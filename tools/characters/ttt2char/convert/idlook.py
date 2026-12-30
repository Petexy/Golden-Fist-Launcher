"""A Tekken 8 costume material's IDs brought to a definition's colours (TEKKEN8['id_look']).

Tekken 8 draws some of a costume's IDs far from what its colour formula bakes (tekken8/bake.py bake_costume): a pale
shirt over a dark detail texture comes out near black, a red leather a dull brown, where its own renders show them
white and red (its lights, sheen and tone curve; TTT2's lights a texture as it is). A definition names, per material,
per ID (4 x channel + level, as the ID map's IDnn), the linear mean colour those texels take, and optionally how much of
their shading they keep: {material: {id: (r, g, b) or (r, g, b, contrast)}}. Each texel keeps its share of the ID's
mean luma raised to `contrast` (1: a plain gain per channel; 0.5: its folds and stitches half as deep), blended in by the
ID map's ramp as the colours are (a later channel on top where it covers). The material's other IDs are as all costume
materials are (tekken8/bake.py film_darks: their darks as deep as Tekken 8's film curve makes them).

Player 2's costume is the same cloth in other colours: an ID it leaves in player 1's colour takes the look as it is, one
it recolours keeps its own hue and gets as much brighter as player 1's does; where player 1's gets darker it stays as
baked, for that is about his colour: black leather is lit deeper than the red one it becomes (looks_2p).
"""
import numpy as np

from ..tekken8 import bake as bake8

LUMA = np.array([0.2126, 0.7152, 0.0722], np.float32)
CORE = 0.5                  # the texels an ID's mean is taken over: its ramp at least this (not its blended edges)


def apply(rgb, eff, textures, looks):
    """rgb (H, W, 3) linear, a costume material's bake; eff its effective parameters; looks {id: (r, g, b[, contrast])}
    -> rgb with those IDs' texels at their looks' means (the module notes). Without an ID map, rgb as it is."""
    t, v = eff['textures'], eff['vectors']
    split = [int(round(v.get('SplitNumberPerChannel', {}).get(k, 0.0))) for k in 'rgba']
    if not looks or not textures.exists(t.get('ID_Map')) or not any(n > 0 for n in split):
        return rgb
    return _apply(rgb, _id_map(eff, textures, rgb.shape[:2]), split, looks, bake8.film_darks(rgb, eff))


def looks_2p(rgb, eff, rgb_2p, eff_2p, textures, looks):
    """The looks player 2's bake rgb_2p takes, for player 1's bake rgb (as baked, before its looks) and its looks."""
    t, v = eff['textures'], eff['vectors']
    split = [int(round(v.get('SplitNumberPerChannel', {}).get(k, 0.0))) for k in 'rgba']
    if not looks or not textures.exists(t.get('ID_Map')) or not any(n > 0 for n in split):
        return {}
    idmap = _id_map(eff, textures, rgb.shape[:2])
    out = {}
    for i, look in looks.items():
        names = 'ID%02d_Color' % i, 'ID%02d_DontColorOP' % i
        same = (v.get(names[0]) == eff_2p['vectors'].get(names[0])
                and eff['scalars'].get(names[1]) == eff_2p['scalars'].get(names[1]))
        core = _shown(idmap, split, i) >= CORE
        if not same and core.any():
            gain = float(np.dot(look[:3], LUMA)) / max(float((rgb[core] @ LUMA).mean()), 1e-6)
            if gain < 1:
                continue
            look = tuple(np.clip(rgb_2p[core].mean(0) * gain, 0, 1)) + tuple(look[3:])
        out[i] = look
    return out


def _id_map(eff, textures, shape):
    return bake8._resize(textures.image(eff['textures']['ID_Map'], bake8.ID_MAP_SIZE)[0], shape, nearest=True)


def _shown(idmap, split, i):
    """How much of each texel the ID `i` is, 0..1: later channels lie on top."""
    ch, j = (i - 1) // bake8.IDS_PER_CHANNEL, (i - 1) % bake8.IDS_PER_CHANNEL + 1
    shown = np.ones(idmap.shape[:2], np.float32)
    for c in range(ch, 4):
        if split[c] > 0:
            k, mask = bake8.id_levels(idmap[..., c], split[c])
            shown = shown * (np.where(k == j, mask, 0.0) if c == ch else 1.0 - np.where(k > 0, mask, 0.0))
        elif c == ch:
            return shown * 0.0
    return shown


def _apply(rgb, idmap, split, looks, others=None):
    """apply() on an ID map already at rgb's size (H, W, 4) uint8 and the material's SplitNumberPerChannel; others: the
    colours of the IDs without a look (rgb's own)."""
    rgb = np.asarray(rgb, np.float32)
    luma = rgb @ LUMA
    levels = [bake8.id_levels(idmap[..., ch], split[ch]) if split[ch] > 0 else None for ch in range(4)]
    others = rgb if others is None else others
    out = others
    for ch in range(4):
        if levels[ch] is None:
            continue
        k, mask = levels[ch]
        layer = others.copy()
        for j in range(1, min(split[ch], bake8.IDS_PER_CHANNEL) + 1):
            look = looks.get(bake8.IDS_PER_CHANNEL * ch + j)
            if look is None:
                continue
            core = _shown(idmap, split, bake8.IDS_PER_CHANNEL * ch + j) >= CORE
            if not core.any():
                continue
            target = np.asarray(look[:3], np.float32)
            contrast = float(look[3]) if len(look) > 3 else 1.0
            mean = np.maximum(rgb[core].mean(0), 1e-6)
            mean_luma = max(float(luma[core].mean()), 1e-6)
            share = np.power(np.maximum(luma, 1e-6) / mean_luma, contrast - 1.0)[..., None]
            on = k == j
            layer[on] = (rgb * (target / mean) * share)[on]
        out = out + np.where(k > 0, mask, 0.0).astype(np.float32)[..., None] * (layer - out)
    return np.clip(out, 0, 1).astype(np.float32)
