"""Unit tests of the converter's Tekken 7 projectile chains (convert/moveset.py PROJ_CONTACT, conv_projectile,
conv_proj_cancels): a projectile turning into the next on its hit keeps its links, one hit each, joined by TTT2's own
contact tests, on made-up tables.

    python3 -m unittest -q tests/test_projectile_chains.py
"""
import collections
import os
import struct
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from ttt2char.convert import idmaps as M  # noqa: E402
from ttt2char.convert import moveset  # noqa: E402
from test_counted_holds import Source7, Map, Defn, reqs, END7  # noqa: E402

HIT, CONTACT, BLOCKED, OTHER, CLASH = 785, 784, 786, 787, 788      # Tekken 7's projectile contact tests
SOUND = 0x8261                                                     # an action the made-up id map knows


class Projectiles(Source7):
    def projectile(self, cancel, hits=1, delay=0, life=100, hc=None):
        """A projectile row (42 words: 6 delay, 9 hits, 10 life) with its cancel list and hit conditions."""
        v = [0] * 42
        v[6], v[9], v[10] = delay, hits, life
        self.tables['projectiles'].append(dict(raw=struct.pack('<42I', *v), cancel=cancel, hit_condition=hc))
        return len(self.tables['projectiles']) - 1

    def links(self, *rows):
        """A projectile cancel list of (requirement ids, option, the projectile it turns into) rows."""
        start = len(self.tables['cancels'])
        for ids, option, to in rows + (((0,), 0x50, 0),):
            req = self.req(*[(a, 0) for a in ids])
            self.tables['cancels'].append(dict(
                direction=M.LIST_END if option == 0x50 else 0, button=0, req=req, extradata=self.extra(0x80),
                win_start=1, win_end=32767, start_frame=1, move_id=to, option=option))
        return start


def converter(k, game='t7', gauge=True):
    c = moveset.Converter.__new__(moveset.Converter)
    c.k, c.game, c.end, c.gauge = k, game, END7, gauge
    req, prop = {0: 0}, {SOUND: 0x81a0}
    c.req_map, c.prop_map = Map(req), Map(prop)
    c.usage = {'req': set(req.values()), 'prop': set(prop.values())}
    c.T = collections.defaultdict(list)
    c.T['cancels'].append(dict(direction=M.LIST_END))     # (a list before: 0 is no list in a projectile row)
    c.cache, c.stats, c.unmapped = {}, collections.Counter(), collections.Counter()
    c.defn, c.extra_index, c.hit_locations, c.opt_anims = Defn(), {}, {}, {}
    c.donor_sound = collections.defaultdict(set)
    c.known_sounds, c.effects, c.voice = set(), None, False
    c.conv_hitconds = lambda i: None if i is None else c.add('hit_conditions', dict(t7=i))
    return c


def words(c, i):
    return struct.unpack('>34I', c.T['projectiles'][i]['raw'])


def rows(c, i):
    """A converted projectile's cancel rows: (requirement conditions, option, its target's Tekken 7 hit conditions)."""
    start = words(c, i)[20]
    if not start:
        return []
    out = []
    for r in c.T['cancels'][start:]:
        if r['direction'] == M.LIST_END:
            break
        target = c.T['hit_conditions'][words(c, r['move_id'])[19]]['t7'] if r['option'] & 0x40 else None
        out.append((reqs(c, r['req']), r['option'], target))
    return out


class Chains(unittest.TestCase):
    def shakunetsu(self):
        """Akuma's hcb+2: 1 -> 2 -> 3 on a hit (785) or a block (786); 787 and 788 too; the last ends on contact."""
        k = Projectiles()
        k.tables['projectiles'].append(dict(raw=bytes(168), cancel=None, hit_condition=None))     # (row 0: none)
        last = k.projectile(k.links(((HIT, 0x8002), 0x01, 0), ((BLOCKED, 0x8001), 0x01, 0)), delay=7, hc=30)
        mid = k.projectile(k.links(((HIT,), 0x41, last), ((BLOCKED,), 0x41, last), ((OTHER,), 0x41, last),
                                   ((CLASH,), 0x41, last)), delay=7, hc=20)
        first = k.projectile(k.links(((HIT,), 0x41, mid), ((BLOCKED,), 0x41, mid), ((OTHER,), 0x41, mid),
                                     ((CLASH,), 0x41, mid)), hits=10, hc=10)
        return k, first

    def test_every_link_is_its_own_projectile_of_one_hit_with_its_own_delay_and_hit_conditions(self):
        k, first = self.shakunetsu()
        c = converter(k)
        i = c.conv_projectile(first)
        self.assertEqual(rows(c, i), [([(621, 0)], 0x40, 20), ([(622, 0)], 0x40, 20)])
        j = c.T['cancels'][words(c, i)[20]]['move_id']
        self.assertEqual(rows(c, j), [([(621, 0)], 0x40, 30), ([(622, 0)], 0x40, 30)])
        last = c.T['cancels'][words(c, j)[20]]['move_id']
        self.assertEqual(rows(c, last), [])             # (its contact rows do nothing TTT2 has: left out)
        self.assertEqual([words(c, n)[4] for n in (i, j, last)], [1, 1, 1])      # (Tekken 7's 10: one hit)
        self.assertEqual([words(c, n)[1] for n in (i, j, last)], [0, 7, 7])      # the links' delay: 8 frames apart
        self.assertEqual(c.stats['projectile cancels into another projectile on its contact (PROJ_CONTACT)'], 4)
        self.assertEqual(c.stats['projectile cancel dropped: requirement'], 4)   # 787, 788: no TTT2 test
        self.assertEqual(c.stats['projectile cancel dropped: a contact row turning into nothing'], 2)

    def test_hit_or_blocked_is_620(self):
        k = Projectiles()
        k.tables['projectiles'].append(dict(raw=bytes(168), cancel=None, hit_condition=None))
        nxt = k.projectile(None, delay=7, hc=2)
        first = k.projectile(k.links(((CONTACT,), 0x41, nxt), ((OTHER,), 0x41, nxt)), hc=1)
        c = converter(k)
        self.assertEqual(rows(c, c.conv_projectile(first)), [([(620, 0)], 0x40, 2)])

    def test_contact_rows_keep_their_tests_and_turns_only(self):
        """Tekken 7's actions on a contact (0x8001 / 0x8002) are left out, and a row turning into nothing goes."""
        k = Projectiles()
        k.tables['projectiles'].append(dict(raw=bytes(168), cancel=None, hit_condition=None))
        nxt = k.projectile(k.links(((HIT, SOUND), 0x01, 0)), delay=7, hc=2)
        first = k.projectile(k.links(((HIT, SOUND), 0x41, nxt), ((BLOCKED, SOUND), 0x01, 0)), hc=1)
        c = converter(k, gauge=False)
        i = c.conv_projectile(first)
        self.assertEqual(rows(c, i), [([(621, 0)], 0x40, 2)])
        self.assertEqual(rows(c, c.T['cancels'][words(c, i)[20]]['move_id']), [])
        self.assertEqual(c.stats['projectile cancel dropped: a contact row turning into nothing'], 2)
        self.assertEqual(c.stats["projectile contact rows: Tekken 7's actions left out (PROJ_CONTACT)"], 1)

    def test_hits_stay_tekken_7s_without_a_gauge_and_tekken_8_has_no_contact_tests(self):
        k, first = self.shakunetsu()
        c = converter(k, gauge=False)
        self.assertEqual(words(c, c.conv_projectile(first))[4], 10)
        self.assertEqual(moveset.PROJ_CONTACT['t8'], {})
        self.assertEqual(sorted(moveset.PROJ_CONTACT['t7'].values()), [620, 621, 622])


if __name__ == '__main__':
    unittest.main()
