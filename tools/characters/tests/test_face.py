"""Unit tests of ttt2char.convert.face (face animations moved with an added fighter's face joints, its eyelids and lower
lip as its own face makes of the donor's) and lids (how its lids hang and close), on made-up data (no game files
needed).

    python3 -m pytest -q tools/characters/tests/test_face.py
"""
import os
import struct
import sys
import unittest
from unittest import mock

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import face, lids, skeleton   # noqa: E402
from ttt2char.movesets import TABLE_ORDER            # noqa: E402
from ttt2char.ttt2 import animation as A, bone, motbin, motion   # noqa: E402

DESCRIPTORS = [A.TRANSLATION, A.ROTATION] * len(skeleton.FACE) + [3, 3] + [A.TRANSLATION] * 6
EMPTY = b'MOTA\0\1\0\0' + struct.pack('>III', 0x14, 0, 0)
UWA = 2 * skeleton.FACE.index('L_UwaMabuta_Joint') + 1
EYE = 2 * skeleton.FACE.index('L_Eye_Joint') + 1


def face_values(frames, seed):
    """Made-up face animation values: joints at made-up places, the lids turning about x up to 1 rad."""
    rng = np.random.default_rng(seed)
    t = np.linspace(0, 1, frames)
    v = np.zeros((frames, len(DESCRIPTORS), 3))
    for c, d in enumerate(DESCRIPTORS):
        if A.is_rotation(d):
            v[:, c] = (0.0, np.pi / 2, 0.0)               # axis +x (rotation_axis: cos x sin y, -sin x, cos x cos y)
            v[:, c, 2] = 0.1 * np.sin(6 * t + c)
        else:
            v[:, c] = rng.normal(size=3) * 40 + np.outer(np.sin(5 * t + c), rng.normal(size=3))
    for name in face.LIDS:
        v[:, 2 * skeleton.FACE.index(name) + 1, 2] = np.sin(np.pi * t) * (1.0 if 'Uwa' in name else 0.3)
    return v


def made_skeleton(offset):
    """A bone.read()-like skeleton: the face joints under a head, their translations moved by `offset` (mm)."""
    names = ['ATAMA_Joint'] + skeleton.FACE
    t = np.zeros((len(names), 3), np.float32)
    t[1:] = np.arange(3 * len(skeleton.FACE)).reshape(-1, 3) + np.asarray(offset, np.float32)
    return dict(parent=[-1] + [0] * len(skeleton.FACE), t=t, r=np.zeros_like(t), opt=[], params=[0.0] * 8,
                names=names, s=np.ones_like(t), scale=1.0)


def made_files():
    """(moveset, pack, [the animations' values]) with two face animations: the moveset's face MOTA has entries 0, 1,
    0 (two share one), a MOTA after it; the pack's face MOTA has both."""
    vals = [face_values(37, 1), face_values(20, 2)]
    anims = [A.encode_compressed(DESCRIPTORS, v) for v in vals]
    mota = face._mota(EMPTY, [0, 1, 0], anims)
    blob = EMPTY + mota + EMPTY
    hdr = bytearray(motbin.BASE)
    hdr[4:8] = b'COM\0'
    slots = [0, None, None, None, len(EMPTY), None, len(EMPTY) + len(mota)] + [None] * 6
    moveset = motbin.build(hdr, b'[X]\0', {t: [] for t in TABLE_ORDER}, blob, slots)
    pack = motion.build_pack([EMPTY, b'', face._mota(EMPTY, [0, 1], anims), EMPTY, EMPTY, EMPTY])
    return moveset, pack, vals


def face_animations(moveset, pack):
    """[(entries' offsets, [decoded values])] of the moveset's face MOTA and the pack's."""
    out = []
    at = motbin.BASE + struct.unpack_from('>I', moveset, 0x1D8 + 4 * face.MOTBIN_SLOT)[0]
    for buf, start in ((moveset, at), (pack, motion.pack_items(pack)[face.PACK_ITEM][0])):
        e, offs = motion.mota_offsets(buf, start)
        out.append((offs, [A.decode(buf, e, start + o)['values'].astype(np.float64) for o in offs]))
    return out


class Retarget(unittest.TestCase):
    def test_offsets(self):
        moves = face.offsets(made_skeleton((1, 2, 3)), made_skeleton((0, 0, 0)))
        self.assertEqual(sorted(moves), list(range(0, 2 * len(skeleton.FACE), 2)))
        np.testing.assert_allclose(moves[0], (1, 2, 3))
        self.assertEqual(face.offsets(made_skeleton((0, 0, 0)), made_skeleton((0, 0, 0))), {})

    def test_moved(self):
        moveset, pack, _ = made_files()
        new_moveset, new_pack, changed, share = face.retarget(moveset, pack, made_skeleton((5, -2, 1)),
                                                              made_skeleton((0, 0, 0)))
        self.assertEqual((changed, share), (4, None))      # two animations in each MOTA (shared ones once)
        before, after = face_animations(moveset, pack), face_animations(new_moveset, new_pack)
        for (offs0, old), (offs1, new) in zip(before, after):
            self.assertEqual([offs0.index(o) for o in offs0], [offs1.index(o) for o in offs1])   # sharing kept
            for a, b in zip(old, new):
                np.testing.assert_allclose(b[:, 0], a[:, 0] + (5, -2, 1), atol=1e-3)   # translations moved
                for c in (UWA, EYE):
                    np.testing.assert_array_equal(b[:, c], a[:, c])                     # the turns as they were
        # the MOTA after the face MOTA moved along
        slot6 = struct.unpack_from('>I', new_moveset, 0x1D8 + 24)[0]
        self.assertEqual(new_moveset[motbin.BASE + slot6:motbin.BASE + slot6 + 4], b'MOTA')
        self.assertEqual(new_moveset[0x1D8:0x1D8 + 4], moveset[0x1D8:0x1D8 + 4])     # the MOTAs before it stay

    def test_nothing_to_do(self):
        moveset, pack, _ = made_files()
        out = face.retarget(moveset, pack, made_skeleton((0, 0, 0)), made_skeleton((0, 0, 0)))
        self.assertEqual(out, (moveset, pack, 0, None))

    def test_a_voice_brings_its_face(self):
        """add_voice_faces: behind the moveset's own, those and what follows them as they were; k is entry - 1."""
        moveset, pack, vals = made_files()
        added = [A.encode_compressed(DESCRIPTORS, face_values(n, n)) for n in (9, 11)]
        got, numbers = face.add_voice_faces(moveset, added)
        self.assertEqual(numbers, [2, 3])                   # (behind the entries 0, 1 and 2)
        (_, before), _ = face_animations(moveset, pack)
        (offs, after), _ = face_animations(got, pack)
        self.assertEqual([len(a) for a in after], [37, 20, 37, 9, 11])
        self.assertEqual(offs[0], offs[2])                  # sharing kept
        for a, b in zip(before, after):
            np.testing.assert_array_equal(a, b)
        slot6 = struct.unpack_from('>I', got, 0x1D8 + 24)[0]
        self.assertEqual(got[motbin.BASE + slot6:], EMPTY)  # the MOTA after it moved along
        np.testing.assert_array_equal(face.library(got), before[0])

    def test_lips_go_with_the_own_jaw(self):
        """A jaw joint elsewhere to the lips: the lower lip takes its share of the turn about its own."""
        moveset, pack, _ = made_files()
        donor, mine = made_skeleton((0, 0, 0)), made_skeleton((0, 0, 0))
        k = 1 + skeleton.FACE.index('Jaw_Joint')
        mine['t'][k] += (0, -17, -12)
        _, old = face_animations(moveset, pack)[0]
        _, new = face_animations(*face.retarget(moveset, pack, mine, donor)[:2])[0]
        jaw = 2 * skeleton.FACE.index('Jaw_Joint') + 1
        for a, b in zip(old, new):
            turn = A.local_rotation(a[:, jaw]) - np.eye(3)
            np.testing.assert_array_equal(b[:, jaw], a[:, jaw])
            for name, share in (('M_LipD_Joint', 0.9), ('L_LipE_Joint', 0.6), ('M_LipU_Joint', 0.0)):
                c = 2 * skeleton.FACE.index(name)
                np.testing.assert_allclose(b[:, c] - a[:, c], share * (turn @ np.array([0, 17.0, 12.0])), atol=2e-3)


PIVOTS = {'L': (30.0, 40.0, 80.0), 'R': (-30.0, 40.0, 80.0)}
BALL, SKIN = 16.0, 17.0


def lid_skeleton():
    """made_skeleton's, both eyes' joints at the eyeballs' centres PIVOTS."""
    s = made_skeleton((0, 0, 0))
    for side, at in PIVOTS.items():
        for name in ('Eye', 'UwaMabuta', 'SitaMabuta'):
            s['t'][s['names'].index('%s_%s_Joint' % (side, name))] = at
    return s


def grid_poly(points, bones, weights, flags, **material):
    """A nud.read()-like polygon of a grid of points (rows, columns, 3), hung on (joint, share (rows, columns)) and the
    head."""
    rows, cols = points.shape[:2]
    v = np.zeros(rows * cols, [('pos', '<f4', 3), ('bones', 'u1', 4), ('w', '<f4', 4)])
    v['pos'] = points.reshape(-1, 3)
    v['bones'][:, 0] = bones
    v['w'][:, 0] = np.asarray(weights).reshape(-1)
    v['w'][:, 1] = 1 - v['w'][:, 0]
    strips = []
    for r in range(rows - 1):
        strips += [i for c in range(cols) for i in (r * cols + c, (r + 1) * cols + c)] + [0xFFFF]
    return dict(verts=v, indices=np.array(strips[:-1], np.uint16),
                materials=[dict(dict(flags=flags, src=0, dst=0, alpha_test=0), **material)])


def on_ball(centre, x, y, radius):
    z = np.sqrt(np.maximum(radius ** 2 - x ** 2 - y ** 2, 0))
    return np.stack([centre[0] + x, centre[1] + y, centre[2] + z], -1)


def lid_model(skel, margin, falloff, opening=6.0, brow=False):
    """A nud.read()-like face: at each of PIVOTS an eyeball and the skin 1 mm before it (more away from the lids), open
    between lids whose margins are `opening` mm from its middle (none at 12 mm to each side), the lids' skin `margin`
    weighted to their joints at the margins and nothing `falloff` mm from them; a row of lashes on each upper one, a
    brow 10 mm over it."""
    polys = []
    x = np.linspace(-15, 15, 31)
    for side, at in PIVOTS.items():
        g = np.linspace(-13, 13, 27)
        polys.append(grid_poly(on_ball(at, *np.meshgrid(g, g), BALL), 0, np.zeros((27, 27)), lids.EYE_FLAGS))
        edge = np.maximum(opening * (1 - (x / 12) ** 2), 0)
        up = np.concatenate([[0, 0.5], np.arange(1, 15)])
        for name, sign in (('UwaMabuta', 1), ('SitaMabuta', -1)):
            y = sign * (edge[None] + up[:, None])
            xs = np.broadcast_to(x, y.shape)
            w = np.broadcast_to(margin * np.clip(1 - up / falloff, 0, 1)[:, None], y.shape)
            joint = skel['names'].index('%s_%s_Joint' % (side, name))
            polys.append(grid_poly(on_ball(at, xs, y, SKIN + 0.3 * up[:, None]), joint, w, 1))
        upper = skel['names'].index('%s_UwaMabuta_Joint' % side)
        for c in range(4, 27, 2):                      # (a lash: a card 2 mm wide, its root on the margin)
            root = on_ball(at, x[c:c + 3], edge[c:c + 3], SKIN)
            polys.append(grid_poly(np.stack([root, root + (0, 3, 5)]), upper, np.full((2, 3), margin), 2, src=1, dst=1))
        far = on_ball(at, x[5:26], edge[5:26] * 0 + 10 + opening, SKIN + 4)
        polys.append(grid_poly(np.stack([far, far + (0, 3, 0)]), upper, np.full((2, 21), 0.1), 2, src=1, dst=1))
    return {'meshes': [{'name': 'face', 'polys': polys}]}


class Lids(unittest.TestCase):
    """The upper lids hung so that one turn closes the whole eye, and turned by the donor's share of a closing turn."""
    X = np.array([1.0, 0, 0])

    def closed(self, model, skel, degrees):
        return [e.share({'upper': (at['upper'], self.X, degrees, np.zeros(3))}) for e, _, at in lids.eyes(model, skel)]

    def poses(self):
        skel = made_skeleton((0, 0, 0))
        _, pack, _ = made_files()
        at, size = motion.pack_items(pack)[face.PACK_ITEM]
        endian, _, anims = face._animations(pack, at, at + size)
        return face.lid_poses([(endian, a) for a in anims], skel)

    def test_a_steep_lid(self):
        """Tekken 8's lid: fully bound at its margin, nothing 2 mm over it."""
        skel = lid_skeleton()
        model = lid_model(skel, 1.0, 2.0)
        margins = lids.hang(model, skel)
        self.assertEqual(sorted(margins), ['L', 'R'])
        m = margins['L']
        self.assertAlmostEqual(float(m.weight(np.array([30.0]))[0]), 1.0, 1)
        self.assertLess(float(m.weight(np.array([40.0]))[0]), 0.65)     # (the eye is less open towards its corners)
        self.assertEqual(float(m.weight(np.array([50.0]))[0]), 0.0)
        for share in self.closed(model, skel, m.degrees):
            self.assertLess(share, 0.02)
        for share in self.closed(model, skel, m.degrees / 2):
            self.assertTrue(0.2 < share < 0.75, share)
        skin = model['meshes'][0]['polys'][1]['verts'].reshape(16, 31)
        np.testing.assert_allclose(skin['w'].sum(-1), 1, atol=1e-6)
        middle = skin['w'][:, 15, 0]
        self.assertGreater(middle[2], 0.95)                             # (LINE: the painted line stays one)
        self.assertTrue((np.diff(middle) <= 1e-6).all() and middle[-1] == 0)
        self.assertLess(skin['w'][0, 5, 0], 0.7)                        # (on the lid alone: the head takes the rest)

    def test_a_half_bound_lid(self):
        """TTT2's and Tekken 7's: half bound, it never closed."""
        skel = lid_skeleton()
        model = lid_model(skel, 0.53, 8.0)
        for share in self.closed(model, skel, 60):
            self.assertGreater(share, 0.02)
        m = lids.hang(model, skel)['R']
        for share in self.closed(model, skel, m.degrees):
            self.assertLess(share, 0.02)

    def test_lashes_follow_their_root(self):
        skel = lid_skeleton()
        model = lid_model(skel, 1.0, 2.0)
        m = lids.hang(model, skel)['L']
        lash = [p['verts'] for p in model['meshes'][0]['polys'][3:15]]
        for v in lash:
            self.assertLess(float(np.ptp(v['w'][:, 0])), 1e-6)          # (one weight for the whole card)
        root = lash[5]['pos'][:3].mean(0)
        self.assertAlmostEqual(float(lash[5]['w'][0, 0]), float(m.weight(root[:1])[0]), 1)
        brow = model['meshes'][0]['polys'][15]['verts']
        self.assertLess(float(brow['w'][:, 0].max()), 0.01)             # (as the skin under it)

    def test_measure_and_follow(self):
        skel = lid_skeleton()
        donor, mine = lid_model(skel, 0.6, 8.0, opening=4.0), lid_model(skel, 1.0, 2.0)
        lids.hang(mine, skel)
        poses = {n: (self.X, np.zeros(3)) if 'Uwa' in n else (np.zeros(3), np.zeros(3)) for n in face.LIDS}
        share = lids.measure(mine, skel, donor, skel, poses)
        self.assertAlmostEqual(share['lower'], 0.6, 2)                  # (its lower lids hang fully on their joints)
        for k in self.closed(mine, skel, share['own']):
            self.assertLess(k, 0.03)
        v = lids.follow([-10.0, 0.0, share['donor'] / 2, share['donor'], 90.0], share)
        np.testing.assert_allclose(A.local_rotation(v)[2], lids.turned(self.X, share['own'] / 2), atol=1e-9)
        self.assertAlmostEqual(float(-v[4, 2]), np.radians(share['own'] * lids.SQUEEZE))    # (a squeezed eye's)
        self.assertLess(-v[0, 2], 0)                                    # (a wide open one's)
        self.assertIsNone(lids.measure({'meshes': []}, skel, donor, skel, poses))
        self.assertEqual(lids.hang({'meshes': []}, skel), {})

    def test_poses(self):
        poses = self.poses()
        self.assertEqual(sorted(poses), sorted(face.LIDS))
        np.testing.assert_allclose(poses['L_UwaMabuta_Joint'][0], (-1, 0, 0), atol=1e-3)
        np.testing.assert_allclose(poses['L_SitaMabuta_Joint'][0], (-0.3, 0, 0), atol=0.02)
        self.assertEqual(face.lid_poses([], made_skeleton((0, 0, 0))), {})

    def test_retarget(self):
        """The upper lids turned about +x by the measured share, in place; the lower ones less."""
        moveset, pack, _ = made_files()
        skel = lid_skeleton()
        donor, mine = lid_model(skel, 0.6, 8.0, opening=4.0), lid_model(skel, 1.0, 2.0)
        lids.hang(mine, skel)
        made = {'own': 30.0, 'donor': 45.0, 'lower': 0.6}
        with mock.patch.object(lids, 'measure', return_value=made):
            new_moveset, new_pack, changed, share = face.retarget(moveset, pack, skel, skel, (mine, donor))
        self.assertEqual((changed, share), (4, made))
        low, eye = (2 * skeleton.FACE.index(n) for n in ('L_SitaMabuta_Joint', 'L_Eye_Joint'))
        for (_, old), (_, new) in zip(face_animations(moveset, pack), face_animations(new_moveset, new_pack)):
            for a, b in zip(old, new):
                turn = np.minimum(np.degrees(a[:, UWA, 2]) / 45, lids.SQUEEZE) * 30
                np.testing.assert_allclose(np.degrees(-b[:, UWA, 2]), turn, atol=0.1)
                np.testing.assert_allclose(b[:, UWA - 1] - PIVOTS['L'], b[:, eye] - PIVOTS['L'], atol=2e-3)
                np.testing.assert_allclose(b[:, low + 1, 2], a[:, low + 1, 2] * 0.6, atol=2e-3)
                np.testing.assert_array_equal(b[:, EYE], a[:, EYE])


class FaceAtTheEyes(unittest.TestCase):
    """A Tekken 8 fighter's face joints: the donor's offsets to the head, moved along to its eyes when far from them."""
    @staticmethod
    def donor():
        names = sorted(set(skeleton.ANCHOR) | set(skeleton.FACE) | set(skeleton.KEEP_OFFSET_TO)
                       | {n for pair in skeleton.SEGMENTS for n in pair})
        t = np.zeros((len(names), 3), np.float32)
        t[:, 0] = np.arange(len(names))                 # (no limb segment of no length)
        t[names.index('ATAMA_Joint')] = (0, 1700, 0)
        for s, x in (('L', 30), ('R', -30)):
            t[names.index(s + '_Eye_Joint')] = (x, 1730, 90)
            t[names.index(s + '_SitaMabuta_Joint')] = (x, 1729, 90)
        t[names.index('Jaw_Joint')] = (0, 1670, 40)
        return dict(names=names, parent=np.full(len(names), -1, np.int32), t=t,
                    r=np.zeros((len(names), 3), np.float32), s=np.ones((len(names), 3), np.float32), scale=1.0)

    @staticmethod
    def source(left, right):
        names = ['BASE', 'Neck', 'Head', 'L_Eye_Joint@L_Eye', 'R_Eye_Joint@R_Eye']
        world = np.tile(np.eye(4), (5, 1, 1))
        world[:, :3, 3] = ((0, 1000, 0), (0, 1600, 0), (0, 1680, 0), left, right)
        return dict(names=names, parents=[-1, 0, 1, 2, 2], world=world)

    def placed(self, left, right):
        out = skeleton.build(self.source(left, right), self.donor())
        at = {n: np.asarray(out['t'][out['names'].index(n)], np.float64) for n in skeleton.FACE}
        return at

    def test_near_its_eyes_stays(self):
        """... but the eye and lid joints, which stand at the eyeball's centre."""
        at = self.placed((33, 1712, 88), (-33, 1712, 88))        # (the donor's offset: 1680 + 30, 90)
        np.testing.assert_allclose(at['L_Eye_Joint'], (33, 1712, 88))
        np.testing.assert_allclose(at['L_SitaMabuta_Joint'], (33, 1711, 88))
        np.testing.assert_allclose(at['Jaw_Joint'], (0, 1650, 40))

    def test_far_from_its_eyes_moves_along(self):
        at = self.placed((32, 1730, 84), (-32, 1730, 84))
        np.testing.assert_allclose(at['L_Eye_Joint'], (32, 1730, 84))
        np.testing.assert_allclose(at['R_Eye_Joint'], (-32, 1730, 84))
        np.testing.assert_allclose(at['L_SitaMabuta_Joint'], (32, 1729, 84))      # (its offset to the eye kept)
        np.testing.assert_allclose(at['Jaw_Joint'], (0, 1670, 34))                # (the middle: no sideways move)

    def test_tekken7_source_has_its_own(self):
        names = ['BASE', 'Neck', 'Head', 'L_Eye_Joint', 'R_Eye_Joint']
        world = np.tile(np.eye(4), (5, 1, 1))
        world[:, :3, 3] = ((0, 1000, 0), (0, 1600, 0), (0, 1680, 0), (32, 1730, 84), (-32, 1730, 84))
        out = skeleton.build(dict(names=names, parents=[-1, 0, 1, 2, 2], world=world), self.donor())
        np.testing.assert_allclose(out['t'][out['names'].index('Jaw_Joint')], (0, 1650, 40))


class SameJoints(unittest.TestCase):
    def test_face_joints_copied(self):
        mine, ref = made_skeleton((0, 0, 0)), made_skeleton((3, 3, 3))
        mine['t'][0] = (7, 7, 7)
        out = bone.read(face.same_joints(bone.write(mine), bone.write(ref)))
        np.testing.assert_array_equal(out['t'][1:], ref['t'][1:])
        np.testing.assert_array_equal(out['t'][0], (7, 7, 7))
        same = bone.write(ref)
        self.assertIs(face.same_joints(same, same), same)


if __name__ == '__main__':
    unittest.main()
