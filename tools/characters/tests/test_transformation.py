"""The transformation's moves given to an added fighter (ttt2char.convert.transformation), on made-up tables and a
made-up motion pack (no game files needed).

    python3 -m unittest tests.test_transformation
"""
import collections
import os
import struct
import sys
import types
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import idmaps as M, tagsystem as TS, transformation as X  # noqa: E402
from ttt2char.movesets import TTT2, Moveset  # noqa: E402
from ttt2char.ttt2 import motion  # noqa: E402

CLIPS = [b'OUT-CLIP', b'IN-CLIP!', b'PUNCHES.', b'A BLOW..', b'OTHERS..']
STANCE, HUB_ALIAS = 0x8001, 0x802F


class Set(Moveset):
    """A made-up TTT2 moveset of the named moves."""

    def __init__(self, *names):
        self.game = 'ttt2'
        self.tables = {name: [] for name in TTT2}
        self.aliases = [0] * 56
        self.namebuf = bytearray(b'\0')
        self.req()                                                      # requirement 0: none
        self.hits()                                                     # hit list 0: hits nobody
        for name in names:
            self.add(name)

    def string(self, s):
        self.namebuf += s.encode() + b'\0'
        return len(self.namebuf) - len(s) - 1

    def add(self, name, **fields):
        row = {f: 0 for f, _, _, _ in TTT2['moves'][1]}
        row.update(name=self.string(name), anim_name=self.string('am_' + name), anim=0x8001, transition=STANCE,
                   voiceclip=None, extraprops=None, begin_props=None, end_props=None, hitbox=b'\0\0\0\0')
        row.update(fields)
        if 'cancel' not in fields:
            row['cancel'] = self.cancels()
        self.tables['moves'].append(row)
        return len(self.tables['moves']) - 1

    def index(self, name):
        return next(i for i in range(len(self.tables['moves'])) if self.move_name(i) == name)

    def req(self, *conditions):
        return TS.write(self.tables, 'requirements', [dict(condition=c, param=p) for c, p in conditions]
                        + [dict(condition=TS.TT_END, param=0)])

    def extra(self, value):
        self.tables['cancel_extras'].append(dict(value=value))
        return len(self.tables['cancel_extras']) - 1

    def cancels(self, *rows):
        base = dict(direction=0, button=0, req=0, extradata=self.extra(128), win_start=1, win_end=32767,
                    start_frame=1, move_id=STANCE, option=0)
        return TS.write(self.tables, 'cancels', [dict(base, **r) for r in rows] + [dict(base, direction=M.LIST_END)])

    def hits(self, *entries):
        return TS.write(self.tables, 'hit_conditions', [dict(req=r, damage=d, reactions=x) for r, d, x in entries]
                        + [dict(req=0, damage=0, reactions=None)])


def reference():
    """A fighter with the transformation, its tables full of other rows first (so that no index is right by luck)."""
    r = Set('Co_Stand', 'Co_Down', 'Co_Other')
    r.req((1, 2), (3, 4))
    r.extra(5)
    t = r.tables
    t['pushback_extras'] += [dict(value=n) for n in range(10)]
    t['pushbacks'] += [dict(duration=1, displacement=2, loops=1, extradata=0),
                       dict(duration=10, displacement=20, loops=3, extradata=4)]
    reaction = r.add(X.REACTION, cancel=r.cancels(dict(req=r.req((165, 4)))), voiceclip=TS.write(
        t, 'voiceclips', [dict(value=26), dict(value=0xFFFFFFFF)]))
    row = {f: 0 for f, _, _, _ in TTT2['reactions'][1]}
    row.update({f: 1 for f in X.PUSHBACKS}, **{f: reaction for f in X.REACTION_MOVES})
    row['downed'] = r.index('Co_Down')
    t['reactions'] += [dict(row), row]
    r.add(X.OUT, anim=0x4000, hit_condition=r.hits((0, 0, 1)),
          cancel=r.cancels(dict(extradata=r.extra(10240), req=r.req((46, 0))), dict(win_start=50, move_id=HUB_ALIAS)),
          extraprops=TS.write(t, 'extra_move_properties', [
              dict(frame=50, id=0x8244, value=100), dict(frame=0, id=0, value=0)]))
    r.add(X.IN, anim=0x4001)
    string, blow = X.PARTS
    r.add(string, anim=0x4002, transition=r.index('Co_Other'))
    r.add(blow, anim=0x4003, first_active=17, hit_condition=r.hits((0, 20, 1)),
          cancel=r.cancels(dict(move_id=r.index('Co_Other'))),          # (a move the donor does not have)
          extraprops=TS.write(t, 'extra_move_properties', [
              dict(frame=20, id=0x801D, value=9), dict(frame=0, id=0, value=0)]))
    r.add(X.HUB, cancel=r.cancels(dict(req=r.req((X.ENTRY_KIND, 1)), move_id=r.index('Co_Stand')),
                                  dict(req=r.req((X.ENTRY_KIND, X.KIND)), move_id=r.index(X.IN))))
    return r


def pack(clips=CLIPS):
    """A motion pack whose first item is a MOTA of the clips."""
    first = 0x14 + 4 * len(clips)
    offsets = [first + sum(len(c) for c in clips[:k]) for k in range(len(clips))]
    mota = b'MOTA' + bytes(8) + struct.pack('>II', len(clips), 0) + struct.pack('>%dI' % len(clips), *offsets)
    return motion.build_pack([mota + b''.join(clips), b'another item'])


class Converter:
    """What the copy takes from moveset.Converter: the donor's tables, grown."""

    def __init__(self, *names, rule=26):
        self.d = Set(*names)
        self.T = self.d.tables
        self.defn = types.SimpleNamespace(MOVESET={} if rule is None else {'transformation': rule})
        self.dn = {self.d.move_name(i): i for i in range(len(self.T['moves']))}
        self.extra_index = {x['value']: i for i, x in enumerate(self.T['cancel_extras'])}
        self.stats = collections.Counter()
        self.pack0_count, self.new_anims = 900, [b'his own']
        self.string, self.move_name = self.d.string, self.d.move_name

    def add(self, table, row):
        self.T[table].append(row)
        return len(self.T[table]) - 1


class Transformation(unittest.TestCase):
    def setUp(self):
        self.c = Converter('Co_Down', 'a', 'b', 'Co_Stand', X.HUB)
        c = self.c
        self.hub = c.T['moves'][c.dn[X.HUB]]
        self.hub['cancel'] = c.d.cancels(dict(req=c.d.req((X.ENTRY_KIND, 1)), move_id=c.dn['Co_Stand']))
        self.before = {name: [dict(row) for row in rows] for name, rows in c.T.items()}
        c.transformation_reference = reference(), pack()

    def made(self):
        X.apply(self.c)
        return {name: self.c.T['moves'][self.c.d.index(name)] for name in (X.OUT, X.IN, X.REACTION, *X.PARTS)}

    def test_only_for_a_definition_that_asks(self):
        c = Converter('Co_Stand', X.HUB, rule=None)
        X.apply(c)                                          # (no reference read either)
        self.assertEqual(len(c.T['moves']), 2)
        self.assertEqual(c.new_anims, [b'his own'])

    def test_clips_are_the_references(self):
        made = self.made()
        self.assertEqual(self.c.new_anims, [b'his own', *CLIPS[:4]])
        self.assertEqual([made[X.OUT]['anim'], made[X.IN]['anim'], made[X.REACTION]['anim']],
                         [0x4000 | 901, 0x4000 | 902, 0x8001])          # the shared one stays

    def test_last_clip_of_the_pack_ends_with_its_item(self):
        r, _ = self.c.transformation_reference
        self.c.transformation_reference = r, pack(CLIPS[:4])
        self.made()
        self.assertEqual(self.c.new_anims[-1], CLIPS[3])

    def test_lists_say_what_the_references_say(self):
        made, T = self.made(), self.c.T
        rows = TS.cancels(T, made[X.OUT]['cancel'])
        self.assertEqual([(TS.reqs(T, r['req']), T['cancel_extras'][r['extradata']]['value'], r['move_id'],
                           r['win_start']) for r in rows],
                         [([(46, 0)], 10240, STANCE, 1), ([], 128, HUB_ALIAS, 50), ([], 128, STANCE, 1)])
        self.assertEqual(TS.props(T, made[X.OUT]['extraprops']), [dict(frame=50, id=0x8244, value=100)])
        self.assertEqual(TS.voices(T, made[X.REACTION]['voiceclip']), [26, 0xFFFFFFFF])
        self.assertIsNone(made[X.OUT]['voiceclip'])
        self.assertEqual(made[X.IN]['hit_condition'], 0)

    def test_shock_wave_reaction(self):
        made, c = self.made(), self.c
        T = c.T
        hits = TS.hits(T, made[X.OUT]['hit_condition'])
        self.assertEqual(len(hits), 1)
        reaction = T['reactions'][hits[0]['reactions']]
        self.assertEqual(reaction['default'], c.d.index(X.REACTION))
        self.assertEqual(reaction['downed'], c.dn['Co_Down'])            # the donor's move of that name
        pushback = T['pushbacks'][reaction['pb_front']]
        self.assertEqual((pushback['duration'], pushback['displacement']), (10, 20))
        self.assertEqual([x['value'] for x in T['pushback_extras'][pushback['extradata']:][:pushback['loops']]],
                         [4, 5, 6])
        self.assertEqual(len(T['pushbacks']), 1)                        # one, for all seven fields

    def test_the_tag_throws_parts_come_bare(self):
        made, T = self.made(), self.c.T
        string, blow = (made[name] for name in X.PARTS)
        for part in (string, blow):
            rows = TS.cancels(T, part['cancel'])
            self.assertEqual([(r['direction'], r['move_id']) for r in rows], [(M.LIST_END, STANCE)])
            self.assertEqual((part['transition'], part['hit_condition']), (STANCE, 0))
        self.assertEqual((string['anim'], blow['anim']), (0x4000 | 903, 0x4000 | 904))
        self.assertEqual(blow['first_active'], 17)
        self.assertEqual(TS.props(T, blow['extraprops']), [dict(frame=20, id=0x801D, value=9)])

    def test_hub_gets_the_way_in_before_its_end(self):
        self.made()
        c, T = self.c, self.c.T
        rows = TS.cancels(T, self.hub['cancel'])
        self.assertEqual([r['direction'] for r in rows], [0, 0, M.LIST_END])
        self.assertEqual([TS.reqs(T, r['req']) for r in rows[:2]], [[(X.ENTRY_KIND, 1)], [(X.ENTRY_KIND, X.KIND)]])
        self.assertEqual([r['move_id'] for r in rows[:2]], [c.dn['Co_Stand'], c.d.index(X.IN)])

    def test_the_donors_rows_stay(self):
        self.made()
        for name, rows in self.before.items():
            now = [dict(row) for row in self.c.T[name][:len(rows)]]
            if name == 'moves':
                for row in now + rows:
                    row.pop('cancel')                                   # (the hub's list is a new one)
            self.assertEqual(now, rows, name)

    def test_refuses_what_it_does_not_know(self):
        self.c.transformation_reference = Set('Co_Stand', X.HUB), pack()
        with self.assertRaisesRegex(ValueError, 'not in TTT2 row 26'):
            X.apply(self.c)
        c = Converter('a', X.HUB)                                       # no Co_Down
        c.transformation_reference = reference(), pack()
        with self.assertRaisesRegex(ValueError, 'Co_Down'):
            X.apply(c)
        c = Converter('Co_Down', X.HUB, X.OUT)
        c.transformation_reference = reference(), pack()
        with self.assertRaisesRegex(ValueError, 'names'):
            X.apply(c)


if __name__ == '__main__':
    unittest.main()
