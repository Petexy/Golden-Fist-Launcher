"""convert/covered.py: surfaces under a costume's own plates, on made-up boxes."""
import os
import sys
import unittest

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..'))

from ttt2char.convert import covered  # noqa: E402


def box(lo, hi):
    """A closed box's corners (t, 3, 3), its faces wound outwards."""
    x0, y0, z0 = lo
    x1, y1, z1 = hi
    v = np.array([(x0, y0, z0), (x1, y0, z0), (x1, y1, z0), (x0, y1, z0),
                  (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)], np.float64)
    quads = [(0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (3, 7, 6, 2), (0, 4, 7, 3), (1, 2, 6, 5)]
    return v[np.array([t for a, b, c, d in quads for t in ((a, b, c), (a, c, d))])]


def _model(corners, uv):
    n = len(corners) * 3
    pos = corners.reshape(-1, 3).astype(np.float32)
    v0, v1 = pos[1::3] - pos[0::3], pos[2::3] - pos[0::3]
    nrm = np.repeat(np.cross(v0, v1), 3, axis=0)
    prim = dict(pos=pos, nrm=nrm, uv=uv, joints=np.zeros((n, 1), np.int64), weights=np.ones((n, 1), np.float32),
                tris=np.arange(n).reshape(-1, 3), part='body', material='m')
    return dict(prims=[prim])


def _bend(n):
    """A test pose moving everything alike: the same as the bind pose."""
    return [np.eye(4)[None]]

class CoveredTest(unittest.TestCase):
    def test_a_box_inside_a_box_is_hidden_and_the_outer_one_shows(self):
        inner, outer = box((-20, -20, -20), (20, 20, 20)), box((-21, -21, -21), (21, 21, 21))
        corners = np.concatenate([inner, outer])
        out = covered.hidden(corners, np.ones(len(corners)))
        assert out[:12].all()
        assert not out[12:].any()

    def test_a_plate_hides_only_what_it_covers(self):
        shell = box((-50, -50, -50), (50, 50, 50))
        plate = box((-30, -30, 50.5), (30, 30, 52))
        corners = np.concatenate([shell, plate])
        out = covered.hidden(corners, np.ones(len(corners)))
        assert not out[:12].any()                    # (the shell shows round the plate)
        little = box((-30, -30, 44), (30, 30, 48))   # a piece just under the face of the shell, inside: hidden
        corners = np.concatenate([shell, little])
        assert covered.hidden(corners, np.ones(len(corners)))[12:].all()

    def test_a_slope_does_not_hide_itself(self):
        a = np.array([[(0, 0, 0), (100, 0, 60), (0, 100, 0)], [(100, 0, 60), (100, 100, 60), (0, 100, 0)]], np.float64)
        assert not covered.hidden(a, np.ones(2)).any()

    def test_player_2_is_painted_from_the_same_places(self):
        shown = np.zeros((1, 4), bool)
        one = np.array([[[0.5, 0.0, 0.0], [0, 0, 0], [0, 0, 0], [0.4, 0.4, 0.4]]], np.float32)
        two = np.array([[[0.6, 0.6, 0.6], [0.5, 0.5, 0.5], [0, 0, 0], [0.2, 0.0, 0.1]]], np.float32)
        assert np.allclose(covered.paint(one, shown)[0], one[0, [0, 0, 3, 3]])
        assert np.allclose(covered.paint(two, shown, one)[0], two[0, [0, 0, 3, 3]])
        assert np.allclose(covered.paint(two, shown)[0, 1], two[0, 1])      # (by its own: not dark there)

    def test_the_tint_goes_by_what_is_seen(self):
        shown = np.array([[True, False], [False, False]])            # (a quarter of the texture shows)
        y, x, share = np.array([0, 3, 7, 1]), np.array([1, 6, 0, 3]), np.array([1.0, 2.0, 3.0, 4.0])
        got = covered.seen((y, x, share), shown, (8, 8))
        assert [a.tolist() for a in got] == [[0, 1], [1, 3], [1.0, 4.0]]
        places = (y[1:3], x[1:3], share[1:3])                        # (nothing of it shows: as it is)
        assert covered.seen(places, shown, (8, 8)) is places

    def test_mark_gives_what_stays_hidden(self):
        corners = np.concatenate([box((-20, -20, -20), (20, 20, 20)), box((-21, -21, -21), (21, 21, 21))])
        k = _model(corners, np.zeros((len(corners) * 3, 2)))
        out, maps = covered.mark(k, dict(parts=('body',)), _bend(1), lambda name: np.ones((4, 4), np.float32),
                                 log=lambda *_: None)
        assert out['free'][:36].all() and not out['free'][36:].any()
        assert maps['m'].any()
        assert len(out['prims'][0]['tris']) == 24     # (nothing cut yet)

    def test_moving_pieces_stay(self):
        corners = np.concatenate([box((-20, -20, -20), (20, 20, 20)), box((-21, -21, -21), (21, 21, 21))])
        k = _model(corners, np.zeros((len(corners) * 3, 2)))
        k['prims'][0]['material'] = 'cape'
        out, maps = covered.mark(k, dict(parts=('body',), moving=('cape',)), _bend(1),
                                 lambda name: np.ones((4, 4), np.float32), log=lambda *_: None)
        assert out is k and maps == {}

    def test_under_what_stays_the_rest_sinks_and_nothing_goes(self):
        """A box 1 mm inside a coat's box: named to stay the coat hides it and keeps its place, the inner one sinks."""
        inner, outer = box((-20, -20, -20), (20, 20, 20)), box((-21, -21, -21), (21, 21, 21))
        k = _model(np.concatenate([inner, outer]), np.zeros((72, 2)))
        whole = k['prims'][0]
        whole['nrm'] = whole['nrm'] / np.linalg.norm(whole['nrm'], axis=1, keepdims=True)
        k['prims'] = [dict(whole, tris=whole['tris'][:12]), dict(whole, tris=whole['tris'][12:], material='coat')]
        out, maps = covered.mark(k, dict(parts=('body',), stay=('coat',)), _bend(1), None, log=lambda *_: None)
        self.assertEqual((int(out['free'].sum()), maps), (0, {}))
        self.assertEqual((out['under'][:36].all(), out['under'][36:].any()), (True, False))
        done = covered.trim(dict(out, source=np.arange(72)), out['free'], out['under'])
        self.assertEqual([len(p['tris']) for p in done['prims']], [12, 12])
        moved = np.linalg.norm(done['prims'][0]['pos'] - whole['pos'], axis=1)
        self.assertEqual((set(moved[:36]), set(moved[36:])), ({covered.UNDER}, {0.0}))

    def test_black_goes_even_if_bending_shows_it(self):
        # (hidden in the bind pose; the test pose moves the inner box out)
        inner, outer = box((-20, -20, -20), (20, 20, 20)), box((-21, -21, -21), (21, 21, 21))
        corners = np.concatenate([inner, outer])
        n = len(corners) * 3
        k = _model(corners, np.zeros((n, 2)))
        joints = np.zeros((n, 1), np.int64)
        joints[:36] = 1
        k['prims'][0]['joints'] = joints
        pose = np.stack([np.eye(4), np.eye(4)])
        pose[1, :3, 3] = (300, 0, 0)
        light = np.ones((4, 4), np.float32)
        kept, _ = covered.mark(k, dict(parts=('body',)), [pose], lambda name: light, log=lambda *_: None)
        assert not kept['free'].any()
        gone, _ = covered.mark(k, dict(parts=('body',)), [pose], lambda name: light * 0, log=lambda *_: None)
        assert gone['free'][:36].all() and not gone['free'][36:].any()

    def test_trim_takes_triangles_with_all_corners_free(self):
        tris = np.array([[0, 1, 2], [1, 2, 3], [3, 4, 5]])
        pos, nrm = np.zeros((6, 3), np.float32), np.tile(np.array((0.0, 0.0, 1.0), np.float32), (6, 1))
        out = dict(prims=[dict(tris=tris, part='body', pos=pos, nrm=nrm)], source=np.array([10, 11, 12, 13, 14, 15]),
                   free=None)
        free = np.zeros(16, bool)
        free[[10, 11, 12, 13]] = True                 # (the first two triangles' corners)
        done = covered.trim(out, free)
        assert done['prims'][0]['tris'].tolist() == [[3, 4, 5]]
        assert 'free' not in done
        # (a free vertex left: down)
        assert done['prims'][0]['pos'][3, 2] == -covered.SINK and done['prims'][0]['pos'][4, 2] == 0

    def test_paint_takes_the_black_only_from_what_no_one_sees(self):
        rgb = np.full((8, 8, 3), 0.5, np.float32)
        rgb[2, 2] = 0.0                              # hidden and black: painted
        rgb[5, 5] = 0.0                              # shown and black: kept
        rgb[6, 2] = 0.3                              # hidden, not dark: kept
        shown = np.ones((8, 8), bool)
        shown[2, 2] = shown[6, 2] = False
        out = covered.paint(rgb, shown)
        assert out[2, 2, 0] == 0.5 and out[5, 5, 0] == 0.0 and out[6, 2, 0] == np.float32(0.3)
        assert rgb[2, 2, 0] == 0.0

    def test_trim_sinks_what_the_bind_pose_does_not_show(self):
        tris = np.array([[0, 1, 2], [3, 4, 5]])
        pos = np.zeros((6, 3), np.float32)
        nrm = np.zeros((6, 4), np.float32)
        nrm[:, 2] = 1.0
        out = dict(prims=[dict(tris=tris, part='body', pos=pos, nrm=nrm)], source=np.arange(6), free=None)
        free, under = np.zeros(6, bool), np.zeros(6, bool)
        under[[0, 1, 2]] = True
        done = covered.trim(out, free, under)
        assert (done['prims'][0]['pos'][:3, 2] == -covered.UNDER).all() and (done['prims'][0]['pos'][3:, 2] == 0).all()

    def test_hair_under_the_headwear_goes(self):
        """Hair inside a closed hood goes, hair outside it stays, whichever way round the hood's corners are listed; in
        one open at the front it stays: it shows there, and hair hides no hair."""
        closed = box((-50, -50, -50), (50, 50, 50))
        opened = closed[np.abs(closed[:, :, 2] - 50).max(1) > 1]
        hair = np.concatenate([box((-40, -40, -48), (40, 40, -46)), box((-10, -10, 60), (10, 10, 62))])
        for hood, turned, stays in ((closed, 1, 12), (closed, -1, 12), (opened, 1, 24)):
            corners = np.concatenate([hood[:, ::turned], hair])
            whole = _model(corners, np.zeros((len(corners) * 3, 2)))['prims'][0]
            n = len(hood)
            whole['nrm'][:n * 3] = np.repeat(np.cross(hood[:, 1] - hood[:, 0], hood[:, 2] - hood[:, 0]), 3, 0)
            model = {'prims': [dict(whole, part='hed', tris=whole['tris'][:n]),
                               dict(whole, part='har', tris=whole['tris'][n:])]}
            covered.hair_under(model, lambda line: None)
            assert len(model['prims'][1]['tris']) == stays
            assert len(model['prims'][0]['tris']) == n
            if stays == 12:
                assert (model['prims'][1]['tris'][:, 0] >= (n + 12) * 3).all()      # (the one outside)


if __name__ == '__main__':
    unittest.main()
