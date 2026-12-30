"""Unit tests of a Tekken 8 fighter's animation on the character select screen (convert/select8.py, the linear key
remover's clips of tekken8/ue5anim.py) on made-up data (no game files needed).

    python3 -m unittest tests.test_tekken8_select
"""
import os
import struct
import sys
import types
import unittest
from unittest import mock

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..'))
sys.path.insert(0, HERE)

from ttt2char import importer  # noqa: E402
from ttt2char.convert import retarget as RT, select8, tagsystem as TS  # noqa: E402
from ttt2char.tekken8 import anim as T8, panm, ue5anim  # noqa: E402
from ttt2char.ttt2 import animation, motion  # noqa: E402
import test_retarget as TR  # noqa: E402
import test_tekken8_anim as TA  # noqa: E402
import test_tekken8_snakes as TS8  # noqa: E402
import test_transformation as TX  # noqa: E402


# ------------------------------------------------------------------------------------------------ the clip reader
def keys(values, frames=None, count=0):
    """One part of a track as the linear key remover writes it: (its bytes, its number of keys); frames: the keys'
    frames, of a clip of `count` frames."""
    values = np.asarray(values, '<f4')
    out = values.tobytes()
    if frames is not None:
        out += np.asarray(frames, np.uint8 if count < 256 else '<u2').tobytes()
        out += b'\x55' * (-len(out) % 4)
    return out, len(values)


def linear_sequence(tracks, frames, track_map, formats=(1, 0, 1, 0), end=8):
    """An AnimSequence export's bytes (properties ending at `end`): tracks [(translation, rotation, scale) of keys() or
    None] per entry of track_map."""
    data, offs, scales = b'', [], []
    for t, r, s in tracks:
        for part, out in ((t, offs), (r, offs), (s, scales)):
            out += (-1, 0) if part is None else (len(data), part[1])
            data += b'' if part is None else part[0]
    stream = struct.pack('<%di' % len(offs + scales), *offs, *scales) + data
    b = bytes(end) + struct.pack('<I', 0) + bytes(16) + struct.pack('<HI', 0, 1)
    b += struct.pack('<ii', 1000, len(track_map)) + struct.pack('<%di' % len(track_map), *track_map)
    b += struct.pack('<iiI', 0, len(stream), 0) + stream
    b += TS8._fstring('AnimCompress_RemoveLinearKeys_0') + TS8._fstring('/Script/None') + struct.pack('<i', 0)
    return b + struct.pack('<i', frames) + bytes(formats) + struct.pack('<5i', len(data), len(offs), len(scales), 2, 1)


class LinearKeys(unittest.TestCase):
    def test_decode(self):
        half = np.sqrt(0.5)
        b = linear_sequence([
            (keys([[1, 2, 3], [5, 2, 3], [5, 2, 9]], [0, 2, 5], 6), keys([[0, half, 0]]), None),
            (None, keys([[0, 0, 0], [half, 0, 0]], [0, 5], 6), keys([[2, 2, 2]]))], 6, [4, 1])
        clip = ue5anim.decode(b, 8)
        self.assertEqual((clip.frames, sorted(clip.tracks)), (6, [1, 4]))
        at, turn, scale = clip.tracks[4]
        np.testing.assert_allclose(at, [[1, 2, 3], [3, 2, 3], [5, 2, 3], [5, 2, 5], [5, 2, 7], [5, 2, 9]])
        np.testing.assert_allclose(turn, np.repeat([[0, half, 0, half]], 6, 0), atol=1e-6)      # (w from x, y, z)
        self.assertIsNone(scale)
        at, turn, scale = clip.tracks[1]
        self.assertIsNone(at)
        np.testing.assert_allclose(np.linalg.norm(turn, axis=1), 1)
        self.assertTrue((np.diff(turn[:, 0]) > 0).all())
        np.testing.assert_allclose(scale, np.full((6, 3), 2.0))

    def test_long_clip(self):
        """From 256 frames on the keys' frames are u16."""
        b = linear_sequence([(keys([[0, 0, 0], [299, 0, 0]], [0, 299], 300), None, None)], 300, [0])
        np.testing.assert_allclose(ue5anim.decode(b, 8).tracks[0][0][:, 0], np.arange(300))

    def test_the_shorter_way(self):
        """Keys at 170 and 190 degrees: w >= 0 stores the second as -170, and the turn goes on through 180."""
        a = np.radians([170.0, 190.0])
        q = np.stack([np.sin(a / 2), 0 * a, 0 * a], 1) * np.sign(np.cos(a / 2))[:, None]
        out, _ = ue5anim.read_keys(keys(q, [0, 2], 3)[0], 0, 2, 3, True)
        R = animation.quaternion_to_matrix(out)
        np.testing.assert_allclose(np.degrees(np.arctan2(R[:, 2, 1], R[:, 2, 2])) % 360, [170, 180, 190], atol=1e-3)

    def test_unknown_formats_refused(self):
        with self.assertRaises(ValueError):
            ue5anim.decode(linear_sequence([(keys([[0, 0, 0]]), None, None)], 2, [0], (1, 0, 2, 0)), 8)


# ------------------------------------------------------------------------------------------------ the clip
def skeleton(names):
    pose = np.zeros((len(names), 10))
    pose[:, 3] = 1.0
    return {'names': list(names), 'parents': [-1] + [0] * (len(names) - 1), 'pose': pose}


def tracks(joints, names, size=1.0):
    """The tracks of a PANM clip's joints on Unreal's skeleton (its frame: y mirrored), on a rig `size` times as big."""
    out = {}
    for name, j in joints.items():
        out[names.index(name)] = (j.translation * [1, -1, 1] * size, j.rotation * [1, -1, 1, -1], None)
    return out


class ClipTest(unittest.TestCase):
    NAMES = ['Root', 'Top', 'L_LowerLeg', 'L_Foot', 'R_LowerLeg', 'R_Foot', 'L_Hand', 'L_Have', 'L_Index0', 'L_Index1',
             'L_Face', 'MUKI']

    def clip(self, beside=0.0, **more):
        bone = (np.array([[40.0, 0, 0]] * 2), None, None)
        found = {'Root': (None, np.array([[0.7, 0, 0, 0.7]] * 2), None),
                 'Top': (np.array([[1.0, 2, 3], [4, 5, 6]]), None, None),
                 'L_LowerLeg': bone, 'L_Foot': bone, 'R_LowerLeg': bone, 'R_Foot': bone,
                 'L_Hand': (None, np.array([[0.1, 0.2, 0.3, 0.9]] * 2), None), 'L_Index1': (None, None, None),
                 'L_Face': bone, 'MUKI': (None, None, None)}
        found.update(more)
        clip = ue5anim.Clip(2, {self.NAMES.index(n): t for n, t in found.items()})
        return select8.Clip(clip, skeleton(self.NAMES), beside)

    def test_axes(self):
        clip = self.clip()
        J = clip.joints()
        self.assertNotIn('Root', J)                                     # (the turn of Unreal's up)
        np.testing.assert_allclose(J['Top'].translation, [[1, -2, 3], [4, -5, 6]])
        np.testing.assert_allclose(J['L_Hand'].rotation, [[0.1, -0.2, 0.3, -0.9]] * 2)
        np.testing.assert_allclose(J['MUKI'].rotation, [[0, 0, 0, 1]] * 2)       # (no keys: not turned, at 0)
        np.testing.assert_allclose(J['MUKI'].translation, 0)
        self.assertTrue(J['MUKI'].stored_rotation and J['MUKI'].stored_translation)
        self.assertEqual((clip.frames, clip.leg, clip.legacy), (2, 800.0, False))
        np.testing.assert_allclose(clip.path(), [[10, -20, 30], [40, -50, 60]])
        np.testing.assert_allclose(self.clip(1200.0).path(), [[-1190, -20, 30], [-1160, -50, 60]])

    def test_hand(self):
        """A hand's own joints, not the hand's nor the face's of that side."""
        sk = RT.Skeleton(['L_Hand', 'L_Index0', 'L_Index1', 'L_Face'], [-1, 0, 1, -1], np.zeros((4, 3)),
                         np.repeat(np.eye(3)[None], 4, 0))
        self.assertEqual(sorted(self.clip().hand(sk, 'L').joints()), ['L_Index1'])
        self.assertIsNone(self.clip().hand(RT.Skeleton(['R_Hand'], [-1], np.zeros((1, 3)), np.eye(3)[None]), 'R'))

    def test_aside(self):
        def at(x):
            return types.SimpleNamespace(frames=len(x), path=lambda: np.stack([x, 0 * x, 0 * x], 1))
        x = np.linspace(-30.0, 80.0, 50)
        self.assertEqual(select8.aside(at(x), at(-x)), 0.0)             # the first one mirrored
        self.assertEqual(select8.aside(at(x), at(x + 40.0)), 0.0)       # a step to the side is his own
        self.assertAlmostEqual(select8.aside(at(x), at(1200.0 + x)), 1200.0)
        self.assertAlmostEqual(select8.aside(at(x), at(2000.0 - x[:40])), 2000.0)


LIMBS = (('Shoulder', 'Spine2'), ('UpperArm', 'Shoulder'), ('LowerArm', 'UpperArm'), ('Hand', 'LowerArm'),
         ('UpperLeg', 'Top'), ('LowerLeg', 'UpperLeg'), ('Foot', 'LowerLeg'))
M, HALF = np.diag([-1.0, 1.0, 1.0]), np.diag([-1.0, 1.0, -1.0])


class SidesTest(unittest.TestCase):
    """The right side's clip, made from the left one's when it is that mirrored but for a limb."""
    PARENTS = {'Root': None, 'Top': 'Root', 'Spine2': 'Top'}
    for _side in 'LR':
        for _name, _up in LIMBS:
            PARENTS['%s_%s' % (_side, _name)] = _up if _up in PARENTS else '%s_%s' % (_side, _up)

    def setUp(self):
        """A skeleton whose right side is its left one, mirrored, each joint's frame turned half round (as Unreal's)."""
        names = list(self.PARENTS)
        r = np.random.default_rng(1)
        pose, world = np.zeros((len(names), 10)), {}
        for i, n in enumerate(names):
            up = world.get(self.PARENTS[n], np.eye(3))
            q = r.normal(size=4) / 3
            if n[:2] == 'R_':
                q = RT._quat(up.T @ M @ world['L_' + n[2:]] @ M @ HALF)
            q /= np.linalg.norm(q)
            pose[i, :4] = q * (1, -1, 1, -1)
            world[n] = up @ animation.quaternion_to_matrix(q) if n != 'Root' else np.eye(3)
        self.skeleton = {'names': names, 'parents': [names.index(p) if p else -1 for p in self.PARENTS.values()],
                         'pose': pose}
        self.clip = self.made(3)

    def made(self, seed, frames=9):
        """A clip of any turns and places at all."""
        r = np.random.default_rng(seed)
        return select8.Clip(ue5anim.Clip(frames, {
            i: (10 * r.normal(size=(frames, 3)), r.normal(size=(frames, 4)), None)
            for i in range(1, len(self.PARENTS))}), self.skeleton)

    def world(self, clip):
        out = {}
        for name in list(self.PARENTS)[1:]:
            R, p = out.get(self.PARENTS[name], (np.eye(3)[None], np.zeros((1, 3))))
            j = clip.joints()[name]
            out[name] = (R @ select8.rotations(j), p + np.einsum('fij,fj->fi', R, j.translation))
        return out

    def test_mirrored(self):
        """Every joint is where its counterpart was, on the other side, turned as that was."""
        a, b = self.world(self.clip), self.world(self.clip.mirrored(self.skeleton))
        for name in a:
            k = {'L_': 'R_', 'R_': 'L_'}.get(name[:2], name[:2]) + name[2:]
            np.testing.assert_allclose(b[name][1], a[k][1] * (-1, 1, 1), atol=1e-9)
            if k != name:
                np.testing.assert_allclose(b[name][0], M @ a[k][0] @ M @ HALF, atol=1e-9)
        again = self.clip.mirrored(self.skeleton).mirrored(self.skeleton).joints()
        for name, j in self.clip.joints().items():
            self.assertLess(RT.angle(select8.rotations(j), select8.rotations(again[name])).max(), 1e-3)

    def test_right_side(self):
        """The second clip as it is, a mirror image or a pose of its own; not one with an arm that is neither."""
        lines = []
        mirror = self.clip.mirrored(self.skeleton)
        self.assertIs(select8.right_side(self.clip, mirror, self.skeleton, lines.append), mirror)
        own = self.made(8)
        self.assertIs(select8.right_side(self.clip, own, self.skeleton, lines.append), own)
        self.assertEqual(lines, [])
        broken = self.clip.mirrored(self.skeleton)
        for name in ('L_UpperArm', 'L_LowerArm', 'L_Hand'):
            broken.joints()[name].rotation[:] = (0, 0, 0, 1)            # (as a track without keys)
        out = select8.right_side(self.clip, broken, self.skeleton, lines.append)
        for name, j in mirror.joints().items():
            np.testing.assert_allclose(out.joints()[name].rotation, j.rotation)
        self.assertIn('L_Hand, L_LowerArm, L_UpperArm', lines[0])
        short = self.made(3, frames=8)
        self.assertIs(select8.right_side(self.clip, short, self.skeleton, lines.append), short)


class FloorTest(unittest.TestCase):
    def test_slope(self):
        """The floor under a walk up a slope, not each step of it; a jump leaves it where it is."""
        F = 300
        slope = np.linspace(10.0, 60.0, F)
        steps = slope + 25.0 * (np.sin(np.arange(F) / 4.0) > 0.5)
        out = select8.floor(steps)
        self.assertLess(np.abs(out - slope).max(), 6.0)
        self.assertLess(np.abs(np.diff(out)).max(), 0.5)
        jump = np.full(F, 4.0)
        jump[100:200] = 500.0
        np.testing.assert_allclose(select8.floor(jump), 4.0)
        np.testing.assert_allclose(select8.floor(np.full(F, 400.0)), 0.0)      # (a seat: no floor to be brought to)


class Files:
    """The player's Tekken 8, as far as moves() asks it."""

    def __init__(self, *paths):
        self.paths = paths

    def find(self, pattern):
        code = pattern.rsplit('/', 1)[1]
        return [p for p in self.paths if p.endswith('/' + code)]


class MovesTest(unittest.TestCase):
    PATHS = ('x/polaris01/motion/abc_cha_select02.uasset', 'x/polaris01/motion/abc_cha_select02_2p.uasset')

    def setUp(self):
        self.bon = TR.ttt2_bon()
        self.fighter = TA.Fighter(self.bon)
        self.values = TR.smooth_values(24)
        self.joints = panm.Animation(self.fighter.clip(self.values)).joints()
        self.cv = T8.Converter(self.fighter.sk, self.bon)

    def clip(self, size=1.0, beside=0.0):
        c = ue5anim.Clip(24, tracks(self.joints, self.fighter.names, size))
        top = self.fighter.names.index('Top')
        c.tracks[top] = (c.tracks[top][0] + [beside, 0, 0],) + c.tracks[top][1:]
        return c

    def test_as_his_own_clip(self):
        """The same pose from Unreal's axes as from the PANM clip's; on a bigger rig the feet are where they were."""
        want, _ = self.cv.channels(panm.Animation(self.fighter.clip(self.values)))
        for size in (1.0, 1.1):
            got, info = self.cv.channels(select8.Clip(self.clip(size), skeleton(self.fighter.names)))
            self.assertAlmostEqual(info['leg'], 860 * TA.SIZE * size, 1)
            np.testing.assert_allclose(got[:, :2], want[:, :2], atol=0.1)
            A, B = (RT.pose(self.cv.cal.dst, v, animation.COMPRESSED)[0] for v in (got, want))
            self.assertLess(RT.angle(A[:, 1:22], B[:, 1:22]).max(), 1e-3)

    def moves(self, clips, paths=PATHS):
        lines = []
        with mock.patch.object(ue5anim, 'read_skeleton', return_value=skeleton(self.fighter.names)), \
                mock.patch.object(ue5anim, 'read_clip', side_effect=clips) as read:
            out = select8.moves(Files(*paths), 'abc', self.cv, self.bon, log=lines.append)
        self.assertEqual([c[0][1] for c in read.call_args_list], list(paths) if out else [])
        return out, lines

    def test_moves(self):
        """Both sides, the second brought back to its place, the lowest sole on the floor all through."""
        (left, right), lines = self.moves([self.clip(), self.clip(beside=120.0)])
        self.assertEqual((left.name, right.name, left.frames), ('T8_select_l', 'T8_select_r', 24))
        self.assertEqual(left.body, right.body)
        self.assertIn('120 cm', lines[0])
        v = np.asarray(animation.decode(left.body)['values'])
        self.assertEqual(v.shape, (24, 23, 3))
        low = select8.soles(self.cv.cal.dst, v).min(1)
        self.assertLess(np.abs(select8.floor(low)).max(), 2.0)
        self.assertEqual(left.hands, {})                                # (a converter without hands)

    def test_none(self):
        self.assertEqual(self.moves([], ())[0], [])
        self.assertEqual(self.moves([], self.PATHS[:1])[0], [])         # (one side's alone is no use)


# ------------------------------------------------------------------------------------------------ the moves
class Append(unittest.TestCase):
    def setUp(self):
        self.c = c = TX.Converter('a', 'stance', 'b')
        c.aliases = [0, 1] + [2] * 54
        c.T['moves'][1].update(cancel=c.d.cancels(dict(move_id=0), dict(move_id=2)), hit_condition=7, vuln=99,
                               m_a8=1280, airborne_start=5)
        c.select_voice = None
        c.select_moves = [select8.Move('T8_select_l', 198, b'left', {'L': b'l', 'R': b'r'}),
                          select8.Move('T8_select_r', 198, b'right', {'R': b'r'})]
        c.hand8_number = {b'l': 0x4005, b'r': 0x4006}.get
        self.before = {name: [dict(row) for row in rows] for name, rows in c.T.items()}

    def test_none(self):
        self.c.select_moves = ()
        select8.append(self.c)
        self.assertEqual(self.c.T, self.before)

    def test_at_the_end(self):
        """Behind all other moves, which stay as they are; no cancels, hits, camera; the stance at the end."""
        c = self.c
        select8.append(c)
        for name, rows in self.before.items():
            self.assertEqual(c.T[name][:len(rows)], rows)
        self.assertEqual([c.move_name(i) for i in range(len(c.T['moves']))],
                         ['a', 'stance', 'b', 'T8_select_l', 'T8_select_r'])
        left, right = c.T['moves'][3:]
        self.assertEqual(c.new_anims, [b'his own', b'left', b'right'])
        self.assertEqual((left['anim'], right['anim']), (0x4000 | 901, 0x4000 | 902))
        end, = TS.cancels(c.T, left['cancel'])
        self.assertEqual((end['direction'], end['move_id'], end['win_start'], end['win_end'], end['start_frame']),
                         (0x8000, 0x8001, 198, 0x7FFF, 198))
        self.assertEqual((left['transition'], left['hit_condition'], left['vuln']), (0x8001, 7, 0x842))
        for field in ('anim_len', 'first_active', 'last_active', 'm_a8', 'airborne_start', 'hitlevel', 'cancel2'):
            self.assertEqual(left[field], 0, field)
        self.assertIsNone(left['voiceclip'])
        self.assertEqual([(x['frame'], x['id'], x['value']) for x in TS.props(c.T, left['extraprops'])],
                         [(0x8001, 0x82db, 0x4005), (0x8001, 0x82dc, 0x4006)])
        self.assertEqual([(x['frame'], x['id'], x['value']) for x in TS.props(c.T, right['extraprops'])],
                         [(0x8001, 0x82dc, 0x4006)])

    def test_his_line(self):
        self.c.select_voice = (0x02000029, 28)
        select8.append(self.c)
        for side, row in enumerate(self.c.T['moves'][3:]):          # (each side a voice of its own: its face hangs on it)
            self.assertEqual(TS.props(self.c.T, row['extraprops'])[-1],
                             dict(frame=28, id=0x82F9, value=0x02000029 + side))

    def test_twice(self):
        select8.append(self.c)
        with self.assertRaises(ValueError):
            select8.append(self.c)


class ImportStep(unittest.TestCase):
    def test_unreadable(self):
        """A clip that can not be read leaves the fighter without the moves, not the player without the fighter."""
        lines = []
        source, d = mock.Mock(store='files'), types.SimpleNamespace(TEKKEN8_CODE='abc')
        with mock.patch.object(importer.bone, 'read', return_value='skeleton'), \
                mock.patch.object(importer.select8, 'moves', side_effect=[['made'], ValueError('codec X')]) as moves:
            self.assertEqual(importer._select_moves(source, d, 'converter', b'bon', lines.append), ['made'])
            self.assertEqual(importer._select_moves(source, d, 'converter', b'bon', lines.append), [])
        moves.assert_called_with('files', 'abc', 'converter', 'skeleton', log=lines.append)
        self.assertIn('codec X', lines[0])


if __name__ == '__main__':
    unittest.main()
