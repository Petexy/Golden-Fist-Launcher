"""Unit test of Tekken 7's countdown variables in their (variable, value) forms (convert/moveset.py COUNTDOWN_TEST:
360 tests, 0x810c sets) -> the TTT2 counted-down variable a definition names (MOVESET['countdown_variables']), on
made-up tables: Geese's one-frame block of MAX mode's activation inside MAX mode.

    python3 -m unittest tests.test_countdown_variables (from tools/characters)
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from test_counted_holds import Source7, converter, reqs  # noqa: E402
from ttt2char.convert import moveset  # noqa: E402

STAND, ACT = 2, 1


class CountdownVariables(unittest.TestCase):
    def gate(self, variables):
        """The stance's 1+2+3 rows: in MAX mode an action-only block of variable 9, then the activation testing it."""
        k = Source7()
        block = k.req((176, 0), (moveset.COUNTDOWN_SET, 9 << 16 | 1))
        act = k.req((moveset.COUNTDOWN_TEST, 9 << 16 | 0))
        k.tables['moves'] = [dict(cancel=0), dict(cancel=None), dict(cancel=None)]
        k.cancels((0, block, 0x2800, STAND), (0, act, 0x80, ACT))
        c = converter(k)
        c.req_map.pairs[176] = 192
        c.usage['req'].add(192)
        c.countdown = variables
        return k, c

    def test_block_and_test_use_the_named_ttt2_variable(self):
        k, c = self.gate({9: 2})
        rows = c.conv_cancel_list(0)
        self.assertEqual([(r['move_id'], reqs(c, r['req'])) for r in rows],
                         [(STAND, [(192, 0), (moveset.VAR_SET[2], 1)]), (ACT, [(moveset.VAR_LE + 2, 0)]),
                          (STAND, [(0, 0)])])
        self.assertEqual(c.stats['Tekken 7 countdown variables (360 / 0x810c) -> TTT2 counted-down variables'], 2)

    def test_a_variable_no_definition_names_stays_as_before(self):
        k, c = self.gate({})
        rows = c.conv_cancel_list(0)
        # the block keeps its MAX test, its action left out; the activation's list is false (dropped)
        self.assertEqual([(r['move_id'], reqs(c, r['req'])) for r in rows], [(STAND, [(192, 0)]), (STAND, [(0, 0)])])

    def test_a_value_other_than_0_is_an_equality_test(self):
        k, c = self.gate({9: 3})
        k.tables['requirements'][k.tables['cancels'][1]['req']]['param'] = 9 << 16 | 5
        rows = c.conv_cancel_list(0)
        self.assertEqual(reqs(c, rows[1]['req']), [(293, 5)])


if __name__ == '__main__':
    unittest.main()
