"""Tekken 7 (or Tekken 8) skin -> TTT2 skin: the colour TTT2's skin shader draws as its own game shows it.

TTT2's skin shader (every body skin, the faces' too) puts light x 2.4 a ^ 2.6 on the screen, a the colour stored in
the texture, and nothing encodes the picture after it. What is on the screen is so the texture's picture colour
(sRGB) of the other two games times the light, once a texel is stored as

    a = A x encoded ^ (1 / 2.6)

with A per channel. A is measured: over the fighters both games have (26 of Tekken 7, 23 of Tekken 8, men and women,
fair and dark), TTT2's own face textures lie on this curve through the other game's baked faces, one A for them all
(spread of A 0.045 for Tekken 7, where a linear gain spreads by 0.13-0.2; Tekken 8's men and women give the same A).
A linear gain (what this module was before) keeps the source's contrast, which the shader's power then makes 2.6 times
as strong: faint tints came out as red blotches and clown lips (Reina), the front of a fair face burnt out (Lucky
Chloe), and each of a fighter's skins (face, neck, body) at a step from the next. A fixed target colour is no way
round it: it bleaches dark fighters (Eddy by 34 levels, Marduk by 26).

The power 1 / 2.6 holds between skins, from one fighter's mean colour to the next. Inside one Tekken 7 skin TTT2's own
textures are not so even: over the same 26 faces the dark texels (a fold, a brow, a beard's shade, a scar) lie on a
slope of 0.52, the ones brighter than the skin on 0.26 (CONTRAST). At 1 / 2.6 throughout, everything drawn on a skin
was fainter than in either game: Fahkumram's black ink was grey, his chest's garuda brown, Geese's scars nearly gone.

Written for this project from the files themselves (no third-party code).
"""
import numpy as np

from .srgb import linear_to_srgb, srgb_to_linear

POWER = 2.6                         # the shader's: 2 x (1 + 0.3)
SHADER_GAIN = 2.4                   # what it multiplies by
LEVEL = {'tekken7': (0.912, 0.836, 0.786), 'tekken8': (0.908, 0.842, 0.806)}      # A, by the source's game
CONTRAST = {'tekken7': (0.52, 0.26)}    # the powers of texels much darker and much brighter than their skin's colour
BEND = 0.15                         # over how much (ln) round the skin's colour one goes over into the other
LUMA = np.array([0.2126, 0.7152, 0.0722])
LUMA7 = np.array([0.3, 0.59, 0.11])     # (the one Tekken 7's skin shader desaturates by)
LEAST_BLUE = 0.22                   # a skin's blue over its red (linear) at the least: least_grey
OWN_KEPT = 0.4                      # how much of a negative Desaturation it keeps in any case: desaturation
LEAST = 1e-3                        # (0 ^ (1 / 2.6) has no slope)


def brightness(level):
    """How much brighter than its own game's picture a skin of this level is drawn, by its luma: what the other parts
    of a face (eyes, teeth) are brought to beside it."""
    return float((SHADER_GAIN * np.asarray(level, np.float64) ** POWER) @ LUMA)


def grey_level(level):
    """The one A that draws as bright as `level`, without its tint."""
    return float((brightness(level) / SHADER_GAIN) ** (1.0 / POWER))


def _warmth(c):
    return (c[..., 0] - c[..., 2]) / np.maximum(c.sum(-1), 1e-6)


def skin_colour(rgb, where=None, game=None):
    """The colour (linear) of a skin texture's skin, of `where` ((H, W) bool) if given: the mean of its texels at least
    as bright as the median one (a face's texture also holds the hair painted on its scalp, its brows and nostrils).
    Tekken 7's textures also hold white (what the clothes cover, nails, the filling between the parts: a sixth of
    Akuma's body, whose bright half is 113 92 78 (sRGB) where his skin is 100 70 48): there the median of the texels
    between 0.5 and 1.6 of the upper quartile's luma."""
    c = np.asarray(rgb, np.float64).reshape(-1, 3) if where is None else np.asarray(rgb, np.float64)[where]
    luma = c @ LUMA
    if game == 'tekken7':
        top = np.percentile(luma, 75)
        return np.median(c[(luma >= 0.5 * top) & (luma <= 1.6 * top)], 0)
    return c[luma >= np.median(luma)].mean(0)


def least_grey(rgb):
    """The least share of the way to its luma a Tekken 7 skin texture (linear) with a negative Desaturation is to go
    (below 0: more colourful). Those numbers take nearly all blue out of the base colour (blue over red 0.05-0.11 on
    Katarina's legs, Akuma's arms, Josie's face), which Tekken 7's lighting puts back: in its own pictures the skin in
    half light has 0.21 (Katarina), 0.25 (Josie, Geese) and more (Akuma 0.33). TTT2's own women and dark men have 0.28
    and more, its tanned ones 0.18-0.21 (Christie, Jin, Hwoarang). As the base colour alone, Akuma was orange; at
    0.16 Josie and Katarina were yellower than any woman beside them. Measured on the median texel: the bright half's
    mean has the nails and the pale folds in it, where Akuma keeps his blue."""
    colour = np.median(np.asarray(rgb, np.float64).reshape(-1, 3), 0)
    luma = float(colour @ LUMA7)
    red, blue = float(colour[0]), float(colour[2])
    return (LEAST_BLUE * red - blue) / max(luma - blue - LEAST_BLUE * (luma - red), 1e-6)


def desaturation(rgb, own):
    """The share of the way to its luma a Tekken 7 skin texture (linear) goes for its material's Desaturation `own`:
    less of a negative one where that leaves it no blue (least_grey), but OWN_KEPT of it at the least. Akuma's texture
    is short of blue itself: at least_grey alone his -0.4 became up to 0.11, greyer than the texture, and he was khaki
    (green and blue over red, sRGB: 0.71 0.50; in his in-engine picture 0.52-0.64 0.24-0.37; now 0.66 0.37)."""
    if own >= 0:
        return own
    return max(own, min(least_grey(rgb), OWN_KEPT * own))


def level_of_gain(colour, gain):
    """The A that keeps a skin of this mean colour (linear) where a linear gain put it (a definition's SKIN_GAIN)."""
    colour = np.asarray(colour, np.float64)
    return linear_to_srgb(np.clip(colour * np.asarray(gain, np.float64), 0, 1)) \
        / np.maximum(linear_to_srgb(np.clip(colour, 0, 1)), LEAST) ** (1.0 / POWER)


def _toned(encoded, colour, contrast):
    """encoded ^ (1 / 2.6), or with a contrast (CONTRAST's) that of the skin's colour (encoded too) with the texels'
    distance from it at their own powers, channel by channel."""
    encoded = np.maximum(encoded, LEAST)
    if contrast is None:
        return encoded ** (1.0 / POWER)
    colour = np.maximum(colour, LEAST)
    dark, bright = contrast
    t = np.log(encoded / colour)
    bent = 0.5 * (dark + bright) * t - 0.5 * (dark - bright) * (np.sqrt(t * t + BEND * BEND) - BEND)
    return colour ** (1.0 / POWER) * np.exp(bent)


def stored(rgb, level, colour=None, game=None):
    """A skin texture (linear rgb) as TTT2 stores it (linear: albedo_image encodes it). level: A. A lifts red most and
    blue least, which makes up for the warm light TTT2 gives skin: texels of other colours (the mauve painted on
    Lidia's lids, grey stubble, white cloth in the same texture) would turn yellow with it, so a texel takes the tint
    as far as it is coloured like the skin (its red over blue against `colour`'s, the skin's: skin_colour). game: the
    source's, for its CONTRAST (None: 1 / 2.6 throughout)."""
    level = np.asarray(level, np.float64)
    colour = skin_colour(rgb, game=game) if colour is None else np.asarray(colour, np.float64)
    w = np.clip(_warmth(np.asarray(rgb, np.float64)) / max(float(_warmth(colour)), 1e-3), 0, 1)[..., None]
    grey = grey_level(level)
    a = (grey + w * (level - grey)) * _toned(linear_to_srgb(np.clip(rgb, 0, 1)), linear_to_srgb(np.clip(colour, 0, 1)),
                                             CONTRAST.get(game))
    return srgb_to_linear(np.clip(a, 0, 1)).astype(np.float32)


def even(rgb, colour=None, game=None):
    """A skin texture (linear) whose texels of another hue than the skin's take the skin's `colour` (skin_colour), at
    their own brightness or the skin's at most: the less of its warmth they have the more, half of it or less
    altogether. For a skin that is meant to be of one hue and shows what its own game hides (a definition's SKIN_EVEN:
    the white filling on Akuma's body where his arms join it, a patch at the edge of his torn sleeves, and the blue
    green vein on his arm)."""
    rgb = np.asarray(rgb, np.float64)
    colour = skin_colour(rgb, game=game) if colour is None else np.asarray(colour, np.float64)
    other = np.clip(2 * (1 - _warmth(rgb) / max(float(_warmth(colour)), 1e-3)), 0, 1)[..., None]
    own = colour * np.minimum((rgb @ LUMA) / max(float(colour @ LUMA), 1e-6), 1)[..., None]
    return (rgb + other * (own - rgb)).astype(np.float32)


def masked(rgb, other, decal, level, other_gain=None):
    """stored() for a skin texture whose `other` texels ((H, W) 0..1: a definition's mask, tekken8/bake.py skin_parts)
    are no skin (the scales and metal round Angel Jin's face): those keep their own colours at the skin's brightness,
    x other_gain (a linear rgb gain, None: none); then decal ((H, W, 3) colour as the shader is to draw it, (H, W)
    weight, or None) painted over."""
    rgb = np.asarray(rgb, np.float32)
    w = np.clip(1.0 - np.asarray(other, np.float32), 0, 1)[..., None]
    skin = w[..., 0] >= 0.5
    own = stored(rgb, level, skin_colour(rgb, skin) if skin.any() else None)
    grey = grey_level(level)
    lifted = rgb if other_gain is None else np.clip(rgb * np.asarray(other_gain, np.float32), 0, 1)
    kept = stored(lifted, (grey, grey, grey))
    out = kept + w * (own - kept)
    if decal is not None:
        colour, weight = decal
        out = out + np.asarray(weight, np.float32)[..., None] * (np.asarray(colour, np.float32) - out)
    return np.clip(out, 0, 1).astype(np.float32)
