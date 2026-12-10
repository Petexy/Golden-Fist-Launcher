"""Which of a move's two lines gives way to its far box's (convert/farlines.py). Made-up data."""
import collections
import types
import unittest

import numpy as np

from test_tekken8_far_boxes import Moves, box, move
from ttt2char.convert import farlines, summons8

HIPS = {1: np.array([0.0, 900.0, 0.0])}


def line(a, b):
    return {1: (np.asarray(a, np.float64), np.asarray(b, np.float64))}


class Choose(unittest.TestCase):
    arm = line((0, 1200, 600), (0, 1200, 1000))                 # elbow .. fist
    tip = line((-300, 1200, 800), (0, 1200, 1100))              # the fist's point, the way it went

    def choose(self, old, far):
        return farlines.choose(old, far, HIPS)

    def test_the_line_whose_point_is_further_out_stays(self):
        under = line((0, 800, 600), (0, 800, 1000))           # a zone under the fist
        choice = self.choose((self.arm, self.tip), under)
        self.assertEqual((choice.keep, choice.short), (1, 0.0))
        self.assertEqual(self.choose((self.tip, self.arm), under).keep, 0)

    def test_a_chain_along_the_limb_leaves_the_fists_way(self):
        fist = line((-400, 1200, 900), (0, 1200, 1000))
        choice = self.choose((self.arm, fist), line((0, 1200, 600), (0, 1200, 2000)))
        self.assertEqual(choice.keep, 1)                        # (the chain covers the arm)
        self.assertAlmostEqual(choice.further, 1000.0)

    def test_a_far_box_on_the_lines_there_changes_nothing(self):
        self.assertIsNone(self.choose((self.arm, self.tip), line((0, 1200, 600), (0, 1200, 1000))).keep)

    def test_a_zone_worth_less_than_the_line_it_replaces_stays_out(self):
        left, right = line((-400, 1200, 500), (-400, 1200, 900)), line((400, 1200, 500), (400, 1200, 900))
        zone = line((0, 1000, 700), (0, 1000, 800))
        self.assertIsNone(self.choose((left, right), zone).keep)
        # .. one that reaches further goes in all the same
        self.assertIsNotNone(self.choose((left, right), line((0, 1000, 700), (0, 1000, 1300))).keep)

    def test_what_lies_within_his_own_room_does_not_count(self):
        hip = line((0, 900, 50), (0, 1000, 900))                # from his hip to the foot
        sweep = line((-250, 1000, 850), (0, 1000, 900))
        choice = self.choose((hip, sweep), line((0, 800, 450), (0, 800, 900)))
        self.assertLess(choice.bare, 250.0)
        self.assertEqual(farlines._away(np.array([[0.0, 900.0, 100.0]]), [(np.zeros(3), np.zeros(3))], HIPS[1]), 0.0)


class Fake:
    """Poses whose answer is given: what far_boxes does with it."""

    def __init__(self, choice):
        self.choice, self.asked = choice, []

    def choose(self, key, old, far, window, active, skip=0):
        self.asked.append((key, old, far, window, active, skip))
        return self.choice


class FarBoxes(unittest.TestCase):
    def boxes(self, choice, d=types.SimpleNamespace(TEKKEN8={}), arm=(box(20, 22, 13), box(20, 22, 39, 12))):
        k = Moves(move(list(arm) + [box(21, 22, 125, 125, (0, 900, 700), (0, 900, 300))], 20, 22))
        poses, stats = Fake(choice), collections.Counter()
        summons8.far_boxes(k, d, lambda x: x, stats, poses=poses)
        return k.tables['moves'][0], poses, stats

    def choice(self, keep, short=0.0):
        return farlines.Choice(keep, 0.0, 300.0, short, 0.0)

    def test_the_line_chosen_stays_with_its_point_before(self):
        mv, poses, _ = self.boxes(self.choice(0))
        self.assertEqual(bytes(mv['hitbox']), bytes((13, 0, summons8.ROOT_CODE, summons8.ROOT_CODE)))
        self.assertEqual(mv['spots'][:2], [13, 0])
        self.assertEqual(bytes(self.boxes(self.choice(1))[0]['hitbox'])[:2], bytes((39, 12)))
        key, old, far, window, active, skip = poses.asked[0]
        self.assertEqual((old, window, active), ([(13, 0), (39, 12)], (20, 22), [21, 22]))      # (the box's own frames)

    def test_a_move_keeps_both_lines_when_the_far_one_is_not_worth_one(self):
        mv, _, stats = self.boxes(self.choice(None))
        self.assertEqual(bytes(mv['hitbox']), bytes((13, 0, 39, 12)))
        self.assertNotIn('far', mv)
        self.assertEqual(stats['moves whose far box adds nothing to their two lines'], 1)

    def test_a_point_not_known_keeps_the_limbs_line(self):
        mv, _, stats = self.boxes(None)
        self.assertEqual(bytes(mv['hitbox'])[:2], bytes((39, 12)))
        self.assertEqual(sum(n for s, n in stats.items() if 'not known' in s), 1)

    def test_a_move_coming_out_shorter_is_counted(self):
        _, _, stats = self.boxes(self.choice(0, short=80.0))
        self.assertEqual(stats['moves reaching less far for their far box'], 1)

    def test_a_weapons_code_is_its_joints_point(self):
        d = types.SimpleNamespace(TEKKEN8={}, HIT_JOINTS={121: ('R_Have', None)})
        _, poses, _ = self.boxes(self.choice(0), d, (box(20, 22, 121, 0, a=(0, 1000, 0)), box(20, 22, 9, 8)))
        self.assertEqual(poses.asked[0][1][0], (('joint', 'R_Have', (0.0, 1000.0, 0.0), (0.0, 0.0, 0.0)), 0))


class Posed(unittest.TestCase):
    """Poses.at / lines on a made-up pose: a fist 300 mm past the forearm's joint, the body turned half round."""

    def setUp(self):
        self.poses = farlines.Poses(None, types.SimpleNamespace(
            sub=types.SimpleNamespace(index={'L_LowerArm': 0, 'L_Hand': 1, 'Hip': 2}),
            cal=types.SimpleNamespace(C=np.eye(3))))
        F = 4
        Wp = np.zeros((F, 3, 3))
        Wp[:, 0] = (0, 1200, 300)
        Wp[:, 1] = [(0, 1200, 600 + 100 * f) for f in range(F)]
        turn = np.repeat(np.diag([-1.0, 1.0, -1.0])[None], F, 0)
        self.poses.poses[7] = (np.repeat(np.eye(3)[None, None], F, 0).repeat(3, 1), Wp, np.zeros((F, 3)), turn)

    def test_points(self):
        self.assertEqual(self.poses.at(7, 13, 0).tolist(), [0.0, 1200.0, 682.0])            # (the fist, past the wrist)
        self.assertEqual(self.poses.at(7, 39, 1).tolist(), [0.0, 1200.0, 882.0])
        self.assertEqual(self.poses.at(7, ('joint', 'L_Hand', (0.0, 0.0, 50.0), (0.0, 9.0, 0.0)), 0).tolist(),
                         [0.0, 1209.0, 650.0])
        self.assertEqual(self.poses.at(7, (10.0, 900.0, 700.0), 0).tolist(), [-10.0, 900.0, -700.0])    # (turned)
        windows = ('windows', ((0, 2, (0.0, 1.0, 0.0)), (2, 1 << 20, (0.0, 2.0, 0.0))))
        self.assertEqual([self.poses.at(7, windows, n).tolist()[1] for n in (1, 2, 3)], [1.0, 2.0, 2.0])
        self.assertIsNone(self.poses.at(7, 70, 0))
        self.assertIsNone(self.poses.at(7, ('joint', 'R_Have', (0.0, 0.0, 0.0), (0.0, 0.0, 0.0)), 0))

    def test_a_point_alone_is_the_way_it_went(self):
        lines = self.poses.lines(7, (13, 0), 2, 3)
        self.assertEqual([[p[2] for p in lines[f]] for f in (2, 3)], [[682.0, 782.0], [782.0, 882.0]])
        self.assertEqual([p[2] for p in self.poses.lines(7, (13, 0), 2, 2, skip=1)[2]], [782.0, 882.0])
        self.assertIsNone(self.poses.lines(7, (13, 70), 2, 3))


if __name__ == '__main__':
    unittest.main()
