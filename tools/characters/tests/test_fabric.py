"""convert/fabric.py: a cloth's shine map and its shader's numbers. Made-up surfaces, numpy alone:
python3 -m unittest discover -s tools/characters/tests -p 'test_*.py'"""
import os
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
from ttt2char.convert import fabric         # noqa: E402


class Textures:
    def __init__(self, **images):
        self.images = images

    def exists(self, path):
        return path in self.images

    def get(self, path):
        return self.images[path], False


def plain(rgba, size=8):
    return np.full((size, size, 4), rgba, np.uint8)


def material(base='M_CH_Base.M_CH_Base', textures=None, **scalars):
    return dict(base=base, scalars=scalars, vectors={}, textures=textures or {})


class Shine(unittest.TestCase):
    def test_leather_cloth_and_metal(self):
        rough = np.array([[0.4, 0.8, 0.3]], np.float32)
        metal = np.array([[0.0, 0.0, 1.0]], np.float32)
        s = fabric.shine(rough, metal).astype(np.float32)[0] / 255
        np.testing.assert_allclose(s[:2, 0], fabric.STRENGTH * (1 - rough[0, :2]), atol=1 / 255)
        self.assertGreater(s[2, 0], s[0, 0] + 0.2)
        self.assertEqual(s[:2, 1].max(), 0)                  # (a mirror on metal alone)
        self.assertGreater(s[2, 1], 0.25)
        self.assertGreater(s[1, 3], s[0, 3])                 # (rougher: a wider, softer highlight)
        self.assertLess(s[2, 3], s[0, 3])
        satin = fabric.shine(rough, metal * 0, 1.0, np.ones_like(rough))
        self.assertEqual(int(fabric.shine(rough, metal, 1.0, np.ones_like(rough))[..., 1].max()), 0)     # (no metal)
        self.assertGreater(int(satin[0, 1, 0]), 2 * int(fabric.shine(rough, metal * 0)[0, 1, 0]))

    def test_surface(self):
        """Roughness between its min and max; Metallic below METAL_FROM is no metal; Noctis's map of all three."""
        tex = Textures(n=plain((128, 128, 255, 51)), s=plain((189, 255, 0, 255)))
        rough, metal, specular = fabric.surface7(material(textures={'Normal': 'n', 'specluar': 's'}, RoughnessMin=0.5,
                                                          RoughnessMax=1.0, Metallic=0.8), tex)
        np.testing.assert_allclose(rough, 0.6, atol=1e-3)
        np.testing.assert_allclose(metal, 0.0)
        np.testing.assert_allclose(specular, 1.0, atol=0.01)
        rough, metal, specular = fabric.surface7(material('M_CH_Base_met_nopat.M', {'specluar': 's'}), tex)
        self.assertEqual((float(rough.max()), float(metal.min())), (0.0, 1.0))
        np.testing.assert_allclose(specular, 1.0, atol=0.01)
        dull = Textures(s=plain((57, 0, 85, 255)))           # (the dark studs of his pockets)
        np.testing.assert_allclose(fabric.surface7(material('M_CH_Base_met_nopat.M', {'specluar': 's'}), dull)[2],
                                   57 / 255 / fabric.SPECULAR, atol=0.01)
        rough, metal, specular = fabric.surface7(material(Metallic=1.0), tex)        # (no textures at all)
        self.assertEqual((rough.shape, float(metal[0, 0])), (specular.shape, 1.0))

    def test_mirror_smooth_metal(self):
        """A metal all but smooth (Josie's collar) loses the broad white highlight; a leather that smooth keeps it."""
        def specular(alpha, metallic):
            tex = Textures(n=plain((128, 128, 255, alpha)))
            return float(fabric.surface7(material(textures={'Normal': 'n'}, RoughnessMin=0.0, RoughnessMax=1.0,
                                                  Metallic=metallic), tex)[2].mean())
        self.assertLess(specular(3, 0.8), 0.15)
        self.assertEqual((specular(3, 0.5), specular(40, 0.8)), (1.0, 1.0))

    def test_dress(self):
        jacket = dict(flags=0x24600099, props=[('NU_vReg_00', [2.0] * 4), ('NU_vReg_12', [1.0] * 4)], textures=[])
        cloth = fabric.dress(dict(jacket), fabric.shine(np.full((4, 4), 0.8), np.zeros((4, 4))), fabric.WOVEN)
        self.assertEqual((cloth['flags'], dict(cloth['props'])['NU_vReg_00'][:3]),
                         (fabric.HIGHLIGHT, list(fabric.WOVEN)))
        self.assertNotIn('NU_vReg_03', dict(cloth['props']))
        metal = fabric.dress(dict(jacket), fabric.shine(np.full((4, 4), 0.3), np.ones((4, 4))))
        self.assertEqual((metal['flags'], dict(metal['props'])['NU_vReg_00'][:3]), (fabric.MIRROR, list(fabric.PLAIN)))
        self.assertIn('NU_vReg_03', dict(metal['props']))
        buttons = np.concatenate([fabric.shine(np.full((1, 4), 0.3), np.ones((1, 4)))] +
                                 [fabric.shine(np.full((1, 4), 0.8), np.zeros((1, 4)))] * 9)
        self.assertEqual(fabric.dress(dict(jacket), buttons)['flags'], fabric.HIGHLIGHT)
        for rough, share in ((0.65, 1.0), (0.4, 0.3)):       # (a cloth marked as metal, a plate that hardly mirrors)
            dull = fabric.shine(np.full((4, 4), rough), np.full((4, 4), share))
            self.assertEqual(fabric.dress(dict(jacket), dull)['flags'], fabric.HIGHLIGHT)
        self.assertGreater(dict(metal['props'])['NU_vReg_00'][3], dict(cloth['props'])['NU_vReg_00'][3])

    def test_exponent(self):
        """The map's own, by how strongly each texel shines."""
        a, b = plain((100, 0, 0, 191)), plain((0, 0, 0, 255))
        self.assertAlmostEqual(fabric.exponent(a), (1.08 - 191 / 255) * 25, places=3)
        self.assertAlmostEqual(fabric.exponent(np.concatenate([a, b])), fabric.exponent(a), places=1)

    def test_deep(self):
        """A stronger colour's weak channels go down, its strongest and every grey stay."""
        rgb = np.array([[[0.2, 0.02, 0.0], [0.5, 0.5, 0.5]]], np.float32)
        plain, deep = fabric.light(rgb), fabric.light(rgb, 1.4)
        np.testing.assert_allclose(deep[0, 1], plain[0, 1], rtol=1e-5)
        self.assertAlmostEqual(float(deep[0, 0, 0]), float(plain[0, 0, 0]), places=5)
        self.assertLess(float(deep[0, 0, 1]), 0.5 * float(plain[0, 0, 1]))

    def test_light(self):
        """Black stays, dark and light cloth is up, white never passes the most TTT2's own white cloth has; coloured
        cloth gets stronger: its strongest channel most."""
        v = np.array([0.02, 0.07, 0.35, 1.0], np.float32)
        lit = fabric.light(v[:, None, None] * np.array([1.0, 0.5, 0.25], np.float32))[:, 0]
        self.assertAlmostEqual(float(lit[0, 0]), 0.02, places=4)
        self.assertTrue(np.all(np.diff(lit[:, 0]) > 0))
        self.assertGreater(lit[1, 0], 1.5 * v[1])
        self.assertGreater(lit[2, 0], 1.5 * v[2])
        self.assertLess(lit[3, 0], fabric.LIGHT_TOP)
        self.assertAlmostEqual(float(fabric.light(np.zeros((1, 1, 3), np.float32)).max()), 0.0, places=4)
        self.assertLess(float(lit[1, 2] / lit[1, 0]), 0.2)

    def test_sheer(self):
        """Darker than it looks where it faces us, by what its own highlight gives back; no mirror."""
        rgb = np.full((2, 2, 3), 0.2, np.float32)
        stored, shine = fabric.sheer(rgb)
        np.testing.assert_allclose((rgb / stored) ** fabric.POWER, fabric.SHEER_LIFT, rtol=1e-4)
        self.assertEqual(int(shine[..., 1].max()), 0)

    def test_flat_and_woven(self):
        self.assertTrue(fabric.is_flat(plain((80, 0, 0, 230))))
        self.assertFalse(fabric.is_flat(np.concatenate([plain((80, 0, 0, 230)), plain((20, 0, 0, 230))])))
        self.assertTrue(fabric.is_woven(material('M_CH_Aniso.M_CH_Aniso')))
        self.assertFalse(fabric.is_woven(material('M_CH_AnisoHair.M_CH_AnisoHair')))
        self.assertFalse(fabric.is_woven(material()))


if __name__ == '__main__':
    unittest.main()
