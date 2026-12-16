"""Tekken 7's screw entry (615) in a string whose earlier hit lifted a standing opponent, for a definition that asks
for it (MOVESET['lifted_screws']: convert/moveset.py LIFTED_SCREW, lift_vars, conv_hitconds): Geese's MAX-mode
f,d,d/f+1+2, whose second hit tailspins the opponent its first hit lifted. Without the definition's key the entry stays
false, as for every other Tekken 7 fighter. Made-up movesets only.

    python3 -m unittest tests.test_tekken7_lifted_screw (from tools/characters)
"""
import collections
import os
import sys
import types
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from test_tekken8_convert import converter, converted  # noqa: E402
from test_tekken8_tornado import Strings  # noqa: E402
from ttt2char.convert import idmaps as M  # noqa: E402
from ttt2char.convert import moveset  # noqa: E402

END7 = M.END_REQ['t7']
SCREW7, AIR7, AIR = moveset.SCREW['t7'], moveset.T7_AIR['t7'], 466      # (TTT2's "opponent airborne": 614's pair)


class Strings7(Strings):
    """The made-up strings as a Tekken 7 moveset (requirement lists end with 881, rows (condition, param))."""
    game = 't7'
    character_id = 40

    def req(self, *rows):
        start = len(self.tables['requirements'])
        self.tables['requirements'] += [dict(condition=r[0], param=r[1]) for r in rows + ((END7, 0),)]
        return start

    def screw(self):
        """A follow-up with a screw entry, then an air entry and the standing one."""
        return self.move(hit=self.hits((((SCREW7, 0),), 900), (((AIR7, 0),), 901), ((), 902)))


class Lifted7(unittest.TestCase):
    def setUp(self):
        k = Strings7()
        self.k = k
        self.launcher, self.poke = k.attack(k.up), k.attack(k.flat)        # My_623EX (sDw_JACKup); My_623B
        self.after_launch, self.after_poke = k.screw(), k.screw()          # My_623EX2; My_623B2
        k.cancels(self.launcher, (self.after_launch, 10, 21))
        k.cancels(self.poke, (self.after_poke, 10, 21))

    def converter(self, opted=True, free=(7,)):
        c = converter(self.k, req={AIR7: AIR})
        c.game, c.end = 't7', END7
        c.T.update(hit_conditions=[], reactions=[], cancel_extras=[])
        c.conv_reaction = lambda rx: rx
        c.bound_reaction = c.after_bound_reaction = None
        c.lift7, c.free_vars, c.extra_index = opted, list(free), {}
        return c

    def conv(self, mv, **kw):
        c = self.converter(**kw)
        start = c.conv_hitconds(self.k.tables['moves'][mv]['hit_condition'])
        return [(converted(c, h['req']), h['reactions']) for h in c.T['hit_conditions'][start:]], c

    def test_screw_after_a_lift_tailspins(self):
        """The screw entry tests "opponent airborne" and that the string began on an opponent on its feet (the
        definition's free variable), and keeps its reaction (the tailspin)."""
        hits, c = self.conv(self.after_launch)
        self.assertEqual(hits, [([(AIR, 0), (moveset.var_ids(7)[0], 1)], 900), ([(AIR, 0)], 901), ([], 902)])
        # the lifting attack's list: the variable set on its frames up to the first active one, 0 in a juggle
        rows = c.lift_rows(self.k.tables['moves'][self.launcher]['cancel'])
        put = moveset.var_ids(7)[3]
        self.assertEqual([converted(c, r['req']) for r in rows], [[(put, moveset.LIFT_FRAMES)], [(AIR, 0), (put, 0)]])
        self.assertEqual(c.lift_rows(self.k.tables['moves'][self.poke]['cancel']), [])

    def test_other_screws_and_other_fighters_stay_false(self):
        """A screw no lift leads into, and any screw of a definition without the key: the air entry plays."""
        for mv, kw in ((self.after_poke, {}), (self.after_launch, dict(opted=False)),
                       (self.after_launch, dict(free=()))):
            hits, c = self.conv(mv, **kw)
            self.assertEqual(hits, [([(AIR, 0)], 901), ([], 902)], (mv, kw))
            self.assertEqual(c.stats['hit condition entry dropped'], 1)

    def test_variable_not_a_countdown_one(self):
        """lift_vars: LIFT_VAR unless the definition's countdown variables take it, then FLAG8_VARS; none whose ids
        the donor's moveset or the fighter's ids (through the id maps) use."""
        c = self.converter()
        empty = {t: [] for t in ('requirements', 'extra_move_properties', 'move_begin_props', 'move_end_props')}
        c.d, c.flag_props, c.flag_reqs = types.SimpleNamespace(tables=empty), {}, {}
        c.countdown = {}
        self.assertEqual(c.lift_vars()[:2], [moveset.LIFT_VAR, 7])
        c.countdown = {9: moveset.LIFT_VAR}
        self.assertEqual(c.lift_vars()[0], 7)
        c.d.tables = dict(empty, requirements=[dict(condition=moveset.var_ids(7)[0], param=1)])
        self.assertNotIn(7, c.lift_vars())
        c.d.tables = empty
        c.req_map.pairs[300] = moveset.var_ids(6)[1]                      # the fighter's 300 maps to 6's <= test
        self.k.tables['requirements'].append(dict(condition=300, param=0))
        self.assertNotIn(6, c.lift_vars())


if __name__ == '__main__':
    unittest.main()
