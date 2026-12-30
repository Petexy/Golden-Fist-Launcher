"""The backs of cloth drawn from both sides (convert/backs.py)."""
import unittest

import numpy as np

from ttt2char.convert import backs


def tube(low, high, radius, around=24, rows=8):
    """An upright tube open at both ends -> (positions, normals outward, triangles)."""
    turn = np.arange(around) * 2 * np.pi / around
    ring = np.stack([np.cos(turn), np.zeros(around), np.sin(turn)], 1)
    pos = np.concatenate([ring * radius + (0, y, 0) for y in np.linspace(low, high, rows)])
    tris = []
    for r in range(rows - 1):
        for i in range(around):
            a, b = r * around + i, r * around + (i + 1) % around
            tris += [(a, a + around, b), (b, a + around, b + around)]
    return pos.astype(np.float32), np.tile(ring, (rows, 1)).astype(np.float32), np.array(tris)


def prim(name, low, high, radius):
    pos, nrm, tris = tube(low, high, radius)
    return dict(material=name, pos=pos, nrm=nrm, tris=tris)


class Backs(unittest.TestCase):
    def test_the_inside_of_a_skirt_shows_from_under_it(self):
        skirt = prim('skirt', 800, 1000, 150)
        got = backs.find([skirt, prim('other', 1200, 1300, 150)], lambda name: name == 'skirt', lambda line: None)
        self.assertEqual(list(got), [0])
        self.assertTrue(got[0].mean() > 0.7)
        self.assertEqual(backs.find([skirt], lambda name: False, lambda line: None), {})

    def test_not_the_inside_of_a_sleeve_filled_by_its_arm(self):
        got = backs.find([prim('sleeve', 800, 1000, 53), prim('arm', 700, 1100, 50)], lambda name: name == 'sleeve',
                         lambda line: None)
        self.assertEqual(got, {})

    def test_a_strip_is_long_and_narrow(self):
        """A scarf's end, one seam of its texture across it; not a flower as narrow, not a skirt's side as long."""
        def pane(wide, long, at):
            y, x = np.mgrid[0:5, 0:3]
            pos = np.stack([x.reshape(-1) * wide / 2, y.reshape(-1) * long / 4, np.full(15, at)], 1).astype(float)
            a = np.array([r * 3 + c for r in range(4) for c in range(2)])
            return pos, np.concatenate([np.stack([a, a + 3, a + 1], 1), np.stack([a + 1, a + 3, a + 4], 1)])
        for wide, long, strip in ((100, 1200, True), (100, 120, False), (400, 1200, False)):
            (p, t), (q, u) = pane(100, 1200, 0.0), pane(wide, long, 500.0)
            got = backs.strips(np.concatenate([p, q]), np.concatenate([t, u + len(p)]))
            self.assertTrue(got[:len(t)].all())
            self.assertEqual(set(got[len(t):]), {strip})
            split = np.arange(3 * len(u)).reshape(-1, 3)                      # (no two triangles share a vertex)
            self.assertEqual(set(backs.strips(q[u].reshape(-1, 3), split)), {strip})
        self.assertEqual(len(backs.strips(p, t[:0])), 0)

    def test_turned(self):
        tris, of = backs.turned(np.array([[4, 7, 5], [5, 7, 9]]), 20)
        self.assertEqual(of.tolist(), [4, 5, 7, 9])
        self.assertEqual(tris.tolist(), [[20, 21, 22], [21, 23, 22]])

    def test_folds_give_a_corner_that_looks_away_the_normal_of_its_own_triangle(self):
        """Two level panes joined by an upright strip 2 mm high whose corners have the panes' normals."""
        pos = np.array([[0, 0, 0], [9, 0, 0], [0, 0, 9], [9, 0, 9],
                        [0, 2, 9], [9, 2, 9], [0, 2, 18], [9, 2, 18]], float)
        nrm = np.tile([0.0, 1.0, 0.0], (8, 1))
        tris = np.array([[0, 2, 1], [1, 2, 3], [2, 4, 3], [3, 4, 5], [4, 6, 5], [5, 6, 7]])
        got, of, own, edge = backs.folds(pos, nrm, tris)
        self.assertTrue(edge.all())
        self.assertEqual(got[[0, 1, 4, 5]].tolist(), tris[[0, 1, 4, 5]].tolist())
        self.assertTrue((got[2:4] >= 8).all())
        self.assertEqual(sorted(of), [2, 3, 4, 5])
        np.testing.assert_allclose(np.abs(own), np.tile([0.0, 0.0, 1.0], (4, 1)), atol=1e-9)
        np.testing.assert_allclose(np.concatenate([pos, pos[of]])[got], pos[tris])
        flat, none, _, _ = backs.folds(pos, nrm, tris[:2])
        self.assertEqual((flat.tolist(), len(none)), (tris[:2].tolist(), 0))

    def test_a_narrow_strip_from_sixty_degrees_on(self):
        """A slope of 70 degrees between two panes with the panes' normals: one 5 mm wide has its own, one of 50 not."""
        for wide, corners in ((5.0, 4), (50.0, 0)):
            z, y = wide * np.cos(np.radians(70)), wide * np.sin(np.radians(70))
            pos = np.array([[0, 0, 0], [90, 0, 0], [0, y, z], [90, y, z]])
            got, of, own, edge = backs.folds(pos, np.tile([0.0, 1.0, 0.0], (4, 1)), np.array([[0, 2, 1], [1, 2, 3]]))
            self.assertEqual((len(of), int(edge.sum())), (corners, corners))
            np.testing.assert_allclose(own[:, 1], np.cos(np.radians(70)), atol=1e-6)

    def test_a_narrow_strip_gets_normals_of_its_own_whole(self):
        """One corner of it is far enough off, the others have its own normal nearly."""
        nrm = np.array([[0.0, 1.0, 0.0], [0.0, 0.1, 1.0], [0.0, 0.1, 1.0]])
        got, of, own, edge = backs.folds(np.array([[0.0, 0, 0], [90, 0, 0], [0, 5, 0]]), nrm, np.array([[0, 1, 2]]))
        self.assertEqual((sorted(of), edge.tolist()), ([0, 1, 2], [True] * 3))
        np.testing.assert_allclose(own, np.tile([0.0, 0.0, 1.0], (3, 1)), atol=1e-9)

    def test_the_back_of_a_pleats_edge_is_lit_as_the_inner_sheets(self):
        # before the body, a pleat's edge of 40 mm, 2 high: two corners the outer sheet's (it looks forward), one the
        # inner one's (backward); the same 6 high, no such edge; then the first one a front's triangle, not alone
        edge = np.array([[0.0, 900, 100], [40, 900, 100], [0, 900, 102]])
        pos = np.concatenate([edge, edge, edge * (1, 1, 3) - (0, 0, 200)])
        nrm = np.array([[0.0, 0, 1], [0.1, 0, 1], [0.2, 0, -1]] * 3)
        at, lit = backs.pleats(pos, nrm, np.arange(9).reshape(3, 3), np.ones(6, bool))
        self.assertEqual(sorted(at), [3, 4, 5])
        np.testing.assert_allclose(lit, [[0.2, 0, -1]] * 3)
        at, lit = backs.pleats(pos, nrm, np.arange(9).reshape(3, 3), np.zeros(6, bool))
        self.assertEqual((len(at), lit.shape), (0, (0, 3)))

    def test_what_opened_legs_unfold_is_no_fold(self):
        """A strip tucked up between the legs, turned over, its normals down as it looks once they are apart; and one
        turned over just like it that hangs from the hips alone, before a pane of cloth twice as big as both."""
        world = np.tile(np.eye(4), (3, 1, 1))
        world[1:, :3, 3] = (-90.0, 950.0, 0.0), (90.0, 950.0, 0.0)
        tuck = np.array([[5.0, 860, 0], [5, 860, 50], [-5, 860, 0], [-5, 860, 50]])     # (the right leg's on the left)
        pane = np.array([[-50.0, 800, 90], [50, 800, 90], [-50, 900, 90], [50, 900, 90]])
        pos = np.concatenate([tuck, tuck, pane])
        nrm = np.repeat([[0.0, -1.0, 0.0], [0.0, -1.0, 0.0], [0.0, 0.0, 1.0]], 4, axis=0)
        joints = np.repeat([[0, 1], [0, 2], [0, 0], [0, 0], [0, 0], [0, 0]], 2, axis=0)
        weights = np.full((12, 2), 0.5)
        tris = np.array([[0, 2, 1], [1, 2, 3], [4, 6, 5], [5, 6, 7], [8, 9, 10], [10, 9, 11]])
        got, of, own, _ = backs.folds(pos, nrm, tris)
        self.assertEqual(sorted(of), [0, 1, 2, 3, 4, 5, 6, 7])
        np.testing.assert_allclose(own, np.tile([0.0, 1.0, 0.0], (8, 1)), atol=1e-9)
        pose = backs.opened(pos, joints, weights, ['cha:KOSHI_jnt', 'cha:MOMO_R_jnt', 'cha:MOMO_L_jnt'], [-1, 0, 0],
                            world)
        self.assertLess(pose[0][:2, 0].max(), -50)                          # (the legs are apart)
        self.assertGreater(pose[0][2:4, 0].min(), 50)
        np.testing.assert_allclose(pose[0][4:], pos[4:], atol=1e-9)
        got, of, own, _ = backs.folds(pos, nrm, tris, pose)
        self.assertEqual(sorted(of), [4, 5, 6, 7])
        self.assertEqual(got[:2].tolist() + got[4:].tolist(), tris[:2].tolist() + tris[4:].tolist())
        # .. nor does cloth that swings from a leg open with it
        still = backs.opened(pos, joints, weights, ['cha:KOSHI_jnt', 'cha:MOMO_R_jnt', 'cha:OPT400_cloth0_0_0'],
                             [-1, 0, 1], world)
        np.testing.assert_allclose(still[0][2:], pos[2:], atol=1e-9)
        self.assertLess(still[0][:2, 0].max(), -50)

    def test_lean_takes_a_level_normal_down_and_leaves_one_straight_up(self):
        got = backs.lean(np.array([[0.0, 0.0, -1.0], [0.0, 1.0, 0.0], [0.0, -1.0, 0.0], [0.6, 0.8, 0.0]]))
        down = np.array([0.0, -backs.LEAN, -1.0]) / (1 + backs.LEAN ** 2) ** 0.5
        np.testing.assert_allclose(got[:3], [down, [0.0, 1.0, 0.0], [0.0, -1.0, 0.0]], atol=1e-9)
        self.assertLess(got[3, 1], 0.75)
        np.testing.assert_allclose(np.linalg.norm(got, axis=1), 1.0)

    def test_matt_has_no_highlight_and_no_mirror(self):
        front = {'flags': 7, 'textures': [{'id': 3}],
                 'props': [('NU_vReg_00', [1.0, 0.4, 0.8, 10.0]), ('NU_vReg_03', [0.0, 0.0, 2.0, 0.5]),
                           ('NU_vReg_08', [0.0, 0.0, 0.0, 1.0])]}
        got = backs.matt(front)
        self.assertEqual(got['props'], [('NU_vReg_00', [0.0, 0.0, 0.0, 10.0]), ('NU_vReg_03', [0.0, 0.0, 2.0, 0.0]),
                                        ('NU_vReg_08', [0.0, 0.0, 0.0, 1.0])])
        self.assertEqual((got['flags'], got['textures']), (7, [{'id': 3}]))
        self.assertEqual(front['props'][0][1], [1.0, 0.4, 0.8, 10.0])      # (the front keeps its own)


if __name__ == '__main__':
    unittest.main()
