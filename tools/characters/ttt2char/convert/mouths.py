"""An added fighter's teeth and mouth, as bright as TTT2's own.

TTT2's fighters share one mouth texture and one of teeth, and its shader draws them as skin (2.4 x light x stored ^
2.6). The other games' are painted for shaders of their own:
* Tekken 7's men's teeth are TTT2's texture, but its women's have the mouth's shade painted in: the front teeth as
  bright (the brightest texels 140-166 of 255, TTT2's 157), the side teeth and gums near black (over the mesh a quarter
  of Lucky Chloe's is under 21 where TTT2's is under 86, half under 71 against 119). After the power an open mouth was
  grey to black. Raising every channel to one power (0.4-0.5) below the brightest texels takes it out: the quarters
  come out within 12 of TTT2's, the gums as pale (stored).
* Tekken 7's tongue and throat are TTT2's at 0.77 of its brightness.
* Noctis and Tekken 8's fighters have both in one texture: Noctis's teeth are brighter (182), Clive's darker (117,
  brown), the others' 141.

Written for this project from the files themselves (no third-party code).
"""
import numpy as np

from .srgb import linear_to_srgb, srgb_to_linear

LUMA = np.array([0.299, 0.587, 0.114], np.float32)
TEETH, MOUTH = 81 / 255, 55 / 255       # the mean lumas of TTT2's two textures
TOP = 150 / 255                         # the teeth's front (between the brightest texels and what most of it has)
FRONT = 99.5                            # percent: a texture's tooth surface is as bright as its brightest texels
DARK = 4 / 255                          # added under the power: the compression's noise in black stays dark
LEAST = 0.2                             # the power


def kind(name, names):
    """'teeth', 'mouth' or 'both': what the texture of the mouth material `name` holds, by its name and whether the
    fighter's materials `names` have teeth of their own."""
    if 'teeth' in name.lower():
        return 'teeth'
    return 'mouth' if any('teeth' in n.lower() for n in names) else 'both'


def stored(rgb, what):
    """The texture (linear rgb (H, W, 3)) of `what` (kind's) as TTT2's shader takes it."""
    encoded = linear_to_srgb(rgb)
    luma = encoded @ LUMA
    if what == 'mouth':
        out = encoded * MOUTH / max(float(luma.mean()), 1e-3)
    else:
        top = max(float(np.percentile(luma, FRONT)), 1e-3)

        def lifted(power):
            return TOP * ((encoded + DARK) / (top + DARK)) ** power
        low, high = LEAST, 1.0
        if what == 'teeth' and float((lifted(1.0) @ LUMA).mean()) < TEETH:
            while high - low > 0.01:
                middle = (low + high) / 2
                low, high = (low, middle) if float((lifted(middle) @ LUMA).mean()) < TEETH else (middle, high)
        out = lifted(high)
    return srgb_to_linear(np.clip(out, 0, 1)).astype(np.float32)
