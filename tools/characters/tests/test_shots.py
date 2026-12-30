"""Unit tests of ttt2char.convert.shots (the title's close-up on an added fighter's face) on a made-up man, camera and
moveset; no game files needed.

    python3 -m unittest discover tools/characters/tests
"""
import os
import struct
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import retarget, shots               # noqa: E402
from ttt2char.movesets import TABLE_ORDER, TTT2             # noqa: E402
from ttt2char.ttt2 import animation, bone, motbin, motion   # noqa: E402

FRAMES, CUT = 360, 150
FACE = np.array([0.0, 1622.0, 80.0])                        # the made-up man's, standing at his place
CAMERA_KIND = [11, 7, 15, 21]                               # a camera animation's channels: eye, look, lens, nothing
JOINTS = [('HARA_ROT1', -1, (0, 1150, 0)), ('MUNE1_jnt', 0, (0, 0, 0)), ('MUNE2_jnt', 1, (0, 122, 0)),
          ('KOSHI_jnt', 0, (0, 0, 0)), ('KUBI_jnt', 2, (0, 215, 0)), ('ATAMA_jnt', 4, (0, 75, 0))]
for _s, _x in (('R', -1), ('L', 1)):
    _n = len(JOINTS)
    JOINTS += [('SAKOTSU_%s_jnt' % _s, 2, (94 * _x, 206, 0)), ('KATA_%s_jnt' % _s, _n, (89 * _x, 0, 0)),
               ('UDE_%s_jnt' % _s, _n + 1, (305 * _x, 0, 0)), ('TE_%s_jnt' % _s, _n + 2, (234 * _x, 0, 0))]
for _s, _x in (('R', -1), ('L', 1)):
    _n = len(JOINTS)
    JOINTS += [('MOMO_%s_jnt' % _s, 3, (98 * _x, -160, 0)), ('HIZA_%s_jnt' % _s, _n, (0, -433, 0)),
               ('ASHI_%s_jnt' % _s, _n + 1, (0, -427, 0))]
JOINTS += [('TSUMASAKI_R_jnt', 16, (0, -80, 80)), ('TSUMASAKI_L_jnt', 19, (0, -80, 80))]


def skeleton():
    """The man (as bone.read gives one), his joints' axes the world's."""
    n = len(JOINTS)
    return dict(names=['cha:' + x[0] for x in JOINTS], parent=[x[1] for x in JOINTS], t=[x[2] for x in JOINTS],
                r=[(0.0, 0.0, 0.0)] * n, scale=1.0, opt=[], params=None, s=[(1.0, 1.0, 1.0)] * n)


def standing(frames=200, x=0.0, z=0.0, turn=0.0, hips=1150.0):
    """Raw body values of the man standing at (x, z), his body turned (degrees; each may be an array of a value a frame)."""
    v = np.zeros((frames, 23, 3))
    v[:, 0, 0], v[:, 0, 2], v[:, 1, 1] = x, z, hips
    v[:, retarget.HARA_CH, 1] = np.radians(turn)
    return v


def camera(side='r'):
    """The donor's camera animation: a shot of the team from 6 m, then a close-up from 1.5 m, both at the man's face."""
    v = np.zeros((FRAMES, 4, 3))
    place = [shots.SIDE[side], 0, shots.STANDS]
    v[:CUT, 0] = np.array([0, 1300, 6200])
    v[CUT:, 0] = FACE + place + np.array([0, 0, 1]) * np.linspace(1500, 1200, FRAMES - CUT)[:, None] + [0, -60, 0]
    v[:, 2, 0] = np.radians(33)
    return v


def step(values, side='r'):
    pose = shots.Pose(0, 'ju_s%sm' % side, side, 0, 0)
    return shots.of_pose(pose, (list(retarget.RAW_DESCRIPTORS), values, animation.RAW), skeleton(),
                         (CAMERA_KIND, camera(side), animation.RAW), FACE)


class Shots(unittest.TestCase):
    def seen(self, made, sideways=0.85, up=0.95):
        """His face is in every picture of the close-up, whole, and the wall is behind all of it."""
        q = made.shot.seen(made.body.face[made.cut:FRAMES])
        self.assertLess(np.abs(q[:, 0]).max(), sideways)
        self.assertLess(np.abs(q[:, 1]).max(), up)
        self.assertGreater(q[:, 2].min(), 700)
        for side in 'rl':
            self.assertGreater(shots.spare(made.shot.eye, made.shot.R, made.shot.lens, side).min(), -shots.EDGE)
        return q

    def test_the_man_has_his_face_where_the_camera_was_made_for(self):
        body = shots.Body(skeleton(), standing(3), animation.RAW)
        np.testing.assert_allclose(body.face[0], FACE, atol=1e-6)
        np.testing.assert_allclose(body.look[0], [0, 0, 1], atol=1e-9)
        self.assertAlmostEqual(shots.Body(skeleton(), standing(3, turn=40), animation.RAW).look[0, 0],
                               np.sin(np.radians(40)))

    def test_one_who_stands_in_the_shot_keeps_the_donors(self):
        values, film, made = step(standing())
        self.assertEqual((made.turn, made.shift, made.down), (0.0, (0.0, 0.0), 0.0))
        np.testing.assert_array_equal(film[:CUT], camera()[:CUT])
        self.assertLess(np.abs(film - camera()).max(), 1.0)
        self.assertEqual(len(values), FRAMES + shots.HELD)              # (his last frame is held to the end of the shot)
        np.testing.assert_array_equal(values[200:], np.repeat(values[199:200], len(values) - 200, 0))

    def test_a_back_is_turned_to_the_camera(self):
        _, _, made = step(standing(turn=130.0))
        self.assertLess(np.abs(shots.yaw_of(made.body.look)).max(), shots.SEEN + 1)
        self.seen(made)
        self.assertAlmostEqual(np.ptp(made.body.points[:, shots.HIPS], axis=0).max(), 0, places=6)

    def test_one_who_turns_away_himself_begins_as_he_did(self):
        turn = np.interp(np.arange(260), [60, 120], [0, 150])
        _, _, made = step(standing(260, turn=turn))
        yaw = shots.yaw_of(made.body.look)
        self.assertLess(np.abs(yaw[CUT:]).max(), shots.SEEN + 3)
        self.assertLess(np.abs(yaw[:20]).max(), shots.SEEN + 3)
        self.assertLess(np.abs(np.diff(yaw)).max(), 4)                  # (nothing jumps)

    def test_one_who_passes_the_camera_is_brought_back(self):
        way = np.interp(np.arange(240), [0, 120], [0, 4000])
        _, _, made = step(standing(240, z=way))
        self.assertLess(made.shift[1], -3000)
        self.seen(made)
        self.assertLess(made.body.face[-1, 2], 1200)

    def test_a_run_from_behind_the_wall_is_shorter_not_farther(self):
        way = np.interp(np.arange(240), [0, 130], [-9000, 5000])
        _, _, made = step(standing(240, z=way))
        self.assertAlmostEqual(made.body.points[0, shots.HIPS, 2], -9000, delta=60)
        self.assertLess(abs(made.body.points[-1, shots.HIPS, 2]), 200)
        self.assertGreater(np.diff(made.body.points[:, shots.HIPS, 2]).min(), -1)       # (never backwards)
        self.seen(made)

    def test_a_kneeling_head_is_found_from_over_the_floor(self):
        _, _, made = step(standing(hips=-150.0))                        # (a face 0.32 m over the floor)
        self.assertLess(made.body.face[0, 1], 330)
        self.seen(made)
        self.assertGreater(made.shot.eye[:, 1].min(), shots.LOWEST - 20)

    def test_one_who_moves_is_followed_smoothly(self):
        t = np.arange(FRAMES)
        _, _, made = step(standing(FRAMES, x=300 * np.sin(t / 25)))
        self.seen(made)
        self.assertLess(np.abs(np.diff(made.shot.eye, 2, axis=0)).max(), shots.CALM)

    def test_one_on_a_ledge_stands_on_the_floor(self):
        height = np.interp(np.arange(300), [200, 240], [700, 0])
        _, _, made = step(standing(300, hips=1150 + height))
        self.assertAlmostEqual(made.down, 700, delta=60)
        self.assertLess(np.abs(made.body.face[:, 1] - FACE[1]).max(), 80)

    def test_one_on_a_ledge_far_behind_comes_forward_too(self):
        _, _, made = step(standing(300, x=1900.0, z=-4500.0, hips=2050.0))    # (up there the first shot would lose his head)
        self.assertAlmostEqual(made.down, 900, delta=60)
        self.assertGreater(made.shift[1], 3500)
        self.assertTrue(made.first.holds(made.body.face[:FRAMES])[:CUT].all())
        self.seen(made)

    def test_a_camera_of_one_shot_is_left(self):
        film = camera()
        film[:CUT] = film[CUT]
        pose = shots.Pose(0, 'ju_srm', 'r', 0, 0)
        self.assertIsNone(shots.of_pose(pose, (list(retarget.RAW_DESCRIPTORS), standing(), animation.RAW), skeleton(),
                                        (CAMERA_KIND, film, animation.RAW), FACE))


EMPTY = b'MOTA' + bytes(8) + struct.pack('>I', 0) + bytes(4)


def files(poses, clips):
    """(moveset, motion pack) bytes with a move for each of poses [(name, clip number)], all with camera animation 0."""
    names, moves, rows = b'[X]\0', [], []
    for name, clip in poses:
        move = {f[0]: None if f[3] in TTT2 else bytes(4) if f[2] == '4s' else 0 for f in TTT2['moves'][1]}
        move.update(name=len(names), anim_name=0, anim=shots.OF_PACK | clip, transition=0, extraprops=len(rows))
        names += name.encode() + b'\0'
        moves.append(move)
        rows += [dict(frame=1, id=0x8300, value=3), dict(frame=1, id=shots.CAMERA_PROP, value=shots.OF_PACK),
                 dict(frame=0, id=0, value=0)]
    tables = dict({t: [] for t in TABLE_ORDER}, moves=moves, extra_move_properties=rows)
    header = bytearray(motbin.BASE)
    header[4:8] = b'COM\0'
    moveset = motbin.build(header, names, tables, EMPTY, [0] + [None] * 12)
    body = motion.extend_mota(EMPTY, [retarget.encode(v, animation.RAW) for v in clips])
    film = motion.extend_mota(EMPTY, [animation.encode_raw(CAMERA_KIND, camera())])
    return moveset, motion.build_pack([body, b'', EMPTY, EMPTY, film, EMPTY])


class Step(unittest.TestCase):
    def test_only_his_own_poses_change(self):
        bon = bone.write(skeleton())
        donor = files([('Ju_srm', 0)], [standing(FRAMES)]) + (bon,)
        given = files([('Ju_srm', 1), ('Ju_srm_01', 0), ('Ju_srs', 1), ('Mk_srm', 1), ('Ju_srm_02', 1)],
                      [standing(FRAMES), standing(180, turn=130.0)])
        moveset, pack, made = shots.filmed(*given, bon, donor)
        self.assertEqual(len(moveset), len(given[0]))
        m, old = motbin.read(moveset), motbin.read(given[0])
        clip = [mv['anim'] & shots.NUMBER for mv in m.tables['moves']]
        self.assertEqual(clip, [2, 0, 1, 1, 2])                         # (the donor's own clip and the partner's stay)
        film = [r['value'] & shots.NUMBER for r in m.tables['extra_move_properties'] if r['id'] == shots.CAMERA_PROP]
        self.assertEqual(film, [1, 0, 0, 0, 1])
        self.assertEqual(len(made), 1)
        self.assertEqual([r for r in m.tables['extra_move_properties'] if r['id'] != shots.CAMERA_PROP],
                         [r for r in old.tables['extra_move_properties'] if r['id'] != shots.CAMERA_PROP])
        for item, n in ((shots.BODIES, 2), (shots.CAMERAS, 1)):         # (what was in the pack is there as it was)
            for k in range(n):
                np.testing.assert_array_equal(shots.clip_of(pack, item, k)[1], shots.clip_of(given[1], item, k)[1])
        body = shots.Body(bone.read(bon), shots.clip_of(pack, 0, 2)[1], animation.RAW)
        self.assertLess(np.abs(shots.yaw_of(body.look)).max(), shots.SEEN + 1)

    def test_a_pose_turned_aside_looks_past_the_lens(self):
        """What would stand before his face (Kazumi's skirt, kneeling) is passed by a turn of the whole pose, of that pose alone."""
        bon = bone.write(skeleton())
        donor = files([('Ju_srm', 0)], [standing(FRAMES)]) + (bon,)
        given = files([('Ju_srm', 1), ('Ju_srm_01', 2)], [standing(FRAMES)] * 3)
        for intros, turn, out in ((None, 0.0, 0.0), ({'srm': {'turn': -32.0, 'out': 300.0}}, -32.0, 300.0)):
            moveset, pack, made = shots.filmed(*given, bon, donor, intros=intros)
            self.assertEqual([round(x.shift[0]) for x in made], [out, 0])   # (away from the partner)
            self.assertEqual([(x.name, round(x.turn)) for x in made], [('Ju_srm', turn), ('Ju_srm_01', 0)])
            m = motbin.read(moveset)
            looks = [shots.Body(bone.read(bon), shots.clip_of(pack, 0, mv['anim'] & shots.NUMBER)[1], animation.RAW).look
                     for mv in m.tables['moves']]
            np.testing.assert_allclose(shots.yaw_of(looks[0]), turn, atol=1.0)
            np.testing.assert_allclose(shots.yaw_of(looks[1]), 0.0, atol=1.0)
            self.assertTrue(made[0].shot.holds(made[0].body.face[made[0].cut:made[0].cut + len(made[0].shot.eye)]).all())

    def test_nothing_of_his_own_no_change(self):
        bon = bone.write(skeleton())
        given = files([('Ju_srm', 0)], [standing(FRAMES)])
        self.assertEqual(shots.filmed(*given, bon, given + (bon,)), given + ([],))


if __name__ == '__main__':
    unittest.main()
