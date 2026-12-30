"""An added fighter's eyes: the colour TTT2's eye shader draws as its own game shows it, and the eye's other textures.

TTT2's eye shader draws 2 x light x blue x stored ^ 2 (as its skin shader raises the stored colour to 2.6: skin.py),
blue the shine map's: 1 on the iris, 0.72 on the white. So an iris stored as its game has it came out nearly black: an
eye is stored as LEVEL x encoded ^ (1 / 2), its iris by sqrt(0.72) = 0.85 less, which the map gives back. LEVEL is
TTT2's own eye textures' white against the other games', over the fighters both have: Tekken 7's 26 0.90 (scatter
0.06), Tekken 8's 23 0.77 (0.05); their irises 0.70 and 0.64 (0.25: TTT2 painted many another colour), 0.8 of the
whites'. Without the power the whites scatter by 0.10. Tekken 8's lids shade the eye deeper than TTT2's (bake.
bake_eye_shadow: 0.3 a third of the way down, 0.16 half way, against 0.2 and 0.1), so at 0.77 its whites were grey
on the screen (Reina's 153 beside Jun's 180 in one intro, Azucena's and Miary Zo's own pictures' as bright as their
cheeks): they are stored that much brighter, 0.84; its irises, right beside their pictures, stay.

The template's other eye textures (a normal map, a shine map with the painted glint and a ring over the iris, the wet
layer's normal map) are the same in TTT2's fighters: an added fighter takes them, scaled to its iris (their mean colours,
which a texture the source has none for takes otherwise, leave the eye a dull disc without a glint). The shine map's
black round pupil is filled as the iris round it: the other games paint their pupils, and not all are round or black
(Eliza's and Azazel's slits, Angel Jin's gold middle vanished under it).

Written for this project from the files themselves (no third-party code).
"""
import numpy as np
from PIL import Image

from .srgb import linear_to_srgb, srgb_to_linear

LEVEL = {'tekken7': 0.90, 'tekken8': 0.84}              # the white's
IRIS_LEVEL = {'tekken7': 0.765, 'tekken8': 0.655}       # the iris's: 0.85 of 0.90 and 0.77
IRIS = 0.44                         # the iris's width in TTT2's eye textures, of the texture's (Tekken 7's: the same)
SAME = 0.03                         # an iris this near IRIS (relative) takes the template's maps as they are
SHINE_SLOT = 2                      # the shine map's place among an eye material's textures
SHADE_OFFSET = 0.5                  # mm: how far the lids' shadow over a Tekken 8 eye is moved forward (it lies 0.25 mm
                                    # over the eyeball; TTT2's own 0.4 to 3: the depth buffer tells them apart)
PUPIL = 0.13                        # its pupil and the pupil's soft edge lie within this of the middle (0.09, 0.1)


def stored(rgb, game, width, tint=None):
    """An eye texture (linear rgb), its iris `width` wide, as TTT2 stores it (linear: albedo_image encodes it). tint: a
    factor (r, g, b) on the iris's linear colour (a definition's TEKKEN8['iris'])."""
    h, w = rgb.shape[:2]
    y, x = np.mgrid[:h, :w]
    r = np.hypot((x + 0.5) / w - 0.5, (y + 0.5) / h - 0.5) / (width / 2)
    white = np.clip((r - 0.95) / 0.1, 0, 1)[..., None]
    level = IRIS_LEVEL[game] + (LEVEL[game] - IRIS_LEVEL[game]) * white
    if tint is not None:
        # (less towards its dark grey edge: tinted, that was a green ring)
        inside = np.clip((0.95 - r) / 0.2, 0, 1)[..., None]
        rgb = rgb * (1 + inside * (np.asarray(tint, np.float32) - 1))
    # (over 1: an iris that glows)
    encoded = np.where(rgb > 1, 1.055 * np.maximum(rgb, 1) ** (1 / 2.4) - 0.055, linear_to_srgb(np.clip(rgb, 0, 1)))
    a = level * np.maximum(encoded, 1e-3) ** 0.5
    return srgb_to_linear(np.clip(a, 0, 1)).astype(np.float32)


def shade(alpha, glow):
    """The opacity of the lids' shadow over an eye whose iris glows (tekken8.bake.iris_glow): it takes the same part of
    a light 1 + glow times as bright, over what the screen shows (Angel Jin's narrow eyes went dark under it)."""
    return 1 - np.minimum((1 - alpha) * (1 + glow) ** (1 / 2.2), 1)


def shine(image):
    """The template's shine map ((H, W, 4) uint8: red the shine, green the painted glint, blue the light) with its pupil
    as its iris; the glint stays."""
    h, w = image.shape[:2]
    y, x = np.mgrid[:h, :w]
    r = np.hypot((x + 0.5) / w - 0.5, (y + 0.5) / h - 0.5)
    ring = image[(r > PUPIL) & (r < 0.9 * IRIS / 2)]
    out = image.copy()
    for c in (0, 2):
        out[r <= PUPIL, c] = np.median(ring[:, c])
    return out


def iris_width(eff, game):
    """The iris's width in the eye texture baked from material `eff`, of the texture's."""
    if game == 'tekken8':
        from ..tekken8 import bake
        return bake.iris_width(eff)
    return IRIS


def is_tekken7(eff):
    """Whether a Tekken 7 material is an eye's (M_CH_Eye_IN, _02, _mrz) with its two colours."""
    return eff['base'].startswith('M_CH_Eye_IN') and {'Color01', 'Color02'} <= set(eff['vectors'])


def _tint(v):
    return np.array([v['r'], v['g'], v['b']], np.float32)


def tekken7_colour(eff, textures):
    """The colour (linear) and alpha of a Tekken 7 eye, by its compiled pixel shaders. M_CH_Eye_IN paints the whole eye
    in Diffuse, the iris x Color01, the white round it x Color02; the later fighters' (_02, and Noctis's _mrz) take the
    iris from a texture of its own, Iris x Color02 (_02: x max(1, 1 + 20 (its largest - 0.9))), over Diffuse x
    Color01. The iris is where the mask's red is (Specular_Mask, Height_Spec_Rough; _mrz: a texture of its shader)."""
    t, one, two = eff['textures'], _tint(eff['vectors']['Color01']), _tint(eff['vectors']['Color02'])
    base, alpha = textures.linear(t['Diffuse'])
    masks = [t.get('Specular_Mask'), t.get('Height_Spec_Rough')] + list(eff.get('fixed', []))
    masks = [x for x in masks if textures.exists(x)]
    m = _sized(textures.linear(masks[0])[0][..., :1], base.shape[:2]) if masks else np.zeros(base.shape[:2] + (1,))
    if textures.exists(t.get('Iris')):
        k = max(1.0, 1.0 + 20.0 * (float(two.max()) - 0.9)) if eff['base'].endswith('_02') else 1.0
        white, iris = base * one, _sized(textures.linear(t['Iris'])[0], base.shape[:2]) * two * k
    else:
        white, iris = base * two, base * one
    return np.clip(white + m * (iris - white), 0, 1).astype(np.float32), alpha


def _sized(a, shape):
    if a.shape[:2] == shape:
        return a
    return np.stack([np.asarray(Image.fromarray(a[..., c].astype(np.float32)).resize(shape[::-1], Image.BILINEAR))
                     for c in range(a.shape[-1])], -1)


def fitted(image, width):
    """A template's eye map ((H, W, 4) uint8, its iris IRIS wide) for an eye texture whose iris is `width` wide: scaled
    about its middle, its edge's colour round it (or cut)."""
    if abs(width / IRIS - 1.0) < SAME:
        return image
    h, w = image.shape[:2]
    dh, dw = max(2, int(round(h * width / IRIS))), max(2, int(round(w * width / IRIS)))
    # (each channel by itself: Pillow weights an RGBA picture's colours by its alpha)
    small = np.stack([np.asarray(Image.fromarray(image[..., c]).resize((dw, dh), Image.BICUBIC))
                      for c in range(image.shape[-1])], -1)
    if width > IRIS:
        y, x = (dh - h) // 2, (dw - w) // 2
        return small[y:y + h, x:x + w].copy()
    out = np.empty_like(image)
    out[:] = np.median(np.concatenate([small[0], small[-1]]), 0)
    y, x = (h - dh) // 2, (w - dw) // 2
    out[y:y + dh, x:x + dw] = small
    return out
