"""A tail of two tubes without a step where the upper one ends (convert/chains.py, fuller)."""
import copy
import unittest

import numpy as np

from ttt2char.convert import chains


def tube(xs, radii, around=8):
    """A tube along x -> (positions, triangles)."""
    turn = np.arange(around) * 2 * np.pi / around
    pos = np.concatenate([np.stack([np.full(around, x), 1600 + r * np.cos(turn), r * np.sin(turn)], 1)
                          for x, r in zip(xs, radii)])
    tris = []
    for row in range(len(xs) - 1):
        for i in range(around):
            a, b = row * around + i, row * around + (i + 1) % around
            tris += [(a, b, a + around), (b, b + around, a + around)]
    return pos, np.array(tris)


class Fuller(unittest.TestCase):
    def test_the_lower_tube_comes_out_of_the_upper_one_before_it_ends(self):
        upper = tube((100, 300, 590), (20, 40, 36))
        lower = tube((500, 590, 660, 740, 1000), (18, 20, 28, 36, 5))
        parts = [np.concatenate([upper[0], lower[0]])]
        parts.append(parts[0] * (-1, 1, 1))
        pos = np.concatenate(parts).astype(np.float32)
        n, m = len(upper[0]), len(parts[0])
        tris = np.concatenate([upper[1], lower[1] + n, upper[1] + m, lower[1] + n + m])
        k = dict(prims=[dict(part='har', material='tail', tris=tris, pos=pos)])
        before = copy.deepcopy(pos)
        chains.fuller(k, 'tail', 500.0, 590.0, 740.0)
        for at in (0, m):
            row = np.linalg.norm(pos[at + n:at + m, 1:] - (1600, 0), axis=1).reshape(5, 8)
            np.testing.assert_allclose(row, np.repeat([[18], [38], [38], [38], [5]], 8, axis=1), atol=0.01)
            np.testing.assert_array_equal(pos[at:at + n], before[at:at + n])        # (the upper one stays)
        np.testing.assert_array_equal(pos[:, 0], before[:, 0])


if __name__ == '__main__':
    unittest.main()
