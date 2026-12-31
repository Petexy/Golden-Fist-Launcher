"""Unit tests of the cancel and requirement rules of a Tekken 8 fighter's conversion (convert/moveset.py): the latches
(LATCHES: Tekken 8's per-move variables 1..4 = TTT2's 313..316 / 0x8096..), the contact test 43, the throw-break
state (460 / 461), the donor rows the fighter's own list answers (OWN_INPUT), the moves a worn item gives (ITEM_WORN)
and a group row's count (count_groups), on made-up tables.

    python3 -m pytest -q tools/characters/tests/test_tekken8_cancels.py
"""
import collections
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from test_counted_holds import Map, Source7, converter as converter7  # noqa: E402
from test_tekken8_convert import Source8, converter, converted  # noqa: E402
from ttt2char.convert import idmaps as M  # noqa: E402
from ttt2char.convert import moveset  # noqa: E402
from ttt2char.movesets import Moveset  # noqa: E402

TAG = 0x40000100


class Latches(unittest.TestCase):
    def setUp(self):
        self.k = Source8(refs=[(0, 'own')])
        # the id maps' own (wrong) pairs of the latches: the overrides win
        self.c = converter(self.k, req={0: 0, 358: 313, 360: 313, 0x80cb: 0x8096, 131: 129, 44: 46})

    def conv(self, *rows):
        start, ok = self.c.conv_reqs(self.k.req(*rows))
        return converted(self.c, start) if ok else None

    def test_latch_tests(self):
        """358..361 test the latches 1..4 (hellsweep, 2: `[(358, 1), (359, 0)] -> d/f+4,2`)."""
        self.assertEqual(self.conv((358, 1), (359, 0)), [(313, 1), (314, 0)])
        self.assertEqual(self.conv((360, 2)), [(315, 2)])
        self.assertEqual(self.conv((361, 0)), [(316, 0)])

    def test_latch_actions(self):
        """0x80c5 + 3k (+1, +2) set (add to, subtract from) latch k; in requirement lists and as properties."""
        self.assertEqual(self.conv((358, 0), (0x80c5, 1)), [(313, 0), (0x8096, 1)])
        self.assertEqual(self.conv((359, 0), (0x80c8, 1)), [(314, 0), (0x8099, 1)])
        self.assertEqual(self.conv((360, 0), (0x80cb, 1), (0x80cf, 2)), [(315, 0), (0x809c, 1), (0x80a0, 2)])
        self.assertEqual(self.c.map_prop(0x80d0), 0x80a1)

    def test_variable_value_forms(self):
        """476 (variable, value) and 0x8152..0x8154 (variable, value): latches 1..4; the others never set (0)."""
        self.assertEqual(self.conv((476, 2, 1), (0x8152, 2, 2)), [(314, 1), (0x8099, 2)])
        self.assertEqual(self.conv((0x8153, 4, 3), (0x8154, 1, 1)), [(0x80a0, 3), (0x8098, 1)])
        self.assertEqual(self.conv((476, 16, 0)), [])                     # variable 16: always 0, true
        self.assertIsNone(self.conv((476, 16, 1)))
        self.assertEqual(self.c.stats['latch tests and actions (variable, value) -> TTT2\'s latches'], 4)

    def test_contact_and_throw_break(self):
        self.assertEqual(self.conv((43, 0)), [(46, 0)])                    # 44 without its bit-3 condition
        self.assertEqual(self.conv((461, 0), (131, 0)), [(129, 0)])        # the break window everyone has
        self.assertIsNone(self.conv((460, 0), (131, 0)))

    def test_tekken7_unchanged(self):
        self.assertNotIn(358, moveset.REQ_OVERRIDE['t7'])
        self.assertNotIn(0x80c5, moveset.PROP_OVERRIDE['t7'])
        self.assertFalse(moveset.OWN_INPUT['t7'])


class StatesAndDistances(unittest.TestCase):
    """799 (0 in every saved fighter's rows) true and left out; requirement 2's values passed as distances (FIT does
    not test them: TTT2's movesets pass 0 and 1536 alone, Angel Jin's string steps 1600 and 2600)."""

    def setUp(self):
        self.k = Source8(refs=[(0, 'own')])
        self.c = converter(self.k, req={0: 0, 2: 2, 44: 46})
        self.c.usage['values'] = {'req': {2: {0, 1536}, 46: {0}}, 'prop': {}}

    def conv(self, *rows):
        start, ok = self.c.conv_reqs(self.k.req(*rows))
        return converted(self.c, start) if ok else None

    def test_state_799_clear(self):
        self.assertEqual(self.conv((358, 1), (799, 0)), [(313, 1)])
        self.assertIsNone(self.conv((799, 1)))
        self.assertEqual(self.c.stats['Tekken 8-only requirements true (left out): state 799 clear'], 1)

    def test_requirement_2_keeps_its_parameter(self):
        self.assertEqual(self.conv((358, 1), (44, 0), (2, 1600)), [(313, 1), (46, 0), (2, 1600)])
        self.assertEqual(self.conv((2, 2600)), [(2, 2600)])
        self.assertEqual(self.c.stats['requirement with a parameter TTT2 never passes -> false'], 0)


def row(direction, button, move_id=0, req=None):
    return dict(direction=direction, button=button, req=req, extradata=None, win_start=1, win_end=32767,
                start_frame=1, move_id=move_id, option=0)


class CancelRows(unittest.TestCase):
    """conv_cancel_list's Tekken 8 rules: REQ_OR (183, the opponent on its feet: TTT2's 63 or 64; 43, hit or block:
    46 or 49) and ACTION_ROW."""

    def setUp(self):
        self.k = Source8(refs=[(0, 'own')] * 3)
        self.k.tables['cancel_extras'] = [dict(value=0x2c00), dict(value=0x80)]
        self.c = converter(self.k, req={0: 0, 44: 46, 717: 458})
        self.c.T.update(cancels=[], cancel_extras=[])
        self.c.extra_index = {}
        self.c.target = lambda m, input_target=False: m

    def conv(self, *rows):
        """Source rows (requirement list, extradata, move) -> the converted rows (move, conditions, extradata)."""
        start = len(self.k.tables['cancels'])
        for req, ex, mid in rows:
            self.k.tables['cancels'].append(dict(row(0, 0, mid, req), extradata=ex))
        self.k.tables['cancels'].append(row(M.LIST_END, 0))
        out = self.c.conv_cancel_list(start)[:-1]
        return [(r['move_id'], converted(self.c, r['req']), self.c.T['cancel_extras'][r['extradata']]['value'])
                for r in out]

    def test_one_row_per_alternative(self):
        """Azucena's 1,1 into Libertador on hit: [44, 183, 717] -> [46, 63, 458] and [46, 64, 458]."""
        self.assertEqual(self.conv((self.k.req((44, 0), (183, 0), (717, 0)), 1, 2), (self.k.req((44, 0)), 1, 1)),
                         [(2, [(46, 0), (63, 0), (458, 0)], 0x80), (2, [(46, 0), (64, 0), (458, 0)], 0x80),
                          (1, [(46, 0)], 0x80)])
        self.assertEqual(self.c.stats['cancels made one row per alternative (REQ_OR)'], 1)
        self.assertEqual(moveset.REQ_OR['t7'], {43: (46, 49), 49: (46, 49)})      # (49: test_tekken7_contact_held)

    def test_contact_rows(self):
        """43 (hit or block) in a cancel row: a row on 46 (the hit) and one on 49 (the block); outside one, 46."""
        self.assertEqual(self.conv((self.k.req((43, 0)), 1, 2), (self.k.req((44, 0)), 1, 1)),
                         [(2, [(46, 0)], 0x80), (2, [(49, 0)], 0x80), (1, [(46, 0)], 0x80)])
        self.assertEqual(converted(self.c, self.c.conv_reqs(self.k.req((43, 0)))[0]), [(46, 0)])

    def test_action_rows(self):
        """Tekken 8's 0x2c00 action rows are TTT2's 0x2800 (its hit rows after one were never taken)."""
        self.assertEqual([x for _, _, x in self.conv((self.k.req((44, 0)), 0, 0x8001), (self.k.req((44, 0)), 1, 2))],
                         [0x2800, 0x80])
        self.c.game = 't7'
        self.assertIsNone(moveset.ACTION_ROW['t7'])


class Donor(Moveset):
    """A made-up TTT2 donor: moves by name, cancel and group lists."""
    game = 'ttt2'

    def __init__(self, names):
        self.names = list(names)
        self.tables = collections.defaultdict(list)
        self.tables['moves'] = [dict(cancel=None) for _ in self.names]

    def move_name(self, i):
        return self.names[i]


class OwnInput(unittest.TestCase):
    """OWN_INPUT: a Tekken 8 fighter's hub gets only the donor's TTT2-only rows its own list does not answer."""

    def setUp(self):
        self.d = Donor(['stance', 'Co_jplp00F', 'Co_StChgOutF', 'Ju_SUPER_0', 'her_9LP', 'her_SUPER'])
        dg = self.d.tables['group_cancels']
        # a TTT2-only group: u/f+1 jump punch, the Tag button, 1+2+3+4
        dg += [row(0x200, 0x40000001, 1), row(0, TAG, 2), row(0, 0x4000000f, 3), row(M.GROUP_END, 0)]
        self.k = Source8(refs=[(0, 'own')])
        self.c = converter(self.k)
        self.c.d = self.d
        self.c.T = {'group_cancels': [dict(r) for r in dg], 'cancels': [], 'moves': self.d.tables['moves']}
        self.c.ttt2_only_generic = {'Co_jplp00F', 'Co_StChgOutF', 'Ju_SUPER_0'}

    def merged(self, own, donor):
        out = self.c.merge_donor_extras(own + [row(M.LIST_END, 0)], donor + [row(M.LIST_END, 0)])
        return out[:-1]

    def test_answered(self):
        answered = self.c.answered_by([row(0x200 | 0x100, 0x40000001), row(0, 0x4000000f), row(M.LIST_END, 0)])
        self.assertTrue(answered(row(0x200, 0x40000001)))       # u/f+1: her u/f, u rows
        self.assertFalse(answered(row(0x80, 0x40000001)))       # u/b+1: not hers
        self.assertTrue(answered(row(0x10, 0x4000000f)))        # her 1+2+3+4 has every direction
        self.assertFalse(answered(row(0, TAG)))                 # Tekken 8 has no Tag
        self.assertFalse(answered(row(0, 0)))                   # automatic rows stay

    def test_group_filtered(self):
        own = [row(0x200, 0x40000001, 4), row(0, 0x4000000f, 5)]
        out = self.merged(own, [row(M.GROUP, 0, 0)])
        groups = [r for r in out if r['direction'] == M.GROUP]
        self.assertEqual(len(groups), 1)
        g = groups[0]['move_id']
        rows = []
        while self.c.T['group_cancels'][g]['direction'] != M.GROUP_END:
            rows.append(self.c.T['group_cancels'][g])
            g += 1
        self.assertEqual([(r['direction'], r['button'], r['move_id']) for r in rows], [(0, TAG, 2)])
        self.assertEqual(self.c.stats['donor rows the fighter answers itself, left out (OWN_INPUT)'], 2)

    def test_group_kept_whole(self):
        out = self.merged([row(0x8, 0x40000004, 4)], [row(M.GROUP, 0, 0)])
        self.assertEqual([r['move_id'] for r in out if r['direction'] == M.GROUP], [0])

    def test_plain_rows(self):
        out = self.merged([row(0x200, 0x40000001, 4)], [row(0x200, 0x40000001, 1), row(0, TAG, 2)])
        self.assertEqual([(r['button'], r['move_id']) for r in out], [(TAG, 2), (0x40000001, 4)])

    def test_tekken7_keeps_every_row(self):
        self.c.game = 't7'
        out = self.merged([row(0x200, 0x40000001, 4)], [row(0x200, 0x40000001, 1)])
        self.assertEqual([r['move_id'] for r in out], [1, 4])


class ItemMoves(unittest.TestCase):
    """ITEM_WORN: the moves an item gives its wearer. The donor's rows that test it go in front of the fighter's own
    rows of a press, whatever those answer; the source's own (its games' item numbers) are false."""
    UPPER, LOWER = (0x100, 0x40000009), (0x100, 0x40000006)

    def setUp(self):
        self.d = Donor(['stance', 'Co_IHummer', 'Co_IJSword', 'Ju_cap10', 'Co_DA_Ground', 'her_8LPRK', 'her_auto'])
        self.d.tables['requirements'] = [dict(condition=c, param=p) for c, p in (
            (214, 0), (moveset.ITEM_WORN, 27), (690, 0), (moveset.ITEM_WORN, 29), (690, 0), (690, 0))]
        dg = self.d.tables['group_cancels']
        # as in every TTT2 stance: the tag dash, the item moves, the donor's own move, in one group
        dg += [row(0, TAG, 4, 5), row(*self.UPPER, 1, 0), row(*self.LOWER, 2, 3), row(0x20, 0x40000009, 3, 5),
               row(M.GROUP_END, 0, 0, 5)]
        self.k = Source8(refs=[(0, 'own')])
        self.c = converter(self.k)
        self.c.d = self.d
        self.c.T = {'group_cancels': [dict(r) for r in dg], 'cancels': [], 'moves': self.d.tables['moves'],
                    'requirements': [dict(r) for r in self.d.tables['requirements']]}
        self.c.move_name = self.d.move_name

    def merged(self, own, donor, common=('Co_DA_Ground',)):
        """The merged list, a group's rows in its place: [(move, in a group)], and the group rows' counts."""
        self.c.ttt2_only_generic = set(common)
        out, counts = [], []
        for r in self.c.merge_donor_extras(own + [row(M.LIST_END, 0)], donor + [row(M.LIST_END, 0)])[:-1]:
            if r['direction'] != M.GROUP:
                out.append((r['move_id'], False))
                continue
            counts.append(r['start_frame'])
            g = self.c.T['group_cancels'][r['move_id']:]
            out += [(x['move_id'], True) for x in g[:next(n for n, x in enumerate(g) if x['direction'] == M.GROUP_END)]]
        return out, counts

    def test_in_front_of_the_own_row_of_the_same_press(self):
        """Tekken 8 fighter: u+1+4 is her own move, answered (OWN_INPUT), and yet the item's comes first."""
        for game in ('t7', 't8'):
            self.c.game = game
            out, counts = self.merged([row(0, 0, 6), row(*self.UPPER, 5)], [row(M.GROUP, 0, 0)])
            self.assertEqual(out, [(1, True), (2, True), (4, False), (6, False), (5, False)])
            self.assertEqual(counts, [2])

    def test_at_the_donors_place(self):
        """After the row that matches the donor's before it, never behind a row a press takes."""
        donor = [row(0, 0, 0), row(M.GROUP, 0, 0)]
        out, _ = self.merged([row(0, 0, 6), row(0, 0, 0), row(0x20, 0x40000001, 5)], donor)
        self.assertEqual([m for m, _ in out], [6, 0, 1, 2, 4, 5])
        donor = [row(0x20, 0x40000001, 0), row(M.GROUP, 0, 0)]
        out, _ = self.merged([row(0, 0, 6), row(0x20, 0x40000001, 0), row(*self.LOWER, 5)], donor)
        self.assertEqual([m for m, _ in out if m in (1, 2)], [1, 2])
        self.assertLess([m for m, _ in out].index(2), [m for m, _ in out].index(0))

    def test_a_press_in_a_group_counts(self):
        """The fighter's own group with a press in it: the item moves stand in front of the whole group."""
        g = len(self.c.T['group_cancels'])
        self.c.T['group_cancels'] += [row(0, 0, 6), row(*self.UPPER, 5), row(M.GROUP_END, 0)]
        out, _ = self.merged([row(M.GROUP, 0, g)], [row(M.GROUP, 0, 0)])
        self.assertEqual(out[:2], [(1, True), (2, True)])
        self.assertFalse(self.c.takes_press(row(0, 0, 6)))
        self.assertFalse(self.c.takes_press(row(0x10, 0, 6)))
        self.assertTrue(self.c.takes_press(row(0x80aa, 0, 6)))

    def test_a_kept_group_has_no_item_row_twice(self):
        """A group mostly of TTT2-only moves is kept (the tag system's): its item rows go in their own group."""
        self.c.game = 't8'
        out, counts = self.merged([row(0x8, 0x40000004, 5)], [row(M.GROUP, 0, 0)],
                                  common=('Co_IHummer', 'Co_IJSword', 'Co_DA_Ground'))
        self.assertEqual(out, [(1, True), (2, True), (4, True), (3, True), (5, False)])
        self.assertEqual(self.c.stats['donor rows the fighter answers itself, left out (OWN_INPUT)'], 0)

    def test_the_item_group_is_told_from_the_fighters(self):
        """A definition's input goes in front of the attacks' first group, which is not the item moves' (Eliza's 4 as
        she crouches: neutral_inputs)."""
        self.c.ttt2_only_generic = {'Co_DA_Ground'}
        rows = self.c.merge_donor_extras([row(M.GROUP, 0, 0), row(M.LIST_END, 0)], [row(M.GROUP, 0, 0),
                                                                                    row(M.LIST_END, 0)])
        self.assertEqual([self.c.of_items(r) for r in rows], [True, False, False])

    def test_plain_rows_and_one_group_for_all_lists(self):
        out, counts = self.merged([row(*self.UPPER, 5)], [row(*self.UPPER, 1, 0), row(*self.LOWER, 2, 3)])
        self.assertEqual((out, counts), ([(1, False), (2, False), (5, False)], []))
        self.merged([row(*self.UPPER, 5)], [row(M.GROUP, 0, 0)])
        n = len(self.c.T['group_cancels'])
        self.merged([row(0, 0, 6)], [row(M.GROUP, 0, 0)])
        self.assertEqual(len(self.c.T['group_cancels']), n)

    def test_the_sources_own_items(self):
        """Tekken 7's 29 is the revolver, TTT2's the katana: a source row with the test is never true."""
        c = converter(self.k, req={0: 0, 50: 46, 700: moveset.ITEM_WORN})
        self.assertEqual(c.conv_reqs(self.k.req((50, 0), (700, 29))), (None, False))
        self.assertTrue(c.conv_reqs(self.k.req((50, 0)))[1])
        self.assertEqual(c.stats['tests of the source\'s own items -> false'], 1)

    def test_the_sources_item_move_is_converted_without_its_row(self):
        """What the row alone brought into the pack (Tekken 8's unnamed moves) stays, for other lists lead there too; a
        row false for another reason as well brings nothing, as before."""
        k = Source7()
        k.tables['moves'] = [dict(cancel=0), dict(cancel=None), dict(cancel=None)]
        k.cancels((0, k.req((700, 29)), 0, 11), (0, k.req((700, 29), (701, 0)), 0, 12))
        c = converter7(k)
        c.req_map = Map({0: 0, 700: moveset.ITEM_WORN})
        c.usage['req'].add(moveset.ITEM_WORN)
        asked = []
        c.target = lambda mid, input_target=False: asked.append(mid) or mid
        self.assertEqual([r['direction'] for r in c.conv_cancel_list(0)], [M.LIST_END])
        self.assertIn(11, asked)
        self.assertNotIn(12, asked)


class GroupCounts(unittest.TestCase):
    def test_a_group_row_counts_its_converted_group(self):
        # TTT2 reads start_frame rows of a group (not up to its end): the source's 5 of a group left with 2 read on
        # into the next group's rows; a group of 3 and one of none
        row = lambda d, mv, st=1: dict(direction=d, button=0, move_id=mv, win_start=0, win_end=0, start_frame=st)
        T = {'group_cancels': [row(0x40, 7), row(0x10, 8), row(M.GROUP_END, 0, 0),
                               row(0x20, 9), row(0x20, 9), row(0x20, 9), row(M.GROUP_END, 0, 0), row(M.GROUP_END, 0, 0)],
             'cancels': [row(M.GROUP, 0, 5), row(M.GROUP, 3, 3), row(M.GROUP, 7, 2), row(0x40, 4, 9),
                         row(M.LIST_END, 0x8001, 0)]}
        self.assertEqual(moveset.count_groups(T), 2)
        self.assertEqual([r['start_frame'] for r in T['cancels']], [2, 3, 0, 9, 0])


if __name__ == '__main__':
    unittest.main()
