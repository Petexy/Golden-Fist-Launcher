"""Command-list entries walked from a state (convert/movelist_rows.py, the entry option 'state' the Tekken 3 fighter's
definition uses: while crouching, while jumping, a stick held on into the next move), on synthetic movesets."""
import unittest

from ttt2char.convert import movelist_rows as R
from test_movelist_rows import Moveset, ONLY, ONE, THREE, FOUR, glyphs, read_mvlt

D, DB, DF, U, F = 0x4, 0x2, 0x8, 0x100, 0x40
TF = THREE | FOUR


def made_up():
    """A stance with a jump (u alone), a crouch (alias slot 2) with d/f+3+4 and d|d/b+3+4, the latter into a move whose
    first frame with d/b held goes on to another; the jump's 3+4 early is one move, later another."""
    m = Moveset()
    ram, low, oops, crush, heli = (m.move([]) for _ in range(5))
    turn = m.move([m.row(DB, 0, oops, window=(1, 1)), m.row(0, 0, low, window=(2, 23), start=23)])
    crouch = m.move([m.row(DF, ONLY | TF, ram), m.row(D | DB, ONLY | TF, turn)])
    jump = m.move([m.row(0x240, ONLY | TF, crush, window=(1, 8)), m.row(0, ONLY | TF, heli, window=(1, 15), start=15)])
    m.set_rows(m.stance, [m.row(D, ONLY | TF, turn), m.row(U, 0, jump)])
    m.aliases = [0, m.stance, crouch]
    return m, dict(ram=ram, low=low, oops=oops, crush=crush, heli=heli, turn=turn, crouch=crouch, jump=jump)


class StateWalk(unittest.TestCase):
    def setUp(self):
        self.m, self.k = made_up()

    def walk(self, state):
        return R.Walk(self.m.T, self.m.aliases, 2000, state)

    def test_starts(self):
        self.assertIsNone(self.walk(None).start)
        self.assertEqual(self.walk('crouch').start, self.k['crouch'])
        self.assertEqual(self.walk('jump').start, self.k['jump'])         # (the stance's u alone goes there)

    def test_the_stance_walk_is_unchanged(self):
        w = self.walk(None)
        found = R.paths(w, {self.k['ram'], self.k['oops'], self.k['heli'], self.k['turn']})
        self.assertEqual(set(found), {self.k['turn']})                   # (no held sticks, no state's moves)

    def test_crouch_with_a_held_stick(self):
        w = self.walk('crouch')
        path = R.paths(w, {self.k['oops']})[self.k['oops']]
        self.assertEqual([s[0] for s in path], [('press', (D, TF)), ('hold', DB)])
        text, inputs, plain, now, begun = R.render(w, path)
        # D held (the crouch), then d/b+3+4 pressed together (the press's row takes d/b too), d/b still held
        self.assertEqual(text, glyphs(('d', 1 + 8), ('d', 0), ('b', TF)))
        self.assertEqual([tuple(b) for b in inputs], [(0, 0x40, 21, 1), (0x60, 0xC0, 1, 2), (0, 0xC0, 2, 0)])
        self.assertIsNone(plain)

    def test_crouch_press(self):
        w = self.walk('crouch')
        path = R.paths(w, {self.k['ram']})[self.k['ram']]
        text, inputs, _, _, _ = R.render(w, path)
        self.assertEqual(text, glyphs(('d', 1 + 8), ('d', 2), ('b', TF)))
        self.assertEqual([tuple(b) for b in inputs], [(0, 0x40, 21, 1), (0x60, 0x60, 1, 2)])

    def test_jump_press_frame(self):
        w = self.walk('jump')
        path = R.paths(w, {self.k['heli'], self.k['crush']})
        self.assertEqual(path[self.k['heli']][0][:2], (('press', (R.NEUTRAL, TF)), 10))
        text, inputs, _, _, _ = R.render(w, path[self.k['heli']])
        self.assertEqual(text, glyphs(('d', 6 + 8), ('b', TF)))
        # u held 3 frames, held on (a jump let go early is another jump), then the press at the jump's frame 10
        self.assertEqual([tuple(b) for b in inputs], [(0, 0x10, 3, 1), (0, 0x10, 9, 0), (0x60, 0, 1, 1)])

    def test_convert_with_states(self):
        k = self.k
        entries = ['Moves', (k['oops'], 'A', {'state': 'crouch'}), (k['heli'], 'B', {'state': 'jump'}),
                   (k['ram'], 'C', {}), (k['turn'], 'D', {})]
        logs = []
        _, rows, demos = read_mvlt(R.convert(self.m.T, self.m.aliases, entries, log=logs.append))
        self.assertIn('Moves', rows[0]['strings'][0])                                   # (a title, decorated)
        self.assertEqual([e['strings'][0] for e in rows[1:]], ['A', 'B', 'D'])          # (C: not from the stance)
        self.assertEqual(rows[1]['strings'][3], glyphs(('d', 1 + 8), ('d', 0), ('b', TF)))
        self.assertEqual(rows[2]['strings'][3], glyphs(('d', 6 + 8), ('b', TF)))
        self.assertEqual(demos[0][1][0], bytes([0, 0x40, 21, 1]))
        self.assertTrue(any('no input from the stance reaches C' in s for s in logs))

    def test_a_state_without_its_move(self):
        m = Moveset()
        target = m.move([])
        m.set_rows(m.stance, [m.row(0, ONLY | THREE, target)])
        m.aliases = [0, m.stance, m.stance]
        self.assertIsNone(R.Walk(m.T, m.aliases, 2000, 'jump').start)
        logs = []
        out = R.convert(m.T, m.aliases, [(target, 'A', {'state': 'jump'}), (target, 'B', {})], log=logs.append)
        _, rows, _ = read_mvlt(out)
        self.assertEqual([e['strings'][0] for e in rows], ['B'])



# made-up words for a state, one per command language (state_words' form)
WORDS = ['w%d ' % k for k in range(R.COMMANDS)]
N, B, NEUTRAL_UP, ONE_TWO = 0x20, 0x10, 0x70, 0x3


class MoreStates(unittest.TestCase):
    """The states 'rising' and 'back', the options 'taps', 'setup' and 'via', and TTT2's own words for them."""

    def convert(self, m, entries, words=None, frames=None):
        logs = []
        out = R.convert(m.T, m.aliases, entries, log=logs.append, words=words, frames=frames)
        return (read_mvlt(out) if out is not None else None), logs

    def test_rising_from_the_crouch(self):
        m = Moveset()
        kick = m.move([])
        crouch = m.move([m.row(NEUTRAL_UP, ONLY | THREE, kick)])
        m.aliases = [0, m.stance, crouch]
        (_, rows, demos), _ = self.convert(m, [(kick, 'A', {'state': 'rising'})], words={'rising': WORDS})
        self.assertEqual(rows[0]['strings'][3:], [w + glyphs(('b', THREE)) for w in WORDS])   # (no held d glyph)
        # d held as the crouch, let go a frame, then 3 with the stick let go
        self.assertEqual([tuple(b) for b in demos[0][1][:3]], [(0, 0x40, 21, 0), (0, 0, 1, 0), (0x40, 0, 1, 1)])

    def test_a_state_without_its_words_is_left_out(self):
        m = Moveset()
        kick = m.move([])
        crouch = m.move([m.row(NEUTRAL_UP, ONLY | THREE, kick)])
        m.aliases = [0, m.stance, crouch]
        out, logs = self.convert(m, [(kick, 'A', {'state': 'rising'}), (kick, 'B', {'state': 'crouch'})])
        self.assertEqual([e['strings'][0] for e in out[1]], ['B'])
        self.assertTrue(any('no words' in s for s in logs))

    def test_back_turned(self):
        m = Moveset()
        spin, front = m.move([]), m.move([])
        m.set_rows(m.stance, [m.row(0, ONLY | ONE_TWO, spin, reqs=((R.BACK_TURNED, 0),)),
                              m.row(0, ONLY | ONE_TWO, front)])
        (_, rows, demos), _ = self.convert(m, [(spin, 'A', {'state': 'back'}), (front, 'B', {})],
                                           words={'back': WORDS})
        self.assertEqual(rows[0]['strings'][4], WORDS[1] + glyphs(('b', ONE_TWO)))
        self.assertEqual(demos[0][0][R.BACK_SLOT], 1)                   # (he starts turned away)
        self.assertEqual(demos[1][0][R.BACK_SLOT], 0)
        self.assertEqual(rows[1]['strings'][4], glyphs(('b', ONE_TWO)))  # (the front row: no words)

    def test_taps_let_go_and_roll_on(self):
        m = Moveset()
        punch, fall_back = m.move([]), m.move([])
        dash = m.move([m.row(0, ONLY | ONE_TWO, punch)])
        low = m.move([m.row(DF | F, 0, dash)])
        let_go = m.move([m.row(D, 0, low)])
        step = m.move([m.row(D, 0, fall_back, window=(1, 10)), m.row(N, 0, let_go, window=(1, 10)), m.row(D, 0, low)])
        m.set_rows(m.stance, [m.row(F, 0, step)])
        self.assertIsNone(self.convert(m, [(punch, 'A', {})])[0])                       # (sticks alone: not walked)
        (_, rows, demos), _ = self.convert(m, [(punch, 'A', {'taps': True})])
        # f, let go, d, d/f (rolled on from d rather than f), 1+2: one frame each
        self.assertEqual(rows[0]['strings'][3], glyphs(('d', 4)) + R.NEUTRAL_MARK + glyphs(('d', 1), ('d', 2),
                                                                                          ('b', ONE_TWO)))
        self.assertEqual([tuple(b) for b in demos[0][1][:5]],
                         [(0, 0x20, 1, 1), (0, 0, 1, 1), (0, 0x40, 1, 1), (0, 0x60, 1, 1), (0x90, 0, 1, 1)])

    def test_taps_wait_only_where_letting_go_takes_nothing(self):
        m = Moveset()
        punch, other = m.move([]), m.move([])
        hop = m.move([m.row(N, 0, other, window=(1, 30)), m.row(0, ONLY | ONE, punch, window=(20, 30))])
        m.set_rows(m.stance, [m.row(U, 0, hop)])
        out, logs = self.convert(m, [(punch, 'A', {'taps': True})])
        self.assertIsNone(out)                          # (waiting for frame 20 lets the stick go: the other row)
        hop2 = m.move([m.row(0, ONLY | ONE, punch, window=(20, 30))])
        m.set_rows(m.stance, [m.row(U, 0, hop2)])
        (_, rows, _), _ = self.convert(m, [(punch, 'A', {'taps': True})])
        self.assertEqual(rows[0]['strings'][3], glyphs(('d', 6), ('b', ONE)))

    def test_taps_follow_a_move_as_it_ends(self):
        m = Moveset()
        kick = m.move([])
        lying = m.move([m.row(0, ONLY | THREE, kick)])
        nap = m.move([])
        m.T['cancels'][m.T['moves'][nap]['cancel']]['move_id'] = lying     # (its list's end row: into lying)
        m.T['cancels'][m.T['moves'][nap]['cancel']]['win_start'] = 0
        m.set_rows(m.stance, [m.row(DB, ONLY | ONE_TWO, nap)])
        self.assertIsNone(self.convert(m, [(kick, 'A', {'taps': True})])[0])          # (its end frame not known)
        (_, rows, demos), _ = self.convert(m, [(kick, 'A', {'taps': True})], frames=lambda i: 40)
        self.assertEqual(rows[0]['strings'][3], glyphs(('d', 0), ('b', ONE_TWO), ('b', THREE)))
        self.assertGreaterEqual(sum(x[2] for x in demos[0][1][:2]), 40)   # (the press after the move's end)

    def test_taps_on_a_move_that_keeps_the_frame_count(self):
        m = Moveset()
        roll = m.move([])
        on = m.move([m.row(F, 0, roll, window=(26, 26), start=26)])
        flop = m.move([m.row(0, 0, on, window=(15, 15), start=15)])
        m.set_rows(m.stance, [m.row(DB, ONLY | TF, flop)])
        m.T['cancel_extras'] = [{'value': 0}, {'value': R.KEEP_FRAME | 1}]
        m.T['cancels'][m.T['moves'][flop]['cancel']]['extradata'] = 1
        (_, rows, demos), _ = self.convert(m, [(roll, 'A', {'taps': True})])
        self.assertEqual(rows[0]['strings'][3], glyphs(('d', 0), ('b', TF), ('d', 4)))
        # d/b+3+4, then f a frame after the frame count the move went on from reaches the row's (as in game)
        self.assertEqual([tuple(b)[1:3] for b in demos[0][1][:3]], [(0xC0, 1), (0, 25), (0x20, 1)])
        m.T['cancels'][m.T['moves'][flop]['cancel']]['extradata'] = 0
        (_, _, demos), _ = self.convert(m, [(roll, 'A', {'taps': True})])
        self.assertEqual([tuple(b)[1:3] for b in demos[0][1][:3]], [(0xC0, 1), (0, 38), (0x20, 1)])

    def test_via(self):
        m = Moveset()
        kick = m.move([])
        roll_f, roll_b = m.move([m.row(0, ONLY | THREE, kick)]), m.move([m.row(0, ONLY | THREE, kick)])
        m.set_rows(m.stance, [m.row(B, 0, roll_b), m.row(F, 0, roll_f)])
        names = {'kick': kick, 'b': roll_b}
        entries = R.entries_of([('kick', 'A', {'taps': True}), ('kick', 'B', {'taps': True, 'via': 'b'}),
                                ('kick', 'C', {'via': 'gone'})], names.get, log=lambda s: None)
        self.assertEqual(len(entries), 2)
        (_, rows, _), _ = self.convert(m, entries)
        self.assertEqual([e['strings'][3] for e in rows],
                         [glyphs(('d', 4), ('b', THREE)), glyphs(('d', 3), ('b', THREE))])     # (f, then b: via)

    def test_a_throw_at_an_opponent_lying_on_the_floor(self):
        m = Moveset()
        thrown = m.move([])
        attempt = m.move([m.row(0, 0, thrown, reqs=((12, 1500),), window=(10, 10), start=10)])
        twin = m.move([m.row(0, 0, attempt, reqs=((R.DOWN_NEAR, 10000),))])
        near = m.move([m.row(0, 0, attempt, reqs=((R.DOWN_NEAR, 500),))])
        m.set_rows(m.stance, [m.row(DB, ONLY | 5, twin), m.row(DB, ONLY | 6, near)])
        words = {('throw', 5, 0): WORDS}
        self.assertIsNone(self.convert(m, [(attempt, 'A', {})], words=words)[0])    # (a standing opponent: no)
        (_, rows, demos), _ = self.convert(m, [(attempt, 'A', {'setup': 'face up feet', 'distance': 1000})],
                                           words=words)
        self.assertEqual(rows[0]['strings'][4], WORDS[1] + glyphs(('d', 0), ('b', 5)))      # (not the near row's)
        self.assertEqual(demos[0][0][:3], [5, 1000, 0])

    def test_a_throw_at_a_lying_opponent(self):
        m = Moveset()
        thrown = m.move([])
        attempt = m.move([m.row(0, 0, thrown, reqs=((12, 1500),), window=(10, 10), start=10)])
        twin = m.move([m.row(0, 0, attempt, reqs=((R.OPPONENT_DOWN, 0),))])
        m.set_rows(m.stance, [m.row(DB, ONLY | 5, twin)])
        words = {('throw', 5, 0): WORDS}
        self.assertIsNone(self.convert(m, [(attempt, 'A', {})], words=words)[0])    # (a standing opponent: no)
        (_, rows, demos), _ = self.convert(m, [(attempt, 'A', {'setup': 'face up feet', 'distance': 1000})],
                                           words=words)
        self.assertEqual(rows[0]['strings'][4], WORDS[1] + glyphs(('d', 0), ('b', 5)))
        self.assertEqual(demos[0][0][:3], [5, 1000, 0])
        (_, rows, demos), _ = self.convert(m, [(attempt, 'A', {'setup': 'face down left', 'distance': 1000})],
                                           words=words)
        self.assertEqual(rows[0]['strings'][4], glyphs(('d', 0), ('b', 5)))      # (no words of TTT2's for it)
        self.assertEqual(demos[0][0][:3], [6, 1000, 3 * R.QUARTER])


class TTT2Words(unittest.TestCase):
    """state_words: the words before the glyphs of TTT2's own lists' entries, by what their demos do."""

    @staticmethod
    def entry(commands, kind=0, demo=0):
        return dict(strings=['n', 'n', 'n'] + commands, demo=demo, count=1, kind=kind, demo_kind=1, icons=(0, 0))

    def test_words_by_demo(self):
        from ttt2char.convert import movelist
        kick, throw = glyphs(('b', THREE)), glyphs(('b', 5))
        up = ['u%d ' % k for k in range(R.COMMANDS)]
        alt = ['a%d ' % k for k in range(R.COMMANDS)]
        back = ['b%d ' % k for k in range(R.COMMANDS)]
        side = ['s%d ' % k for k in range(R.COMMANDS)]
        rising = [bytes([0, 0x40, 21, 0]), bytes([0, 0, 1, 0]), bytes([0x40, 0, 1, 1])]
        crouching = [bytes([0, 0x40, 21, 1]), bytes([0x40, 0x60, 1, 2])]
        entries = [self.entry([w + kick for w in up], demo=0), self.entry([w + kick for w in up], demo=1),
                   self.entry([w + kick for w in alt], demo=2), self.entry([kick] * R.COMMANDS, demo=3),
                   self.entry([w + kick for w in back], demo=4), self.entry([w + throw for w in side], demo=5),
                   self.entry([w + kick for w in side], demo=6)]
        demos = [([0, 2000, 0, 0, 0, 0, 0], 3, 0), ([0, 2000, 0, 0, 0, 0, 0], 3, 0), ([0, 2000, 0, 0, 0, 0, 0], 3, 0),
                 ([0, 2000, 0, 0, 0, 0, 0], 2, 3), ([0, 2000, 0, 0, 0, 1, 0], 2, 3),
                 ([0, 1500, 49153, 0, 0, 0, 0], 2, 3), ([0, 2000, 0, 0, 0, 0, 0], 2, 3)]
        data = movelist.write(entries, demos, rising + crouching)
        words = R.state_words([data])
        self.assertEqual(words['rising'], up)                  # (the words most such entries have)
        self.assertEqual(words['back'], back)
        self.assertEqual(words[('throw', 0, 3)], side)         # (a throw from the left side)
        self.assertEqual(set(words), {'rising', 'back', ('throw', 0, 3)})


if __name__ == '__main__':
    unittest.main()
