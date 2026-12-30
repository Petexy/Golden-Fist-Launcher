"""Unit tests of ttt2char.convert.skinmaps: a skin's shine and shade from its own game's maps, its shine's colour by how
bright it is, on made-up textures (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import os
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import skinmaps                 # noqa: E402
from ttt2char.convert.srgb import srgb_to_linear      # noqa: E402

MEAN = np.array([18.0, 4.0, 0.0, 239.0])            # a template's shine texture


class Textures:
    """Made-up textures: {path: (H, W, 4) uint8}."""

    def __init__(self, **images):
        self.images = images

    def exists(self, path):
        return path in self.images

    def get(self, path):
        return self.images[path], False

    def image(self, path, size=0):
        return self.images[path], False


def flat(r, g=0, b=0, shape=(64, 64)):
    a = np.zeros(shape + (4,), np.uint8)
    a[:] = (r, g, b, 255)
    return a


class ShineMap(unittest.TestCase):
    def test_tekken7_by_its_specular_red(self):
        s = flat(100)
        s[:32] = (200, 0, 0, 255)                   # (lips: twice the shine)
        eff = {'textures': {'Specular': 'S'}, 'scalars': {}}
        women = skinmaps.shine_map(eff, Textures(S=s), 'tekken7', 'female', MEAN)
        men = skinmaps.shine_map(eff, Textures(S=s), 'tekken7', 'male', MEAN)
        self.assertEqual(women[-1, 0].tolist(), [22, 4, 0, 239])
        self.assertEqual(women[0, 0].tolist(), [45, 4, 0, 239])
        self.assertEqual(men[-1, 0].tolist(), [34, 4, 0, 239])

    def test_tekken8_by_its_roughness(self):
        eff = {'textures': {'tx02_RAD': 'R'}, 'scalars': {'Roughness_Min': 0.2, 'Roughness_Max': 1.0}}
        made = skinmaps.shine_map(eff, Textures(R=flat(128, 255)), 'tekken8', 'female', MEAN)
        self.assertAlmostEqual(int(made[0, 0, 0]), 255 * 0.42 * (1 - (0.2 + 0.8 * 128 / 255)), delta=1)
        self.assertEqual(made[0, 0, 1:].tolist(), [4, 0, 239])

    def test_none_without_a_map(self):
        self.assertIsNone(skinmaps.shine_map({'textures': {}, 'scalars': {}}, Textures(), 'tekken7', 'male', MEAN))
        self.assertIsNone(skinmaps.shine_map({'textures': {'tx02_RAD': 'gone'}, 'scalars': {}}, Textures(), 'tekken8',
                                             'male', MEAN))
        self.assertIsNone(skinmaps.light_map({'textures': {'Specular': 'S'}, 'scalars': {}}, Textures(S=flat(9)), MEAN))

    def test_sized(self):
        eff = {'textures': {'Specular': 'S'}, 'scalars': {}}
        made = skinmaps.shine_map(eff, Textures(S=flat(9, shape=(1024, 512))), 'tekken7', 'male', MEAN, 128)
        self.assertEqual(made.shape, (128, 64, 4))
        self.assertTrue(skinmaps.is_face('MI_CH_dnc_skin_face') and skinmaps.is_face('MI_CH_okm_fac_skin'))
        self.assertFalse(skinmaps.is_face('MI_CH_dnc_skin_arm'))


class LightMap(unittest.TestCase):
    def test_the_shader_cubes_it(self):
        eff = {'textures': {'tx02_RAD': 'R'}, 'scalars': {'AO_Dark': 0.5, 'AO_Bright': 1.0}}
        light = np.array([251.0, 0.0, 0.0, 255.0])
        rad = np.full((512, 512, 4), 230, np.uint8)             # (Tekken 8's plain skin is not quite white)
        rad[:128] = 0                                           # a quarter of it in a fold
        out = skinmaps.light_map(eff, Textures(R=rad), light)
        self.assertEqual(out[-1, 0].tolist(), [251, 0, 0, 255])         # the plain skin: TTT2's own
        plain = 0.5 + 0.5 * 230 / 255
        self.assertAlmostEqual((out[0, 0, 0] / 251.0) ** 3, 0.5 / plain, delta=0.01)


class ShineColour(unittest.TestCase):
    def test_a_highlight_as_bright_on_every_skin(self):
        def colour(red):
            return skinmaps.shine_colour(np.full((4, 4, 3), srgb_to_linear(np.array([red, red * 0.8, red * 0.7]))))
        np.testing.assert_allclose(colour(0.75), (0.24, 0.42, 0.47), rtol=1e-4)
        np.testing.assert_allclose(np.divide(colour(0.5), colour(0.75)), 1.5 ** 2.3, rtol=1e-4)
        self.assertLess(colour(0.0)[0], 2.0)            # (a black texture: no number without end)


if __name__ == '__main__':
    unittest.main()
