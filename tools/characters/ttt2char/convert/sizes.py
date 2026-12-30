"""How large an added fighter's textures are kept: by how large the surface they cover is on the body.

TTT2's own fighters have 1.2-1.3 texels for each mm of their faces and 0.8-1.3 for each mm of their clothes, in every
map of a material (Lili's dress and Nina's top 512 x 1024), and the select screen shows a fighter at about 1 pixel a mm
(a 2560 x 1440 picture; a fight at 0.6). Every texture capped at 512 and the largest halved again, the added fighters'
clothes had 0.13-0.6 (Kazumi's robe 0.21, her own game's 0.84) and their normal and shine maps half of that: no seams,
no weave, no zip teeth. A cloth's textures are now as large as its surface asks for: the smallest power of two with
TEXELS for each mm, MOST at most and never more than its game has. A small piece gets a smaller one than its game's (a
buckle's 512 texels over 2 cm were not seen by anyone), which pays for much of the large ones.

Faces, hair and skin stay at 512 (model.MAX_TEX): a face has TTT2's own 1.3 texels a mm there, and at 1024 the pores'
and the strands' noise, averaged away at 512, comes back as grain (TTT2's skin shader raises it to the power 2.6). Their
small pieces are halved while FINE for each mm are left.

A cloth that shows half or less of its picture's rows or columns gets that part alone (windows): Kunimitsu's two scarf
ends lie on the top fifth of a picture they share with the scarf and its fringe, and had 256 x 48 texels for a metre
each, their blossoms as squares.

What a fight has room for is less than all clothes ask for: model.TextureBank.fit halves what has the most bytes for its
surface until a fighter fits (model.TEXTURE_BUDGET), so what is left is spread as evenly over the body as it can be.
An Improved fighter's clothes ask for twice as much (FINER_TEXELS) and have more room (model.IMPROVED_TEXTURES); its
face, hair and skin are the same.
"""
import math

import numpy as np

TEXELS = 0.8                    # cloth: texels for each mm at least (TTT2's own clothes: 0.8-1.3)
MOST = 1024                     # a cloth's texture at most, on its longest side (its game's own are 2048 at most)
LEAST = 128                     # and at least (what its uvs leave of a small piece's map is a part of it)
FINE = 3.0                      # a face's and hair's, 512 at most (model.MAX_TEX): halved while this is left (a
                                # moustache, an eye's gloss, a brow of 9-20; TTT2's own faces 1.3)
FINER_TEXELS, FINER_MOST = 1.6, 2048    # a cloth's in an Improved fighter (improved.py): twice as fine, and as large
                                # as its game's own
CANVAS = 1024                   # but its colour, player 2's mask and its shine: before a fighter is drawn the title
                                # colours every colour texture on one canvas of this size (sub_06A5EC24), and of a
                                # larger one shows the first quarter four times over
STEPS = 64                      # windows: their edges lie on this part of a picture (whole texels from 64 on) ..
AROUND = 1 / 64                 # .. and this much of it stays round what is shown (the filter and the mips reach there)


def surfaces(prims):
    """{material: (texture widths for each mm of its surface, its surface in mm2)} of the model's prims: the median over
    the surface (by area) of a triangle's size in the texture against its size on the body, so a texture w x h texels
    has sqrt(w h) x the first for each mm. A material without a surface or without uvs is left out."""
    parts = {}
    for p in prims:
        t = np.asarray(p['tris'], np.int64)
        a, b, c = (p['pos'][t[:, i]] for i in range(3))
        area = np.linalg.norm(np.cross(b - a, c - a), axis=1) / 2
        a, b, c = (p['uv'][t[:, i]] for i in range(3))
        e, f = b - a, c - a
        parts.setdefault(p['material'], []).append((area, np.abs(e[:, 0] * f[:, 1] - e[:, 1] * f[:, 0]) / 2))
    out = {}
    for name, found in parts.items():
        area, uv = (np.concatenate(x) for x in zip(*found))
        seen = (area > 1e-6) & (uv > 0)
        if seen.any():
            area, uv = area[seen], uv[seen]
            order = np.argsort(uv / area)
            half = order[np.searchsorted(np.cumsum(area[order]), area.sum() / 2)]
            out[name] = math.sqrt(uv[half] / area[half]), float(area.sum())
    return out


def windows(prims, materials):
    """{material: (left, top, width, height)}, in STEPS of its picture, for those of the `materials` that show a half, a
    quarter or an eighth of its columns or rows at most (each apart; what runs over the picture's edge shows all)."""
    out = {}
    for name in materials:
        uv = np.concatenate([p['uv'][np.unique(p['tris'])] for p in prims if p['material'] == name])
        uv = uv - np.floor(np.median(uv, 0))
        at, size = [0, 0], [STEPS, STEPS]
        for k, (low, high) in enumerate(zip(uv.min(0), uv.max(0))):
            if low < 0 or high > 1:
                continue
            first = math.floor(max(low - AROUND, 0) * STEPS)
            last = math.ceil(min(high + AROUND, 1) * STEPS)
            size[k] = min(n for n in (STEPS, STEPS // 2, STEPS // 4, STEPS // 8) if n >= last - first)
            at[k] = min(first, STEPS - size[k])
        if min(size) < STEPS:
            out[name] = (*at, *size)
    return out


def windowed(prims, found):
    """The prims with the uvs of the materials `found` (windows) on those parts of their pictures."""
    out = []
    for p in prims:
        if p['material'] in found:
            at, size = np.array(found[p['material']], np.float64).reshape(2, 2) / STEPS
            used = np.unique(p['tris'])
            uv = np.array(p['uv'], np.float64)          # (a part's prims share their streams)
            tile = np.floor(np.median(uv[used], 0))     # (the picture may be laid whole tiles away)
            uv[used] = (uv[used] - tile - at) / size
            p = dict(p, uv=uv.astype(p['uv'].dtype))
        out.append(p)
    return out


def part(picture, window):
    """The window (windows) of a picture (h, w, channels)."""
    h, w = picture.shape[:2]
    picture = picture.repeat(max(1, STEPS // h), 0).repeat(max(1, STEPS // w), 1)
    h, w = picture.shape[:2]
    left, top, width, height = window
    return picture[top * h // STEPS:(top + height) * h // STEPS, left * w // STEPS:(left + width) * w // STEPS]


def places(prims, width, height, points=6):
    """The texels (y, x) of a texture of width x height the triangles of the prims show, and how much of the body each
    stands for (mm2): `points` x (`points` + 1) / 2 places over every triangle, each its part of the triangle. A
    texture's texels do not count alike: Azucena's chains and wrist bands fill a third of her top's, a hundredth of it
    on her."""
    i, j = np.meshgrid(np.arange(points), np.arange(points), indexing='ij')
    keep = i + j < points
    at = np.stack([i[keep], j[keep], points - 1 - i[keep] - j[keep]], 1)
    at = (at + 1 / 3) / points                          # (the middles of the parts a side in `points` makes)
    texels, shares = [], []
    for p in prims:
        t = np.asarray(p['tris'], np.int64)
        a, b, c = (p['pos'][t[:, i]] for i in range(3))
        area = np.linalg.norm(np.cross(b - a, c - a), axis=1) / 2
        uv = np.einsum('kc,tcd->tkd', at, np.asarray(p['uv'], np.float64)[t]).reshape(-1, 2) * (width, height)
        texels.append(np.floor(uv).astype(np.int64) % (width, height))
        shares.append(np.repeat(area / len(at), len(at)))
    x, y = np.concatenate(texels).T
    return y, x, np.concatenate(shares)


def longest(width, height, widths, texels=TEXELS, most=MOST, least=LEAST):
    """The longest side of a texture of width x height texels (its game's) on a surface with `widths` texture widths for
    each mm (surfaces): halved while `texels` for each mm are left, and to `most`."""
    side = max(width, height)
    has = math.sqrt(width * height) * widths            # texels for each mm at the size its game has
    while side > most or (side // 2 >= least and has / 2 >= texels):
        side, has = side // 2, has / 2
    return side
