"""The head's and the body's skin joined at the neck (convert/rims.py)."""
import unittest

import numpy as np

from ttt2char.convert import rims


def tube(low, high, radius, rows=5, around=12):
    """An open tube about the y axis -> (positions, normals, triangles), its rows from `low` to `high`."""
    turn = np.arange(around) * 2 * np.pi / around
    ring = np.stack([np.sin(turn), np.zeros(around), np.cos(turn)], 1)
    pos = np.concatenate([ring * radius + (0, y, 0) for y in np.linspace(low, high, rows)])
    tris = []
    for r in range(rows - 1):
        for i in range(around):
            a, b = r * around + i, r * around + (i + 1) % around
            tris += [(a, b, a + around), (b, b + around, a + around)]
    return pos, np.tile(ring, (rows, 1)), np.array(tris)


def neck(gap, girth=0.0, material='MI_CH_xyz_face_skin'):
    """A body's neck up to y 0 and a head's from `gap` on, `girth` mm wider; both rims skinned alike, every vertex of
    a ring its own way."""
    p0, n0, t0 = tube(-100.0, 0.0, 50.0)
    p1, n1, t1 = tube(gap, 100.0 + gap, 50.0 + girth)
    pos = np.concatenate([p0, p1]).astype(np.float32)
    joints = np.zeros((len(pos), 8), np.int32)
    weights = np.zeros((len(pos), 8), np.float32)
    joints[:, 1] = 1
    ring = np.arange(len(pos)) % 12
    height = np.concatenate([np.repeat(np.arange(-4, 1), 12), np.repeat(np.arange(0, 5), 12)])
    weights[:, 1] = 0.1 + 0.06 * ring + 0.02 * height
    weights[:, 0] = 1 - weights[:, 1]
    s = dict(pos=pos, nrm=np.concatenate([n0, n1]).astype(np.float32), joints=joints, weights=weights)
    return dict(prims=[dict(s, part='bdf', material='MI_CH_xyz_body_skin', tris=t0),
                       dict(s, part='fac', material=material, tris=t1 + len(p0))])


class Rims(unittest.TestCase):
    def test_the_heads_rim_is_put_on_the_bodys(self):
        k = neck(6.0, girth=4.0)
        out = rims.close(k, log=lambda line: None)
        before, after = k['prims'][0]['pos'], out['prims'][0]['pos']
        self.assertIs(out['prims'][1]['pos'], after)
        np.testing.assert_allclose(after[60:72], before[48:60], atol=1e-3)
        np.testing.assert_array_equal(after[:60], before[:60])                  # (the body stays)
        self.assertTrue((np.diff(after[60:, 1].reshape(5, 12), axis=0) > 0).all())
        np.testing.assert_array_equal(after[-12:], before[-12:])                # (and what lies past FADE)

    def test_rims_already_one_and_other_materials_stay(self):
        for k in (neck(0.0), neck(6.0, material='MI_CH_xyz_collar'), neck(rims.NEAR + 1)):
            self.assertIs(rims.close(k, log=lambda line: None), k)


if __name__ == '__main__':
    unittest.main()
