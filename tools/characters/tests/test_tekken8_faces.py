"""Unit tests of a Tekken 8 fighter's own faces for its lines (tekken8/faces.py): the face's joints on TTT2's, which clip
belongs to a pose, where its line starts in it, the mouth shut away from the voice; on made-up data (no game files
needed).

    python3 -m unittest tests.test_tekken8_faces
"""
import os
import sys
import types
import unittest
from unittest import mock

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..'))
sys.path.insert(0, HERE)

from ttt2char.convert import talk  # noqa: E402
from ttt2char.movesets import Moveset  # noqa: E402
from ttt2char.tekken8 import anmbin, faces, panm  # noqa: E402
from ttt2char.tekken8.city32 import city32  # noqa: E402
import test_face as TF  # noqa: E402

RATE = 48000
# a made-up face's joints: where they are from the head (cm: up, ahead, left), and the middle of the skin on them
JOINTS = {'C_LowJaw': ((2.0, 2.0, 0.0), (0.0, 6.0, 0.0)), 'C_UpLip': ((3.0, 10.0, 0.0), (0.0, 0.5, 0.0)),
          'C_LowLip': ((2.0, 10.0, 0.0), (0.0, 0.5, 0.0)), 'C_UpTeeth': ((3.5, 9.0, 0.0), (0.0, 0.0, 0.0))}
for _side, _left in (('L', 3.0), ('R', -3.0)):
    JOINTS['%s_Eye' % _side] = (8.0, 8.0, _left), (0.0, 0.0, 0.0)
    JOINTS['%s_UpEyelid' % _side] = (8.0, 8.0, _left), (0.6, 1.0, 0.0)


def face_mesh(spread=0.8):
    """A mesh.SkeletalMesh of those joints, each with six points of skin so far from its middle."""
    listed = ['Root', faces.HEAD, faces.NULL] + list(JOINTS)
    pose = np.tile([0, 0, 0, 1.0, 0, 0, 0, 1, 1, 1], (len(listed), 1))
    points, on = [], []
    for i, (at, skin) in enumerate(JOINTS.values(), 3):
        pose[i, 4:7] = np.array(at) * (1, -1, 1)
        for off in np.concatenate([np.eye(3), -np.eye(3)]) * spread:
            points.append((np.array(at) + skin + off) * (1, -1, 1))
            on.append([i, 0])
    return types.SimpleNamespace(
        skeleton=dict(names=listed, parents=[-1, 0, 1] + [2] * len(JOINTS), pose=pose),
        geometry=lambda lod: dict(positions=np.array(points), joints=np.array(on), weights=np.array([[1.0, 0]] * len(on))))


def moving(name, frames, turn=None, by=None):
    """The panm.Joint of a joint turned about the axis to the left (degrees, down in front) and moved (cm) so far."""
    v = np.tile([1.0, 1, 1, 0, 0, 0, 1, 0, 0, 0], (frames, 1))
    v[:, 7:10] = JOINTS[name][0]
    if turn is not None:
        half = np.radians(np.asarray(turn, float)) / 2
        v[:, 5], v[:, 6] = np.sin(half), np.cos(half)
    if by is not None:
        v[:, 7:10] += by
    return panm.Joint(v, 0, panm.RAW)


def said(*parts):
    """int16 [1, samples]: (seconds, how loud) of a 1000 Hz sound one after the other."""
    x = np.concatenate([np.full(int(s * RATE), float(a)) for s, a in parts])
    return np.round(x * np.sin(2 * np.pi * 1000 * np.arange(len(x)) / RATE))[None].astype(np.int16)


class Nearest(unittest.TestCase):
    @staticmethod
    def skin(points):
        points = np.asarray(points, float)
        return len(points), points.sum(0), points.T @ points

    def test_a_rigid_motion_comes_back(self):
        points = np.concatenate([np.eye(3), -np.eye(3)]) * 60 + (5, 70, 90)
        turn = talk.turns([[0.3, 0, 0], [0, 0.1, 0.2]])
        t = np.array([[1.0, 2, 3], [0, -4, 1]])
        got = faces.nearest([(np.concatenate([turn, t[:, :, None]], 2), self.skin(points))])
        np.testing.assert_allclose(got[0], turn, atol=2e-3)
        np.testing.assert_allclose(np.einsum('fij,nj->fni', got[0], points) + got[1][:, None],
                                   np.einsum('fij,nj->fni', turn, points) + t[:, None], atol=0.15)

    def test_the_skin_weighs(self):
        """Two joints: the move of both by how much skin each has; hardly any skin around the middle does not turn."""
        still, up = np.eye(4)[None, :3], np.eye(4)[None, :3].copy()
        up[0, 1, 3] = 4.0
        a, b = self.skin([[0, 0, 0]] * 3), self.skin([[0.1, 0, 0]])
        turn, t = faces.nearest([(still, a), (up, b)])
        np.testing.assert_allclose(turn[0], np.eye(3), atol=0.03)
        np.testing.assert_allclose(t[0], (0, 1, 0), atol=0.01)


class Rig(unittest.TestCase):
    def setUp(self):
        self.rig = faces.Rig(face_mesh())

    def test_at_rest(self):
        moved = self.rig.moved({}, 2)
        self.assertEqual(sorted(moved), ['Jaw_Joint', 'L_Eye_Joint', 'L_UwaMabuta_Joint', 'M_LipD_Joint',
                                         'M_LipU_Joint', 'R_Eye_Joint', 'R_UwaMabuta_Joint'])       # (no upper teeth)
        for turn, t in moved.values():
            np.testing.assert_allclose(turn, np.tile(np.eye(3), (2, 1, 1)), atol=1e-9)
            np.testing.assert_allclose(t, 0, atol=1e-9)
        np.testing.assert_allclose(self.rig.opening(moved), 0, atol=1e-9)
        np.testing.assert_allclose(self.rig.rest['C_UpLip'][:3, 3], (0, 30, 100))     # mm: left, up, ahead

    def test_the_mouth_opens(self):
        """The jaw's turn and the lips' way apart, in TTT2's axes: (up, ahead) turning down is a turn about its x."""
        joints = {'C_LowJaw': moving('C_LowJaw', 3, turn=[0, 3, 6]),
                  'C_LowLip': moving('C_LowLip', 3, by=[[0, 0, 0], [-0.4, 0, 0], [-0.8, 0, 0]]),
                  'C_UpLip': moving('C_UpLip', 3, by=[[0, 0, 0], [0.1, 0, 0], [0.2, 0, 0]])}
        moved = self.rig.moved(joints, 3)
        np.testing.assert_allclose(moved['M_LipD_Joint'][1][2], (0, -8, 0), atol=1e-6)
        turn = moved['Jaw_Joint'][0][2]
        self.assertAlmostEqual(np.degrees(np.arctan2(turn[2, 1], turn[2, 2])), 6.0, places=5)
        np.testing.assert_allclose(self.rig.opening(moved), [0, 0.5 + 5 / 15, 1 + 10 / 15], atol=1e-6)

    def test_a_lid_closes(self):
        got = self.rig.closing({'L_UpEyelid': moving('L_UpEyelid', 3, turn=[0, 30, -10])}, 3)
        np.testing.assert_allclose(got['L_UwaMabuta_Joint'], [0, 30, -10], atol=1e-6)
        np.testing.assert_allclose(got['R_UwaMabuta_Joint'], 0, atol=1e-6)


class Voice(unittest.TestCase):
    AUDIO = said((1.0, 0), (0.5, 9000), (1.0, 0))

    def test_loudness(self):
        loud = faces.loudness(self.AUDIO, RATE)
        self.assertEqual(len(loud), 150)
        self.assertGreater(loud[65:88].min(), 0.4)
        self.assertLess(max(loud[:50].max(), loud[125:].max()), 0.05)
        self.assertGreater(loud[96], 2 * loud[53])              # (it falls slower than it rises)

    def test_heard(self):
        got = faces.heard(self.AUDIO, RATE, 200)
        np.testing.assert_array_equal(got[60 - faces.BEFORE + faces.EASE:90], 1)
        self.assertEqual((got[:60 - faces.BEFORE].max(), got[90 + faces.AFTER:].max()), (0, 0))
        self.assertTrue((np.diff(got[:60]) >= 0).all() and (np.diff(got[90:]) <= 0).all())
        self.assertEqual(faces.heard(said((1, 0)), RATE, 60).max(), 0)                  # (nothing is said)

    def test_held(self):
        turn = talk.turns([[0.4, 0, 0]] * 3)
        moved = {'Jaw_Joint': (turn, np.ones((3, 3))), 'L_Eye_Joint': (turn, np.ones((3, 3)))}
        got = faces.held(moved, np.array([0, 0.5, 1]))
        np.testing.assert_allclose(got['Jaw_Joint'][0], talk.turns([[0, 0, 0], [0.2, 0, 0], [0.4, 0, 0]]), atol=1e-9)
        np.testing.assert_allclose(got['Jaw_Joint'][1][:, 0], [0, 0.5, 1])
        self.assertIs(got['L_Eye_Joint'], moved['L_Eye_Joint'])

    def test_fit(self):
        loud = faces.loudness(said((0.2, 0), (0.3, 9000), (0.2, 0), (0.6, 4000), (0.2, 0)), RATE)
        opening = np.zeros(300)
        opening[37:37 + len(loud)] = 3 * loud
        r, at = faces.fit(opening, loud, 0, 80)
        self.assertEqual(at, 37)
        self.assertGreater(r, 0.98)
        self.assertLess(faces.fit(opening, loud, 0, 10)[0], r)              # (only where it may start)
        self.assertEqual(faces.fit(np.zeros(300), loud, 0, 80)[0], -1)      # (a mouth that stays shut)


class PoseClips(unittest.TestCase):
    """Which face clip is a pose's (the moves' rows in their order, key list 2), by numbers and lengths."""

    def clips(self, moves, bodies, lengths):
        """pose_clips of moves [(name, [(property, value)])] with bodies so long, face clips 100, 101.. so long."""
        rows, table = [], []
        for i, (name, props) in enumerate(moves):
            table.append(dict(name_key=name, anim=0x8000 | i, extraprops=len(rows)))
            rows += [dict(id=p, frame=1, value=v) for p, v in props] + [dict(id=0, frame=0, value=0)]
        moveset = types.SimpleNamespace(tables=dict(moves=table, extra_move_properties=rows))
        moveset.iter_list = types.MethodType(Moveset.iter_list, moveset)
        listed = [100 + i for i in range(len(lengths))]
        long = {(anmbin.BODY, i): n for i, n in enumerate(bodies)}
        long.update(((anmbin.FACE, key), n) for key, n in zip(listed, lengths))
        banks = types.SimpleNamespace(own=types.SimpleNamespace(key_lists={anmbin.FACE: listed}),
                                      where=lambda c, key: (c, key) in long, blob=lambda c, key: long[c, key],
                                      anim_key=lambda n: n)
        with mock.patch.object(faces.panm, 'Animation', side_effect=lambda n: types.SimpleNamespace(frames=n)):
            return faces.pose_clips(moveset, banks)

    LINE, FACE = (faces.LINE_FACE, 0), faces.FACE

    def test_counted_back_from_the_next_face(self):
        got = self.clips([('a', [self.LINE]), ('x', [(1, 2)]), ('b', [self.LINE]), ('c', [(self.FACE, 3)])],
                         [200, 5, 300, 400], [50, 200, 300, 400])
        self.assertEqual(got, {'a': 101, 'b': 102})

    def test_after_the_last_face(self):
        got = self.clips([('c', [(self.FACE, 0)]), ('a', [self.LINE]), ('b', [self.LINE])],
                         [50, 200, 300], [50, 200, 70, 300])
        self.assertEqual(got, {'a': 101, 'b': 103})

    def test_none_of_another_length(self):
        got = self.clips([('a', [self.LINE]), ('b', [self.LINE]), ('c', [(self.FACE, 2)])],
                         [201, 300, 400], [200, 300, 400])
        self.assertEqual(got, {'b': 101})


class Scene(unittest.TestCase):
    def test_length(self):
        scene = dict(PlaybackRange={'LowerBound': dict(Value=dict(Value=1000)), 'UpperBound': dict(Value=dict(Value=49000))},
                     TickResolution=dict(Numerator=24000, Denominator=1))
        store = mock.Mock()
        store.find.return_value = ['a file']
        store.package.return_value.exports = [types.SimpleNamespace(class_name='Level'),
                                              types.SimpleNamespace(class_name='MovieScene')]
        with mock.patch.object(faces.uprops, 'read', return_value=(scene, 0)):
            self.assertEqual(faces.scene_frames(store, 'abc_sta_00'), 120)
        with mock.patch.object(faces.uprops, 'read', return_value=({}, 0)):
            self.assertIsNone(faces.scene_frames(store, 'abc_sta_00'))


class Lines(unittest.TestCase):
    """Faces.line_track: a clip of 300 frames, whose mouth opens with the voice from its frame 40 on."""
    AUDIO = said((0.5, 0), (0.4, 9000), (0.3, 0), (0.5, 9000), (1.5, 0))

    def faces(self, opening, eyes=0.0):
        F = len(opening)
        joints = {'C_LowJaw': moving('C_LowJaw', F, turn=8 * opening), 'L_Eye': moving('L_Eye', F, turn=np.full(F, eyes)),
                  'C_LowLip': moving('C_LowLip', F, by=np.outer(opening, (-1, 0, 0)))}
        clip = types.SimpleNamespace(frames=F, joints=lambda: joints)
        banks = types.SimpleNamespace(blob=lambda category, key: (category, key))
        clips = types.SimpleNamespace(cut={'Play_abc_sta_01': 0.5}, select=None)
        poses = {city32(b'abc_s01'): 77}
        for p in (mock.patch.object(faces, 'pose_clips', return_value=poses),
                  mock.patch.object(faces, 'scene_frames', return_value=280),
                  mock.patch.object(faces.panm, 'Animation', side_effect={(anmbin.FACE, 77): clip}.get)):
            p.start()
            self.addCleanup(p.stop)
        return faces.Faces('store', 'abc', face_mesh(), TF.made_skeleton((0, 0, 0)), clips, ('moveset', banks))

    def opening(self):
        loud = faces.loudness(self.AUDIO, RATE)
        out = np.full(300, 0.3)                                         # (a mouth that is never quite shut)
        out[40:40 + len(loud)] += loud
        return out

    def test_its_own_face(self):
        f = self.faces(self.opening(), eyes=20.0)
        track = f.line_track('Play_abc_sta_01', self.AUDIO, RATE)
        self.assertEqual(track.frames, 192 + faces.PAST)
        self.assertEqual(sorted(track.joints), ['Jaw_Joint', 'M_LipD_Joint', 'M_LipU_Joint'])           # (no eyes)
        turn = track.joints['Jaw_Joint'][1]
        angle = np.degrees(np.arctan2(turn[:, 2, 1], turn[:, 2, 2]))
        self.assertGreater(angle[35:50].min(), 5)                       # while the voice speaks
        self.assertAlmostEqual(np.abs(angle[:10]).max(), 0, places=6)   # shut before it, and after it
        self.assertAlmostEqual(np.abs(angle[130:]).max(), 0, places=6)
        np.testing.assert_allclose(track.joints['M_LipD_Joint'][0][0],
                                   f.places['M_LipD_Joint'][1][:3, 3], atol=1e-6)       # (the pack's own place)
        self.assertEqual(f.left_out, {})

    def test_a_face_of_something_else(self):
        f = self.faces(np.random.default_rng(3).random(300))
        self.assertIsNone(f.line_track('Play_abc_sta_01', self.AUDIO, RATE))
        self.assertIn('abc_sta_01', f.left_out)

    def test_none(self):
        f = self.faces(self.opening())
        for name in ('Play_abc_sta_02', 'Play_abc_win_01', 'Play_VO_abc_something_else', 'x'):
            self.assertIsNone(f.line_track(name, self.AUDIO, RATE), name)
        self.assertEqual((f.left_out, f.select_tracks()), ({}, {}))


if __name__ == '__main__':
    unittest.main()
