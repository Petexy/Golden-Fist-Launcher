"""A skin's shine and shade, from its own game's maps: TTT2's skin shader beside the colour (skin.py).

What the shader adds to a skin's colour (read from its code; the faces' and the bodies' are the same):

    shine = S.r x (2 x skin(red) x NU_vReg_00 x lamp x (reflection) ^ ((1.08 - S.a) x 25) + ...)
    light = ... x L.r ^ 3

S (slot 2): r how much a texel shines, g its mirror, b 0, a the highlight's width: 239, wide and soft, on every fighter
of the game; L (slot 3): r 251 on them, g and b 0 on their bodies. Flat maps of those means made the added fighters'
faces wax: no wetter lips, nostrils and brows that shine like the cheeks.

  The shine map, over the fighters both games have (each one's median over the front of the face; spread 0.32 for all):
    TTT2's S.r = SHINE7 x Tekken 7's Specular.r, women and men apart (TTT2's men shine more); inside a face the two
        maps have the same contrast, lips to nostrils; their bodies' (S.r 38 of 255 women, 50 men) agree with it
    TTT2's S.r = SHINE8 x (1 - roughness), Tekken 8's roughness lerp(Roughness_Min, Roughness_Max, tx02_RAD.r)
  The shade (Tekken 8): its lerp(AO_Dark, AO_Bright, tx02_RAD.g), 0.5 to 1, the folds and the throat under the chin,
    into the light, which the shader cubes: the plain skin (the map's median) at TTT2's 251, as skin.py's level has it
    (as they are, these maps took 5 % off every skin). (Tekken 7's Specular.b is one its shader multiplies the colour
    by: model.bake_albedo.)
  The shine's colour: over TTT2's 29 fighters NU_vReg_00 = SHINE_COLOUR x (0.75 / the red stored in the skin) ^ 2.3
    (spread 0.15): three times as strong on Raven and Eddy as on Jun, so a highlight is as bright on every skin. All
    added fighters had Jun's, the least of all: the dark ones' skin was dull.

Written for this project from the files themselves (no third-party code).
"""
import numpy as np
from PIL import Image

from . import skin
from .srgb import linear_to_srgb

SHINE7 = {'female': 0.224, 'male': 0.336}
SHINE8 = 0.42
SHINE_COLOUR, SHINE_RED, SHINE_POWER = np.array([0.24, 0.42, 0.47]), 0.75, 2.3
FACE_SIZE, BODY_SIZE = 256, 128     # texels: the maps' longest side (TTT2's bodies have flat ones)


def is_face(name):
    """Whether a skin material is a face's (its maps are seen closest): MI_CH_dnc_skin_face, MI_CH_okm_fac_skin."""
    return '_fac' in name


def _sized(channel, longest):
    """A (H, W) 0..1 channel at `longest` texels on its longest side at most."""
    h, w = channel.shape
    k = max(1, max(h, w) // longest)
    im = Image.fromarray(np.asarray(channel, np.float32))
    return np.asarray(im.resize((max(w // k, 4), max(h // k, 4)), Image.BOX), np.float32)


def _map(red, mean):
    """red ((H, W) 0..1) in the template's texture, whose other channels keep their mean: (H, W, 4) uint8."""
    out = np.empty(red.shape + (4,), np.uint8)
    out[:] = np.asarray(mean, np.float32) + 0.5
    out[..., 0] = np.clip(red * 255.0, 0, 255) + 0.5
    return out


def _rad(eff, textures, channel, size):
    path = eff['textures'].get('tx02_RAD')
    if not path or not textures.exists(path):
        return None
    return _sized(textures.image(path, 2 * size)[0][..., channel].astype(np.float32) / 255.0, size)


def shine_map(eff, textures, game, sex, mean, size=FACE_SIZE):
    """The material's slot 2 texture (H, W, 4), None without a source map: mean: the template texture's mean RGBA."""
    s = eff['scalars']
    if game == 'tekken7':
        path = eff['textures'].get('Specular')
        if not path or not textures.exists(path):
            return None
        shine = SHINE7[sex] * _sized(textures.get(path)[0][..., 0].astype(np.float32) / 255.0, size)
    else:
        rough = _rad(eff, textures, 0, size)
        if rough is None:
            return None
        low, high = s.get('Roughness_Min', 0.0), s.get('Roughness_Max', 1.0)
        shine = SHINE8 * (1.0 - (low + (high - low) * rough))
    return _map(np.clip(shine, 0, 1), mean)


def light_map(eff, textures, mean, size=FACE_SIZE):
    """The material's slot 3 texture (H, W, 4) with Tekken 8's shade in it, None without a source map (Tekken 7)."""
    shade = _rad(eff, textures, 1, size)
    if shade is None:
        return None
    dark, bright = eff['scalars'].get('AO_Dark', 0.5), eff['scalars'].get('AO_Bright', 1.0)
    light = np.clip(dark + (bright - dark) * shade, 0, 1)
    light = np.cbrt(light / max(float(np.median(light)), 1e-3))
    return _map(light * float(mean[0]) / 255.0, mean)


def shine_colour(rgb, game=None):
    """NU_vReg_00's red, green and blue for a skin texture as stored (linear rgb: skin.stored), of a source's game."""
    red = max(float(linear_to_srgb(skin.skin_colour(rgb, game=game)[0])), 0.3)
    return [float(x) for x in SHINE_COLOUR * (SHINE_RED / red) ** SHINE_POWER]
