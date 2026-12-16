"""Unit tests of the converter's Tekken 7 projectile chains (convert/moveset.py PROJ_CONTACT, PROJ_AT_ONCE,
conv_projectile, conv_proj_cancels): a projectile turning into the next on its hit keeps its links, one hit each, joined
by TTT2's own contact tests, unless the definition names its move among the chains dealt at once (one projectile, the
links as its hits), on made-up tables.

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
SPAWN = 0x820b                                                     # Tekken 7's projectile spawn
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

    def spawner(self, *pis):
        """A move spawning projectiles pis (Tekken 7's 0x820b): its name Mz_<index>."""
        start = len(self.tables['extra_move_properties'])
        self.tables['extra_move_properties'] += [dict(frame=18, id=SPAWN, value=pi) for pi in pis] + [
            dict(frame=0, id=0, value=0)]
        self.tables['moves'].append(dict(extraprops=start))
        return self.move_name(len(self.tables['moves']) - 1)


def converter(k, game='t7', gauge=True, at_once=()):
    c = moveset.Converter.__new__(moveset.Converter)
    c.k, c.game, c.end, c.gauge = k, game, END7, gauge
    req, prop = {0: 0}, {SOUND: 0x81a0}
    c.req_map, c.prop_map = Map(req), Map(prop)
    c.usage = {'req': set(req.values()), 'prop': set(prop.values())}
    c.T = collections.defaultdict(list)
    c.T['cancels'].append(dict(direction=M.LIST_END))     # (a list before: 0 is no list in a projectile row)
    c.cache, c.stats, c.unmapped = {}, collections.Counter(), collections.Counter()
    c.defn, c.extra_index, c.hit_locations, c.opt_anims = Defn(), {}, {}, {}
    if at_once:
        c.defn = type('D', (), {'MOVESET': dict(Defn.MOVESET, projectile_chains_at_once=at_once)})()
    c.donor_sound = collections.defaultdict(set)
    c.known_sounds, c.effects, c.voice = set(), None, False
    c.conv_hitconds = lambda i: None if i is None else c.add('hit_conditions', dict(t7=i))
    c.chain_hitconds = lambda first, last: c.add('hit_conditions', dict(t7=first, last=last))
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


class AtOnce(unittest.TestCase):
    """PROJ_AT_ONCE: the chains of the moves a definition names are one projectile dealing the links' hits (on
    consecutive frames), with the last link's airborne hit conditions (chain_hitconds), and no turns."""

    def two_chains(self):
        """Shakunetsu's 3-link chain (spawned by one move) and a 5-link super (spawned by another)."""
        k, shak = Chains.shakunetsu(None)
        nxt = 0
        for n in range(4):                     # the super's links, the last first, turning on 784 (787: no test)
            nxt = k.projectile(k.links(((CONTACT,), 0x41, nxt), ((OTHER,), 0x41, nxt)) if nxt else None,
                               delay=7, hc=50 + 10 * (4 - n))
        super_ = k.projectile(k.links(((CONTACT,), 0x41, nxt), ((OTHER,), 0x41, nxt)), hits=10, hc=50)
        return k, shak, super_, k.spawner(shak), k.spawner(super_)

    def test_a_named_moves_chain_is_one_projectile_of_its_links_hits(self):
        k, shak, super_, shak_move, super_move = self.two_chains()
        c = converter(k, at_once=(super_move,))
        i = c.conv_projectile(super_)
        self.assertEqual(words(c, i)[4], 5)                     # the chain's five links (Tekken 7's 10: one each)
        self.assertEqual(words(c, i)[1], 0)                     # its own delay: the hits come on consecutive frames
        self.assertEqual(words(c, i)[20], 0)                    # no turn: its contact rows stay out (787: no test)
        self.assertEqual(c.T['hit_conditions'][words(c, i)[19]], dict(t7=50, last=90))   # the last link's air entries
        self.assertEqual(len(c.T['projectiles']), 1)             # (the links are not converted)
        self.assertEqual(c.stats['projectile chains dealt at once (PROJ_AT_ONCE)'], 1)
        self.assertEqual(c.stats['projectile cancel dropped: a contact row of a chain dealt at once (PROJ_AT_ONCE)'], 1)

    def test_the_other_chains_stay_link_by_link(self):
        """Akuma's Shakunetsu keeps Tekken 7's links 8 frames apart while his super is dealt at once."""
        k, shak, super_, shak_move, super_move = self.two_chains()
        c = converter(k, at_once=(super_move,))
        i = c.conv_projectile(shak)
        self.assertEqual(words(c, i)[4], 1)
        self.assertEqual(rows(c, i), [([(621, 0)], 0x40, 20), ([(622, 0)], 0x40, 20)])
        self.assertEqual(words(c, c.conv_projectile(super_))[4], 5)
        c = converter(k)                                         # nothing named: every chain link by link
        self.assertEqual(words(c, c.conv_projectile(super_))[4], 1)
        self.assertEqual(rows(c, c.conv_projectile(super_)), [([(620, 0)], 0x40, 60)])

    def test_the_chain_follows_hits_only(self):
        """784 (hit or blocked) and 785 (hit) turns are the chain's links; 786 (blocked), 787 not; a loop ends."""
        k = Projectiles()
        k.tables['projectiles'].append(dict(raw=bytes(168), cancel=None, hit_condition=None))
        a = k.projectile(None, hc=1)
        b = k.projectile(k.links(((BLOCKED,), 0x41, a), ((OTHER,), 0x41, a)), hc=2)
        first = k.projectile(k.links(((BLOCKED,), 0x41, a), ((HIT,), 0x41, b)), hc=3)
        c = converter(k)
        self.assertEqual(c.projectile_chain(first), [first, b])
        k.tables['cancels'][k.tables['projectiles'][b]['cancel']].update(req=k.req((CONTACT, 0)), move_id=first)
        self.assertEqual(c.projectile_chain(first), [first, b])  # (b back to the first: the chain ends)
        self.assertEqual(moveset.PROJ_HIT, {'t7': (784, 785), 't8': ()})

    def test_a_name_the_moveset_has_not_is_an_error(self):
        k, shak, super_, shak_move, super_move = self.two_chains()
        c = converter(k, at_once=(super_move, 'Mz_missing'))
        with self.assertRaises(ValueError):
            c.conv_projectile(super_)

    def test_the_definitions_name_their_moves(self):
        """Akuma's super and EX Shakunetsu, Geese's Double Reppuken (the moves spawning those chains)."""
        from ttt2char.characters import akuma, geese
        self.assertEqual(akuma.MOVESET['projectile_chains_at_once'], ('Ry_shinhadouken', 'Ry_ShadohEX'))
        self.assertEqual(geese.MOVESET['projectile_chains_at_once'], ('My_EX_SPReppuu',))


if __name__ == '__main__':
    unittest.main()
