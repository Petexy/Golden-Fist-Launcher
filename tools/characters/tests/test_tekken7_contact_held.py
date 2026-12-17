"""Unit tests of Tekken 7's held contact test 49 in a cancel list (convert/moveset.py HIT_HELD): a jump attack's
`[(49)] 35-35 -> the landing` before `35-35 -> the whiff landing` keeps the contact (a hit or a block) in a latch set
on the hit's frame (46) or the blocked one (49); a row whose next row is the same without the test is left out. On
made-up tables.

    python3 -m unittest -q test_tekken7_contact_held
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from test_counted_holds import Map, Source7, converter  # noqa: E402
from ttt2char.convert import idmaps as M  # noqa: E402
from ttt2char.convert import moveset  # noqa: E402

LANDING, WHIFF_LANDING = 5, 6             # move numbers: the landing on contact, the slow one on a whiff
CONTACT = 49                              # Tekken 7: the move made contact (hit or block), held to the move's end


class ContactHeld(unittest.TestCase):
    def setUp(self):
        self.k = Source7()
        self.c = converter(self.k)

    def landing(self, *rows):
        """A jump attack's list: (requirement rows, target) rows at frame 35 (its landing frame) and its end row."""
        i = self.k.cancels(*[(0, self.k.req(*reqs), 0x80, target) for reqs, target in rows])
        for r in self.k.tables['cancels'][i:i + len(rows)]:
            r.update(win_start=35, win_end=35, start_frame=35)
        return i

    def shown(self, out):
        t = self.c.T['requirements']

        def reqs(start):
            got = []
            while t[start]['condition'] != moveset.TT_END:
                got.append((t[start]['condition'], t[start]['param']))
                start += 1
            return got
        return [((r['win_start'], r['win_end']), r['move_id'], reqs(r['req'])) for r in out[:-1]]

    def test_landing_on_contact(self):
        """The contact row is one row on the hit's latch value (1) and one on the block's (2), after the actions
        setting them; the latch the last free one (COUNT_LATCH, 3, kept for counted holds): 2, 315 / 0x8096 + 6."""
        i = self.landing(([(CONTACT, 0)], LANDING), ([(0, 0)], WHIFF_LANDING))
        self.assertEqual(self.shown(self.c.conv_cancel_list(i)), [
            ((1, 32767), 0x8001, [(46, 0), (0x8096 + 6, 1)]),
            ((1, 32767), 0x8001, [(49, 0), (315, 0), (0x8096 + 6, 2)]),
            ((35, 35), LANDING, [(315, 1)]), ((35, 35), LANDING, [(315, 2)]),
            ((35, 35), WHIFF_LANDING, [(0, 0)])])

    def test_same_either_way(self):
        """Noctis's jump attacks land on the same move either way: the contact row is left out, no latch is set."""
        i = self.landing(([(CONTACT, 0)], LANDING), ([(0, 0)], LANDING))       # (0: always)
        self.assertEqual(self.shown(self.c.conv_cancel_list(i)), [((35, 35), LANDING, [(0, 0)])])
        self.assertEqual(self.c.stats['contact tests with the same row either way (left out)'], 1)

    def test_latch_the_list_maps_onto(self):
        """A latch the list's own ids map onto (here 352 -> 315, latch 2) is not taken: 1 (314)."""
        self.c.req_map = Map({0: 0, 352: 315})
        self.c.usage['req'].add(315)
        i = self.landing(([(352, 1)], LANDING), ([(CONTACT, 0)], LANDING), ([(0, 0)], WHIFF_LANDING))
        out = self.shown(self.c.conv_cancel_list(i))
        self.assertEqual(out[0], ((1, 32767), 0x8001, [(46, 0), (0x8096 + 3, 1)]))
        self.assertIn(((35, 35), LANDING, [(314, 1)]), out)

    def test_outside_a_cancel_list(self):
        """In a group list (shared by moves) the contact is the frame's own tests, 46 or 49."""
        g = self.k.cancels((0, self.k.req((CONTACT, 0)), 0x80, LANDING), table='group_cancels', end=M.GROUP_END)
        out = self.c.conv_cancel_list(g, 'group_cancels', M.GROUP_END)
        self.assertEqual(self.shown(out), [((1, 32767), LANDING, [(46, 0)]), ((1, 32767), LANDING, [(49, 0)])])

    def test_tekken7_tables(self):
        self.assertEqual(moveset.HIT_HELD['t7'], (CONTACT,))
        self.assertEqual(moveset.REQ_OR['t7'][CONTACT], (46, 49))
        self.assertNotIn(CONTACT, moveset.REQ_OVERRIDE['t7'])


if __name__ == '__main__':
    unittest.main()
