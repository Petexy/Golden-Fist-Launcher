"""Two Tekken 8 fighters' movesets as one (tekken8/merge.py), the command lists joined (convert/movelist.py joined),
the sound ids a merged fighter borrows (tekken8/voice.py borrowed_ids), a part bound in a clip's pose
(tekken8/model.py _rested) and a big section drawn in bands (convert/model.py bands), on made-up data.

    python3 -m unittest discover tools/characters/tests
"""
import os
import struct
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char import InputError                       # noqa: E402
from ttt2char.convert import movelist                 # noqa: E402
from ttt2char.tekken8 import merge, motbin, voice     # noqa: E402
from ttt2char.tekken8 import model as model8          # noqa: E402
from ttt2char.tekken8.city32 import city32            # noqa: E402
from test_tekken8_motbin import NULL, build, cancel, fields_bin, layout_names, move, requirement   # noqa: E402

GROUP, GROUP_END, LIST_END = 0x8012, 0x8013, 0x8000     # (the file's numbers; the reader's are 0x800B / 0x800C)
P = merge.PRESS
HIT = 44
BASE_ID, OWN_ID = 12, 117


def fighter(code, roster, names, cancels, groups, lists, requirements, hits=None):
    """A made-up fighter: names [(name, animation name)], cancels and groups (row bytes), lists {move: its cancel
    list's first row}, requirements (row bytes), hits (hit_hits' tables and {move: its hit-condition list}) ->
    motbin.read's moveset."""
    offs, block = layout_names(names)
    tables, of = hits or ({'hit_conditions': [struct.pack('<QIIQ', 0, 0, 0, NULL)]}, {})
    T = dict(tables, **{'requirements': requirements,
                        'cancel_extras': [struct.pack('<I', 0x80)],
                        'cancels': cancels, 'group_cancels': groups,
                        'moves': [move(offs[i][0], offs[i][1], anim=i, cancel_=lists.get(i),
                                       hit_condition=of.get(i, 0)) for i in range(len(names))]})
    data = build(T, [0] * 60, roster=roster, name_block=block)
    prot = [(city32(n), city32(a), 0, 0, roster * 0xFFFF + 1, city32(code.upper() + '_' + n)) for n, a in names]
    return motbin.read(data, fields_bin(data, prot), code)


def key(name):
    return 'key:%08x' % city32(name)


BASE_NAMES = [('Dvl_sKAM00_', 'dvl_stance'), ('Dj_A', 'dj_a'), ('Dj_B', 'dj_b')]
OWN_NAMES = [('Ang_sKAM00_', 'ang_stance'), ('Dj_A', 'dj_a'), ('Ang_A2', 'ang_a2'), ('Ang_U', 'ang_u'),
             ('Ang_U2', 'ang_u2'), ('Ang_U3', 'ang_u3')]


def hit_hits(damage, displacement, reaction_move, move_with_hits=1):
    """Hit tables: the list of every move (no hit) and one more (row 1) for move_with_hits: one row of that damage
    whose reaction pushes back by `displacement` and plays the move reaction_move on every side."""
    pushback = struct.pack('<HHIQ', 5, displacement, 0, NULL)
    reaction = struct.pack('<7Q6HIIH15HI', *([0] * 7 + [0] * 6 + [0, 0, 0] + [reaction_move] * 15 + [0]))
    return ({'hit_conditions': [struct.pack('<QIIQ', 0, 0, 0, NULL), struct.pack('<QIIQ', 0, damage, 0, 0)],
             'reactions': [reaction], 'pushbacks': [pushback]}, {move_with_hits: 1})


def base(hits=None):
    """The base: a stance whose command group has f+1 (Dj_A), and Dj_A's 1 on hit into Dj_B; one requirement list
    tests the fighter is itself (220)."""
    reqs = [requirement(1100),                                  # 0: (none)
            requirement(HIT), requirement(1100),                # 1: on hit
            requirement(220, BASE_ID), requirement(1100)]       # 3: is the base fighter
    cancels = [cancel(GROUP, 0), cancel(LIST_END, 0x8001),                                        # the stance's
               cancel(0, 2, button=P | 1, req=1, extra=0, start=10, end=20, frame=20),          # Dj_A's
               cancel(0x40, 1, button=P | 2, req=3, extra=0), cancel(LIST_END, 0x8001)]
    groups = [cancel(0x40, 1, button=P | 1, req=0, extra=0, start=1, end=32767, frame=1), cancel(GROUP_END, 0)]
    return fighter('dvl', BASE_ID, BASE_NAMES, cancels, groups, {0: 0, 1: 2}, reqs, hits)


def own(hits=None):
    """The fighter: his copy of the stance and of Dj_A, whose hit goes on by itself into Ang_A2 (no button); his own
    Ang_U, which goes on by itself into Ang_U2 and (a router) into Ang_U3."""
    reqs = [requirement(1100), requirement(HIT), requirement(1100)]
    cancels = [cancel(GROUP, 0), cancel(LIST_END, 0x8001),                                        # his stance's
               cancel(merge.NOT_BACK, 2, req=1, extra=0, start=1, end=20, frame=20),            # Dj_A's
               cancel(LIST_END, 0x8001),
               cancel(merge.NOT_BACK, 4, req=0, extra=0, start=10, end=10, frame=10),           # Ang_U's
               cancel(merge.NOT_BACK, 5, req=0, extra=0, start=2, end=2, frame=2),
               cancel(LIST_END, 0x8001)]
    groups = [cancel(0x40, 1, button=P | 1, req=0, extra=0), cancel(GROUP_END, 0)]
    return fighter('ang', OWN_ID, OWN_NAMES, cancels, groups, {0: 0, 1: 2, 3: 4}, reqs, hits)


SPEC = {'code': 'dvl', 'id': BASE_ID,
        'pairs': {key('Ang_sKAM00_'): key('Dvl_sKAM00_')},
        'roots': [key('Ang_U')],
        'drop': [(key('Ang_U'), key('Ang_U3'))],
        'extend': [(key('Dj_A'), key('Dj_A'), [(key('Ang_A2'), '2', None)])],
        'rows': [{'like': key('Dj_A'), 'input': 'f+2+3', 'to': key('Ang_U')}]}
LISTS = {c: 10 * (c + 1) for c in range(6)}                    # (the base bank's key list lengths)


def merged(spec=SPEC):
    return merge.merge(base(), own(), spec, LISTS, log=lambda s: None)


def rows(m, start, end):
    return [r for _, r in m.iter_list('cancels', start, lambda c: c['direction'] == end)]


class Inputs(unittest.TestCase):
    def test_parse(self):
        self.assertEqual(merge.parse_input('2+3'), (0, P | 6))
        self.assertEqual(merge.parse_input('d/f+1+4'), (0x8, P | 9))
        self.assertEqual(merge.parse_input('n+2+3'), (0x20, P | 6))
        self.assertEqual(merge.parse_input('U/F+2'), (0x200, P | 2))
        for bad in ('', '5', 'f', 'x+1', '1,2'):
            with self.assertRaises(ValueError):
                merge.parse_input(bad)

    def test_the_stick_alone(self):
        """'hold f' of a 'rows' rule: the direction, no button; only into a move."""
        self.assertEqual(merge.parse_row_input('hold f'), (0x40, 0))
        self.assertEqual(merge.parse_row_input('hold U/B'), (0x80, 0))
        self.assertEqual(merge.parse_row_input('f+1'), (0x40, P | 1))
        for bad in ('hold', 'hold ', 'hold x', 'hold f+1', 'f'):
            with self.assertRaises(ValueError):
                merge.parse_row_input(bad)

    def test_key(self):
        self.assertEqual(merge.key('key:0000ABCD'), 0xABCD)
        with self.assertRaises(ValueError):
            merge.key('Dj_A')


class Merge(unittest.TestCase):
    def setUp(self):
        self.m = merged()
        self.by = {mv['name_key']: i for i, mv in enumerate(self.m.tables['moves'])}

    def index(self, name):
        return self.by[city32(name)]

    def test_moves(self):
        """The base's moves first, as they are; then his own the rules reach (not his copies, not a dropped
        router's target)."""
        m = self.m
        self.assertEqual([mv['name_key'] for mv in m.tables['moves']],
                         [city32(n) for n, _ in BASE_NAMES] + [city32(n) for n in ('Ang_A2', 'Ang_U', 'Ang_U2')])
        self.assertEqual(m.added8, {2: 3, 3: 4, 4: 5})
        self.assertEqual(m.pairs8, {0: 0, 1: 1})
        self.assertEqual([mv['code8'] for mv in m.tables['moves']], ['dvl'] * 3 + ['ang'] * 3)
        self.assertEqual((m.code, m.character_id, m.prefixes8), ('ang', OWN_ID, ('Ang', 'Dvl')))

    def test_move_keys_by_fighter(self):
        """Each move's key is its own fighter's code's (movenames checks them per move)."""
        m = self.m
        for i, mv in enumerate(m.tables['moves']):
            name = (BASE_NAMES + OWN_NAMES[2:5])[i][0]
            self.assertEqual(mv['move_key'], city32(m.move_code(i).upper() + '_' + name))

    def test_banks_and_names_shifted(self):
        m, b = self.m, base()
        u = m.tables['moves'][self.index('Ang_U')]
        self.assertEqual(u['anim'], 3 + LISTS[0])             # (his clip 3, after the base's list 0)
        self.assertEqual(u['name'], own().tables['moves'][3]['name'] + b.name_block)
        self.assertEqual(m.name_block, b.name_block + own().name_block)
        self.assertEqual(m.name_lengths(self.index('Ang_U')), (len('Ang_U'), len('ang_u')))

    def test_owner_tests(self):
        """The base's tests of its own fighter test him (also in the copy the new row into Ang_U took of Dj_A's row
        into itself)."""
        m = self.m
        owner = [r for r in m.tables['requirements'] if r['condition'] == 220]
        self.assertEqual([r['param'] for r in owner], [OWN_ID, OWN_ID])

    def test_automatic_step_becomes_a_press(self):
        """Dj_A's list: a press of 2 (an action row setting a latch, its window to the step's last frame), then his
        automatic row testing that latch and its hit, then the base's rows as they were (after the new input of the
        rule 'rows': Dj_A enters Dj_A by a press too)."""
        m = self.m
        a = m.tables['moves'][self.index('Dj_A')]
        got = rows(m, a['cancel'], merge.LIST_END)
        new, press, step, follow, back, end = got
        self.assertEqual((new['direction'], new['button'], new['move_id']), (0x40, P | 6, self.index('Ang_U')))
        self.assertEqual((press['direction'], press['button'], press['move_id']), (0, P | 2, merge.STANCE))
        self.assertEqual(m.tables['cancel_extras'][press['extradata']]['value'], merge.ACTION)
        self.assertEqual((press['win_start'], press['win_end']), (1, 20))
        self.assertEqual(m.reqs(press['req']), [(merge.LATCH_SET, 1, 0, 0, 0)])
        self.assertEqual((step['direction'], step['button'], step['move_id']),
                         (merge.NOT_BACK, 0, self.index('Ang_A2')))
        self.assertEqual(m.reqs(step['req']), [(merge.LATCH_REQ, 1, 0, 0, 0), (HIT, 0, 0, 0, 0)])
        self.assertEqual((follow['button'], follow['move_id']), (P | 1, self.index('Dj_B')))
        self.assertEqual((back['button'], back['move_id']), (P | 2, self.index('Dj_A')))
        self.assertEqual(end['direction'], merge.LIST_END)

    def test_router_dropped(self):
        """Ang_U's automatic row into Ang_U3 is gone (and Ang_U3 not added); the one into Ang_U2 stays."""
        m = self.m
        u = m.tables['moves'][self.index('Ang_U')]
        targets = [r['move_id'] for r in rows(m, u['cancel'], merge.LIST_END) if r['direction'] != merge.LIST_END]
        self.assertEqual(targets, [self.index('Ang_U2')])

    def test_new_input_first_where_the_base_enters_the_move(self):
        """f+2+3 into Ang_U heads the list of every move entering Dj_A by a press, its own rows' or its command
        group's (the stance), its window and conditions those of that move's row into Dj_A; the group stays as it
        was, a move entering Dj_A by no press gets nothing."""
        m = self.m
        stance = m.tables['moves'][m.resolve_alias(merge.STANCE)]
        got = rows(m, stance['cancel'], merge.LIST_END)
        self.assertEqual([(r['direction'], r['button'], r['move_id']) for r in got],
                         [(0x40, P | 6, self.index('Ang_U')), (merge.GROUP, 0, 0), (merge.LIST_END, 0, 0x8001)])
        self.assertEqual((got[0]['win_start'], got[0]['win_end'], got[0]['start_frame']), (1, 32767, 1))
        self.assertEqual(m.reqs(got[0]['req']), [])
        group = [r for _, r in m.iter_list('group_cancels', 0, lambda c: c['direction'] == merge.GROUP_END)]
        self.assertEqual([(r['direction'], r['button'], r['move_id']) for r in group[:1]],
                         [(0x40, P | 1, self.index('Dj_A'))])
        a = rows(m, m.tables['moves'][self.index('Dj_A')]['cancel'], merge.LIST_END)
        self.assertEqual([q[:2] for q in m.reqs(a[0]['req'])], [(220, OWN_ID)])      # (its row into Dj_A's)
        for name in ('Dj_B', 'Ang_U', 'Ang_U2'):
            self.assertFalse(any(r['button'] == P | 6 for r in rows(m, m.tables['moves'][self.index(name)]['cancel'],
                                                                     merge.LIST_END)), name)

    def test_a_press_the_new_input_takes_from_the_base_is_logged(self):
        """A row of the base for the same press in a list the new input heads (Devil Jin's d/f+2+3 throw, his
        any+1+4 while walking) gives way to it: logged, unless it is false for him whatever happens (another
        fighter's own row, Heat)."""
        logs = []
        merge.merge(base(), own(), SPEC, LISTS, log=logs.append)
        self.assertIn('merge: f+2+3 -> #4 in 2 lists', logs)
        self.assertFalse(any('comes before' in s for s in logs))
        reqs = [requirement(1100), requirement(HIT), requirement(1100), requirement(220, BASE_ID), requirement(1100),
                requirement(220, 13), requirement(1100), requirement(1028, 1), requirement(1100)]
        cancels = [cancel(GROUP, 0),
                   cancel(0, 2, button=P | 6, req=0, extra=0, start=1, end=32767, frame=1),        # 2+3 -> Dj_B
                   cancel(0x40, 2, button=P | 6, req=5, extra=0, start=1, end=32767, frame=1),     # another's
                   cancel(0x40, 2, button=P | 6, req=7, extra=0, start=1, end=32767, frame=1),     # Heat
                   cancel(LIST_END, 0x8001),
                   cancel(0, 2, button=P | 1, req=1, extra=0, start=10, end=20, frame=20), cancel(LIST_END, 0x8001)]
        groups = [cancel(0x40, 1, button=P | 1, req=0, extra=0, start=1, end=32767, frame=1), cancel(GROUP_END, 0)]
        clash = fighter('dvl', BASE_ID, BASE_NAMES, cancels, groups, {0: 0, 1: 5}, reqs)
        logs = []
        merge.merge(clash, own(), SPEC, LISTS, log=logs.append)
        self.assertEqual([s for s in logs if 'comes before' in s],
                         ['merge: f+2+3 -> #4: in 1 of them it comes before a row into #2'])

    def test_links_inside(self):
        m = self.m
        n = {t: len(rows_) for t, rows_ in m.tables.items()}
        for t, rows_ in m.tables.items():
            for r in rows_:
                for name, link in merge.LINKS.get(t, ()):
                    v = r.get(name)
                    if v is None or link == 'move':
                        continue
                    self.assertLess(v, n[link], (t, name))
        for r in m.tables['cancels']:
            if r['direction'] == merge.GROUP:
                self.assertLess(r['move_id'], n['group_cancels'])
            elif r['move_id'] < 0x8000:
                self.assertLess(r['move_id'], n['moves'])

    def test_inputs_unchanged(self):
        b, o = base(), own()
        merge.merge(b, o, SPEC, LISTS, log=lambda s: None)
        self.assertEqual(b.tables, base().tables)
        self.assertEqual(o.tables, own().tables)

    def test_missing_move(self):
        spec = dict(SPEC, roots=[key('Nobody')])
        with self.assertRaises(InputError):
            merged(spec)
        spec = dict(SPEC, extend=[(key('Dj_A'), key('Dj_A'), [(key('Ang_U2'), '2', None)])])
        with self.assertRaises(InputError):           # (Dj_A has no row into Ang_U2)
            merged(spec)


class Copies(unittest.TestCase):
    """'copies': a second one of a move under a key of its own."""

    def test_a_copy_takes_its_own_input(self):
        spec = dict(SPEC, copies={'key:0000c0b1': key('Ang_U')},
                    rows=[{'into': key('Dj_A'), 'input': 'b+1', 'window': (1, 5, 1), 'to': 'key:0000c0b1'}])
        m = merge.merge(base(), own(), spec, LISTS, log=lambda s: None)
        by = {mv['name_key']: i for i, mv in enumerate(m.tables['moves'])}
        self.assertEqual(by[0xc0b1], len(m.tables['moves']) - 1)                    # (last: the others keep their places)
        first = rows(m, m.tables['moves'][by[city32('Dj_A')]]['cancel'], merge.LIST_END)[0]
        self.assertEqual(first['move_id'], by[0xc0b1])
        a, b = m.tables['moves'][by[city32('Ang_U')]], m.tables['moves'][by[0xc0b1]]
        # (the list too: SPEC's 'extend' rule into Ang_U is Ang_U's, a rule for the copy names the copy's key)
        self.assertEqual({k for k in a if a[k] != b[k]}, {'name_key', 'move_key', 'cancel'})

    def test_a_key_that_is_taken(self):
        with self.assertRaises(InputError):
            merge.merge(base(), own(), dict(SPEC, copies={key('Dj_A'): key('Ang_U')}), LISTS, log=lambda s: None)


class LateStick(unittest.TestCase):
    """A 'rows' rule whose input is a direction alone: a press whose stick comes after its buttons."""

    def merged(self, rule):
        return merge.merge(base(), own(), dict(SPEC, rows=[rule]), LISTS, log=lambda s: None)

    def test_first_in_the_move_for_its_window(self):
        m = self.merged({'into': key('Dj_A'), 'input': 'hold f', 'window': (1, 3, 1), 'to': key('Ang_U')})
        by = {mv['name_key']: i for i, mv in enumerate(m.tables['moves'])}
        first = rows(m, m.tables['moves'][by[city32('Dj_A')]]['cancel'], merge.LIST_END)[0]
        self.assertEqual((first['direction'], first['button'], first['move_id']), (0x40, 0, by[city32('Ang_U')]))
        self.assertEqual((first['win_start'], first['win_end'], first['start_frame']), (1, 3, 1))

    def test_not_from_the_stance(self):
        """(every step forward would be that move)"""
        with self.assertRaises(InputError):
            self.merged({'like': key('Dj_A'), 'input': 'hold f', 'to': key('Ang_U')})


class Retarget(unittest.TestCase):
    """'rows' with 'retarget': the base's rows into the move pressed with exactly that input go to the target, in
    place; its other inputs into the move stay."""

    def merged(self, rule, logs=None):
        spec = dict(SPEC, rows=[rule])
        return merge.merge(base(), own(), spec, LISTS, log=(logs.append if logs is not None else lambda s: None))

    def test_only_that_input_goes_to_the_target(self):
        logs = []
        m = self.merged({'like': key('Dj_A'), 'input': 'f+1', 'to': key('Ang_U'), 'retarget': True}, logs)
        by = {mv['name_key']: i for i, mv in enumerate(m.tables['moves'])}
        u, a = by[city32('Ang_U')], by[city32('Dj_A')]
        group = [r for _, r in m.iter_list('group_cancels', 0, lambda c: c['direction'] == merge.GROUP_END)]
        self.assertEqual([(r['direction'], r['button'], r['move_id']) for r in group[:1]], [(0x40, P | 1, u)])
        stance = rows(m, m.tables['moves'][m.resolve_alias(merge.STANCE)]['cancel'], merge.LIST_END)
        self.assertEqual(stance[0]['direction'], merge.GROUP)              # (no new row in the list)
        own_rows = rows(m, m.tables['moves'][a]['cancel'], merge.LIST_END)
        self.assertIn((0x40, P | 2, a), [(r['direction'], r['button'], r['move_id']) for r in own_rows])
        self.assertTrue(any(x.startswith('merge: f+1 -> ') and 'instead of' in x for x in logs), logs)

    def test_an_input_the_base_does_not_use_is_an_error(self):
        with self.assertRaises(InputError):
            self.merged({'like': key('Dj_A'), 'input': 'b+1', 'to': key('Ang_U'), 'retarget': True})


class CopiesHits(unittest.TestCase):
    """His copy of Dj_A (whose hit goes on into Ang_A2 by itself) hits otherwise than Devil Jin's: Angel Jin's d+1
    keeps them standing for the next hit, Devil Jin's knocks down. Once pressed, Dj_A hits as his copy does."""

    def merged(self, own_hits, base_hits=hit_hits(10, 0, 2)):
        return merge.merge(base(base_hits), own(own_hits), SPEC, LISTS, log=lambda s: None)

    def hit_list(self, m, i):
        return [([tuple(q[:2]) for q in m.reqs(h['req'])], h['damage'], h['reactions'])
                for h in merge._Rules(m, None, None, None, None, None).hit_rows(m.tables['moves'][i]['hit_condition'])]

    def test_his_hits_once_pressed(self):
        m = self.merged(hit_hits(12, 30, 5))                # (his reaction: Ang_U3, a move no rule reaches)
        by = {mv['name_key']: i for i, mv in enumerate(m.tables['moves'])}
        a = by[city32('Dj_A')]
        hits = self.hit_list(m, a)
        into = next(r for r in rows(m, m.tables['moves'][a]['cancel'], LIST_END) if r['move_id'] == by[city32('Ang_A2')])
        k = next(q[0] - merge.LATCH_REQ for q in m.reqs(into['req']) if q[0] != HIT)
        self.assertEqual([(reqs, damage) for reqs, damage, _ in hits], [([(merge.LATCH_REQ + k, 1)], 12), ([], 10)])
        theirs, mine = (m.tables['reactions'][r] for _, _, r in hits)
        self.assertEqual(theirs['default'], by[city32('Ang_U3')])       # (added for it)
        self.assertEqual(m.tables['pushbacks'][theirs['pb_front']]['displacement'], 30)
        self.assertEqual(mine['default'], by[city32('Dj_B')])
        self.assertEqual(m.tables['pushbacks'][mine['pb_front']]['displacement'], 0)

    def test_alike_hits_left_as_they_are(self):
        """His copy's hit rows do what Devil Jin's do (the same damage, pushback and reaction move): unchanged."""
        m = self.merged(hit_hits(10, 0, 1), hit_hits(10, 0, 1))   # (both react with Dj_A: his copy is Devil Jin's)
        a = m._by_key[city32('Dj_A')]
        self.assertEqual(m.tables['moves'][a]['hit_condition'], 1)
        self.assertEqual(self.hit_list(m, a), [([], 10, 0)])


LATE_NAMES = OWN_NAMES + [('Ang_Ac', 'ang_ac')]


def own_late(frames=(10, 12, 20), hits=None, switch=True, end=40):
    """The fighter for 'late': his Dj_A goes into his copy Ang_Ac at frame 1 with no input (switch; else with a
    press), whose hit (frames[0]..frames[1]) goes on into Ang_A2 at frames[2] by itself, and on block too; the move
    ends at `end`."""
    reqs = [requirement(1100), requirement(HIT), requirement(1100), requirement(47), requirement(1100)]
    first, last, frame = frames
    cancels = [cancel(GROUP, 0), cancel(LIST_END, 0x8001),                                        # his stance's
               cancel(0, 6, button=0 if switch else P | 4, req=0, extra=0, start=1, end=1, frame=1),   # Dj_A's
               cancel(LIST_END, 0x8001),
               cancel(merge.NOT_BACK, 4, req=0, extra=0, start=10, end=10, frame=10),           # Ang_U's
               cancel(merge.NOT_BACK, 5, req=0, extra=0, start=2, end=2, frame=2),
               cancel(LIST_END, 0x8001),
               cancel(merge.NOT_BACK, 2, req=1, extra=0, start=first, end=last, frame=frame),   # Ang_Ac's
               cancel(merge.NOT_BACK, 2, req=3, extra=0, start=first, end=last, frame=frame),
               cancel(LIST_END, 0x8001, frame=end)]
    groups = [cancel(0x40, 1, button=P | 1, req=0, extra=0), cancel(GROUP_END, 0)]
    return fighter('ang', OWN_ID, LATE_NAMES, cancels, groups, {0: 0, 1: 2, 3: 4, 6: 7}, reqs, hits)


LATE_SPEC = dict(SPEC, pairs={key('Ang_sKAM00_'): key('Dvl_sKAM00_'), key('Ang_Ac'): key('Dj_A')},
                 extend=[(key('Dj_A'), key('Ang_Ac'), [(key('Ang_A2'), '2', None)])], late=10)


class LatePresses(unittest.TestCase):
    """'late': a press after the hit still plays the step, at Tekken 8's frame, on the hit kept (51 / 49)."""

    def merged(self, spec=LATE_SPEC, **kw):
        m = merge.merge(base(kw.pop('base_hits', None)), own_late(**kw), spec, LISTS, log=lambda s: None)
        by = {mv['name_key']: i for i, mv in enumerate(m.tables['moves'])}
        return m, by

    def steps(self, m, by):
        a = m.tables['moves'][by[city32('Dj_A')]]
        got = [r for r in rows(m, a['cancel'], LIST_END) if r['direction'] != LIST_END]
        presses = [r for r in got if r['move_id'] == merge.STANCE and r['button']]
        into = [r for r in got if r['move_id'] == by[city32('Ang_A2')]]
        return presses, into

    def test_press_and_row_to_the_transition_on_the_kept_hit(self):
        m, by = self.merged()
        presses, into = self.steps(m, by)
        self.assertEqual([(r['button'], r['win_start'], r['win_end']) for r in presses], [(P | 2, 1, 22)])
        k = m.reqs(presses[0]['req'])[0][0] - merge.LATCH_SET
        self.assertEqual([(r['win_start'], r['win_end'], r['start_frame']) for r in into], [(10, 22, 20)] * 2)
        self.assertEqual([[q[:2] for q in m.reqs(r['req'])] for r in into],
                         [[(merge.LATCH_REQ + k // 3, 1), (51, 0)], [(merge.LATCH_REQ + k // 3, 1), (49, 0)]])

    def test_transition_later_than_the_hit_plus_late(self):
        """Tekken 8 goes on at frame 32 after a hit at 18-19: the press is taken to 31 (the step still at 32)."""
        m, by = self.merged(frames=(18, 19, 32), end=54)
        presses, into = self.steps(m, by)
        self.assertEqual(presses[0]['win_end'], 31)
        self.assertEqual({(r['win_start'], r['win_end'], r['start_frame']) for r in into}, {(18, 31, 32)})

    def test_not_past_the_move_end(self):
        m, by = self.merged(frames=(10, 12, 12), end=16)
        presses, into = self.steps(m, by)
        self.assertEqual(presses[0]['win_end'], 15)

    def test_several_inputs_each_a_press_of_its_own(self):
        spec = dict(LATE_SPEC, extend=[(key('Dj_A'), key('Ang_Ac'), [(key('Ang_A2'), ('2', '1'), None)])])
        m, by = self.merged(spec)
        presses, into = self.steps(m, by)
        self.assertEqual(sorted(r['button'] for r in presses), [P | 1, P | 2])
        latches = {r['button']: m.reqs(r['req'])[0][0] - merge.LATCH_SET for r in presses}
        tested = sorted(m.reqs(r['req'])[0][0] - merge.LATCH_REQ for r in into)
        self.assertEqual(tested, sorted([latches[P | 1] // 3] * 2 + [latches[P | 2] // 3] * 2))

    def test_without_late_presses_by_the_hit(self):
        spec = dict(LATE_SPEC)
        del spec['late']
        m, by = self.merged(spec)
        presses, into = self.steps(m, by)
        self.assertEqual(presses[0]['win_end'], 12)
        self.assertEqual({(r['win_start'], r['win_end']) for r in into}, {(10, 12)})
        self.assertEqual(sorted(m.reqs(r['req'])[1][0] for r in into), [HIT, 47])

    def hits(self, m, by):
        a = m.tables['moves'][by[city32('Dj_A')]]
        return [([tuple(q[:2]) for q in m.reqs(h['req'])], h['damage']) for h in
                merge._Rules(m, None, None, None, None, None).hit_rows(a['hit_condition'])]

    def test_his_copy_hits_whether_pressed_or_not_when_it_plays_from_frame_1(self):
        m, by = self.merged(hits=hit_hits(12, 30, 5, 6), base_hits=hit_hits(10, 0, 2))
        self.assertEqual(self.hits(m, by), [([], 12)])

    def test_a_copy_his_move_reaches_by_a_press_hits_once_pressed(self):
        m, by = self.merged(hits=hit_hits(12, 30, 5, 6), base_hits=hit_hits(10, 0, 2), switch=False)
        got = self.hits(m, by)
        self.assertEqual([d for _, d in got], [12, 10])
        self.assertEqual(got[1][0], [])


class JoinedLists(unittest.TestCase):
    def test_demos_follow_their_entries(self):
        def part(name, n):
            entries = [dict(strings=['T'] * 12, demo=0xFFFF, count=0, kind=movelist.KIND_TITLE, demo_kind=0,
                            icons=(0, 0))]
            entries += [dict(strings=[name] * 12, demo=k, count=1, kind=movelist.KIND_MOVE, demo_kind=1,
                             icons=(0, 0)) for k in range(n)]
            return entries, [([0] * 7, 2, 2 * k) for k in range(n)], [b'\1\0\0\0'] * (2 * n)
        one = movelist.joined([part('a', 2), None, part('b', 3)])
        count, demos = struct.unpack_from('>II', one, 8)
        self.assertEqual((count, demos), (7, 5))
        entries_at, demos_at = struct.unpack_from('>II', one, 20)
        got = [struct.unpack_from('>HH', one, entries_at + 92 * k + 64) for k in range(7)]
        self.assertEqual([d for d, _ in got], [0xFFFF, 0, 1, 0xFFFF, 2, 3, 4])
        firsts = [struct.unpack_from('>8HI', one, demos_at + 20 * k)[8] for k in range(5)]
        self.assertEqual(firsts, [0, 2, 4, 6, 8])
        self.assertIsNone(movelist.joined([None]))


class Bands(unittest.TestCase):
    def test_big_section_split_by_height(self):
        """A section with more triangles than one strip holds is drawn as bands of them by height, every triangle once;
        a small one stays as it is."""
        from ttt2char.convert import model
        n = model.MOST_TRIANGLES * 2 + 5
        pos = np.zeros((3 * n, 3))
        pos[:, 1] = np.repeat(np.random.default_rng(1).permutation(n), 3)
        big = {'material': 'body', 'pos': pos, 'tris': np.arange(3 * n).reshape(n, 3)}
        small = {'material': 'face', 'pos': pos, 'tris': big['tris'][:10]}
        out = list(model.bands([big, small]))
        self.assertEqual(len(out), 4)
        self.assertIs(out[3], small)
        self.assertTrue(all(len(p['tris']) <= model.MOST_TRIANGLES for p in out))
        self.assertEqual(sorted(np.concatenate([p['tris'][:, 0] for p in out[:3]]).tolist()),
                         big['tris'][:, 0].tolist())
        tops = [pos[p['tris'][:, 0], 1].max() for p in out[:3]]
        bottoms = [pos[p['tris'][:, 0], 1].min() for p in out[:3]]
        self.assertTrue(tops[0] < bottoms[1] and tops[1] < bottoms[2])


class BorrowedVoices(unittest.TestCase):
    def test_own_event_of_the_same_name(self):
        have = {'Play_ANG_Attack_M_002'}
        got = voice.borrowed_ids('ang', {1: 'Play_ANG_Attack_S_001'},
                                 [('dvl', {1: 'Play_DVL_Attack_S_009', 2: 'Play_DVL_Attack_M_002',
                                           3: 'Play_DVL_Attack_Line_004'}),
                                  ('dvs', {4: 'Play_DVS_Other_001', 2: 'Play_DVS_Attack_M_005'})],
                                 lambda n: n if n in have else None)
        self.assertEqual(got, {1: 'Play_ANG_Attack_S_001', 2: 'Play_ANG_Attack_M_002',
                               3: 'Play_DVL_Attack_Line_004', 4: 'Play_DVS_Other_001'})


class RestPose(unittest.TestCase):
    def test_joint_bound_in_its_rest(self):
        """A joint the rest pose turns (90 degrees about Z): the vertices it skins turn with it about the joint, the
        others stay; the part's skeleton gets the rest as its bind."""
        class Part:
            name = 'wings'
            skeleton = {'names': ['Root', 'Wing'], 'parents': [-1, 0],
                        'pose': np.array([[0, 0, 0, 1, 0, 0, 0, 1, 1, 1], [0, 0, 0, 1, 10, 0, 0, 1, 1, 1]], np.float64)}
        geo = {'positions': np.array([[20.0, 0, 0], [1.0, 0, 0]], np.float32),
               'normals': np.array([[1.0, 0, 0, 0], [1.0, 0, 0, 0]], np.float32),
               'tangents': np.array([[0, 1.0, 0, 1], [0, 1.0, 0, 1]], np.float32),
               'joints': np.array([[1], [0]]), 'weights': np.array([[255], [255]], np.uint8)}
        half = np.sqrt(0.5)
        part = Part()
        out = model8._rested(part, geo, ['Root', 'Wing'], {'Wing': (np.array([0, 0, half, half]), None)},
                             lambda s: None)
        np.testing.assert_allclose(out['positions'], [[10, 10, 0], [1, 0, 0]], atol=1e-4)
        np.testing.assert_allclose(out['normals'], [[0, 1, 0], [1, 0, 0]], atol=1e-5)
        np.testing.assert_allclose(part.skeleton['pose'][1, :4], [0, 0, half, half], atol=1e-6)
        self.assertIs(model8._rested(part, geo, ['Root', 'Wing'], {'Other': (None, None)}, lambda s: None), geo)

    def test_mirror(self):
        """A clip's joint is the mesh's mirrored in Y: rest_pose takes it back (a rotation's x and z, a place's y)."""
        np.testing.assert_array_equal(model8.MIRROR_Q * np.array([0.1, 0.2, 0.3, 0.9]), [-0.1, 0.2, -0.3, 0.9])
        np.testing.assert_array_equal(model8.MIRROR_T * np.array([19.8, -19.0, 6.0]), [19.8, 19.0, 6.0])


if __name__ == '__main__':
    unittest.main()
