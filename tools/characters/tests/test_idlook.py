"""Unit tests of convert/idlook.py (a definition's costume IDs at given colours) on made-up data."""
import os
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import idlook          # noqa: E402


def _texture():
    """A 4 x 4 bake: the left half one ID (R channel level 1 of 2), the right half another (level 2), the bottom row
    under a G channel ID on top; its colours a made-up shading."""
    rgb = np.zeros((4, 4, 3), np.float32)
    rgb[:, :2] = (0.10, 0.05, 0.05)
    rgb[0, 0] = (0.20, 0.10, 0.10)                  # (a brighter texel: its share of the mean)
    rgb[:, 2:] = (0.02, 0.02, 0.02)
    idmap = np.zeros((4, 4, 4), np.uint8)
    idmap[:, :2, 0] = 127                           # R, 2 levels: 127 -> level 1 (ID01) at full ramp
    idmap[:, 2:, 0] = 255                           # level 2 (ID02)
    idmap[3, :, 1] = 255                            # G, 1 level: ID05, over both
    return rgb, idmap


class IdLook(unittest.TestCase):
    def test_plain_gain_to_the_mean(self):
        rgb, idmap = _texture()
        out = idlook._apply(rgb, idmap, [2, 1, 0, 0], {1: (0.4, 0.1, 0.1)})
        core = np.zeros((4, 4), bool)
        core[:3, :2] = True
        mean = rgb[core].mean(0)
        np.testing.assert_allclose(out[1, 1], rgb[1, 1] * np.array([0.4, 0.1, 0.1]) / mean, rtol=5e-3)
        np.testing.assert_allclose(out[0, 0] / out[1, 1], [2.0, 2.0, 2.0], rtol=5e-3)    # its shading kept
        np.testing.assert_allclose(out[:, 2:], rgb[:, 2:])                               # other IDs as baked
        np.testing.assert_allclose(out[3], rgb[3])                                       # under a G ID on top: as baked

    def test_contrast_flattens_its_shading(self):
        rgb, idmap = _texture()
        out = idlook._apply(rgb, idmap, [2, 1, 0, 0], {1: (0.4, 0.4, 0.4, 0.5)})
        ratio = out[0, 0] / out[1, 1]
        np.testing.assert_allclose(ratio, [2 ** 0.5] * 3, rtol=5e-3)                     # 2 x as bright -> sqrt(2)

    def test_top_channel_id(self):
        rgb, idmap = _texture()
        out = idlook._apply(rgb, idmap, [2, 1, 0, 0], {5: (0.5, 0.5, 0.5)})
        np.testing.assert_allclose(out[3].mean(0), [0.5, 0.5, 0.5], rtol=1e-5)           # the G ID's row, wherever
        np.testing.assert_allclose(out[:3], rgb[:3])

    def test_player_2(self):
        """An ID both players wear in one colour takes the look; a recoloured one its own hue, as much brighter, and
        nothing where player 1's gets darker."""
        rgb, idmap = _texture()

        class Maps:
            def exists(self, path):
                return path == 'ID'

            def image(self, path, size=None):
                return idmap, False
        red, blue = {'r': 1.0, 'g': 0.0, 'b': 0.0}, {'r': 0.0, 'g': 0.0, 'b': 1.0}
        split = {'r': 2.0, 'g': 1.0}
        eff, eff2 = ({'base': 'M_CH_ITM_id_RGBA', 'overrides': {}, 'textures': {'ID_Map': 'ID'}, 'scalars': {},
                      'vectors': {'SplitNumberPerChannel': split, 'ID01_Color': red, 'ID02_Color': c}}
                     for c in (red, blue))
        two = rgb.copy()
        two[:, 2:] = (0.01, 0.01, 0.05)
        looks = {1: (0.4, 0.1, 0.1), 2: (0.04, 0.04, 0.04, 0.5)}
        got = idlook.looks_2p(rgb, eff, two, eff2, Maps(), looks)
        self.assertEqual(got[1], looks[1])
        np.testing.assert_allclose(got[2], (0.02, 0.02, 0.10, 0.5), rtol=1e-4)
        np.testing.assert_allclose(idlook.apply(two, eff2, Maps(), got)[1, 3], (0.02, 0.02, 0.10), rtol=1e-3)
        self.assertEqual(idlook.looks_2p(rgb, eff, two, eff2, Maps(), {2: (0.005, 0.005, 0.005)}), {})

    def test_no_looks_or_ids_keep_the_bake(self):
        rgb, idmap = _texture()
        np.testing.assert_allclose(idlook._apply(rgb, idmap, [2, 1, 0, 0], {9: (1, 1, 1)}), rgb)

        class NoTextures:
            def exists(self, path):
                return False
        eff = {'textures': {}, 'vectors': {'SplitNumberPerChannel': {'r': 2.0}}}
        self.assertIs(idlook.apply(rgb, eff, NoTextures(), {1: (1, 1, 1)}), rgb)


if __name__ == '__main__':
    unittest.main()
