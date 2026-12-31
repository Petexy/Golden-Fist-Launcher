"""Unit tests of an added fighter's eyes, lashes and mouth (ttt2char.convert.eyes, lashes, mouths; tekken8.bake's eye
and its shadow) on made-up textures (no game files needed).

    python3 -m unittest discover -s tools/characters/tests -p "test_eyes.py"
"""
import os
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import eyes, lashes, model, mouths, occlusion    # noqa: E402
from ttt2char.convert.srgb import linear_to_srgb, srgb_to_linear        # noqa: E402
from ttt2char.tekken8 import bake                                       # noqa: E402


def col(*c):
    return {'r': c[0], 'g': c[1], 'b': c[2], 'a': 1.0}


class Textures:
    """{name: linear (H, W, 3)} as a source's texture reader."""

    def __init__(self, images):
        self.images = {k: np.asarray(v, np.float32) for k, v in images.items()}

    def exists(self, name):
        return name in self.images

    def linear(self, name, size=None):
        return self.images[name], None


def disc(size, radius, inside, outside):
    y, x = (np.mgrid[:size, :size] + 0.5) / size - 0.5
    return np.where((np.hypot(x, y) < radius)[..., None], inside, outside).astype(np.float32)


class Colours(unittest.TestCase):
    def test_stored(self):
        """TTT2's shader draws 2 x blue x stored ^ 2: the iris (blue 1) and the white (0.72) come out as encoded,
        Tekken 8's white a little brighter (its lids' shadow is deeper)."""
        rgb = np.full((64, 64, 3), 0.25, np.float32)
        encoded = float(linear_to_srgb(np.float32(0.25)))
        for game, white, iris in (('tekken7', 0.90, 0.90), ('tekken8', 0.84, 0.77)):
            out = linear_to_srgb(eyes.stored(rgb, game, 0.44))
            self.assertAlmostEqual(float(out[2, 2, 0]), white * encoded ** 0.5, 3)
            self.assertAlmostEqual(float(out[32, 32, 0]), 0.85 * iris * encoded ** 0.5, 2)
            ratio = float(out[2, 2, 0] ** 2 * 0.72 / out[32, 32, 0] ** 2)
            self.assertAlmostEqual(ratio, (white / iris) ** 2, delta=0.01)

    def test_tint(self):
        """A definition's factor falls on the iris alone."""
        rgb = np.full((64, 64, 3), 0.25, np.float32)
        plain, red = (eyes.stored(rgb, 'tekken8', 0.44, t) for t in (None, (1.0, 1.0, 0.25)))
        np.testing.assert_allclose(red[2, 2], plain[2, 2], rtol=1e-4)
        np.testing.assert_allclose(red[32, 32, :2], plain[32, 32, :2], rtol=1e-4)
        self.assertLess(float(red[32, 32, 2]), 0.6 * float(plain[32, 32, 2]))

    def test_tekken7_two_colours(self):
        """M_CH_Eye_IN: Diffuse x Color01 where the mask is, x Color02 round it."""
        tex = Textures({'D': np.full((8, 8, 3), 0.5), 'M': disc(16, 0.25, 1.0, 0.0).repeat(1, 2)})
        eff = {'base': 'M_CH_Eye_IN', 'textures': {'Diffuse': 'D', 'Specular_Mask': 'M'},
               'vectors': {'Color01': col(0.1, 1.0, 0.8), 'Color02': col(0.9, 0.9, 0.9)}}
        self.assertTrue(eyes.is_tekken7(eff))
        out, _ = eyes.tekken7_colour(eff, tex)
        np.testing.assert_allclose(out[4, 4], (0.05, 0.5, 0.4), atol=1e-3)
        np.testing.assert_allclose(out[0, 0], (0.45, 0.45, 0.45), atol=1e-3)

    def test_tekken7_iris_texture(self):
        """... the later fighters': an iris of its own x Color02, Diffuse x Color01 round it."""
        tex = Textures({'D': np.full((8, 8, 3), 0.5), 'I': np.full((8, 8, 3), 0.4), 'M': disc(8, 0.25, 1.0, 0.0)})
        eff = {'base': 'M_CH_Eye_IN_02', 'textures': {'Diffuse': 'D', 'Iris': 'I', 'Height_Spec_Rough': 'M'},
               'vectors': {'Color01': col(0.8, 0.8, 0.8), 'Color02': col(0.2, 0.3, 0.5)}}
        out, _ = eyes.tekken7_colour(eff, tex)
        np.testing.assert_allclose(out[4, 4], (0.08, 0.12, 0.2), atol=1e-3)
        np.testing.assert_allclose(out[0, 0], (0.4, 0.4, 0.4), atol=1e-3)
        self.assertFalse(eyes.is_tekken7({'base': 'M_CH_Base', 'vectors': eff['vectors']}))

    def test_shine_without_a_pupil(self):
        image = np.zeros((64, 64, 4), np.uint8)
        image[..., 0], image[..., 2], image[..., 3] = 90, 178, 255
        y, x = (np.mgrid[:64, :64] + 0.5) / 64 - 0.5
        r = np.hypot(x, y)
        image[r < eyes.IRIS / 2] = (16, 0, 255, 255)
        image[r < 0.09] = (0, 200, 0, 255)
        out = eyes.shine(image)
        np.testing.assert_array_equal(out[32, 32], (16, 200, 255, 255))           # (the glint stays)
        np.testing.assert_array_equal(out[2, 2], image[2, 2])

    def test_fitted(self):
        image = np.zeros((64, 64, 4), np.uint8)
        image[..., 2] = 178
        y, x = (np.mgrid[:64, :64] + 0.5) / 64 - 0.5
        image[np.hypot(x, y) < eyes.IRIS / 2, 2] = 255
        self.assertIs(eyes.fitted(image, eyes.IRIS), image)
        for width in (0.3, 0.6):
            out = eyes.fitted(image, width)
            self.assertEqual(out.shape, image.shape)
            self.assertAlmostEqual(float((out[32, :, 2] > 216).mean()), width, delta=0.05)


class Tekken8Eye(unittest.TestCase):
    def test_iris(self):
        """The iris IRIS_RADIUS wide of an eye scaled about its middle, its colour x IrisBrightness."""
        tex = Textures({'S': np.full((64, 64, 3), 0.8), 'I': np.full((64, 64, 3), 0.2)})
        eff = {'name': 'MI_CH_x_eye_L', 'base': 'M_CH_Eyes', 'textures': {'Sclera': 'S', 'IrisColor': 'I'},
               'vectors': {}, 'scalars': {'IrisScaleByCenter': 1.4, 'IrisBrightness': 2.0, 'LimbusDarkScale': 0.0}}
        self.assertAlmostEqual(bake.iris_width(eff), 0.42)
        out, _ = bake.bake_eye(eff, tex, 128)
        np.testing.assert_allclose(out[64, 64], (0.4,) * 3, atol=1e-3)
        np.testing.assert_allclose(out[2, 2], (0.8,) * 3, atol=1e-3)
        self.assertAlmostEqual(float((out[64, :, 0] < 0.6).mean()), 0.42, delta=0.04)

    def test_shadow(self):
        eff = {'name': 'MI_CH_x_eye_ao', 'base': 'M_Eye_Blur_AO', 'textures': {}, 'vectors': {},
               'scalars': {'Shadow amount': 0.5, 'Shadow top': 2.0, 'Shadow top exponent': 2.0, 'Shadow bottom': 0.0,
                           'Shadow inner corner': 0.0, 'Shadow outer corner': 0.0}}
        self.assertEqual(bake.classify(eff['name'], eff, None), ('shade', False, True))
        rgb, alpha = bake.bake_albedo(eff, Textures({}))
        self.assertEqual(float(rgb.max()), 0.0)
        n = len(alpha)
        self.assertGreater(float(alpha[0, 0]), 0.8)                     # nearly black at the lid's edge
        self.assertAlmostEqual(float(alpha[n // 2, 0]), 1 - 0.75 ** (1 / 2.2), 1)  # (0.5 x 2 x 0.5 ^ 2 is gone)
        self.assertLess(float(alpha[-1].max()), 0.01)
        self.assertEqual(model.ORDER['shade'] > model.ORDER['eye'], True)
        self.assertLess(model.ORDER['shade'], model.ORDER['lash'])


class Shade(unittest.TestCase):
    def test_glow(self):
        """The lids' shadow stays over an eye without a light of its own; over a glowing one it nearly goes."""
        alpha = np.array([0.0, 0.25, 0.9])
        np.testing.assert_allclose(eyes.shade(alpha, 0.0), alpha)
        got = eyes.shade(alpha, 3.0)
        np.testing.assert_allclose(got[:2], 0.0)
        self.assertAlmostEqual(float(got[2]), 1 - 0.1 * 4 ** (1 / 2.2))

    def test_glowing_iris(self):
        """A glowing iris is stored brighter than any lit one."""
        rgb = np.full((32, 32, 3), 1.0, np.float32)
        lit, glowing = (linear_to_srgb(eyes.stored(rgb * k, 'tekken8', 0.5))[16, 16, 0] for k in (1.0, 4.0))
        self.assertAlmostEqual(float(lit), eyes.IRIS_LEVEL['tekken8'], 3)
        self.assertGreater(float(glowing), 1.3 * float(lit))


class Lashes(unittest.TestCase):
    def test_warm(self):
        """A brow without blue gets TTT2's least of it; others stay."""
        rgb = srgb_to_linear(np.array([[[0.29, 0.19, 0.0], [0.3, 0.25, 0.2]]], np.float32))
        got = linear_to_srgb(lashes.warm(rgb))
        np.testing.assert_allclose(got[0, 0], [0.29, 0.19, 0.29 * lashes.LEAST_BLUE], atol=1e-3)
        np.testing.assert_allclose(got[0, 1], [0.3, 0.25, 0.2], atol=1e-3)

    def test_a_beard_of_strands_is_darker(self):
        """Negan's brows and beard, in Tekken 7's hair shader: LEVEL of the encoded colour, whatever it is."""
        rgb = srgb_to_linear(np.array([[[0.44, 0.36, 0.33], [1.4, 0.0, 0.1]]], np.float32))
        got = linear_to_srgb(lashes.lit_as_hair(rgb))[0]
        np.testing.assert_allclose(got, lashes.LEVEL * np.array([[0.44, 0.36, 0.33], [1.0, 0.0, 0.1]]), atol=1e-3)

    def prim(self, material, lo, hi):
        uv = np.array([(lo[0], lo[1]), (hi[0], lo[1]), (lo[0], hi[1]), (9.0, 9.0)])
        return dict(material=material, uv=uv, tris=np.array([[0, 1, 2]]))

    def test_boxes(self):
        prims = [self.prim('lash', (0.5, 0.25), (0.6, 0.5)), self.prim('lash', (0.55, 0.3), (0.75, 0.4)),
                 self.prim('brow', (0, 0), (1, 1)), self.prim('tiled', (0, 0), (0.2, 3))]
        got = lashes.boxes(prims, ['lash', 'brow', 'tiled'])
        self.assertEqual(sorted(got), ['lash'])                         # (all of the atlas, or repeated: kept)
        np.testing.assert_allclose(got['lash'], (0.496, 0.246, 0.754, 0.504))
        corner = np.array([[0.496, 0.504]] * 2)
        np.testing.assert_allclose(lashes.moved(corner, got['lash'], np.array([False, True])), [[0, 0.5], [0, 1]],
                                   atol=1e-9)
        np.testing.assert_allclose(lashes.moved(corner, None, np.array([False, True])),
                                   [[0.496, 0.252], [0.496, 0.752]])

    def test_below(self):
        """A card is under the eye by the lid it hangs on, whole."""
        joints = np.array([[0, 1]] * 3 + [[0, 2]] * 3 + [[2, 1]] * 3)
        weights = np.array([[0.5, 0.5]] * 3 + [[0.5, 0.5]] * 3 + [[0.6, 0.4], [0.6, 0.4], [0.3, 0.7]])
        prim = dict(pos=np.arange(27.0).reshape(-1, 3), tris=np.arange(9).reshape(-1, 3), joints=joints,
                    weights=weights)
        share = lashes.lower_share(prim, np.array([5, 7, 6]),
                                   [''] * 5 + ['Head__offset', 'L_SitaMabuta_Joint', 'R_UwaMabuta_Joint'])
        np.testing.assert_allclose(share, [-0.5] * 3 + [0.5] * 3 + [0.2, 0.2, -0.4])
        self.assertEqual(lashes.below(prim, share).tolist(), [False] * 3 + [True] * 3 + [False] * 3)

    def test_lighter_below(self):
        """Solid lashes under the eye come down to TTT2's; a texture both rows share, and lighter ones, stay."""
        def card(v0, v1):
            return dict(pos=np.eye(3), uv=np.array([(0, v0), (1, v0), (0, v1)]), tris=np.array([[0, 1, 2]]))
        rows = [-np.ones(3), np.ones(3)]
        alpha = np.ones((64, 64), np.float32)
        got = lashes.lighter_below(alpha, [card(0.0, 0.45), card(0.55, 1.0)], rows)
        np.testing.assert_allclose(got[:32], 1.0)
        np.testing.assert_allclose(got[40:], lashes.LOWER, atol=1e-6)
        self.assertIs(lashes.lighter_below(alpha, [card(0.0, 0.9), card(0.1, 1.0)], rows), alpha)
        np.testing.assert_allclose(lashes.lighter_below(alpha * 0.4, [card(0.0, 0.45), card(0.55, 1.0)], rows),
                                   0.4)

    def test_strands(self):
        """A strand Tekken 8 draws (its opacity over the clip) is solid, others go; no black at its edge."""
        alpha = np.zeros((128, 128), np.float32)
        alpha[:, 40:44], alpha[:, 80:84] = 0.6, 0.1
        rgb = np.zeros((128, 128, 3), np.float32)
        rgb[:, 40:44] = srgb_to_linear(np.array([0.5, 0.4, 0.3], np.float32))
        out, a = lashes.strands(rgb, alpha, 0.3, (0.25, 0.25, 0.75, 0.75))
        self.assertEqual(a.shape, (128, 64))
        np.testing.assert_allclose(a[64:], lashes.BELOW * a[:64])       # (the lashes under the eye)
        self.assertAlmostEqual(float(a[30, 9]), 1.0, 2)
        self.assertLess(float(a[30, 45:].max()), 0.05)
        faint = lashes.strands(rgb, alpha, 0.3, (0.25, 0.25, 0.75, 0.75), strong=0.5)[1]        # (a definition's)
        over, thin = a[:64], a[:64] < 0.99
        np.testing.assert_allclose(faint[:64][thin], over[thin] * 0.5 / lashes.STRONG, atol=1e-6)
        self.assertLess(float(faint.max()), 0.51)
        np.testing.assert_allclose(linear_to_srgb(out)[30, 7:13], [[0.3, 0.24, 0.18]] * 6, atol=0.01)

    def test_wide(self):
        """A lash under a pixel wide comes out about as wide as TTT2's, a texel lashes.TEXEL to twice that."""
        prims = [dict(material='lash', pos=np.array([(0.0, 0, 0), (10, 0, 0), (0, 5, 0)]),
                      uv=np.array([(0.0, 0), (0.5, 0), (0, 0.5)]), tris=np.array([[0, 1, 2]]))]
        span = lashes.spans(prims, 'lash')
        np.testing.assert_allclose(span, (20.0, 10.0))
        alpha = np.zeros((1024, 1024), np.float32)
        alpha[:, 200:208] = 1.0                                         # 0.16 mm
        _, a = lashes.strands(np.full((1024, 1024, 3), 0.1, np.float32), alpha, 0.3, None, span)
        self.assertEqual(a.shape, (256, 256))
        row = a[64]
        self.assertTrue(0.6 < row.max() < 1.0, row.max())
        self.assertAlmostEqual(float((row > row.max() / 2).sum()) * 20 / 256, 0.33, delta=0.09)


class BrowSheet(unittest.TestCase):
    """Tekken 8's eyebrows painted on a sheet of the skin under them."""

    def grid(self, x, y, z, material, uv=None):
        gx, gy = np.meshgrid(x, y)
        pos = np.stack([gx.ravel(), gy.ravel(), np.full(gx.size, float(z))], 1)
        n, w = len(y), len(x)
        tris = [t for r in range(n - 1) for c in range(w - 1) for a in [r * w + c]
                for t in ((a, a + 1, a + w), (a + 1, a + w + 1, a + w))]
        if uv is None:
            uv = np.stack([(gx - x[0]) / (x[-1] - x[0]), (y[-1] - gy) / (y[-1] - y[0])], -1).reshape(-1, 2)
        return dict(material=material, part='fac', pos=pos, nrm=np.tile([0.0, 0, 1], (len(pos), 1)),
                    tan=np.tile([1.0, 0, 0, 1], (len(pos), 1)), uv=uv, tris=np.array(tris),
                    joints=np.zeros((len(pos), 8), int), weights=np.tile([1.0] + [0] * 7, (len(pos), 1)))

    def test_sheet(self):
        skin = self.grid(np.arange(-70.0, 71, 5), np.arange(-30.0, 31, 5), 0, 'skin')
        # (two strips over one another on each side, the texture's left half solid)
        brows = [self.grid(np.array([x, x + 40.0]), np.array([-4.0, 4]), z, 'brow')
                 for x in (12, -52) for z in (1, 1.5)]
        alpha = np.zeros((32, 32), np.float32)
        alpha[:, :16] = 1.0
        rgb = np.full((32, 32, 3), 0.25, np.float32)
        prim, colour, cover = lashes.sheet([(brows, rgb, alpha, 0.3)], [skin])
        self.assertEqual(prim['material'], 'brow')
        np.testing.assert_allclose(prim['pos'][:, 2], lashes.SHEET_OFFSET)
        self.assertLess(len(prim['pos']), len(skin['pos']) / 2)
        self.assertEqual(cover.shape, (2 * lashes.SHEET[1], lashes.SHEET[0]))
        self.assertAlmostEqual(float(cover.max()), 1.0)
        self.assertEqual(float(cover[0].max()), 0.0)                    # (its rim is clear)
        encoded = float(linear_to_srgb(np.float32(0.25)))
        self.assertAlmostEqual(float(linear_to_srgb(colour)[32, 60, 0]), lashes.LEVEL * encoded, 2)
        # each side's strands land where the strips had them: solid over the first half of each strip
        for low, side in ((12, prim['pos'][:, 0] > 0), (-52, prim['pos'][:, 0] < 0)):
            at = [(p[0], cover[min(int(v * cover.shape[0]), cover.shape[0] - 1), min(int(u * 256), 255)])
                  for p, (u, v) in zip(prim['pos'][side], prim['uv'][side])
                  if abs(p[1]) < 3 and 0 <= u < 1 and 0 <= v < 1]
            for x, c in at:
                self.assertAlmostEqual(float(c), 1.0 if low + 0.5 < x < low + 19.5 else 0.0, 2, (low, x))

    def test_no_skin(self):
        brow = self.grid(np.array([12.0, 52]), np.array([-4.0, 4]), 0, 'brow')
        far = self.grid(np.arange(-70.0, 71, 5), np.arange(200.0, 230, 5), 0, 'skin')
        layer = ([brow], np.ones((8, 8, 3), np.float32), np.ones((8, 8), np.float32), 0.3)
        self.assertIsNone(lashes.sheet([layer], [far]))

    def test_layers(self):
        """Strands over a painted brow, on skin of another part: the brow shows where they are not."""
        skin = dict(self.grid(np.arange(0.0, 71, 5), np.arange(-30.0, 31, 5), 0, 'skin'), part='head')
        strip = [self.grid(np.array([12.0, 52]), np.array([-4.0, 4]), 1, 'hair')]
        half = np.zeros((32, 32), np.float32)
        half[:, :16] = 1.0
        red, blue = (np.tile(np.array(c, np.float32), (32, 32, 1)) for c in ((1, 0, 0), (0, 0, 1)))
        prim, colour, cover = lashes.sheet([(strip, red, np.full((32, 32), 0.5, np.float32), None),
                                            (strip, blue, half, 0.5)], [skin], 1.0)
        self.assertEqual((prim['part'], prim['material'], cover.shape), ('head', 'hair', lashes.SHEET[::-1]))
        np.testing.assert_allclose(colour[32, 60], [0, 0, 1], atol=0.01)
        np.testing.assert_allclose(colour[32, 190], [1, 0, 0], atol=0.01)
        self.assertAlmostEqual(float(cover[32, 60]), 1.0, 2)
        self.assertAlmostEqual(float(cover[32, 190]), 0.5, 2)


class Mouths(unittest.TestCase):
    def test_kinds(self):
        names = ['MI_CH_x_teeth', 'MI_CH_x_mouth', 'MI_CH_x_skin_face']
        self.assertEqual([mouths.kind(n, names) for n in names[:2]], ['teeth', 'mouth'])
        self.assertEqual(mouths.kind('MI_CH_fac_inner_mouth', names[2:]), 'both')

    def luma(self, texture):
        return linear_to_srgb(texture) @ mouths.LUMA

    def test_teeth(self):
        """Front teeth as bright as TTT2's, the shade painted into the side ones and the gums taken out."""
        made = np.full((8, 40, 3), 0.55, np.float32) * np.linspace(0.02, 1, 40, dtype=np.float32)[None, :, None] ** 2
        made[:4] *= (1.0, 0.4, 0.3)                        # (gums)
        out = mouths.stored(srgb_to_linear(made).astype(np.float32), 'teeth')
        self.assertAlmostEqual(float(self.luma(out).mean()), mouths.TEETH, delta=0.01)
        self.assertAlmostEqual(float(self.luma(out).max()), mouths.TOP, delta=0.02)
        colour = linear_to_srgb(out)[0, 20]
        self.assertGreater(float(colour[1] / colour[0]), 0.5)              # (paler, as TTT2's gums)
        fine = srgb_to_linear(np.full((4, 4, 3), mouths.TOP, np.float32)).astype(np.float32)
        np.testing.assert_allclose(mouths.stored(fine, 'teeth'), fine, atol=2e-3)

    def test_mouth(self):
        rgb = srgb_to_linear(np.full((4, 4, 3), 0.2, np.float32) * (1.0, 0.5, 0.4)).astype(np.float32)
        out = linear_to_srgb(mouths.stored(rgb, 'mouth'))
        self.assertAlmostEqual(float((out @ mouths.LUMA).mean()), mouths.MOUTH, 3)
        self.assertAlmostEqual(float(out[0, 0, 1] / out[0, 0, 0]), 0.5, 2)

    def test_both(self):
        """One texture of both: one gain, by its teeth."""
        rgb = np.concatenate([np.full((4, 8, 3), 0.7), np.full((12, 8, 3), 0.35)]).astype(np.float32)
        out = self.luma(mouths.stored(srgb_to_linear(rgb).astype(np.float32), 'both'))
        self.assertAlmostEqual(float(out[0, 0]), mouths.TOP, 2)
        self.assertAlmostEqual(float(out[8, 0]), mouths.TOP / 2, delta=0.01)

    @staticmethod
    def sheet(corners, right, low, high, joint, turned=1):
        """A square of a mouth's mesh: its corners (left low, right low, left high, right high) in mm, the band of the
        texture on it (from the left to `right`, from `low` to `high`), its joint, and which way it looks (along z)."""
        uv = np.array([(0, low), (right, low), (0, high), (right, high)], np.float64)
        return dict(pos=np.array(corners, np.float64), nrm=np.tile([0.0, 0.0, 2.0 * turned], (4, 1)), uv=uv,
                    tris=np.array([(0, 1, 2), (1, 3, 2)]), joints=np.tile([joint, 1], (4, 1)),
                    weights=np.tile([1.0, 0.0], (4, 1)))

    def test_both_on_the_mesh(self):
        """With the mesh known its teeth, tongue, gums and cheeks each go to TTT2's level, by as much as the mesh shows:
        flesh near a tooth that looks the tooth's way is gum, flesh as near that faces it is cheek."""
        encoded = np.zeros((40, 32, 3), np.float32)
        encoded[:8] = (0.7, 0.65, 0.6)                                  # teeth
        encoded[8:16] = (0.6, 0.3, 0.3)                                 # the tongue
        encoded[16:24] = (0.9, 0.45, 0.45)                              # the gums: brighter than the tongue
        encoded[24:32] = (0.8, 0.4, 0.4)                                # the cheeks
        encoded[32:] = (1.0, 0.0, 0.0)                                  # (a part no triangle shows)
        names = ['Head', 'Jaw_Joint', 'Bero1_Joint', 'Bero2_Joint']
        own = np.array([2, 0, 3])                                       # its game's joints: tongue, head, tongue

        def square(y0, y1, z):
            return [(0, y0, z), (70, y0, z), (0, y1, z), (70, y1, z)]
        prims = [self.sheet(square(0, 10, 0), 1, 0, 0.2, 1), self.sheet(square(0, 10, -20), 1, 0.2, 0.4, 0),
                 self.sheet(square(10, 40, 0), 1, 0.4, 0.6, 1), self.sheet(square(0, 40, 3), 1, 0.6, 0.8, 1, turned=-1)]
        where = mouths.surface(prims, [own] * 4, names)
        self.assertEqual((len(where['tris']), int(where['tris'].max())), (8, 15))
        np.testing.assert_allclose(where['flesh'], [1] * 4 + [0] * 4 + [1] * 8)
        np.testing.assert_allclose(np.linalg.norm(where['nrm'], axis=1), 1)
        out = self.luma(mouths.stored(srgb_to_linear(encoded).astype(np.float32), 'both', where)).mean(1)
        self.assertAlmostEqual(float(out[4]), mouths.TOP, 2)
        self.assertAlmostEqual(float(out[12]), mouths.TONGUE, 2)
        np.testing.assert_allclose(out[25:31], mouths.FLESH, atol=0.015)    # 3 mm before the teeth, and all of it dark
        self.assertGreater(float(out[16]), mouths.GUM)                      # (2 mm from the teeth; it fades from there)
        self.assertLess(float(out[16]), mouths.TOP)
        self.assertTrue((np.diff(out[16:19]) < 0).all())
        np.testing.assert_allclose(out[18:24], mouths.FLESH, atol=0.015)    # .. and beyond 7 mm it is as dark

    def test_gums_of_other_mouths(self):
        """The gum ends farther from the teeth in a wider mouth; it is no brighter against its teeth than its own game
        paints it; without a tooth there is none."""
        encoded = np.zeros((32, 32, 3), np.float32)
        encoded[:8], encoded[8:] = (0.7, 0.65, 0.6), (0.3, 0.14, 0.14)      # teeth, and gums darker than TTT2's

        def out(size, texture=encoded):
            prims = [self.sheet(np.array([(0, y0, 0), (70, y0, 0), (0, y1, 0), (70, y1, 0)]) * size, 1, low, high, 0)
                     for y0, y1, low, high in ((0, 10, 0, 0.25), (10, 40, 0.25, 1))]
            where = mouths.surface(prims, [np.array([0, 1])] * 2, ['Head', 'Jaw_Joint'])
            return self.luma(mouths.stored(srgb_to_linear(texture).astype(np.float32), 'both', where)).mean(1)
        found = out(1.0)
        np.testing.assert_allclose(out(3.0), found, atol=0.005)
        most = float((encoded[8, 0] @ mouths.LUMA) * mouths.TOP / (encoded[0, 0] @ mouths.LUMA))
        self.assertLess(most, mouths.GUM)
        self.assertLess(float(found[8]), most + 0.005)
        self.assertGreater(float(found[8]), 0.9 * most)
        np.testing.assert_allclose(out(1.0, np.full_like(encoded, 0.4) * (1, 0.5, 0.5)), mouths.FLESH, atol=0.01)

    def test_finer(self):
        """Cut triangles cover the same ground once, all turned the same way, and take along what the corners have."""
        corners = np.array([[(0, 0, 0), (9, 0, 0), (0, 9, 0)], [(20, 0, 0), (21, 0, 0), (20, 1, 0)]], np.float64)
        corners = np.concatenate([corners, 3 * corners[:, :, :1] + corners[:, :, 1:2]], 2)
        small = mouths._finer(corners, 2.0)
        self.assertLessEqual(np.linalg.norm((small[:, [1, 2, 0]] - small)[:, :, :3], axis=2).max(), 2.0)
        turned = np.cross(small[:, 1, :3] - small[:, 0, :3], small[:, 2, :3] - small[:, 0, :3])[:, 2]
        self.assertGreater(turned.min(), 0)
        self.assertAlmostEqual(turned.sum() / 2, 41)
        np.testing.assert_allclose(small[:, :, 3], 3 * small[:, :, 0] + small[:, :, 1], atol=1e-9)

    def test_inner_lips(self):
        """The skin that looks back behind the lips is found, also where it hangs on the head; other skin that looks back
        is not, and hide() draws it no brighter than TTT2's."""
        names = ['Head', 'cha:M_LipU_Joint', 'cha:M_LipD_Joint']
        # a strip two vertices wide from the lip's front inwards: how far forward its normal looks, where it is, whether
        # it hangs on the lip (its innermost row is the head's); then a triangle of the head's back, joined to nothing
        rows = [(1.0, 10, 1), (0.5, 9, 1), (0.0, 8, 1), (-0.6, 6, 1), (-1.0, 3, 0)]
        ahead, z, lip = np.array([r for r in rows for _ in range(2)] + [(-1.0, -30, 0)] * 3).T
        x, y = np.array([(0, 0), (5, 0)] * len(rows) + [(0, 0), (5, 0), (0, 5)], np.float64).T
        first = np.arange(0, 2 * len(rows) - 2, 2)[:, None]
        skin = dict(pos=np.c_[x, y, z], nrm=np.c_[0 * x, np.sqrt(1 - ahead ** 2), ahead],
                    tris=np.concatenate([first + (0, 1, 2), first + (1, 3, 2), [(10, 11, 12)]]),
                    uv=np.c_[x / 5, np.r_[np.repeat(np.arange(5), 2) / 6, 0.9, 0.9, 1.0]],
                    joints=np.tile([0, 1], (len(x), 1)), weights=np.c_[1 - lip, lip])
        own = np.array([0, 1])
        found = mouths.inner_lips([skin], [own], names)
        np.testing.assert_allclose(found['scale'][[0, 2, 6, 8]], [1, 1, 0, 0])
        self.assertTrue(0 < found['scale'][4] < 1)
        np.testing.assert_allclose(found['scale'][10:], 1)
        face = np.full((32, 32, 3), 0.6, np.float32)
        out = occlusion.hide(face, found, srgb_to_linear(mouths.INNER_LIP))
        self.assertAlmostEqual(float(out[1, 16, 0]), 0.6, 3)
        np.testing.assert_allclose(linear_to_srgb(out)[19, 16], mouths.INNER_LIP, atol=0.01)
        self.assertIsNone(mouths.inner_lips([dict(skin, weights=np.zeros((len(x), 2)))], [own], names))


if __name__ == '__main__':
    unittest.main()
