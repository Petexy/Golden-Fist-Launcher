"""Unit tests of the id4 costume bake and the glowing cloth (tekken8/bake.py: bake_id4, id4_terms, glowing_cloth; the
id4 shine) and a definition's synthetic 2P colours (convert/model.py colours_over) on made-up data (no game files
needed).

    python3 -m unittest tests.test_tekken8_id4      (from tools/characters)
"""
import os
import sys
import unittest

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..'))

from ttt2char.convert import model  # noqa: E402
from ttt2char.tekken8 import bake  # noqa: E402

H, W = 8, 4


class Textures:
    """material.Textures' interface over made-up images {path: (RGBA uint8 (H, W, 4), sRGB flag)}."""

    def __init__(self, images):
        self.images = images

    def exists(self, path):
        return bool(path) and path in self.images

    def image(self, path, max_size=None):
        return self.images[path]

    def linear(self, path, max_size=None):
        img, srgb = self.images[path]
        x = img[..., :3].astype(np.float32) / 255.0
        return (bake.srgb_to_linear(x) if srgb else x).astype(np.float32), img[..., 3].astype(np.float32) / 255.0


def flat(rgb, srgb=False, shape=(H, W)):
    img = np.zeros(shape + (4,), np.uint8)
    img[..., :3] = np.asarray(rgb, np.uint8)
    img[..., 3] = 255
    return img, srgb


def colour(r, g, b):
    return {'r': r, 'g': g, 'b': b, 'a': 1.0}


def id4(base=(128, 128, 128), metal=0, cm=(0, 0, 0), tse=(0, 0, 0), crystal=False, scalars=None, vectors=None,
        material='M_CH_ITM_id4_UNI'):
    """A made-up id4 material: a flat colour texture (sRGB), RMA (roughness 128, metal, AO 255), CM_Map, TSE."""
    s = {'Fresnel Contrast': 12.0, 'Emissive Inside Intensity': 2.0, 'InsideMapTile_U': 2.0, 'InsideMapTile_V': 1.0,
         'Crystal_Metalness_Min': 0.0, 'Crystal_Metalness_Max': 0.5, 'Crystal_Roughness_Min': 0.0,
         'Crystal_Roughness_Max': 0.5, 'Wave Min Intensity': 1.0, 'Wave Max Intensity': 3.0,
         'Blink Min Brightness': 1.0, 'Blink Max Brightness': 1.0}
    for i in range(1, 5):
        s.update({'ID%02d_Metalness_Min' % i: 0.0, 'ID%02d_Metalness_Max' % i: 1.0,
                  'ID%02d_Roughness_Min' % i: 0.0, 'ID%02d_Roughness_Max' % i: 1.0,
                  'ID%02d_EmissiveIntensity' % i: 0.0})
    s.update(scalars or {})
    v = {'ID%02d_Color' % i: colour(0, 0, 0) for i in range(1, 5)}
    v.update({'Inside Color': colour(1.0, 0.5, 0.0), 'Outside Color': colour(1.0, 0.0, 0.0)})
    v.update(vectors or {})
    eff = {'base': material, 'scalars': s, 'vectors': v, 'overrides': {},
           'switches': {'Use Crystal': crystal, 'Use Emissive Animation': True,
                        'Use Emissive Animation for Crystal': False},
           'textures': {'BaseColor_A': 'c', 'RMA_A': 'rma', 'CM_Map': 'cm', 'TSE': 'tse', 'InsideMap': 'inside'}}
    images = {'c': flat(base, True), 'rma': flat((128, metal, 255)), 'cm': flat(cm), 'tse': flat(tse),
              'inside': flat((255, 255, 255), False, (2, 2))}
    return eff, Textures(images)


def lin(rgb):
    return bake.srgb_to_linear(np.asarray(rgb, np.float32) / 255.0)


class Id4AdjustTest(unittest.TestCase):
    def test_zero_leaves_the_colour(self):
        c = np.array([[0.2, 0.5, 0.7]], np.float32)
        np.testing.assert_allclose(bake.id4_adjust(c, colour(0, 0, 0)), c, atol=1e-6)

    def test_brightness_and_saturation(self):
        c = np.array([[0.2, 0.5, 0.7]], np.float32)
        np.testing.assert_allclose(bake.id4_adjust(c, colour(0, 0, 1)), [[1, 1, 1]], atol=1e-6)
        np.testing.assert_allclose(bake.id4_adjust(c, colour(0, 0, -1)), [[0, 0, 0]], atol=1e-6)
        np.testing.assert_allclose(bake.id4_adjust(c, colour(0, 0, 0.5)), 0.5 * c + 0.5, atol=1e-6)
        grey = bake.id4_adjust(c, colour(0, -1, 0))      # (-1: all the way to its luma)
        self.assertAlmostEqual(float(grey.max() - grey.min()), 0.0, places=6)

    def test_hue_turn_keeps_grey(self):
        c = np.array([[0.4, 0.4, 0.4], [0.9, 0.1, 0.1]], np.float32)
        out = bake.id4_adjust(c, colour(1.0 / 3.0, 0, 0))
        np.testing.assert_allclose(out[0], c[0], atol=1e-6)
        self.assertGreater(out[1, 1], out[1, 0])        # (a third of a turn: red to green)
        np.testing.assert_allclose(bake.id4_adjust(c, colour(1.0, 0, 0)), c, atol=1e-5)


class Id4BakeTest(unittest.TestCase):
    def test_family_matched_whole(self):
        eff, tex = id4()
        rgb, a = bake.bake_albedo(eff, tex)
        self.assertIsNone(a)
        np.testing.assert_allclose(rgb, lin((128, 128, 128)) * np.ones((H, W, 3)), atol=1e-5)
        eff, tex = id4(metal=255)
        rgb, _ = bake.bake_albedo(eff, tex)              # (a metal: its colour at ID4_METAL)
        np.testing.assert_allclose(rgb, lin((128, 128, 128)) * bake.ID4_METAL * np.ones((H, W, 3)), atol=1e-5)
        eff, tex = id4(metal=255, material='M_CH_ITM_id4_got')
        rgb, _ = bake.bake_albedo(eff, tex)              # (another id4 shader: its colour texture as it is)
        np.testing.assert_allclose(rgb, lin((128, 128, 128)) * np.ones((H, W, 3)), atol=1e-5)

    def test_ids_by_mask(self):
        # ID01 white over ID02's black where CM_Map's R is set, ID04 by B on top of it
        eff, tex = id4(cm=(255, 0, 0), vectors={'ID01_Color': colour(0, 0, 1), 'ID02_Color': colour(0, 0, -1)})
        np.testing.assert_allclose(bake.bake_albedo(eff, tex)[0], 1.0, atol=1e-6)
        eff, tex = id4(cm=(0, 0, 0), vectors={'ID01_Color': colour(0, 0, 1), 'ID02_Color': colour(0, 0, -1)})
        np.testing.assert_allclose(bake.bake_albedo(eff, tex)[0], 0.0, atol=1e-6)
        eff, tex = id4(cm=(255, 0, 255), vectors={'ID01_Color': colour(0, 0, 1), 'ID04_Color': colour(0, 0, -1)})
        np.testing.assert_allclose(bake.bake_albedo(eff, tex)[0], 0.0, atol=1e-6)

    def test_emission_by_area(self):
        dark = bake.bake_albedo(*id4(base=(60, 60, 60), cm=(0, 255, 0)))[0]
        eff, tex = id4(base=(60, 60, 60), cm=(0, 255, 0), tse=(0, 0, 255), scalars={'ID03_EmissiveIntensity': 4.0})
        k = bake.id4_terms(eff, tex)
        # X x ID03's intensity x TSE.B x the wave's mean (2) x the blink's (1)
        np.testing.assert_allclose(k['emission'], lin((60, 60, 60)) * 8.0 * np.ones((H, W, 3)), rtol=1e-5)
        lit = bake.bake_albedo(eff, tex)[0]
        np.testing.assert_allclose(lit, np.clip(dark + bake.srgb_to_linear(bake.glow_encode(k['emission'])), 0, 1),
                                   atol=1e-6)
        self.assertTrue((lit > dark + 0.05).all())
        eff, tex = id4(base=(60, 60, 60), cm=(255, 0, 0), tse=(0, 0, 255), scalars={'ID03_EmissiveIntensity': 4.0})
        np.testing.assert_allclose(bake.id4_terms(eff, tex)['emission'], 0.0)     # (ID01's area: none)

    def test_crystal(self):
        eff, tex = id4(base=(255, 255, 255), metal=255, tse=(255, 0, 0), crystal=True)
        k = bake.id4_terms(eff, tex)
        f = bake.facing_mean(12.0)
        # lerp(C Outside, Inside InsideMap, facing): red, a little orange; glow = Inside x facing x intensity 2
        np.testing.assert_allclose(k['colour'][0, 0], [1.0, 0.5 * f, 0.0], atol=1e-5)
        np.testing.assert_allclose(k['emission'][0, 0], np.array([1.0, 0.5, 0.0]) * f * 2.0, atol=1e-5)
        np.testing.assert_allclose(k['metal'], 0.5, atol=1e-6)             # (the crystal's metal range)
        self.assertTrue(0.0 < f < 0.5)

    def test_facing_mean(self):
        # (the same mean over the angle t to the view: x = sin t, dx = cos t dt)
        t = (np.arange(20000) + 0.5) / 20000 * np.pi / 2
        f = np.cos(t) ** 12.0
        mean = float((np.minimum(f, 1) * np.clip(10 * (1 - f), 0, 1) * np.cos(t)).sum() * (np.pi / 2 / 20000))
        self.assertAlmostEqual(bake.facing_mean(12.0), mean, places=3)
        self.assertGreater(bake.facing_mean(1.0), bake.facing_mean(12.0))

    def test_shine_by_area(self):
        eff, tex = id4(metal=255)
        plain = bake.specular(eff, tex)
        eff, tex = id4(metal=255, tse=(255, 0, 0), crystal=True)
        crystal = bake.specular(eff, tex)               # (rougher half: glossier; half the metal)
        self.assertLess(int(crystal[0, 0, 3]), int(plain[0, 0, 3]))        # (A: how wide the highlight is)
        self.assertGreater(int(crystal[0, 0, 0]), int(plain[0, 0, 0]))
        eff, tex = id4(metal=255, material='M_CH_ITM_id_RGBA')
        eff['textures'] = {'RMA_A': 'rma'}
        np.testing.assert_array_equal(bake.specular(eff, tex), plain)     # (other shaders as before)


class GlowingClothTest(unittest.TestCase):
    def cloth(self, tse_b=255, obd_g=0, fresnel=True):
        eff = {'base': 'M_CH_ITM_id_RGBA', 'overrides': {},
               'scalars': {'EmissiveIntensity': 2.0, 'Wave Min Intensity': 1.0, 'Wave Max Intensity': 1.0,
                           'Blink Min Brightness': 1.0, 'Blink Max Brightness': 3.0, 'Fresnel Exp': 0.5},
               'vectors': {'Fresnel Color': colour(1.0, 1.0, 0.0)},
               'switches': {'Use Emissive Animation': True, 'Use Fresnel': fresnel},
               'textures': {'TSE': 'tse', 'OBD': 'obd'}}
        return eff, Textures({'tse': flat((0, 0, tse_b)), 'obd': flat((255, obd_g, 0))})

    def test_emission(self):
        rgb = np.full((H, W, 3), 0.2, np.float32)
        eff, tex = self.cloth()
        out = bake.glowing_cloth(rgb, eff, tex)
        e = 0.2 * 2.0 * 1.0 * 2.0                       # X x intensity x wave x blink means
        want = np.clip(0.2 + bake.srgb_to_linear(bake.glow_encode(np.full((H, W, 3), e, np.float32))), 0, 1)
        np.testing.assert_allclose(out, want, atol=1e-6)
        eff, tex = self.cloth(tse_b=0)
        np.testing.assert_allclose(bake.glowing_cloth(rgb, eff, tex), rgb, atol=1e-6)     # (no mask: as it was)
        eff, tex = self.cloth()
        np.testing.assert_allclose(bake.glowing_cloth(rgb, eff, tex, 0.0), rgb, atol=1e-6)  # (a gain of 0)

    def test_fresnel(self):
        rgb = np.full((H, W, 3), 0.2, np.float32)
        eff, tex = self.cloth(tse_b=0, obd_g=255)
        f = bake.fresnel_mean(0.5)
        np.testing.assert_allclose(bake.glowing_cloth(rgb, eff, tex)[0, 0],
                                   [0.2 + 0.8 * f, 0.2 + 0.8 * f, 0.2 - 0.2 * f], atol=1e-5)
        eff, tex = self.cloth(tse_b=0, obd_g=255, fresnel=False)
        np.testing.assert_allclose(bake.glowing_cloth(rgb, eff, tex), rgb, atol=1e-6)


class ColoursOverTest(unittest.TestCase):
    def test_over(self):
        own = {'MI_a': {'ID01_Color': colour(1, 0.8, 0.3), 'ID02_Color': colour(0.5, 0.5, 0.5)}, '_scalp': 'x'}
        out = model.colours_over(own, {'MI_a': {'ID01_Color': colour(0.9, 0.9, 1)},
                                       'MI_b': {'Fresnel Color': colour(1, 1, 1)}})
        self.assertEqual(out['MI_a']['ID01_Color'], colour(0.9, 0.9, 1))
        self.assertEqual(out['MI_a']['ID02_Color'], colour(0.5, 0.5, 0.5))
        self.assertEqual(out['MI_b'], {'Fresnel Color': colour(1, 1, 1)})
        self.assertEqual(out['_scalp'], 'x')
        self.assertEqual(own['MI_a']['ID01_Color'], colour(1, 0.8, 0.3))      # (player 1's left as they are)
        self.assertEqual(model.colours_over(None, {'MI_b': {}}), {'MI_b': {}})


if __name__ == '__main__':
    unittest.main()
