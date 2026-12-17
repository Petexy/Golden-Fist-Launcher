"""Unit tests of Tekken 7's 2D arc hold (convert/arcs.py): 0x822b (hold the arc still: 1, let it go: 0) becomes the
runtime's ARC_HOLD as a property and as a requirement list's action, and a move's two let-go rows that only take
actions (0x2800), one on the arc rising (630) and one falling (631), each with its scale (0x822d), become one row
taking ARC_HOLD 0 and ARC_SCALE with both scales. On made-up tables.

    python3 -m unittest -q test_tekken7_arc_hold
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from test_counted_holds import Source7, converter  # noqa: E402
from ttt2char.convert import arcs, moveset  # noqa: E402

HOLD, SCALE = 0x822b, 0x822d             # Tekken 7: hold the arc; scale it (vertical speed %, gravity %)
RISING, FALLING = 630, 631               # Tekken 7: the arc goes up / down
ACTION_ONLY, END_ROW = 0x2800, 0x401     # extradata: a row that only takes its actions; the move's end
UP, DOWN = 0x82640000, 0x64500000        # rising 130 / 100, falling 100 / 80 (the air fireball's let-go)
THROWN, STAND = 7, 3              # move numbers: the move's END; standing (the let-go rows' target)


class ArcHold(unittest.TestCase):
    def setUp(self):
        self.k = Source7()
        self.c = converter(self.k)

    def at(self, i, n, frame):
        for r in self.k.tables['cancels'][i:i + n]:
            r.update(win_start=frame, win_end=frame, start_frame=frame)

    def shown(self, out):
        t = self.c.T['requirements']

        def reqs(start):
            got = []
            while t[start]['condition'] != moveset.TT_END:
                got.append((t[start]['condition'], t[start]['param']))
                start += 1
            return got
        extras = self.c.T['cancel_extras']
        return [((r['win_start'], r['win_end']), extras[r['extradata']]['value'], r['move_id'], reqs(r['req']))
                for r in out[:-1]]

    def test_release_scale(self):
        """Rising A, B, falling A, B, whichever list comes first; None for lists that are not such a pair."""
        up = [(RISING, 0), (HOLD, 0), (SCALE, UP)]
        down = [(FALLING, 0), (HOLD, 0), (SCALE, DOWN)]
        self.assertEqual(arcs.release_scale(up, down), 0x82646450)
        self.assertEqual(arcs.release_scale(down, up), 0x82646450)
        self.assertEqual(arcs.release_scale(up, up), None)                                    # (one way twice)
        self.assertEqual(arcs.release_scale(up, [(FALLING, 0), (HOLD, 0)]), None)            # (no scale)
        self.assertEqual(arcs.release_scale(up, [(FALLING, 0), (HOLD, 1), (SCALE, DOWN)]), None)    # (not the same)
        self.assertEqual(arcs.release_scale(up, down, 't8'), None)                            # (Tekken 8: none)

    def test_let_go_pair_becomes_one_row(self):
        """The air fireball's frame 17: the let-go pair is one row (the hold off, both scales) before the move's end
        row, in the same window."""
        i = self.k.cancels((0, self.k.req((RISING, 0), (HOLD, 0), (SCALE, UP)), ACTION_ONLY, STAND),
                           (0, self.k.req((FALLING, 0), (HOLD, 0), (SCALE, DOWN)), ACTION_ONLY, STAND),
                           (0, self.k.req((0, 0)), END_ROW, THROWN))
        self.at(i, 3, 17)
        self.assertEqual(self.shown(self.c.conv_cancel_list(i)), [
            ((17, 17), ACTION_ONLY, STAND, [(arcs.ARC_HOLD, 0), (arcs.ARC_SCALE, 0x82646450)]),
            ((17, 17), END_ROW, THROWN, [(0, 0)])])
        self.assertEqual(self.c.stats['arc let-go pairs (rising, falling) made one row'], 1)

    def test_input_rows_on_the_arc_s_way_are_not_a_let_go(self):
        """Rows taken on an input (a jump's rising / falling air specials: specialcancels.restore_jump_specials) are
        not merged: their tests of the arc's way have no TTT2 counterpart, the rows are left out as before."""
        i = self.k.cancels((0x8104, self.k.req((RISING, 0), (SCALE, 0x96500000)), 0x80, THROWN),
                           (0x8104, self.k.req((FALLING, 0), (SCALE, 0x64280000)), 0x80, THROWN))
        self.assertEqual(self.shown(self.c.conv_cancel_list(i)), [])
        self.assertEqual(self.c.stats['arc let-go pairs (rising, falling) made one row'], 0)

    def test_a_lone_way_row_is_not_a_let_go(self):
        i = self.k.cancels((0, self.k.req((RISING, 0), (HOLD, 0), (SCALE, UP)), ACTION_ONLY, STAND),
                           (0, self.k.req((0, 0)), END_ROW, THROWN))
        self.at(i, 2, 17)
        self.assertEqual(self.shown(self.c.conv_cancel_list(i)), [((17, 17), END_ROW, THROWN, [(0, 0)])])

    def test_the_jump_row_takes_the_hold(self):
        """A jump's row into the air fireball takes the hold as it is taken (value 1)."""
        i = self.k.cancels((0x8104, self.k.req((HOLD, 1)), 0x80, THROWN))
        self.assertEqual(self.shown(self.c.conv_cancel_list(i)), [((1, 32767), 0x80, THROWN, [(arcs.ARC_HOLD, 1)])])

    def test_the_hold_as_a_property(self):
        """A dive kick's frame-1 hold and its let-go are ARC_HOLD properties."""
        self.assertEqual(self.c.map_prop(HOLD), arcs.ARC_HOLD)

    def test_ids(self):
        """ARC_HOLD is none of the importer's other own ids (the arcs', the weapon hold's 0x822B, the warps')."""
        self.assertNotIn(arcs.ARC_HOLD, (arcs.ARC_SCALE, arcs.BAKED, arcs.AIR_MARK, arcs.ARC, arcs.AIR_MOVE,
                                         moveset.WEAPON_HOLD_PROP, moveset.TT_WARP, moveset.TT_CONTINUE))
        self.assertEqual(moveset.REQ_OVERRIDE['t7'][HOLD], arcs.ARC_HOLD)
        self.assertNotIn(HOLD, moveset.REQ_OVERRIDE['t8'])


if __name__ == '__main__':
    unittest.main()
