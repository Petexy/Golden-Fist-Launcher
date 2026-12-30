"""Unit tests of ttt2char.convert.skin: another game's skin as TTT2's skin shader draws it (light x 2.4 a ^ 2.6), on
made-up colours (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import os
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import skin                     # noqa: E402
from ttt2char.convert.srgb import linear_to_srgb, srgb_to_linear   # noqa: E402

FAIR, DARK, MAUVE, GREY = (0.45, 0.21, 0.14), (0.10, 0.04, 0.02), (0.11, 0.06, 0.10), (0.2, 0.2, 0.2)


def drawn(rgb):
    """What TTT2's skin shader puts on the screen of a stored texture (linear rgb) in a light of 1."""
    return skin.SHADER_GAIN * np.asarray(linear_to_srgb(rgb), np.float64) ** skin.POWER


def flat(colour, n=4):
    out = np.zeros((n, n, 3), np.float32)
    out[:] = colour
    return out


class Stored(unittest.TestCase):
    def test_drawn_as_its_own_picture(self):
        """The shader draws every skin, fair or dark, as its own game's picture colour x one factor per channel."""
        for game in ('tekken7', 'tekken8'):
            level = np.array(skin.LEVEL[game])
            for colour in (FAIR, DARK):
                shown = drawn(skin.stored(flat(colour), level))[0, 0]
                np.testing.assert_allclose(shown / linear_to_srgb(np.array(colour)),
                                           skin.SHADER_GAIN * level ** skin.POWER, rtol=1e-4)

    def test_contrast_is_the_picture_s(self):
        tex = flat(FAIR)
        tex[0] = np.array(FAIR) * 0.4                      # (a shaded part of the same skin)
        shown = drawn(skin.stored(tex, skin.LEVEL['tekken8']))
        np.testing.assert_allclose(shown[0, 0] / shown[2, 0], linear_to_srgb(tex[0, 0]) / linear_to_srgb(tex[2, 0]),
                                   rtol=1e-3)

    def test_other_colours_keep_their_hue(self):
        level = skin.LEVEL['tekken7']
        tex = flat(FAIR)
        tex[0, 0], tex[0, 1] = MAUVE, GREY
        k = drawn(skin.stored(tex, level)) / linear_to_srgb(tex)
        np.testing.assert_allclose(k[0, 1], skin.brightness(level), rtol=1e-3)           # (grey stubble: grey)
        whole = k[2, 2].max() - k[2, 2].min()
        self.assertLess(k[0, 0].max() - k[0, 0].min(), 0.2 * whole)                      # (mauve: nearly one factor)

    def test_tekken7_s_marks_stand_out(self):
        """A Tekken 7 skin's own colour is stored as any skin's; a tattoo on it is drawn darker than its picture's
        share of the skin, a highlight painted on it less bright; darker stays darker."""
        level = np.array(skin.LEVEL['tekken7'])
        tex = flat(FAIR, 8)
        shares = (0.02, 0.1, 0.4, 0.8, 1.2, 1.5)
        tex[0, :6] = np.array(FAIR) * np.array(shares)[:, None]
        even, own = drawn(skin.stored(tex, level)), drawn(skin.stored(tex, level, game='tekken7'))
        np.testing.assert_allclose(own[2, 0], even[2, 0], rtol=1e-3)
        self.assertTrue((own[0, 1] < 0.75 * even[0, 1]).all())
        self.assertTrue((own[0, 5] < even[0, 5]).all())
        self.assertTrue((np.diff(own[0, :6, 0]) > 0).all())

    def test_black_and_white(self):
        out = skin.stored(np.array([[[0, 0, 0], [1, 1, 1], [2, 2, 2]]], np.float32), skin.LEVEL['tekken7'], FAIR)
        self.assertTrue(np.isfinite(out).all())
        self.assertTrue((out >= 0).all() and (out <= 1).all())
        self.assertEqual(out.dtype, np.float32)

    def test_skin_colour(self):
        """The skin's own colour, not that of the hair painted on a scalp; of a part of the texture if one is given."""
        tex = flat(FAIR)
        tex[:2] = (0.02, 0.02, 0.02)
        np.testing.assert_allclose(skin.skin_colour(tex), FAIR, rtol=1e-6)
        white = flat(FAIR, 8)
        white[:2] = (0.9, 0.9, 0.9)                        # (what Tekken 7 leaves white under the clothes)
        np.testing.assert_allclose(skin.skin_colour(white, game='tekken7'), FAIR, rtol=1e-6)
        self.assertGreater(skin.skin_colour(white)[2], 1.5 * FAIR[2])
        where = np.zeros((4, 4), bool)
        where[:2] = True
        np.testing.assert_allclose(skin.skin_colour(tex, where), 0.02, rtol=1e-6)


class Levels(unittest.TestCase):
    def test_brightness(self):
        self.assertAlmostEqual(skin.brightness((1.0, 1.0, 1.0)), skin.SHADER_GAIN, places=6)
        for game, level in skin.LEVEL.items():
            self.assertTrue(1.2 < skin.brightness(level) < 1.8, game)
            grey = skin.grey_level(level)
            self.assertAlmostEqual(skin.brightness((grey,) * 3), skin.brightness(level), places=6)
            self.assertTrue(min(level) < grey < max(level))

    def test_level_of_gain(self):
        """The level that leaves a skin of this colour where a linear gain put it, whatever the colour."""
        for colour, gain in ((FAIR, (1.26, 1.28, 1.63)), (DARK, (2.0, 2.5, 3.0)), (FAIR, (1.0, 1.0, 1.0))):
            level = skin.level_of_gain(colour, gain)
            np.testing.assert_allclose(skin.stored(flat(colour), level)[0, 0], np.array(colour) * gain, rtol=1e-4)

    def test_level_of_gain_flattens_the_rest(self):
        """... and its shades nearer to it than the gain leaves them (the shader's power brings them back)."""
        gain = (1.2, 1.2, 1.2)
        tex = flat(FAIR)
        tex[0] = np.array(FAIR) * 0.4
        out = skin.stored(tex, skin.level_of_gain(FAIR, gain), FAIR)
        self.assertGreater(out[0, 0, 0] / out[2, 0, 0], 0.4)
        self.assertLess(out[0, 0, 0], out[2, 0, 0])


class Masked(unittest.TestCase):
    def test_no_mask_is_stored(self):
        tex = flat(FAIR)
        tex[1] = DARK
        level = np.array(skin.LEVEL['tekken8'])
        np.testing.assert_allclose(skin.masked(tex, np.zeros((4, 4)), None, level), skin.stored(tex, level), atol=1e-6)

    def test_all_masked(self):
        """A texture without any skin: greys as bright as the skin, no colour of the skin's in them."""
        level = np.array(skin.LEVEL['tekken8'])
        out = drawn(skin.masked(flat(GREY), np.ones((4, 4)), None, level))
        np.testing.assert_allclose(out[0, 0], skin.brightness(level) * srgb(0.2), rtol=1e-3)


def srgb(x):
    return float(linear_to_srgb(np.array([x]))[0])


class Even(unittest.TestCase):
    def test_other_hues_take_the_skin_s(self):
        """White filling becomes skin, a cold vein the skin's hue at its own brightness; the skin and its folds stay."""
        warm, fold = (0.3, 0.15, 0.06), (0.1, 0.05, 0.02)
        rgb = np.array([[warm] * 8, [fold, (0.9, 0.9, 0.9), (0.05, 0.08, 0.08)] + [warm] * 5], np.float32)
        out = skin.even(rgb, warm)
        np.testing.assert_allclose(out[0], rgb[0], atol=1e-6)
        np.testing.assert_allclose(out[1, 0], fold, atol=1e-6)
        np.testing.assert_allclose(out[1, 1], warm, atol=1e-6)
        np.testing.assert_allclose(out[1, 2] / out[1, 2, 0], np.array(warm) / warm[0], atol=1e-5)
        self.assertAlmostEqual(float(out[1, 2] @ skin.LUMA), float(rgb[1, 2] @ skin.LUMA), places=5)


class LeastGrey(unittest.TestCase):
    def test_a_skin_keeps_some_blue(self):
        rgb = flat((0.40, 0.20, 0.10))
        s = skin.least_grey(rgb)
        self.assertLess(s, 0.0)                     # (it may still get more colourful)
        out = rgb + s * ((rgb @ skin.LUMA7)[..., None] - rgb)
        self.assertAlmostEqual(float(out[0, 0, 2] / out[0, 0, 0]), skin.LEAST_BLUE, places=4)
        self.assertGreater(skin.least_grey(flat((0.40, 0.20, 0.05))), 0.0)
        self.assertAlmostEqual(skin.least_grey(flat((0.40, 0.20, 0.40 * skin.LEAST_BLUE))), 0.0, places=5)

    def test_a_skin_keeps_some_of_its_colour(self):
        """A negative Desaturation never greys: a texture without blue (Akuma's) keeps a part of it."""
        brown, pale = flat((0.40, 0.20, 0.05)), flat((0.40, 0.25, 0.20))
        self.assertAlmostEqual(skin.desaturation(brown, -0.4), -0.4 * skin.OWN_KEPT)
        self.assertEqual(skin.desaturation(pale, -0.1), -0.1)
        self.assertEqual(skin.desaturation(brown, 0.2), 0.2)
        between = flat((0.40, 0.20, 0.10))
        self.assertAlmostEqual(skin.desaturation(between, -0.1), skin.least_grey(between))


if __name__ == '__main__':
    unittest.main()
