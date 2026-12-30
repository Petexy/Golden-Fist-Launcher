"""Hair of Tekken 7 and 8 as TTT2's (convert/hair7.py) on made-up strands: the colour levels, the strands' contrast and
grain, the alpha's clumps, the joins of cards and the sheen texture.

    python3 -m unittest discover tools/characters/tests
"""
import os
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import hair7                                  # noqa: E402
from ttt2char.convert.srgb import linear_to_srgb, srgb_to_linear     # noqa: E402


def levels(rgb):
    """Linear colours as sRGB 0..255."""
    return linear_to_srgb(np.asarray(rgb, np.float64)) * 255


def linear(*c):
    return srgb_to_linear(np.array(c, np.float64) / 255.0)


def strands(colour, spread, size=128, grain=False, seed=3):
    """Hair of `colour` (linear) running down v, its strands (columns; grain: single texels) a factor apart."""
    rng = np.random.default_rng(seed)
    factor = np.exp(rng.normal(0, spread, (size if grain else 1, size)))
    return (np.asarray(colour) * np.broadcast_to(factor, (size, size))[..., None]).astype(np.float32)


class Look(unittest.TestCase):
    def test_black_brown_and_light(self):
        black, light = levels(hair7.look(linear(20, 15, 12))), levels(hair7.look(linear(130, 100, 60)))
        self.assertTrue(45 < black @ hair7.LUMA < 62, black)            # (TTT2's black hair: 53 49 46)
        self.assertTrue(135 < light @ hair7.LUMA < 165, light)          # (its light hair: 140-165)
        self.assertGreater(light[0] - light[2], 40)                     # still blond
        # red hair stays as red as it was; black and brown hair loses near half its colour
        red, brown = linear(103, 55, 42), linear(64, 42, 32)
        for own, least, most in ((red, 0.85, 0.95), (brown, 0.4, 0.65)):
            made = hair7.look(own)
            kept = (np.ptp(made) / (made @ hair7.LUMA)) / (np.ptp(own) / (own @ hair7.LUMA))
            self.assertTrue(least < kept < most, kept)
        # any light hair gets that level, however light Tekken 7 made its base colour
        lighter = levels(hair7.look(linear(200, 170, 120))) @ hair7.LUMA
        self.assertLess(abs(lighter - light @ hair7.LUMA), 15)

    def test_grey_stays_grey_and_red_red(self):
        grey = hair7.look(linear(105, 105, 105))
        np.testing.assert_allclose(grey, grey[0], rtol=1e-6)
        red = levels(hair7.look(linear(100, 38, 21)))
        self.assertGreater(red[0], 1.5 * red[1])


class Stored(unittest.TestCase):
    def test_level_and_spread(self):
        alpha = np.ones((128, 128), np.float32)
        for colour, spread in ((linear(130, 100, 60), 0.6), (linear(30, 28, 26), 0.8)):
            out = hair7.stored(strands(colour, spread), alpha, 0.5)
            luma = levels(out) @ hair7.LUMA
            self.assertLess(abs(luma.mean() - levels(hair7.look(colour)) @ hair7.LUMA), 12)
            self.assertTrue(5 < luma.std() < 13, luma.std())             # (TTT2's own: 9)

    def test_under_hair_takes_the_dye(self):
        # hair half as bright as the head's (Lidia's under hair): a shade of its blond, not a brown of its own
        alpha = np.ones((64, 64), np.float32)
        dye = linear(140, 127, 114)
        under = strands(dye * 0.2, 0.1, 64)
        alone, dyed = hair7.stored(under, alpha, 0.5), hair7.stored(under, alpha, 0.5, dye)
        self.assertLess((levels(alone) @ hair7.LUMA).mean(), 80)
        self.assertGreater((levels(dyed) @ hair7.LUMA).mean(), 115)

    def test_dark_parts_of_a_grey_beard(self):
        # a beard dark at its left half and grey at its right: apart where it is no metal, one shade where it is
        alpha = np.ones((128, 128), np.float32)
        beard = strands(linear(115, 100, 90), 0.1)
        beard[:, :64] *= 0.12

        def apart(metal):
            luma = levels(hair7.stored(beard, alpha, 0.5, metal=metal)) @ hair7.LUMA
            return luma[:, 80:120].mean() - luma[:, 8:48].mean()
        self.assertGreater(apart(False), 60)
        self.assertLess(apart(True), 40)

    def test_tips_of_their_own_colour(self):
        # black roots and light tips (Noctis's) stay apart; a head's ordinary shading from root to tip is evened out
        alpha = np.ones((128, 128), np.float32)

        def apart(factor):
            run = np.geomspace(1 / factor, factor, 128, dtype=np.float32)
            hair = strands(linear(40, 42, 48), 0.1) * run[:, None, None]
            luma = levels(hair7.stored(hair, alpha, 0.5)) @ hair7.LUMA
            return luma[-16:].mean() - luma[:16].mean()
        self.assertGreater(apart(5.0), 45)
        self.assertLess(apart(1.8), 30)

    def test_tips_keep_their_hue(self):
        """A dark blue painted from root to tip stays blue; plain black hair as blue is greyed as TTT2's is."""
        alpha = np.ones((128, 128), np.float32)

        def blue(factor):
            run = np.geomspace(1 / factor, factor, 128, dtype=np.float32)
            made = hair7.stored(strands(linear(26, 27, 34), 0.1) * run[:, None, None], alpha, 0.5).mean((0, 1))
            return made[2] / made[0]
        self.assertAlmostEqual(blue(5.0), (linear(26, 27, 34)[2] / linear(26, 27, 34)[0]), delta=0.05)
        self.assertLess(blue(1.5), 0.85 * blue(5.0))

    def test_ends_of_another_dye(self):
        """Kunimitsu: black hair, its lower half crimson; the crimson strong whatever black hair's look is."""
        rgb = strands(linear(39, 33, 39), 0.2)
        alpha, share = np.ones(rgb.shape[:2], np.float32), np.zeros(rgb.shape[:2], np.float32)
        share[64:] = 1.0
        stored = hair7.stored(rgb, alpha, 0.5)
        crimson = linear(115, 14, 40) / linear(39, 33, 39)
        made = hair7.dyed(stored, rgb, alpha, 0.5, crimson, share)
        np.testing.assert_allclose(made[:64], stored[:64], atol=1e-6)
        end = levels(made[64:].mean((0, 1)))
        self.assertGreater(end[0], 130)                          # (a stored 150 is drawn at 144, 90 at 66)
        self.assertGreater(end[0], 2 * end[1])
        self.assertGreater(made[64:].std((0, 1))[0], 0.01)       # its strands are still there

    def test_mean_colour(self):
        a, b = np.full((8, 8, 3), 0.2, np.float32), np.full((8, 8, 3), 0.4, np.float32)
        half = np.zeros((8, 8), np.float32)
        half[:4] = 1
        a[4:] = 9.0                                                      # (never drawn)
        got = hair7.mean_colour([(a, half, 0.5), (b, np.ones((8, 8), np.float32), 0.5)])
        np.testing.assert_allclose(got, (0.2 * 0.5 + 0.4) / 1.5, rtol=1e-5)
        self.assertIsNone(hair7.mean_colour([]))

    def test_grain_smoothed_along_the_strands(self):
        def alike(rgb):                         # (how alike a texel is to the next one down its strand)
            v = rgb @ hair7.LUMA
            v = v - v.mean()
            return float((v * np.roll(v, 1, 0)).mean() / (v * v).mean())
        alpha, colour = np.ones((512, 128), np.float32), linear(106, 102, 100)
        rng = np.random.default_rng(1)
        grit = (colour * np.exp(rng.normal(0, 0.5, (512, 128)))[..., None]).astype(np.float32)
        self.assertLess(alike(grit), 0.1)
        self.assertGreater(alike(hair7.stored(grit, alpha, 0.5)), 0.8)
        combed = hair7.combed(grit, alpha, 0.5)
        self.assertGreater(alike(combed), 0.8)
        self.assertAlmostEqual(float((combed @ hair7.LUMA).mean()), float((grit @ hair7.LUMA).mean()), places=3)
        self.assertLess((levels(combed) @ hair7.LUMA).std(), 12)

    def test_fine_strands_fainter(self):
        # cards whose texels are finer than a strand of TTT2's: their strands wider, never single texels
        def across(rgb):
            v = rgb @ hair7.LUMA
            v = v - v.mean()
            return float((v * np.roll(v, 1, 1)).mean() / (v * v).mean())
        alpha, hair = np.ones((128, 128), np.float32), strands(linear(30, 28, 26), 0.5)
        self.assertLess(across(hair7.stored(hair, alpha, 0.5, texel=0.8)), 0.4)
        self.assertGreater(across(hair7.stored(hair, alpha, 0.5, texel=0.2)), 0.7)

    def test_no_width_of_strands_stronger_than_ttt2s(self):
        """Locks 5 mm wide with dark lines between them come down to TTT2's strength in each width (a sine lies in
        three of them, so 1.6 levels each and 7 together, of 16); what is below it stays."""
        def ribs(depth):                        # (a sine 5 mm long across 0.5 mm texels)
            return np.exp(depth * np.sin(2 * np.pi * np.arange(256) / 10.0)) * np.ones((64, 1))
        on, level = np.ones((64, 256), bool), float(linear(120, 120, 120)[0])
        strong, faint = ribs(0.4), ribs(0.01)
        self.assertLess(hair7._spread(hair7.evened(strong, on, level, 0.5), on, level),
                        0.5 * hair7._spread(strong, on, level))
        np.testing.assert_allclose(hair7.evened(faint, on, level, 0.5), faint, rtol=1e-4)

    def test_narrow_texture_has_no_strands_in_its_shading(self):
        """The shading of whole locks is as coarse across a strip of 64 texels as across 512."""
        on, hair = np.ones((512, 64), bool), np.ones((512, 64), np.float32)
        hair[:, ::4] = 0.5
        self.assertLess(float(hair7._coarse(hair, on).std()), 0.01)

    def test_texel_width(self):
        # a card of 60 x 400 mm over a quarter of the texture's width and all its height
        prim = dict(pos=np.array([[0, 0, 0], [60, 0, 0], [0, -400, 0], [60, -400, 0]], np.float32),
                    uv=np.array([[0.25, 0], [0.5, 0], [0.25, 1], [0.5, 1]], np.float32),
                    tris=np.array([[0, 1, 2], [2, 1, 3]]))
        self.assertAlmostEqual(hair7.texel_width([prim], (512, 256)), 60 / 128, places=5)
        self.assertEqual(hair7.texel_width([], (512, 256)), hair7.TEXEL)


class Alpha(unittest.TestCase):
    def test_clumps(self):
        # a strip fraying into single texels: as many drawn as before, in far fewer pieces along the strands
        rng = np.random.default_rng(0)
        alpha = np.zeros((512, 512), np.float32)
        alpha[:300, 100:300] = 1
        alpha[300:480, 100:300] = rng.random((180, 200)) * np.linspace(1, 0.4, 180)[:, None]
        out = hair7.clumps(alpha, 0.5)
        on, was = out >= 0.5, alpha >= 0.5
        self.assertLess(abs(on.mean() - was.mean()), 0.01)
        cuts = lambda a: int((a[1:] != a[:-1]).sum())                    # noqa: E731
        self.assertLess(cuts(on), 0.2 * cuts(was))
        self.assertTrue(on[5:290, 110:290].all())                        # what was solid stays

    def test_loose_strands_gathered(self):
        """Single hairs finer than a pixel become fewer, wider locks; a solid lock with a texel's width says no more."""
        rng, alpha = np.random.default_rng(4), np.zeros((256, 256), np.float32)
        for x in rng.integers(40, 90, 14):
            alpha[20:230, x] = 1
        plain, locks = hair7.clumps(alpha, 0.5), hair7.clumps(alpha, 0.5, 0.5)
        self.assertGreater(hair7.thin(plain >= 0.5, 0.5), hair7.LOOSE)
        self.assertLess(hair7.thin(locks >= 0.5, 0.5), 0.5 * hair7.thin(plain >= 0.5, 0.5))
        self.assertLess(abs((locks >= 0.5).mean() - (alpha >= 0.5).mean()), 0.01)
        solid = np.zeros((256, 256), np.float32)
        solid[20:230, 40:90] = 1
        np.testing.assert_array_equal(hair7.clumps(solid, 0.5), hair7.clumps(solid, 0.5, 0.5))

    def test_thin(self):
        on = np.zeros((4, 32), bool)
        on[:, 2:4], on[:, 8:14] = True, True     # (strands of 1 and of 3 mm)
        self.assertAlmostEqual(hair7.thin(on, 0.5), 0.25)
        self.assertEqual(hair7.thin(np.zeros((4, 4), bool), 0.5), 0.0)

    def test_tips_without_their_roots(self):
        """A card's tips end at the texture's edge, which repeats: its roots do not come in there, smoothed or halved
        with them, and a test at 0.1 is brought to a half."""
        alpha = np.zeros((128, 512), np.float32)
        alpha[60:, 100:140] = 1
        soft = alpha * 0.8 + 0.01
        out, cut = hair7.tested(hair7.clumps(soft, 0.1), 0.1)
        self.assertEqual(cut, 0.5)
        self.assertTrue((out[-1, 110:130] >= cut).all())
        self.assertFalse((0.5 * (out[0] + out[-1]) > cut).any())
        np.testing.assert_array_equal(hair7.tested(soft, 0.1)[0] >= 0.5, soft >= 0.1)
        self.assertIs(hair7.tested(soft, 0.6)[0], soft)

    def test_translucent_layer(self):
        # a soft layer that never reaches its own cut (Fahkumram's cropped scalp), or hardly (Master Raven's shaved
        # side), is no hair cut to strands
        alpha = np.random.default_rng(2).uniform(0.2, 0.8, (64, 64)).astype(np.float32)
        self.assertTrue(hair7.layer(alpha, 0.85))
        self.assertTrue(hair7.layer(alpha, 0.63))
        self.assertFalse(hair7.layer(alpha, 0.5))
        self.assertFalse(hair7.layer(None, 0.5))

    def test_solid_and_empty(self):
        for value in (0.0, 1.0):
            alpha = np.full((16, 16), value, np.float32)
            np.testing.assert_array_equal(hair7.clumps(alpha, 0.5), alpha)

    def test_filled_carries_an_edge_on(self):
        # the rows past a light strip's end are its colour, not the mean of the dark strips lying under it
        rgb, alpha = np.zeros((64, 64, 3), np.float32), np.zeros((64, 64), np.float32)
        rgb[:32], alpha[:32] = 0.4, 1
        rgb[40:], alpha[40:] = 0.05, 1
        out = hair7.filled(rgb, alpha, 0.5)
        np.testing.assert_allclose(out[32:35], 0.4, atol=1e-6)
        np.testing.assert_allclose(out[37:40], 0.05, atol=1e-6)
        np.testing.assert_array_equal(out[alpha > 0], rgb[alpha > 0])

    def test_sized(self):
        rgb, alpha = hair7.sized(np.full((64, 32, 3), 0.25, np.float32), None, (16, 32))
        self.assertEqual((rgb.shape, alpha.shape), ((32, 16, 3), (32, 16)))
        np.testing.assert_allclose(rgb, 0.25)
        self.assertTrue((alpha == 1).all())

    def test_sized_keeps_what_is_drawn(self):
        """Thin strands under a low test: halved twice, every texel they only touch would be drawn."""
        alpha = np.zeros((128, 128), np.float32)
        alpha[:, ::8] = 1
        plain = hair7.sized(np.ones((128, 128, 3), np.float32), alpha, (32, 32))[1]
        noise = np.random.default_rng(3).random((128, 128)) * 0.05
        kept = hair7.sized(np.ones((128, 128, 3), np.float32), alpha + noise,
                           (32, 32), 0.1)[1]
        self.assertGreater((plain >= 0.1).mean(), 3 * 0.125)
        self.assertLess((kept >= 0.1).mean(), 0.2)

    def test_side(self):
        """A strip four times as wide as high keeps the texels a square one has."""
        self.assertEqual([hair7.side(2048, 512, 512), hair7.side(2048, 1024, 512), hair7.side(512, 2048, 512)],
                         [1024, 512, 512])


class Sheen(unittest.TestCase):
    def test_own_strands_at_the_templates_level(self):
        template = np.zeros((64, 64, 4), np.uint8)
        template[..., 0], template[..., 2], template[..., 3] = 95, 100, 255
        template[..., 1] = np.linspace(98, 184, 64)[:, None]
        hair = strands(linear(130, 100, 60), 0.3)
        out = hair7.sheen(template, hair, np.ones((128, 128), np.float32), 0.5)
        self.assertLess(abs(out[..., 0].mean() - 95), 4)
        self.assertTrue(5 < out[..., 0].std() < 10, out[..., 0].std())   # (TTT2's own, that lie elsewhere: 25)
        self.assertEqual(int(np.ptp(out[..., 1])), 0)                     # no light starting again on every card
        np.testing.assert_array_equal(out[..., 2:], template[..., 2:])
        light = np.asarray(hair).reshape(128, 128, 3)[0] @ hair7.LUMA     # its bright strands shine
        self.assertGreater(np.corrcoef(light.reshape(64, 2).mean(1), out[32, :, 0])[0, 1], 0.7)


if __name__ == '__main__':
    unittest.main()
