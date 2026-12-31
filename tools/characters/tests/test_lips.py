"""Unit tests of ttt2char.convert.lips (how an added fighter's lips go with its jaw), on a made-up face (no game files
needed).

    python3 -m pytest -q tools/characters/tests/test_lips.py
"""
import os
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import lips                   # noqa: E402

NAMES = ['Head', 'Jaw_Joint', 'M_LipU_Joint', 'L_LipU_Joint', 'R_LipU_Joint', 'M_LipD_Joint', 'L_LipD_Joint',
         'R_LipD_Joint', 'L_LipE_Joint', 'R_LipE_Joint']
SKIN = dict(flags=1, src=0, dst=0, alpha_test=0)
VERTEX = np.dtype([('pos', 'f4', 3), ('bones', 'i4', 4), ('w', 'f4', 4)])


def made_face(corner=0.0):
    """(model, skeleton, {joint: its place in the head's frame}) of a flat face with a slit for a mouth: each edge of it
    hangs on its nearest lip joints, the outside on the head. corner: how high the mouth's corners rest (mm)."""
    places = {'Jaw_Joint': (0, -20, 20), 'M_LipU_Joint': (0, -45, 100), 'M_LipD_Joint': (0, -46, 99)}
    for side, s in (('L', 1), ('R', -1)):
        places[side + '_LipU_Joint'] = (14 * s, -45 + corner / 4, 98)
        places[side + '_LipD_Joint'] = (14 * s, -46 + corner / 4, 97)
        places[side + '_LipE_Joint'] = (26 * s, -45.5 + corner, 90)
    head = np.array([0, 1600, 0])
    skel = dict(names=['cha:' + n for n in NAMES], parent=[-1] + [0] * (len(NAMES) - 1), r=np.zeros((len(NAMES), 3)),
                t=np.array([head] + [places[n] for n in NAMES[1:]], np.float64))
    x = np.linspace(-26, 26, 53)
    height = np.interp(np.abs(x), (0, 14, 26), (0, corner / 4, corner))

    def edge(upper):
        """The lip's own joints' shares along the slit (n, 4), and which they are."""
        middle = NAMES.index('M_LipU_Joint' if upper else 'M_LipD_Joint')
        w = np.zeros((len(x), 4))
        w[:, 0] = np.clip(1 - np.abs(x) / 14, 0, 1)
        w[:, 2] = np.clip((np.abs(x) - 14) / 12, 0, 1)
        w[:, 1] = 1 - w[:, 0] - w[:, 2]
        side = np.where(x < 0, middle + 2, middle + 1)
        return w, np.stack([np.full(len(x), middle), side, np.where(x < 0, 9, 8), np.zeros(len(x), int)], 1)
    rows = []
    for upper in (True, False):
        inner = np.zeros(len(x), VERTEX)
        inner['pos'] = np.stack([x, -45.5 + height + (0.01 if upper else -0.01), 95 - np.abs(x) / 5], 1) + head
        inner['w'], inner['bones'] = edge(upper)
        outer = np.zeros(len(x), VERTEX)
        outer['pos'] = (inner['pos'] - head) * (1.6, 1, 1) + head + (0, 25 if upper else -50, 0)
        outer['w'][:, 0] = 1
        rows += [inner, outer]
    n = len(x)
    strips = []
    for k in (0, 2):
        strips += [i for c in range(n) for i in (k * n + c, (k + 1) * n + c)] + [0xFFFF]
    for c in (0, n - 1):                                                # the cheeks beside the corners
        strips += [c, n + c, 3 * n + c, 0xFFFF]
    teeth = np.zeros(3, VERTEX)                                         # (before the slit: not the skin)
    teeth['pos'] = np.array([(-20, -80, 90), (20, -80, 90), (0, -20, 90)]) + head
    teeth['w'][:, 0] = 1
    model = dict(meshes=[dict(name='fac', polys=[
        dict(materials=[SKIN], verts=np.concatenate(rows), indices=np.array(strips, np.uint16)),
        dict(materials=[dict(SKIN, flags=lips.MOUTH_FLAGS)], verts=teeth, indices=np.array([0, 1, 2], np.uint16))])])
    return model, skel, {n: np.array(p, np.float64) for n, p in places.items()}


class Moves(unittest.TestCase):
    def test_the_table_at_its_own_degrees(self):
        out = lips.moves([0, 5, 10])
        for name, (t5, t10, r5, r10) in lips.BY_JAW.items():
            np.testing.assert_allclose(out[name][0], [(0, 0, 0), t5, t10], atol=1e-9)
            np.testing.assert_allclose(out[name][1], [(0, 0, 0), r5, r10], atol=1e-9)

    def test_both_sides_mirror(self):
        out = lips.moves([7], lips.Fit(0.2, 0.1, 0.8))
        for name in ('LipU', 'LipD', 'LipE'):
            (t, r), (u, s) = out['L_%s_Joint' % name], out['R_%s_Joint' % name]
            np.testing.assert_allclose(t * (-1, 1, 1), u)
            np.testing.assert_allclose(r * (1, -1, -1), s)

    def test_an_open_mouth_is_no_square(self):
        """The middle of the lower lip goes furthest down, its sides less, the corners least, and those come in."""
        out = lips.moves(np.arange(1, 11))
        middle, side, corner = (out[n][0] for n in ('M_LipD_Joint', 'L_LipD_Joint', 'L_LipE_Joint'))
        self.assertTrue((middle[:, 1] < side[:, 1]).all() and (side[:, 1] < corner[:, 1]).all())
        self.assertTrue((corner[:, 0] < 0).all())
        self.assertTrue((out['L_LipD_Joint'][1][:, 2] > 0).all())

    def test_a_fit_moves_the_corners_and_sides(self):
        plain, fitted = lips.moves([8]), lips.moves([8], lips.Fit(0.3, -0.1, 0.5))
        self.assertAlmostEqual(float((plain['L_LipE_Joint'][0] - fitted['L_LipE_Joint'][0])[0, 1]), 2.4)
        self.assertAlmostEqual(float((plain['R_LipD_Joint'][0] - fitted['R_LipD_Joint'][0])[0, 1]), -0.8)
        self.assertAlmostEqual(float(fitted['R_LipD_Joint'][1][0, 2] / plain['R_LipD_Joint'][1][0, 2]), 0.5)
        np.testing.assert_allclose(plain['M_LipD_Joint'][0], fitted['M_LipD_Joint'][0])


class Measured(unittest.TestCase):
    def test_the_opening(self):
        """Shut there is none; open its corners lie between its edges and its lower lip is a curve; the teeth do not count."""
        model, skel, rest = made_face()
        opening = lips.Opening(model, skel, rest)
        self.assertEqual(len(opening.layers), 1)
        self.assertIsNone(opening.shape(0))
        shape = opening.shape(9)
        self.assertGreater(shape.corner, 0.1)
        self.assertLess(shape.corner, 0.9)
        self.assertTrue(0 < shape.half < shape.out < 1 and 0.5 < shape.filled < 1)

    def test_corners_go_by_where_they_rest(self):
        """High corners are drawn down, low ones stay up, and either mouth comes nearer to TTT2's shape by it."""
        fits = {}
        for corner in (-4.0, 4.0):
            model, skel, rest = made_face(corner)
            fits[corner] = fit = lips.measure(model, skel, rest)
            opening = lips.Opening(model, skel, rest)
            before, after = (abs(opening.shape(9, f).corner - lips.WANTED.corner) for f in (lips.AS_THEIRS, fit))
            self.assertLess(after, before)
            for value, (low, high) in zip(fit, lips.MOST):
                self.assertTrue(low <= value <= high)
        self.assertGreater(fits[4.0].corner, fits[-4.0].corner)

    def test_a_face_without_lips(self):
        model, skel, rest = made_face()
        for name in ('M_LipD_Joint', 'L_LipE_Joint'):
            self.assertEqual(lips.measure(model, skel, {n: p for n, p in rest.items() if n != name}), lips.AS_THEIRS)
        model['meshes'][0]['polys'].pop(0)                              # (no skin round them)
        self.assertEqual(lips.measure(model, skel, rest), lips.AS_THEIRS)

    def test_a_large_face_moves_more(self):
        rest = made_face()[2]
        self.assertAlmostEqual(lips.size({n: 2 * p for n, p in rest.items()}), 2 * lips.size(rest))


if __name__ == '__main__':
    unittest.main()
