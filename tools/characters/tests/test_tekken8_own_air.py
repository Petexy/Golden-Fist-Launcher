"""Angel Jin's gameplay rules on made-up tables: a throw whose victim deals points itself at the frame its attacker
deals the rest of its amount (VICTIM_POINTS8: dealt once), the opt-in MOVESET['own_air_reactions8'] (a fighter's air
reactions keep Tekken 8's own moves: Converter.target, and its air slams their own spike: conv_hitconds), and the
merge's teleport rows (an 'extend' from the fighter's copy of a base move: its button rows go first), a throw
victim's points by the definition (MOVESET['throw_points8']) and the runtime's warp on a teleport's hides
(MOVESET['teleport_warp8']; a vanish too early for a fade moves after one).

    python3 -m unittest tests.test_tekken8_own_air
"""
import collections
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from test_tekken8_convert import converter as converter8  # noqa: E402
from test_tekken8_flags import Flags8  # noqa: E402
from test_tekken8_reaction_stun import converter as reaction_converter, refused  # noqa: E402
import test_tagsystem  # noqa: E402
from ttt2char.convert import moveset, tagsystem  # noqa: E402
from ttt2char.movesets import REACTION_MOVE_FIELDS  # noqa: E402

AMOUNT, DEAL, VICTIM_POINTS = 0x828b, 0x828c, 0x8087
LIGHT = moveset.EFFECT8_SPAWN                       # (a made-up effect id 64 spawned at a vanish)


class VictimPoints(unittest.TestCase):
    """An attack throw (move 2: amount 30, 0 % at frame 20 = what is left) whose victim (move 3) deals 30 itself at
    frame 20: the throw deals 30 once, not 60."""

    def setUp(self):
        self.k = Flags8(refs=[(0, 'own')])
        self.c = converter8(self.k, req={0: 0})
        self.always = self.k.req((0, 0))
        self.xp = self.k.props((0x8001, AMOUNT, 30, self.always), (20, DEAL, 0, self.always))
        self.k.tables['moves'] = [dict(hit_condition=None, extraprops=None)] * 2 + [
            dict(hit_condition=0, extraprops=self.xp), dict(hit_condition=None, extraprops=None)]
        self.k.tables['hit_conditions'] = [dict(req=self.k.req(), damage=10, reactions=0)]
        self.k.tables['reactions'] = [dict({f: None for f in REACTION_MOVE_FIELDS}, standing=3)]

    def victim(self, *rows):
        self.k.tables['moves'][3]['extraprops'] = self.k.props(*[r + (self.always,) for r in rows]) if rows else None

    def deals(self):
        rows = tagsystem.props(self.c.T, self.c.conv_xps(self.xp, 2))
        return [(r['frame'], r['value']) for r in rows if r['id'] == 0x8058]

    def test_without_the_victims_points_the_rest_is_dealt(self):
        self.victim()
        self.assertEqual(self.deals(), [(20, 30)])

    def test_the_victims_points_at_the_frame_count_as_dealt(self):
        self.victim((20, VICTIM_POINTS, 30))
        self.assertEqual(self.deals(), [])
        self.assertEqual(self.c.stats['throw damage: the victim\'s own points at the frame counted as dealt'], 1)

    def test_part_of_the_rest(self):
        self.victim((20, VICTIM_POINTS, 12))
        self.assertEqual(self.deals(), [(20, 18)])

    def test_points_at_another_frame_change_nothing(self):
        self.victim((40, VICTIM_POINTS, 30))
        self.assertEqual(self.deals(), [(20, 30)])

    def test_a_percentage_is_unchanged(self):
        self.xp = self.k.props((0x8001, AMOUNT, 30, self.always), (20, DEAL, 50, self.always))
        self.k.tables['moves'][2]['extraprops'] = self.xp
        self.victim((20, VICTIM_POINTS, 30))
        self.assertEqual(self.deals(), [(20, 15)])

    def test_tekken7_has_no_such_property(self):
        self.assertIsNone(moveset.VICTIM_POINTS8['t7'])


class ThrowPoints(VictimPoints):
    """MOVESET['throw_points8'] (opt-in): the victim's own points (move 3: 30 at frame 20) become the definition's, and
    its attacker's rest is still counted with Tekken 8's points (nothing dealt twice)."""

    def setUp(self):
        super().setUp()
        self.c.prop_map = type(self.c.prop_map)({VICTIM_POINTS: 0x8059})   # (the id maps' pair)

    def victim_points(self):
        rows = tagsystem.props(self.c.T, self.c.conv_xps(self.k.tables['moves'][3]['extraprops'], 3)) or []
        return [(r['frame'], r['value']) for r in rows if r['id'] == 0x8059]

    def test_the_definitions_points(self):
        self.victim((20, VICTIM_POINTS, 30))
        self.assertEqual(self.victim_points(), [(20, 30)])
        self.c.points8 = {self.c.name(3): 14}
        self.assertEqual(self.victim_points(), [(20, 14)])
        self.assertEqual(self.deals(), [])                      # (the attacker's rest: Tekken 8's 30 counted)
        self.assertGreaterEqual(self.c.stats['throw points: the definition\'s (throw_points8)'], 1)

    def test_other_moves_keep_their_points(self):
        self.victim((20, VICTIM_POINTS, 30))
        before = self.victim_points()
        self.c.points8 = {self.c.name(2): 14}                   # (not the victim)
        self.assertEqual(self.victim_points(), before)

    def test_off_by_default(self):
        self.assertEqual(moveset.Converter.points8, {})


class TeleportWarp(unittest.TestCase):
    """MOVESET['teleport_warp8'] (opt-in): a teleport's hides (TELEPORT8 on the move) get the runtime's warp
    (TT_WARP): out over the fade before a hide, in from a show, each with the flash."""

    def setUp(self):
        self.k = Flags8(refs=[(0, 'own')])
        self.c = converter8(self.k, req={0: 0})
        self.always = self.k.req((0, 0))
        self.k.tables['moves'] = [dict(hit_condition=None, extraprops=None)] * 2

    def warps(self, *rows, on=True):
        self.c.teleport_warp8 = {'out': (10, 10), 'in': (10, 12)} if on else None
        xp = self.k.props(*[r + (self.always,) for r in rows])
        out = tagsystem.props(self.c.T, self.c.conv_xps(xp, 1)) or []
        return [(r['frame'], r['value']) for r in out if r['id'] == moveset.TT_WARP]

    def test_vanish_fades_out_before_the_hide(self):
        self.assertEqual(self.warps((0x8001, moveset.TELEPORT8, 1), (20, moveset.HIDE8, 1)),
                         [(10, 1 << 24 | 1 << 16 | 10 << 8 | 10)])

    def test_show_fades_in_from_its_frame(self):
        self.assertEqual(self.warps((0x8001, moveset.TELEPORT8, 1), (0x8001, moveset.HIDE8, 1), (10, moveset.HIDE8, 0)),
                         [(10, 1 << 16 | 10 << 8 | 10)])        # (never a flash past the fade: the runtime's arrival with a hit)

    def test_a_hide_too_early_for_a_fade_comes_after_one(self):
        # hide at 2, show at 20: the hide moves to 1 + 9 (half the frames to the show), the fade out from frame 1
        self.assertEqual(self.warps((0x8001, moveset.TELEPORT8, 1), (2, LIGHT, 64), (2, moveset.HIDE8, 1),
                                    (20, moveset.HIDE8, 0)),
                         [(1, 1 << 24 | 1 << 16 | 9 << 8 | 10), (20, 1 << 16 | 10 << 8 | 10)])
        self.assertEqual(self.c.stats['Tekken 8 teleport hides moved after a fade out (TELEPORT8)'], 1)

    def test_a_hide_at_the_start_comes_after_a_fade(self):
        self.assertEqual(self.warps((0x8001, moveset.TELEPORT8, 1), (0x8001, LIGHT, 64), (0x8001, moveset.HIDE8, 1),
                                    (18, moveset.HIDE8, 0)),
                         [(1, 1 << 24 | 1 << 16 | 8 << 8 | 10), (18, 1 << 16 | 10 << 8 | 10)])

    def test_the_hide_row_moves_with_its_fade(self):
        self.c.teleport_warp8 = {'out': (10, 10), 'in': (10, 12)}
        t7 = [(0x8001, moveset.TELEPORT8, 1, None), (0x8001, LIGHT, 64, None), (0x8001, moveset.HIDE8, 1, None),
              (18, moveset.HIDE8, 0, None)]
        self.assertEqual(self.c.teleport_hide_frame(0x8001, 1, t7), 9)
        self.assertEqual(self.c.teleport_hide_frame(18, 0, t7), 18)          # (a show keeps its frame)
        self.assertEqual(self.c.teleport_hide_frame(20, 1, t7), 20)          # (room for a fade: its own frame)
        # a hide at the start with no light there: still hidden from the move before (the appear), not moved
        self.assertEqual(self.c.teleport_hide_frame(0x8001, 1, [r for r in t7 if r[1] != LIGHT]), 0x8001)

    def test_no_room_for_a_fade_before_the_show(self):
        self.assertEqual(self.warps((0x8001, moveset.TELEPORT8, 1), (2, LIGHT, 64), (2, moveset.HIDE8, 1),
                                    (8, moveset.HIDE8, 0)),
                         [(8, 1 << 16 | 10 << 8 | 10)])

    def test_a_shorter_fade_where_the_move_is_short(self):
        self.assertEqual(self.warps((0x8001, moveset.TELEPORT8, 1), (7, moveset.HIDE8, 1)),
                         [(1, 1 << 24 | 1 << 16 | 6 << 8 | 10)])

    def test_hides_of_other_moves_and_off(self):
        self.assertEqual(self.warps((20, moveset.HIDE8, 1), (40, moveset.HIDE8, 0)), [])
        self.assertEqual(self.warps((0x8001, moveset.TELEPORT8, 1), (20, moveset.HIDE8, 1), on=False), [])
        self.assertIsNone(moveset.Converter.teleport_warp8)


class OwnAirReactions(unittest.TestCase):
    """test_tekken8_reaction_stun's moveset: move 3 'dw_launch50' leaves the ground (the remap: TTT2's launch 2),
    0 / 1 guards on the ground."""

    def converter(self, on=True, standing=()):
        c = reaction_converter()
        c.own_air8 = on
        c._standing8 = frozenset(standing)
        return c

    def test_an_air_reaction_keeps_tekken8s_own(self):
        c = self.converter()
        self.assertEqual(c.target(3, reaction=True), 0)         # the first new move: Tekken 8's own
        self.assertEqual(c.queue, [3])
        self.assertEqual(refused(c), 1)

    def test_off_keeps_the_remap(self):
        c = self.converter(on=False)
        self.assertEqual(c.target(3, reaction=True), 2)
        self.assertEqual((c.queue, refused(c)), ([], 0))

    def test_a_standing_only_reaction_keeps_the_remap(self):
        c = self.converter(standing=(3,))
        c.other_float8 = lambda mid, j: False                   # (FLOAT8's own rules: not this one's)
        c.guard_copy8 = lambda mid, j: j
        self.assertEqual(c.target(3, reaction=True), 2)

    def test_ground_reactions_and_other_targets_unchanged(self):
        c = self.converter()
        self.assertEqual(c.target(1, reaction=True), 1)         # a guard of the same length: the remap
        self.assertEqual(c.target(3), 2)                        # not a reaction slot's move
        self.assertEqual(c.queue, [])

    def test_own_moves_are_not_converted_as_reactions(self):
        c = self.converter()
        c.cls[3] = 'K'                                          # (target() would not convert it)
        self.assertEqual(c.target(3, reaction=True), 2)


class OwnAirSlams(test_tagsystem.Slams):
    """conv_hitconds with own_air_reactions8: a slam told by its reaction (it lands at once) keeps its own entry."""

    def test_slam_told_by_its_reaction(self):
        self.c.own_air8 = True
        own_spike = self.T.reaction(15)

        def move(name, a, b, fall, trans):
            self.t7.tables['moves'].append(dict(name=len(self.t7.namebuf), airborne_start=a, airborne_end=b,
                                                ground_fall=fall, transition=trans))
            self.t7.namebuf += name.encode() + b'\0'
            return len(self.t7.tables['moves']) - 1
        self.t7.tables.update(moves=[], reactions=[])
        self.t7.namebuf, self.t7.aliases = b'', [0] * 56
        self.t7.aliases[0x0a] = move('dwKAM_00D', 0, 0, 0, 0x8001)
        spike = move('#43', 1, 1, 1, 0x800a)
        self.t7.tables['reactions'] += [dict(default=spike)]
        self.c.conv_reaction = lambda rx: own_spike if rx == 0 else rx
        i = self.t7_hits(([614], 0), ([], self.ground))
        self.assertEqual(self.converted(i), [(self.r466, own_spike), (self.r_none, self.ground)])
        self.assertEqual(self.c.stats['air slams -> the air hit after a bound'], 0)

    def test_the_bound_reaction_still_gives_way(self):
        """A slam the map makes the donor's bound reaction is still no bound (bounds: the definition's list)."""
        self.c.own_air8 = True
        i = self.t7_hits(([614], self.slam), ([], self.ground))
        self.assertEqual(self.converted(i), [(self.r466, self.after), (self.r_none, self.ground)])


class TeleportDefinition(unittest.TestCase):
    """Angel Jin's definition: his teleport is entered from each of the run's four moves (by key) and listed."""

    def test_run_rows(self):
        from ttt2char.characters import angel_jin
        rules = {r['into']: (r['input'], r['to']) for r in angel_jin.TEKKEN8_BASE['rows']
                 if r.get('into') and r['input'] == 'b+3+4'}
        for run in ('key:d8ba327e', 'key:55d466c8', 'key:b4050732', 'key:2b658105'):
            self.assertEqual(rules[run], ('b+3+4', angel_jin.TELEPORT_BACK))
        self.assertEqual([e[:2] for e in angel_jin.COMMANDS if isinstance(e, tuple) and e[1].startswith('Teleport')],
                         [(angel_jin.TELEPORT, 'Teleport'), (angel_jin.TELEPORT_BACK, 'Teleport Back')])
        self.assertLessEqual(angel_jin.MOVESET['teleport_warp8']['in'][1], angel_jin.MOVESET['teleport_warp8']['in'][0])
        self.assertTrue(angel_jin.MOVESET['own_air_reactions8'])
        self.assertEqual(set(angel_jin.MOVESET['teleport_warp8']), {'out', 'in'})
        self.assertEqual(list(angel_jin.MOVESET['throw_points8'].values()), [14])

    def test_every_way_hands_press_it(self):
        """f+3+4 and b+3+4 from the stance, and each single-button move they open with when one button, or the stick,
        is early or late: the other button takes it to the teleport of that side, f forward and b back (else f+3, b+3
        or Fly came out of it)."""
        from ttt2char.characters import angel_jin
        on, back = angel_jin.TELEPORT, angel_jin.TELEPORT_BACK
        rows = [r for r in angel_jin.TEKKEN8_BASE['rows'] if r['to'] in (on, back)]
        self.assertEqual({(r['input'], r['to']) for r in rows if 'like' in r and r.get('retarget')},
                         {('f+3+4', on), ('b+3+4', back)})
        late = {(r['into'], r['input']): (r['window'], r['to']) for r in rows if 'into' in r}
        for move, other, to in (('key:02b46317', '4', on), ('key:2bc95cc4', '3', on),              # f+3, f+4
                                ('key:ea89de0e', '4', back), ('key:cc3e467d', '3', back),          # b+3, b+4 (two moves)
                                ('key:e5954bb6', '3', back), ('key:1e1566f7', '3', on),            # f,F+4
                                ('key:ffa73b09', 'hold f', on), ('key:ffa73b09', 'hold b', back)):  # Fly
            (first, last, _), target = late[(move, other)]
            self.assertEqual((first, target), (1, to))
            self.assertTrue(3 <= last < 20, (move, other))        # (f+3's own 4 is taken from frame 20)
        for stick_let_go, to in (('key:4d42ebe7', on), ('key:e7d7939e', back)):
            self.assertEqual(late[(stick_let_go, 'n+3+4')][1], to)

    def test_teleports_are_no_kick(self):
        """Each has a clip of its own (a dash's: not Mourning Crow's, f+3), and they go opposite ways."""
        from ttt2char.characters import angel_jin
        clips = angel_jin.MOVESET['teleport_clips']
        self.assertEqual(set(clips), {angel_jin.TELEPORT, angel_jin.TELEPORT_BACK})
        self.assertEqual(angel_jin.TEKKEN8_BASE['copies'], {angel_jin.TELEPORT_BACK: angel_jin.TELEPORT})
        self.assertTrue(clips[angel_jin.TELEPORT]['way'] > 0 > clips[angel_jin.TELEPORT_BACK]['way'])
        self.assertNotEqual(clips[angel_jin.TELEPORT]['clip'], clips[angel_jin.TELEPORT_BACK]['clip'])
        for spec in clips.values():
            self.assertNotEqual(spec['clip'], 'key:02b46317')

    def test_other_tekken8_fighters_do_not_opt_in(self):
        from ttt2char import characters
        for name in ('reina', 'azucena', 'miary_zo', 'victor', 'clive', 'azazel'):
            try:
                d = __import__('ttt2char.characters.' + name, fromlist=['MOVESET'])
            except ImportError:
                continue
            for key in ('own_air_reactions8', 'throw_points8', 'teleport_warp8'):
                self.assertFalse(getattr(d, 'MOVESET', {}).get(key), (name, key))
        self.assertTrue(characters)


if __name__ == '__main__':
    unittest.main()
