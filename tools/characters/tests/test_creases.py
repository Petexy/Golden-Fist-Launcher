"""Creases of sleeves at a bent elbow (convert/creases.py), with a made-up arm and sleeve."""
import os
import sys
import unittest

import numpy as np

sys.dont_write_bytecode = True
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import creases  # noqa: E402

NAMES = ['cha:KATA_L_jnt', 'cha:KATA_100_L', 'cha:UDE_L_jnt', 'cha:slide_ude_l', 'cha:TE_L_jnt']
PARENTS = [-1, 0, 0, 1, 2]
ELBOW = np.array([300.0, 1400.0, 0.0])


def sleeve(radius=45.0, over=10.0):
    """A tube along x round an elbow at ELBOW, its weights going from bone 0 to 2 within `over` mm."""
    n, xs = 24, np.arange(-300.0, 301.0, 10.0)
    a = np.arange(n) * 2 * np.pi / n
    ring = np.stack([np.zeros(n), np.cos(a), np.sin(a)], 1)
    pos = np.concatenate([ELBOW + (x, 0, 0) + ring * radius for x in xs])
    tris = np.array([t for i in range(len(xs) - 1) for k in range(n) for b in [i * n] for l in [(k + 1) % n]
                     for t in ((b + k, b + n + k, b + n + l), (b + k, b + n + l, b + l))])
    share = np.clip((pos[:, 0] - ELBOW[0]) / over + 0.5, 0, 1)
    joints = np.tile([0, 2, 0, 0], (len(pos), 1))
    weights = np.stack([1 - share, share, 0 * share, 0 * share], 1).astype(np.float32)
    return dict(part='bdu', pos=pos, nrm=np.tile(ring, (len(xs), 1)), tris=tris, joints=joints, weights=weights)


def world():
    out = np.tile(np.eye(4), (len(NAMES), 1, 1))
    out[2, :3, 3] = ELBOW
    return out


class Creases(unittest.TestCase):
    def even(self, *prims, cloth=(0,)):
        said = []
        maps = {'bdu': np.arange(len(NAMES))}
        return creases.even(prims, range(len(prims)), cloth, maps, NAMES, PARENTS, world(), said.append), said

    def turned(self, prim):
        share = (prim['weights'] * np.isin(prim['joints'], (2, 3, 4))).sum(1)
        c, s = np.cos(creases.BEND), np.sin(creases.BEND)
        turn = np.array([[c, 0, -s], [0, 1, 0], [s, 0, c]])                    # (x goes to z and past it)
        return creases._turned(prim['pos'], prim['nrm'], prim['tris'], share, ELBOW, turn)

    def test_a_sharp_change_of_weight_is_spread_till_nothing_turns_over(self):
        prim = sleeve()
        self.assertGreater(self.turned(prim), 1000)
        (out,), said = self.even(prim)
        self.assertEqual(self.turned(out), 0)
        self.assertEqual(len(said), 1)
        np.testing.assert_allclose(out['weights'].sum(1), 1, atol=1e-5)
        far = np.abs(prim['pos'][:, 0] - ELBOW[0]) > 170
        np.testing.assert_allclose(out['weights'][far], prim['weights'][far], atol=1e-6)
        self.assertGreater(sleeve()['weights'][:, 1].max(), 0.99)              # (what it was given stays as it was)

    def test_a_sleeve_too_wide_for_the_radii_gets_better(self):
        prim = sleeve(radius=100.0)
        (out,), _ = self.even(prim)
        self.assertLess(self.turned(out), 0.3 * self.turned(prim))

    def test_the_arm_goes_with_its_sleeve(self):
        arm = sleeve(radius=35.0)
        (cloth, skin), _ = self.even(sleeve(), arm)
        np.testing.assert_allclose(skin['weights'], cloth['weights'], atol=0.03)

    def test_a_smooth_sleeve_and_what_is_not_cloth_stay(self):
        smooth, skin = sleeve(over=300.0), sleeve()
        (a, b), said = self.even(smooth, skin)
        self.assertIs(a, smooth)
        self.assertIs(b, skin)
        self.assertFalse(said)

    def test_each_sides_bones_keep_their_shares(self):
        prim = sleeve()
        prim['joints'][:, 2:] = (1, 3)                                         # (a helper above and one below)
        w = prim['weights']
        prim['weights'] = np.stack([w[:, 0] * 0.75, w[:, 1] * 0.5, w[:, 0] * 0.25, w[:, 1] * 0.5], 1)
        (out,), _ = self.even(prim)
        both = (prim['weights'] > 0).all(1)
        new = out['weights'][both]
        np.testing.assert_allclose(new[:, 0], 3 * new[:, 2], rtol=1e-4)
        np.testing.assert_allclose(new[:, 1], new[:, 3], rtol=1e-4)


if __name__ == '__main__':
    unittest.main()
