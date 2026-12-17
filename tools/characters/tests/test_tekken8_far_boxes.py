"""A Tekken 8 move's far reaching hit box (a chain, a blade of light): convert/summons8.py FAR BOXES. Made-up data."""
import collections
import types
import unittest

from ttt2char.convert import prefabs8, summons8
from ttt2char.tekken8 import motbin


def box(first, last, loc, loc2=0, a=(0, 0, 0), b=(0, 0, 0), radius=0.0):
    return motbin.Hitbox(first, last, loc, loc2, 0, float(radius), 0.0, tuple(map(float, a)), tuple(map(float, b)), 0)


def move(boxes, first, last):
    boxes = tuple(boxes) + (box(0, 0, 0),) * (8 - len(boxes))
    return dict(hitboxes=boxes, first_active=first, last_active=last,
                hitbox=bytes((boxes[0].loc, boxes[0].loc2, boxes[1].loc, boxes[1].loc2)))


class Moves:
    """A moveset of moves, each with its own clip unless `clips` says otherwise."""

    def __init__(self, *moves, clips=None):
        self.tables = {'moves': list(moves)}
        self.clips = clips or list(range(len(moves)))

    def anim_ref(self, i):
        return self.clips[i], 'own'

    def move_name(self, i):
        return None


ARM = [box(20, 22, 13), box(20, 22, 13, 8)]
CHAIN = box(20, 22, 12, 13, a=(1200, 0, 0))
ON = types.SimpleNamespace(TEKKEN8={})           # (every fighter, unless its definition says no)
OFF = types.SimpleNamespace(TEKKEN8={'far_boxes': False})


def prepare(k, d=ON):
    lines = []
    found = summons8.prepare(k, d, log=lines.append, place=lambda x: x)
    return found, lines


class FarBoxes(unittest.TestCase):
    def test_a_chain_hits_along_the_forearm_past_the_fist(self):
        # something of the fighter's must hit from the ground origin for him to have root points at all
        k = Moves(move(ARM + [CHAIN], 20, 22), move([box(5, 6, 125, 125, (0, 900, 700), (0, 900, 300))], 5, 6))
        found, _ = prepare(k)
        codes = k.tables['moves'][0]['hitbox']
        self.assertEqual(codes[:2], bytes((13, 8)))             # the arm, its two points
        self.assertEqual(tuple(codes[2:]), summons8.ROOT_CODES)
        self.assertEqual(found[0], [('joint', 'L_LowerArm', (1200.0, 0.0, 0.0), (0.0, 0.0, 0.0)),
                                    ('joint', 'L_Hand', (0.0, 0.0, 0.0), (0.0, 0.0, 0.0))])
        self.assertEqual(summons8.spot_joints(k, ON), ['L_Hand', 'L_LowerArm'])

    def test_a_thick_chain_reaches_to_its_round_end(self):
        a, _ = summons8.far_ends(box(1, 1, 12, 13, a=(1200, 0, 0), radius=150))
        self.assertAlmostEqual(a[2][0], 1350.0)

    def test_for_a_fighter_without_them_the_move_stays_and_is_counted(self):
        k = Moves(move(ARM + [CHAIN], 20, 22))
        _, lines = prepare(k, OFF)
        self.assertEqual(k.tables['moves'][0]['hitbox'], bytes((13, 0, 13, 8)))
        self.assertTrue(any('left out' in x and x.endswith(': 1') for x in lines), lines)

    def test_of_two_blades_as_long_the_lower(self):
        line = summons8.far_line([box(10, 12, 125, 125, (0, 1300, 2000), (0, 1300, 200)),
                                  box(10, 12, 125, 125, (0, 1000, 2000), (0, 1000, 200))], (10, 12))
        self.assertEqual(line, [(0.0, 1000.0, 2000.0), (0.0, 1000.0, 200.0)])

    def test_a_swinging_blade_frame_by_frame(self):
        hb = [box(10, 12, 13), box(10, 10, 125, 125, (0, 1000, 3000), (0, 2000, 400)),
              box(11, 11, 125, 125, (0, 0, 2000), (0, 1500, 300))]
        tip, _ = summons8.far_line(hb, (10, 12))
        at_rest = ('joint', 'L_Hand', (0.0, 0.0, 0.0), (0.0, 0.0, 0.0))
        self.assertEqual(tip, ('windows', ((0, 9, at_rest), (9, 10, (0.0, 1000.0, 3000.0)),
                                           (10, 12, (0.0, 0.0, 2000.0)), (12, 1 << 20, at_rest))))

    def test_short_offsets_and_moves_already_hitting_ahead_stay(self):
        near = box(20, 22, 12, 13, a=(120, 0, 0))
        ahead = [box(5, 6, 125, 125, (0, 900, 700), (0, 900, 300)), box(0, 0, 0),
                 box(5, 6, 125, 125, (0, 900, 2000), (0, 900, 300))]
        k = Moves(move(ARM + [near], 20, 22), move(ahead, 5, 6))
        prepare(k)
        self.assertFalse(any(m.get('far') for m in k.tables['moves']))

    def test_a_move_whose_points_the_definition_chose_keeps_them(self):
        chosen = [13, 0, ('joint', 'L_Hand', (900.0, 0.0, 0.0), (0.0, 0.0, 0.0)), 13]
        mv = dict(move(ARM + [CHAIN], 20, 22), spots=list(chosen))
        plain = dict(move(ARM + [CHAIN], 20, 22), spots=[13, 0, 13, 8])         # (two body lines: no choice of reach)
        stats = collections.Counter()
        summons8.far_boxes(Moves(mv, plain), ON, lambda x: x, stats)
        self.assertEqual(mv['spots'], chosen)
        self.assertNotIn('far', mv)
        self.assertTrue(plain['far'])

    def test_a_ball_off_a_limb_is_hit_along_the_line_across_it(self):
        a, b = summons8.far_ends(box(1, 1, 16, a=(1000, 0, 0), radius=200))
        self.assertEqual((a[1], a[2], b[1], b[2]), ('R_Foot', (1200.0, 0.0, 0.0), 'R_Foot', (800.0, 0.0, 0.0)))

    def test_a_weapons_end_stays_on_the_weapon(self):
        sword = dict(bone='sword', pair=0, summon=1, points={121: ({'offset': (0, 1000, 0)}, 0)})
        d = types.SimpleNamespace(TEKKEN8={}, WEAPONS=[sword], HIT_JOINTS={121: ('R_Have', 9)})
        blade = box(1, 1, 121, 15, a=(0, 1000, 0), b=(0, -400, 150))
        a, b = summons8.far_ends(blade, d)
        self.assertEqual((a, b[1], b[2]), (121, 'R_LowerLeg', (0.0, -400.0, 150.0)))     # (its own point's code)
        longer = summons8.far_ends(box(1, 1, 121, 125, a=(0, 1300, 0), b=(0, 500, 900)), d)
        self.assertEqual((longer[0][1], longer[0][2], longer[1]), ('R_Have', (0.0, 1300.0, 0.0), (0.0, 500.0, 900.0)))
        self.assertEqual(summons8.far_ends(box(1, 1, 121, 125, a=(0, 0, 50), b=(0, 500, 900)), d)[0], 9)
        self.assertEqual(summons8.far_ends(box(1, 1, 126, 125, b=(0, 500, 900)))[0], 126)        # (no joint known)
        k = Moves(move([box(20, 22, 121, 0, a=(0, 1000, 0)), box(20, 22, 13), box(20, 20, 121, 15, (0, 1000, 0), (0, -400, 150))],
                       20, 22))
        prepare(k, d)
        self.assertEqual(bytes(k.tables['moves'][0]['hitbox']), bytes([121, 0, 121, 0xFA]))

    def test_points_chosen_for_a_move_on_another_ones_frame_take_the_nearest_two(self):
        far = ('windows', ((0, 9, ('joint', 'R_Foot', (0.0, 0.0, 0.0), (0.0, 0.0, 0.0))),
                           (9, 1 << 20, ('joint', 'R_LowerLeg', (0.0, 500.0, 200.0), (0.0, 0.0, 0.0)))))
        foot = ('joint', 'R_Foot', (0.0, 0.0, 0.0), (0.0, 0.0, 0.0))
        own = ('joint', 'R_Foot', (75.0, -150.0, 0.0), (0.0, 0.0, 0.0))
        shin = ('joint', 'R_LowerLeg', (0.0, 480.0, 200.0), (0.0, 0.0, 0.0))
        self.assertEqual(prefabs8._spot_codes([None, None, own, shin], [foot, far], (0xFA, 0xFB), 9), [None, None, 0xFA, 0xFB])
        # (both nearest to one point: the line keeps two ends)
        self.assertEqual(prefabs8._spot_codes([(0.0, 600.0, 550.0), (0.0, 600.0, 500.0)],
                                              [(0.0, 850.0, 550.0), (0.0, 850.0, 300.0)], (0xFA, 0xFB), 0), [0xFA, 0xFB])

    def test_on_one_frame_of_a_clip_the_move_that_had_its_points_keeps_them(self):
        far = move([box(13, 13, 9, 8), box(13, 13, 13), box(13, 13, 125, 125, (0, 950, 800), (0, 950, 200))], 13, 13)
        own = move([box(13, 13, 125, 125, (0, 1150, 700), (0, 1150, 300)), box(13, 13, 13)], 13, 13)
        k = Moves(far, own, clips=[7, 7])
        found, _ = prepare(k, types.SimpleNamespace(TEKKEN8={}))
        self.assertIn((0.0, 1150.0, 700.0), [s for _, _, s in found[7][0][1]])
        self.assertEqual(bytes(far['hitbox'])[:2], bytes([9, 8]))
        self.assertEqual(sorted(bytes(far['hitbox'])[2:]), [0xFC, 0xFD])      # (four slots without a weapon: its own too)

    def test_the_slot_a_move_leaves_free_is_its_frames_other_moves(self):
        near, mid, tip = (0.0, 900.0, 0.0), (0.0, 900.0, 800.0), (0.0, 900.0, 1000.0)
        self.assertEqual(prefabs8._with_room([tip], [mid, near], 0, 2), [tip, near])
        self.assertEqual(prefabs8._with_room([tip, tip], [tip], 0, 2), [tip])
        self.assertEqual(prefabs8._with_room([tip, mid], [near], 0, 2), [tip, mid])
        self.assertEqual(prefabs8._with_room([tip], [mid, near], 0, 4), [tip, near, mid])
        self.assertEqual(prefabs8._spot_codes([None, None, mid, near], [tip, near], (0xFA, 0xFB), 0), [None, None, 0xFA, 0xFB])

    def test_without_summons_a_shared_clip_is_cut_by_frames_for_a_far_move_only(self):
        late = [box(30, 30, 13), box(30, 30, 13, 8), box(30, 30, 125, 125, (0, 500, 900), (0, 500, 300))]
        early = [box(9, 9, 13), box(9, 9, 13, 8), box(9, 9, 125, 125, (0, 1200, 2000), (0, 1200, 500))]
        k = Moves(move(early, 9, 9), move(late, 30, 30), clips=[7, 7])
        found, _ = prepare(k)
        self.assertEqual(found[7][0][0], 'windows')
        self.assertEqual({bytes(m['hitbox']) for m in k.tables['moves']}, {bytes([13, 8, 0xFA, 0xFB])})
        ahead = [move([box(f, f, 125, 125, (0, y, 900), (0, y, 300)), box(f, f, 13)], f, f) for f, y in ((5, 700), (8, 900))]
        found, _ = prepare(Moves(*ahead, clips=[7, 7]))
        self.assertNotEqual(found[7][0][0], 'windows')                          # (as these moves always were)

    def test_a_clip_two_moves_play_takes_each_ones_points_in_its_frames(self):
        swing = move([box(10, 11, 13), box(10, 11, 13, 8), box(10, 10, 125, 125, (0, 1000, 3000), (0, 1000, 400))], 10, 11)
        late = move([box(30, 30, 9), box(30, 30, 9, 12), box(30, 30, 125, 125, (0, 500, 900), (0, 500, 300))], 30, 30)
        k = Moves(swing, late, clips=[7, 7])
        found = summons8.RootPoints()
        stats = collections.Counter()
        summons8.far_boxes(k, ON, lambda x: x, stats)
        found = summons8.roots(k)
        prefabs8.root_windows(k, found, stats)
        kind, rows = found[7][0]
        self.assertEqual(kind, 'windows')
        self.assertTrue(all(not isinstance(s[0], str) or s[0] == 'joint' for _, _, s in rows), rows)   # (no nesting)
        self.assertIn((9, 11, (0.0, 1000.0, 3000.0)), rows)
        self.assertEqual(rows[-1][2], (0.0, 500.0, 900.0))
        self.assertEqual([a for a, _, _ in rows[1:]], [b for _, b, _ in rows[:-1]])                    # (no gap)


class ThickBoxes(unittest.TestCase):
    THICK = box(20, 22, 12, 13, a=(1200, 0, 0), radius=150)

    def test_a_thick_chain_hits_along_its_lower_and_upper_edge(self):
        # (a line through the middle alone passed over an opponent doubled over, within the chain's thickness)
        k = Moves(move(ARM + [self.THICK], 20, 22))
        found, lines = prepare(k)
        self.assertEqual(tuple(k.tables['moves'][0]['hitbox']), (0xFA, 0xFB, 0xFC, 0xFD))
        self.assertEqual(found[0], [('joint', 'L_LowerArm', (0.0, 0.0, 0.0), (0.0, -150.0, 0.0)),
                                    ('joint', 'L_LowerArm', (1350.0, 0.0, 0.0), (0.0, -150.0, 0.0)),
                                    ('joint', 'L_LowerArm', (0.0, 0.0, 0.0), (0.0, 150.0, 0.0)),
                                    ('joint', 'L_LowerArm', (1350.0, 0.0, 0.0), (0.0, 150.0, 0.0))])
        self.assertTrue(any('both edges' in x for x in lines), lines)

    def test_the_lower_edge_can_hang_lower(self):
        k = Moves(move(ARM + [self.THICK], 20, 22))
        key = 'key:%08x' % k.tables['moves'][0].setdefault('name_key', 0x1234)
        low = types.SimpleNamespace(TEKKEN8={'far_boxes': True, 'far_lower': {key: 100.0}})
        found, _ = prepare(k, low)
        self.assertEqual([p[3][1] for p in found[0]], [-250.0, -250.0, 150.0, 150.0])
        with self.assertRaises(ValueError):
            prepare(Moves(move(ARM + [self.THICK], 20, 22)),
                    types.SimpleNamespace(TEKKEN8={'far_boxes': True, 'far_lower': {'key:0000beef': 100.0}}))

    def test_a_thick_line_ahead_of_him_too(self):
        k = Moves(move([box(5, 5, 125, 125, (0, 1300, 1100), (0, 1300, 300), 300)], 5, 5))
        found, _ = prepare(k)
        self.assertEqual(found[0], [(0.0, 1000.0, 0.0), (0.0, 1000.0, 1400.0), (0.0, 1600.0, 0.0), (0.0, 1600.0, 1400.0)])

    def test_thin_boxes_balls_and_parts_of_the_window_do_not(self):
        self.assertIsNone(summons8.thick_lines(CHAIN))
        self.assertIsNone(summons8.thick_lines(box(1, 1, 125, 0, (0, 700, 600), radius=500)))
        self.assertIsNone(summons8.thick_lines(box(1, 1, 125, 125, (0, 3200, 600), (0, 3200, 400), 300)))
        k = Moves(move(ARM + [box(21, 21, 12, 13, a=(1200, 0, 0), radius=150)], 20, 22))
        prepare(k)
        self.assertEqual(tuple(k.tables['moves'][0]['hitbox'][:2]), (13, 8))

    def test_four_root_points_only_where_the_weapons_leave_their_places(self):
        sword = dict(bone='sword', pair=0, summon=1, points={70: ('tip', 0), 71: ('hilt', 1)})
        armed = types.SimpleNamespace(TEKKEN8={}, WEAPONS=[sword])
        self.assertEqual([s for _, s in summons8.root_codes(ON)], [2, 3, 0, 1])
        self.assertEqual([s for _, s in summons8.root_codes(OFF)], [2, 3])
        self.assertEqual([s for _, s in summons8.root_codes(armed)], [2, 3])
        k = Moves(move(ARM + [self.THICK], 20, 22))
        prepare(k)
        self.assertEqual([w['points'] for w in summons8.weapons(ON, k)],
                         [{0xFA: ('origin', 2)}, {0xFB: ('origin', 3)}, {0xFC: ('origin', 0)}, {0xFD: ('origin', 1)}])
        self.assertEqual(len(summons8.ROOT_BIND), 4)


if __name__ == '__main__':
    unittest.main()
