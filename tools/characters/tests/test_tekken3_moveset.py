"""Unit tests of ttt2char.tekken3.moveset3 (a Tekken 3 fighter grafted onto a TTT2 moveset) on made-up data: the
made-up D file and program of test_tekken3_moves, their rows converted to TTT2 rows (commands, who, groups,
sequences, requirements, the END), the learnt votes, the donor rows his own input answers, and the reaction a made-up
donor's rows give an attack (no game files and none of the games' numbers needed).

    python3 -m unittest tools/characters/tests/test_tekken3_moveset.py
"""
import collections
import os
import sys
import types
import unittest

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..'))
sys.path.insert(0, HERE)

from ttt2char.tekken3 import exe as X  # noqa: E402
from ttt2char.tekken3 import moves3  # noqa: E402
from ttt2char.tekken3 import moveset3 as G  # noqa: E402
from ttt2char.tekken3.moves3 import Ref  # noqa: E402
from test_tekken3_moves import CELL, D, FID, NONE, STAND, dfile, move, program, record, sample  # noqa: E402

ALWAYS = 0                                       # the made-up donor's requirement list [(0, 0)]


def cancel(cmd, move_id=10, req=0, param=0, who=0, flags=6, win=(1, 255), start=1):
    return X.Cancel(cmd, who, req, param, move_id, flags, win[0], win[1], start)


def bare(fighter, learnt=None):
    """A Graft3 with only the tables and state its list conversion needs (his own moves at 100 + index, his stance
    own move 0, his crouch the common file's move 0)."""
    g = object.__new__(G.Graft3)
    g.f, g.L, g.d = fighter, learnt or G.Learnt(), None
    g.T = {'requirements': [dict(condition=0, param=0), dict(condition=G.TT_END, param=0)],
           'cancel_extras': [dict(value=128)], 'input_sequences': [], 'inputs': [], 'group_cancels': [],
           'cancels': [], 'moves': []}
    g.req_index = G.Graft3._index_lists(g.T['requirements'], lambda r: r['condition'] == G.TT_END,
                                        lambda r: (r['condition'], r['param']))
    g.extra_index, g.extra_default = {128: 0}, {k: 0 for k in ('press', 'auto', 'end', 'group', 'dash', 'sequence')}
    g.seq_index, g.cache, g.victims, g.connects = {}, {}, {}, {}
    g.stats, g.dropped = collections.Counter(), collections.Counter()
    g.newidx = {Ref(False, i): 100 + i for i in range(len(fighter.own.moves))}
    g.stance, g.crouch = Ref(False, 0), Ref(True, 0)
    g.alloc_ok = g.linking = 0
    g.ref_victim, g.pool, g._pool, g.reaction_choice, g.dn_first = fighter, [], None, {}, {}
    g.borrowed, g._air, g.air_source = {}, {}, {}
    g._run_rows, g._run_answers, g.labels = None, {}, {}
    return g


def fighter():
    data, common, exe = sample()
    return moves3.Fighter(moves3.DFile(data), moves3.DFile(common), exe, CELL)


class CommandTest(unittest.TestCase):
    def test_directions(self):
        self.assertEqual(G.directions(STAND | 1), 0x70)                 # b, N, f
        self.assertEqual(G.directions(D(3) | 1), 0x8)                   # d/f
        self.assertEqual(G.directions(D(*range(1, 10)) | 1), 0)         # every direction: any
        self.assertEqual(G.directions(D(7, 8, 9)), 0x380)

    def test_buttons(self):
        self.assertEqual(G.buttons(STAND | 3), G.PRESS | 3)              # 1+2: a chord
        self.assertEqual(G.buttons(STAND | 0x10 | 3), G.ANY | 3)         # 1|2: either
        self.assertEqual(G.buttons(STAND | 0x10 | 1), G.PRESS | 1)       # one button: pressed
        self.assertEqual(G.buttons(D(2) | 0x10), 0)                      # a direction alone

    def test_window(self):
        self.assertEqual(G.window(moves3.OPEN_WINDOW), G.OPEN)
        self.assertEqual(G.window(30), 30)

    def test_requirements(self):
        self.assertEqual(G.requirement_rows(0, 0), [(0, 0)])
        self.assertEqual(G.requirement_rows(2, 1536), [(3, 1536)])
        self.assertEqual(G.requirement_rows(5, 1536), [(6, 1536)])
        self.assertEqual(G.requirement_rows(25, 1800), [(G.NEAR, 1800)])
        self.assertEqual(G.requirement_rows(36, 0), [(G.BACK_TURNED, 0)])
        self.assertEqual(G.requirement_rows(62, 0), [(G.SIDE[0], 0)])
        self.assertEqual(G.requirement_rows(65, 0), [(G.SIDE_AWAY[1], 0)])     # turned away: one condition
        self.assertIsNone(G.requirement_rows(48, 0))
        self.assertIsNone(G.requirement_rows(51, 0))                            # body contact: TTT2 has none

    def test_contact_requirements(self):
        # blocked and "touched no one by the last active frame": TTT2's own tests of the move's contact
        self.assertEqual(G.requirement_rows(26, 0), [(G.HIT, 0)])
        self.assertEqual(G.requirement_rows(27, 0), [(G.BLOCKED, 0)])
        self.assertEqual(G.requirement_rows(28, 0), [(G.WHIFF, 0)])
        self.assertEqual(len({G.HIT, G.BLOCKED, G.WHIFF}), 3)

    def test_opponent_requirements(self):
        # the opponent in the front quadrant: an angle, not the row's param (Tekken 3's rows give 0)
        self.assertEqual(G.requirement_rows(39, 0), [(G.IN_FRONT, G.FRONT_QUADRANT)])
        self.assertEqual(G.FRONT_QUADRANT, 0x10000 // 8)                        # a quarter turn, centred ahead
        # lying, not in the air, within the row's distance
        self.assertEqual(G.requirement_rows(55, 1800), [(G.DOWN_NEAR, 1800)])
        self.assertEqual(G.requirement_rows(55, 900), [(G.DOWN_NEAR, 900)])

    def test_ground_throws_keep_no_push(self):
        # a move with a row for the throw connecting on a lying opponent: no push sphere (the lying body would push
        # him out of his hand's reach); any other move keeps Tekken 3's mode
        rows = {Ref(False, 1): [2, 0], Ref(False, 2): [0, 12], Ref(False, 3): [17], Ref(False, 4): [18, 9]}
        g = object.__new__(G.Graft3)
        g.stats, g.no_push = collections.Counter(), set()
        g.f = types.SimpleNamespace(
            rows=lambda ref: [moves3.Row(types.SimpleNamespace(req=q), None) for q in rows[ref]],
            push_mode=lambda ref: 0x35)
        self.assertEqual([g.push_mode(Ref(False, k)) for k in (1, 2, 3, 4)], [0x35, G.NO_PUSH, G.NO_PUSH, 0x35])
        self.assertEqual(g.push_mode(Ref(False, 2)), G.NO_PUSH)                 # (asked again: counted once)
        self.assertEqual(g.no_push, {Ref(False, 2), Ref(False, 3)})             # the attempts ground_throw_twins takes
        self.assertEqual(G.NO_PUSH & 0xF, 0)                                    # mode 0: the sphere bits apply
        self.assertEqual(G.NO_PUSH >> 4, 0xFF)                                  # every one of the 8 spheres off
        self.assertEqual(G.LYING_THROWS, frozenset(k for k in G.THROW_CONNECTS
                                                   if 11 <= G.REQUIREMENT_RULES[k][0][0] <= 18))
        self.assertEqual(g.stats['ground throws without push spheres'], 2)

    def test_throw_states(self):
        # "my throw connected" by the opponent's state and side: TTT2's code is Tekken 3's + 1 (2..19 -> 3..20)
        self.assertEqual(G.THROW_CONNECTS, frozenset(range(2, 20)))
        self.assertEqual(G.requirement_rows(10, 1536), [(11, 1536)])           # lying, caught from the front
        self.assertEqual(G.requirement_rows(19, 900), [(20, 900)])
        self.assertEqual([G.throw_side(c) for c in (3, 4, 5, 6)], [3, 4, 5, 6])
        self.assertEqual([G.throw_side(c) for c in (11, 12, 13, 14, 19)], [3, 4, 5, 6, 3])

    def test_sequence_inputs(self):
        s = X.Sequence(12, (2, 3 | 1 << 8, 6 | 0x13 << 8))
        self.assertEqual(G.sequence_inputs(s), [(0x4, G.RELEASED), (0x8, 1), (0x40, G.ANY | 3)])
        self.assertEqual(G.sequence_inputs(X.Sequence(0, (6, 5, 6))),
                         [(0x40, G.RELEASED), (G.NEUTRAL, G.RELEASED), (0x40, G.RELEASED)])

    def test_hit_locations(self):
        self.assertEqual(G.hit_location(0), 0)
        self.assertEqual(G.hit_location(2), 5)          # the head slot -> ATAMA
        self.assertEqual(G.hit_location(11), 3)         # the pelvis -> KOSHI
        self.assertEqual(G.hit_location(23), 71)        # a point the program names -> a still point
        self.assertIsNone(G.hit_location(40))

    def test_steps(self):
        f = fighter()
        self.assertEqual(G.t3_step(f, cancel(STAND | 1)), ('p', 5, 1))
        self.assertEqual(G.t3_step(f, cancel(STAND | 0x13)), ('p', 5, 1))
        self.assertEqual(G.t3_step(f, cancel(D(2, 3) | 8)), ('p', 2, 8))
        self.assertEqual(G.t3_step(f, cancel(X.DASH)), ('d', 6))
        self.assertEqual(G.t3_step(f, cancel(0x10)), 'auto')
        self.assertIsNone(G.t3_step(f, cancel(D(2))))
        self.assertEqual(G.t3_step(f, cancel(0xC00E)), ('s', ((2, 0), (3, 0), (6, 1))))
        ranks = [G.step_rank(s) for s in ('auto', ('p', 5, 1), ('p', 5, 3), ('p', 2, 1), ('d', 6))]
        self.assertEqual(ranks, sorted(ranks))


    def test_recoil_keeps_the_push_mode(self):
        # a recoil on a block (every row into it tests the block) from moves of one mode with spheres off keeps that
        # mode; a recoil some other row goes to, from a mode with every sphere on or from moves of two modes, or one
        # whose own mode is not 0 keeps its own (made-up moves: rows (requirement, target global id) by move)
        rows = {Ref(False, 1): [(27, 2)], Ref(False, 2): [], Ref(False, 3): [(27, 4)], Ref(False, 4): [],
                Ref(False, 5): [(0, 4), (27, 6)], Ref(False, 6): [], Ref(False, 7): [(27, 8)],
                Ref(False, 8): [], Ref(True, 0): [(27, 8)]}
        modes = {Ref(False, 1): 0xF00, Ref(False, 3): 0xF00, Ref(False, 5): 0x0, Ref(False, 7): 0xF00,
                 Ref(True, 0): 0xF70}
        g = object.__new__(G.Graft3)
        g.stats, g._into = collections.Counter(), None
        g.f = types.SimpleNamespace(
            rows=lambda ref: [moves3.Row(X.Cancel(0, 0, q, 0, t, 6, 1, 255, 1), None) for q, t in rows[ref]],
            refs=lambda: [r for r in rows if not r.common], common=types.SimpleNamespace(moves=[0]),
            target=lambda gid: Ref(False, gid), push_mode=lambda ref: modes.get(ref, 0))
        self.assertEqual(g.recoil_push_mode(Ref(False, 2), 0), 0xF00)          # m1's block recoil
        self.assertEqual(g.recoil_push_mode(Ref(False, 4), 0), 0)              # also the always row of m5
        self.assertEqual(g.recoil_push_mode(Ref(False, 6), 0), 0)              # from every sphere on
        self.assertEqual(g.recoil_push_mode(Ref(False, 8), 0), 0)              # from two modes
        self.assertEqual(g.recoil_push_mode(Ref(False, 2), 0x35), 0x35)        # its own mode is not 0
        self.assertEqual(g.stats['recoils on a block keeping the push mode of the move blocked'], 1)


class ListTest(unittest.TestCase):
    def setUp(self):
        self.f = fighter()
        self.g = bare(self.f)

    def test_stance_list(self):
        rows = self.g.conv_list(Ref(False, 0))
        self.assertEqual([(r['direction'], r['button'], r['move_id']) for r in rows],
                         [(0x70, G.PRESS | 1, 101), (G.GROUP, 0, 0), (G.DASH_FORWARD, 0, 101),
                          (G.LIST_END, 0, G.STANDING)])
        first, dash, end = rows[0], rows[2], rows[3]
        self.assertEqual((first['req'], first['win_start'], first['win_end'], first['start_frame']),
                         (ALWAYS, 1, G.OPEN, 1))
        self.assertEqual(G.tagsystem.reqs(self.g.T, dash['req']), [(G.NEAR, 1800)])
        self.assertEqual((end['win_start'], end['win_end'], end['start_frame']), (0, 0, 0))
        self.assertEqual(self.g.dropped['row: for other fighters'], 2)        # d+2 here, u+3 in the group

    def test_group(self):
        self.g.conv_list(Ref(False, 0))
        group = self.g.T['group_cancels']
        self.assertEqual([(r['direction'], r['button'], r['move_id']) for r in group],
                         [(0x2, G.PRESS | 4, G.CROUCHING), (0x100, G.PRESS | 8, 103), (G.GROUP_END, 0, 0)])
        self.assertEqual(self.g.conv_group(5), 0)                              # converted once

    def test_jab_list(self):
        rows = self.g.conv_list(Ref(False, 1))
        auto, either, end = rows
        self.assertEqual((auto['direction'], auto['button'], auto['win_start'], auto['win_end'], auto['move_id']),
                         (0, 0, 8, 10, 102))
        self.assertEqual(G.tagsystem.reqs(self.g.T, auto['req']), [(G.HIT, 0)])
        self.assertEqual((either['direction'], either['button']), (0x70, G.ANY | 3))
        self.assertEqual((end['win_start'], end['win_end'], end['move_id']), (30, G.OPEN, G.STANDING))

    def test_learnt_extradata(self):
        L = G.Learnt()
        L.extradata[('press', 0x0E)][150] += 2
        g = bare(self.f, L)
        either = g.conv_list(Ref(False, 1))[1]
        self.assertEqual(g.T['cancel_extras'][either['extradata']]['value'], 150)
        end = g.conv_list(Ref(False, 1))[2]
        self.assertEqual(g.T['cancel_extras'][end['extradata']]['value'], 128)      # nothing learnt: the donor's

    def test_blocked_recoil_takes_ttt2s_value(self):
        # a row on a block (Tekken 3's 27) into another clip whose learnt value TTT2's recoils on a block never have
        # (the automatic rows' 0x401 without the frame count: 0x1) takes the value most of them have; one they have
        # stays; rows on no block, and nothing learnt about blocks, keep theirs (made-up values)
        L = G.Learnt()
        L.extradata[('auto', 6)][0x401] += 3
        g = bare(self.f, L)
        value = lambda row: g.T['cancel_extras'][row['extradata']]['value']
        self.assertEqual(value(g.conv_row(cancel(moves3.ANY_OF, req=27))), 0x1)        # nothing learnt about blocks
        L.blocked.update({0x80: 5, 0x182: 2})
        self.assertEqual(L.blocked_extra(), 0x80)
        self.assertEqual(value(g.conv_row(cancel(moves3.ANY_OF, req=27))), 0x80)
        self.assertEqual(value(g.conv_row(cancel(moves3.ANY_OF))), 0x1)                # no block
        L.extradata[('auto', 6)][0x182] += 9
        self.assertEqual(value(g.conv_row(cancel(moves3.ANY_OF, req=27))), 0x182)      # TTT2's recoils have it
        self.assertEqual(g.stats["rows on a block into another clip: TTT2's value for a recoil"], 1)

    def test_learn_blocked_recoils(self):
        # TTT2's automatic rows on a block into a move of another clip vote their value; into the same clip, the
        # stance or the crouch, a press or another requirement do not (a made-up TTT2 moveset)
        T = {'requirements': [dict(condition=G.BLOCKED, param=0), dict(condition=G.TT_END, param=0),
                              dict(condition=0, param=0), dict(condition=G.TT_END, param=0)],
             'cancel_extras': [dict(value=0x80), dict(value=0x401), dict(value=0x99)],
             'group_cancels': [], 'moves': [dict(anim=k, cancel=None) for k in (0, 1, 2, 3, 0)]}
        row = lambda d, b, req, ex, t: dict(direction=d, button=b, req=req, extradata=ex, move_id=t)
        T['cancels'] = [row(0, 0, 0, 0, 1), row(0, 0, 0, 1, 4), row(0, 0, 0, 2, G.STANDING),
                        row(0, 0, 0, 2, G.CROUCHING), row(0, G.PRESS | 1, 0, 2, 1), row(0, 0, 2, 2, 1),
                        row(G.LIST_END, 0, 2, 2, 0)]
        T['moves'][0]['cancel'] = 0
        m = types.SimpleNamespace(tables=T, aliases=[0, 2, 3])          # (the stance move 2, the crouch move 3)
        L = G.Learnt()
        L.add_blocked(m, G.MR.Walk(T, m.aliases))
        self.assertEqual(dict(L.blocked), {0x80: 1})

    def test_turned_to_him(self):
        # a row that keeps the facing (mode 6) into an attack, from a move that keeps turning to the opponent: the
        # learnt value of a row that aims (made-up values)
        L = G.Learnt()
        L.extradata[('press', moves3.KEEP_AIM)][0x80] += 3
        L.extradata[('press', moves3.AIM_MODE)][0x182] += 3
        g = bare(self.f, L)
        value = lambda row: g.T['cancel_extras'][row['extradata']]['value']
        self.assertEqual(value(g.conv_list(Ref(False, 0))[0]), 0x182)               # stance: 1 -> jab
        self.assertEqual(value(g.conv_row(cancel(STAND | 1), Ref(False, 1))), 0x80)  # from the jab: kept
        self.assertEqual(value(g.conv_row(cancel(STAND | 1), group=5)), 0x182)       # a group the stance calls
        # (and the stance's f,f row into the jab)
        self.assertEqual(g.stats['rows from a move that keeps facing the opponent into an attack: turned to him'], 3)

    def test_jump_takes_the_donor_jump_value(self):
        # a row that turns him to the opponent into a jump (jumps_aimed) takes the donor stance's value for a jump of
        # its input (made-up values); other inputs and other rows keep theirs
        g = self.g
        g.jump_extra = {(0x70, G.PRESS | 1): 0x219}
        value = lambda row: g.T['cancel_extras'][row['extradata']]['value']
        self.f.jumps_aimed = lambda r: r.move == 10
        self.assertEqual(value(g.conv_row(cancel(STAND | 1), Ref(False, 1))), 0x219)
        self.assertEqual(value(g.conv_row(cancel(STAND | 2), Ref(False, 1))), 128)          # no such jump: the donor's
        self.assertEqual(value(g.conv_row(cancel(STAND | 1, move_id=11), Ref(False, 1))), 128)   # not a jump
        self.assertEqual(g.stats["rows into a jump that turns him to the opponent: the donor stance's jump value"], 1)

    def test_capture_only_on_throw_connects(self):
        # the learnt 'auto' value is the capture (a throw pair's row): a walk or follow-up row gets the next one, a
        # throw-connect row into a connect with a victim the donor's capture, one into a move without a victim not
        L = G.Learnt()
        L.extradata[('auto', 6)].update({0x1234: 9, 0x9234: 2, 0x401: 1})
        g = bare(self.f, L)
        g.capture = 0x1234
        value = lambda row: g.T['cancel_extras'][row['extradata']]['value']
        # (rows of no known move: the next move plays its own clip, the frame count is not kept: 0x401 -> 0x1)
        self.assertEqual(value(g.conv_row(cancel(moves3.ANY_OF))), 0x1)
        self.assertEqual(value(g.conv_row(cancel(STAND))), 0x1)                       # a direction row
        self.assertEqual(value(g.conv_row(cancel(moves3.ANY_OF, req=2, param=1536))), 0x1)     # no victim
        self.assertEqual(g.stats['throw-connect rows into a move with no victim: no capture'], 1)
        g.connects[self.f.target(10)] = 0
        row = g.conv_row(cancel(moves3.ANY_OF, req=2, param=1536))
        self.assertEqual(value(row), 0x1234)
        self.assertEqual(G.tagsystem.reqs(g.T, row['req']), [(3, 1536)])
        g.capture = None                                                          # no donor capture: learnt
        self.assertEqual(value(g.conv_row(cancel(moves3.ANY_OF))), 0x1234)

    def test_sequence_row(self):
        row = self.g.conv_row(cancel(0xC00E))
        self.assertEqual(row['direction'], G.SEQ0)
        s = self.g.T['input_sequences'][0]
        self.assertEqual((s['window'], s['amount']), (12, 3))
        self.assertEqual([(x['direction'], x['button']) for x in self.g.T['inputs']],
                         [(0x4, G.RELEASED), (0x8, G.RELEASED), (0x40, G.PRESS | 1)])
        self.assertEqual(self.g.conv_row(cancel(0xC00E))['direction'], G.SEQ0)       # the same sequence again
        self.assertEqual(len(self.g.T['input_sequences']), 1)

    def test_dropped_rows(self):
        self.assertIsNone(self.g.conv_row(cancel(STAND | 1, req=48)))
        self.assertIsNone(self.g.conv_row(cancel(STAND | 1, move_id=5)))                # gid 5: not in his map
        self.assertIsNone(self.g.conv_row(cancel(0xC010)))                              # no such sequence
        self.assertEqual(sum(self.g.dropped.values()), 3)

    def test_unconverted_common_move(self):
        self.g.stance = self.g.crouch = None
        self.assertIsNone(self.g.target(40))                     # not while linking: not converted
        self.assertEqual(self.g.stats['common-file moves converted (his rows go on to them)'], 0)


class KeepFrameTest(unittest.TestCase):
    """A row keeps the frame count (KEEP_FRAME) only into a move of the same clip (a string's part of one clip goes
    on in it; a jump's kick or the stance's jump play their own clip from its first frame)."""

    def setUp(self):
        self.f = fighter()
        clips = {0: 'a', 1: 'b', 2: 'b', 3: 'c'}                 # the jab and its second hit: one clip
        self.f.anim_ref = lambda ref: types.SimpleNamespace(key=clips[ref.index])
        L = G.Learnt()
        L.extradata[('press', 0x0E)][0x401] += 1
        self.g = bare(self.f, L)

    def value(self, row):
        return self.g.T['cancel_extras'][row['extradata']]['value']

    def test_same_clip_keeps_the_frame(self):
        r = cancel(STAND | 0x10 | 3, move_id=11, flags=0x0E)
        self.assertEqual(self.value(self.g.conv_row(r, Ref(False, 1))), 0x401)     # jab -> its second hit
        self.assertEqual(self.value(self.g.conv_row(r, Ref(False, 0))), 0x1)       # stance -> another clip
        self.assertEqual(self.value(self.g.conv_row(r)), 0x1)                      # a group's row: unknown
        self.assertEqual(self.value(self.g.conv_row(cancel(STAND | 0x10 | 3, move_id=12, flags=0x0E),
                                                   Ref(False, 1))), 0x1)          # jab -> the victim's clip

    def test_timeline_mode_keeps_the_frame(self):
        L = G.Learnt()
        L.extradata[('auto', 0x02)][0x401] += 1
        g = bare(self.f, L)
        value = lambda row: g.T['cancel_extras'][row['extradata']]['value']
        r = cancel(0x10, move_id=12, flags=0x02, win=(10, 24), start=10)        # mode 2 from frame 10: kept
        self.assertEqual(value(g.conv_row(r, Ref(False, 0))), 0x401)
        r = cancel(0x10, move_id=12, flags=0x0C, win=(10, 24), start=10)        # a restarting mode
        self.assertEqual(value(g.conv_row(r, Ref(False, 0))), 0x1)

    def test_list_rows_know_their_move(self):
        rows = self.g.conv_list(Ref(False, 1))
        self.assertEqual(self.value(rows[1]), 0x401)                               # 1|2 -> the second hit
        self.assertTrue(self.g.same_clip(Ref(False, 1), 11))
        self.assertFalse(self.g.same_clip(None, 11))
        self.assertFalse(self.g.same_clip(Ref(False, 1), 5))                      # not in his map


class HalfTurnTest(unittest.TestCase):
    """A row with Tekken 3's half-turn bit gives TTT2's (TURN_ROW) and no other row does, whatever was learnt; a move
    whose END record turns hands its clip off with the half mark (handoff_next)."""

    def setUp(self):
        M = types.SimpleNamespace
        moves = {i: M(transition=10, raw=bytes(64)) for i in range(6)}     # 0 the stance, back to it at the END
        moves[1].transition = 13                                  # a roll ending turned (END bit 7) into 3
        raw = bytearray(64)
        raw[0x12:0x14] = (0x4000).to_bytes(2, 'little')
        moves[2] = M(transition=14, raw=bytes(raw))              # a throw ending a quarter round turned into 4
        moves[5].transition = 15                                  # back into its own clip: no hand-off
        self.lists = {1: [cancel(X.END, 13, flags=moves3.ROW_TURN | 0x0B, win=(0, 0))],
                      2: [cancel(X.END, 14, flags=0x06, win=(24, 255))],
                      3: [cancel(X.END, 10, flags=0x06)], 5: [cancel(X.END, 15, flags=moves3.ROW_TURN | 0x0B)]}
        Clip = collections.namedtuple('Clip', 'key')
        f = M(move=lambda r: moves[r.index], end_row=lambda r: self.lists[r.index][-1],
              target=lambda g: Ref(False, g - 10) if 10 <= g < 16 else None,
              anim_ref=lambda r: Clip('o%03d' % r.index), animations={Clip('o%03d' % i): M(frames=30) for i in moves})
        self.g = object.__new__(G.Graft3)
        self.g.f, self.g.stance, self.g.crouch, self.g.victims = f, Ref(False, 0), Ref(True, 0), {}

    def test_handoff_next(self):
        self.assertEqual(self.g.handoff_next(Ref(False, 1)), ('o003', None, 0, True))
        self.assertEqual(self.g.handoff_next(Ref(False, 2)), ('o004', 24, 0x4000, False))    # it ends on 24
        self.assertIsNone(self.g.handoff_next(Ref(False, 3)))                         # no turn
        self.assertIsNone(self.g.handoff_next(Ref(False, 5)))                         # the same clip
        self.g.victims = {Ref(False, 1): 0}
        self.assertIsNone(self.g.handoff_next(Ref(False, 1)))                         # TTT2's down move follows

    def test_turn_bit_follows_tekken3(self):
        L = G.Learnt()
        L.extradata[('auto', 0x0B)][0x8219] += 3                 # learnt with the bit: a row without one drops it
        L.extradata[('auto', 0x8B)][0x80] += 3                   # learnt without: a turning row gets it
        g = bare(fighter(), L)
        value = lambda flags: g.T['cancel_extras'][g.conv_row(cancel(0x10, flags=flags))['extradata']]['value']
        self.assertEqual(value(0x0B), 0x219)
        self.assertEqual(value(0x8B), 0x8080)
        self.assertEqual(g.stats['cancel extradata: half turn taken off (Tekken 3\'s row has none)'], 1)
        self.assertEqual(g.stats['cancel extradata: half turn set as Tekken 3\'s row has it'], 1)


class VictimHandoffTest(unittest.TestCase):
    """A victim clip (HARA_ROT1 upright, as every converted clip) ending in a TTT2 down move (HARA_ROT1 lying): its
    tail is re-split so that HARA_ROT1 is the next's when the game's pre-blend starts, the drawn body unchanged; a clip
    whose HARA_ROT1 already lies as the next's is left as it is."""

    def setUp(self):
        import numpy as np
        from test_retarget import RT, lying_next, smooth_values, ttt2_bon
        from ttt2char.ttt2 import animation
        self.np, self.RT, self.A = np, RT, animation
        self.sk = RT.ttt2_skeleton(ttt2_bon())
        v = smooth_values(40)
        v[:, 3] = 0.0
        v[:, 2, 2] = 0.0                                # no turn: the facing the next lies in is his
        v[:, 6] = RT.SPINE_PARAMETER
        self.data = RT.encode(v)
        self.v = animation.decode(self.data, '>')['values'].astype(np.float64)
        self.nxt = lying_next(self.sk, self.v)

    def preblend_gap(self, values, nxt):
        """Degrees between MUNE1's / KOSHI's world after the game's pre-blend from the clip's last frame and as the
        next move starts (the larger)."""
        from test_retarget import preblend_end
        return max(float(self.RT.angle(a, b)) for a, b in preblend_end(values, nxt))

    def test_resplit(self):
        np, RT = self.np, self.RT
        out = G.victim_handoff(self.data, self.nxt, self.A.COMPRESSED)
        self.assertIsNotNone(out)
        w = self.A.decode(out, '>')['values'].astype(np.float64)
        self.assertEqual(w.shape, self.v.shape)
        W0, P0 = RT.pose(self.sk, self.v, root_motion=False)
        W1, P1 = RT.pose(self.sk, w, root_motion=False)
        self.assertLess(RT.angle(W1[:, 1:22], W0[:, 1:22]).max(), 0.1)           # the drawn body (degrees)
        self.assertLess(np.abs(P1 - P0).max(), 5.0)                               # (mm)
        self.assertLess(self.preblend_gap(w, self.nxt), 0.5)        # the pre-blend lands on the next's pose
        self.assertGreater(self.preblend_gap(self.v, self.nxt), 10.0)  # (which it did not: the sit-up)

    def test_ends_early(self):
        np, RT = self.np, self.RT
        from test_retarget import lying_next
        nxt = lying_next(self.sk, self.v[:31])                     # his move leaves the clip on frame 30
        out = G.victim_handoff(self.data, nxt, self.A.COMPRESSED, end=30)
        w = self.A.decode(out, '>')['values'].astype(np.float64)
        H = self.A.local_rotation(w[:, 3])
        start = 30 - 1 - RT.PREBLEND
        self.assertLess(float(RT.angle(H[start:31], H[start]).max()), 0.5)       # settled as the pre-blend starts
        self.assertGreater(float(RT.angle(H[start - 5], H[start])), 1.0)        # (and not long before)
        self.assertLess(self.preblend_gap(w[:31], nxt), 10.0)                     # (90 without)
        self.assertGreater(self.preblend_gap(self.v[:31], nxt), 45.0)

    def test_no_resplit(self):
        lying = self.nxt.copy()
        lying[:] = self.v[-1]                                       # the next's frame 0 is his last: nothing to do
        self.assertIsNone(G.victim_handoff(self.data, lying, self.A.COMPRESSED))


class LyingThrowTest(unittest.TestCase):
    """Ground throws: the other way up's codes the opposite side's and turned by the row; a victim clip starts lying as
    the down move he is caught in (HARA_ROT1 alone re-split) and hands off to the down move it ends as, turned half
    round by the row when it lies the other way; the drawn body stays as it was."""

    def setUp(self):
        from test_retarget import RT, lying_next, smooth_values, ttt2_bon
        from ttt2char.ttt2 import animation
        self.RT, self.A = RT, animation
        self.sk = RT.ttt2_skeleton(ttt2_bon())
        v = smooth_values(60)
        v[:, 3] = 0.0
        v[:, 2, 2] = 0.0
        v[:, 6] = RT.SPINE_PARAMETER
        self.data = RT.encode(v)
        self.v = animation.decode(self.data, '>')['values'].astype(np.float64)
        self.nxt = lying_next(self.sk, self.v)

    def values(self, data):
        self.assertIsNotNone(data)
        return self.A.decode(data, '>')['values'].astype(np.float64)

    def same_body(self, w):
        W0, P0 = self.RT.pose(self.sk, self.v, root_motion=False)
        W1, P1 = self.RT.pose(self.sk, w, root_motion=False)
        self.assertLess(self.RT.angle(W1[:, 1:22], W0[:, 1:22]).max(), 0.1)           # degrees
        self.assertLess(np.abs(P1 - P0).max(), 5.0)                                     # mm

    def test_other_way_up_codes(self):
        # Tekken 3 10..13 lying -> TTT2 11..14 (front, back, left, right); 14..17 the other way up -> the opposite
        # side's code (TTT2 15..18), each connect turning the facing half round
        self.assertEqual([G.requirement_rows(k, 1536)[0][0] for k in range(10, 18)], [11, 12, 13, 14, 16, 15, 18, 17])
        self.assertTrue(G.OTHER_WAY_UP <= G.LYING_THROWS)
        L = G.Learnt()
        g = bare(fighter(), L)
        g.capture = 0x1ADC
        g.connects = {Ref(False, 1): 0}
        g.f.target = lambda gid: Ref(False, 1)
        value = lambda req: g.T['cancel_extras'][g.conv_row(cancel(0x10, move_id=101, req=req))['extradata']]['value']
        self.assertEqual(value(12), 0x1ADC)                               # face up: TTT2's half turn as the throw's
        self.assertEqual(value(15), 0x1ADC | G.TURN_ROW)                  # the other way up: the row's turn too

    def test_lie_cost(self):
        a = G.lie_worlds(self.v, self.A.COMPRESSED, 5)
        turned = tuple(G._up_half() @ w for w in a)
        self.assertLess(G.lie_cost(a, a), 1e-3)
        self.assertLess(G.lie_cost(turned, a, half=True), 1e-3)
        self.assertGreater(G.lie_cost(turned, a), 90.0)

    def test_end_turned_half(self):
        # a next lying the other way round (its HARA_ROT1 half round): the row turns him, HARA_ROT1 ends as it is drawn
        nxt = self.nxt.copy()
        Hn = G._up_half() @ self.A.local_rotation(self.nxt[3][None])[0]
        nxt[3] = self.A.axis_angle_from_matrix(Hn)
        w = self.values(G.victim_handoff(self.data, nxt, self.A.COMPRESSED, half=True))
        self.same_body(w)
        np.testing.assert_allclose(w[:, 2], self.v[:, 2], atol=1e-3)                  # the turn his own
        H = self.A.local_rotation(w[-1, 3][None])[0]
        self.assertLess(float(self.RT.angle(H, G._up_half() @ Hn)), 1.0)               # the next's, half round

    def test_end_not_turned(self):
        w = self.values(G.victim_handoff(self.data, self.nxt, self.A.COMPRESSED))
        self.same_body(w)
        H = self.A.local_rotation(w[-1, 3][None])[0]
        self.assertLess(float(self.RT.angle(H, self.A.local_rotation(self.nxt[3][None])[0])), 1.0)

    def test_lying_start(self):
        lie = self.A.local_rotation(self.nxt[3][None])[0]
        w = self.values(G.victim_lying_start(self.data, lie, hold=6, ease=8))
        self.same_body(w)
        H = self.A.local_rotation(w[:, 3])
        self.assertLess(float(self.RT.angle(H[:7], lie).max()), 0.5)                    # lying from frame 0
        np.testing.assert_allclose(w[15:], self.v[15:], atol=1e-3)                      # then the clip's own

    def test_ground_throw_twins(self):
        # the attempt (no push, a hit on frame 20) gets a twin with Tekken 3's push mode and no hit; rows into it go to
        # the twin, whose first row goes on into the attempt from its own frame while the opponent lies
        g = bare(fighter())
        g.twins = {}
        g.f = types.SimpleNamespace(push_mode=lambda ref: 0x35)
        g.newidx = {Ref(False, 0): 0, Ref(False, 1): 1, Ref(False, 2): 2}
        g.no_push = {Ref(False, 1)}                     # (move 2's own push mode is the same number: not a throw)
        end = dict(direction=G.LIST_END, button=0, req=ALWAYS, extradata=0, win_start=0, win_end=0, start_frame=0,
                   move_id=0x8001, option=0)
        g.T['cancels'] = [dict(end, direction=0x2, button=0x5, win_start=1, win_end=5, move_id=1), dict(end, move_id=1),
                          dict(end, direction=0, req=ALWAYS, move_id=7), dict(end), dict(end)]
        g.T['group_cancels'] = [dict(end, direction=G.GROUP, move_id=1),                 # a group call: a list
                                dict(end, direction=0x4, button=0x5, move_id=1),
                                dict(end, direction=G.GROUP_END, move_id=1)]
        g.T['moves'] = [dict(m_a8=0, first_active=0, cancel=0, hitlevel=0, last_active=0, transition=1),
                        dict(m_a8=G.NO_PUSH, first_active=20, last_active=20, cancel=2, hitlevel=0x17,
                             transition=0x8001),
                        dict(m_a8=G.NO_PUSH, first_active=12, last_active=13, cancel=4, hitlevel=0x17,
                             transition=0x8001)]
        g.ground_throw_twins()
        self.assertEqual(len(g.T['moves']), 4)                                          # (no twin of move 2)
        twin = g.T['moves'][3]
        self.assertEqual((twin['m_a8'], twin['hitlevel'], twin['first_active']), (0x35, 0, 0))
        self.assertEqual(g.T['cancels'][0]['move_id'], 3)                              # the press -> the twin
        self.assertEqual(g.T['cancels'][1]['move_id'], 3)                              # an END into it too
        self.assertEqual(g.T['moves'][0]['transition'], 3)                             # and a move going on into it
        first = g.T['cancels'][twin['cancel']]
        self.assertEqual((first['move_id'], first['win_start'], first['win_end']), (1, 1, 19))
        rows = g.T['requirements'][first['req']:]
        self.assertEqual((rows[0]['condition'], rows[1]['condition']), (G.DOWN_NEAR, G.TT_END))  # lying, not juggled
        self.assertGreaterEqual(rows[0]['param'], 10000)                                     # anywhere
        self.assertEqual([r['move_id'] for r in g.T['group_cancels']], [1, 3, 1])            # group rows name lists
        self.assertTrue(g.T['cancel_extras'][first['extradata']]['value'] & G.KEEP_FRAME)
        self.assertEqual(g.T['cancels'][twin['cancel'] + 1]['move_id'], 7)              # then the attempt's rows
        self.assertEqual(g.T['moves'][1]['m_a8'], G.NO_PUSH)                            # the attempt as it was
        self.assertEqual(g.T['moves'][1]['transition'], 0x8001)


class VictimThrowTest(unittest.TestCase):
    """A throw connect clip whose frame-0 root offset sits in channel 1 gets it in channel 0 (TTT2's throw clips' place,
    the drawn body the same every frame)."""

    def setUp(self):
        import numpy as np
        from test_retarget import RT, smooth_values, ttt2_bon
        from ttt2char.ttt2 import animation
        self.np, self.RT, self.A = np, RT, animation
        self.sk = RT.ttt2_skeleton(ttt2_bon())
        v = smooth_values(30)
        v[:, 1, 0], v[:, 1, 2] = 40.0, -1100.0             # the thrower 1.1 m behind the shared origin
        v[:, 6] = RT.SPINE_PARAMETER
        self.data = RT.encode(v)
        self.v = animation.decode(self.data, '>')['values'].astype(np.float64)

    def drawn(self, v):
        """Bone positions as the game draws a throw's clip: channel 0's place, no turn."""
        _, P = self.RT.pose(self.sk, v, root_motion=False)
        return P + (v[:, 0] * self.sk.scale)[:, None]

    def test_offset_into_channel_0(self):
        np = self.np
        out = G.victim_thrower(self.data)
        self.assertIsNotNone(out)
        w = self.A.decode(out, '>')['values'].astype(np.float64)
        np.testing.assert_allclose(w[:, 1, [0, 2]], 0.0, atol=0.5)
        np.testing.assert_allclose(w[:, 1, 1], self.v[:, 1, 1], atol=0.5)
        o = np.array([self.v[0, 1, 0], 0, self.v[0, 1, 2]])
        np.testing.assert_allclose(w[:, 0], self.v[:, 0] + o, atol=1.0)          # the same offset every frame
        self.assertLess(np.abs(self.drawn(w) - self.drawn(self.v)).max(), 2.0)  # the drawn body (mm)
        self.assertTrue(np.array_equal(w[:, 2:], self.v[:, 2:]))                # turn and rotations untouched

    def test_no_offset(self):
        v = self.v.copy()
        v[:, 1, 0] = v[:, 1, 2] = 0.0
        self.assertIsNone(G.victim_thrower(self.RT.encode(v)))


class ThrowerStartTest(unittest.TestCase):
    """A throw connect's clip whose body is turned off the attempt's (a side or head throw: the game turns his facing
    a quarter or half round as it connects) starts with its turn turned by the nearest quarter turns and goes back to
    its own; nothing else changes (the game draws the clip without the turn); a clip turned less than an eighth off
    the attempt is left alone."""

    def setUp(self):
        from test_retarget import RT, smooth_values
        from ttt2char.ttt2 import animation
        self.RT, self.A = RT, animation
        v = smooth_values(40)
        v[:, 3] = 0.0                                   # HARA_ROT1 upright, the turn in the hips and chest
        v[:, 6] = RT.SPINE_PARAMETER
        self.data = RT.encode(v)
        self.v = animation.decode(self.data, '>')['values'].astype(np.float64)

    def attempt(self, yaw):
        """An attempt whose frame 3 is the clip's frame 0, its chest and hips turned back by `yaw` about the
        vertical (HARA_ROT1 as the clip's)."""
        p = np.repeat(self.v[:1], 6, 0)
        H = self.A.local_rotation(self.v[0, 3][None])[0]
        for c in (4, 5):
            C = self.A.local_rotation(self.v[0, c][None])[0]
            p[:, c] = self.A.axis_angle_from_matrix(H.T @ G._about_up(-yaw) @ H @ C)
        return self.RT.encode(p)

    def turn(self, v):
        T = self.A.local_rotation(v[:, 2])
        return np.degrees(np.unwrap(np.arctan2(T[:, 0, 2], T[:, 0, 0])))

    def test_body_yaw(self):
        p = self.A.decode(self.attempt(np.radians(80)), '>')['values'].astype(np.float64)
        self.assertAlmostEqual(np.degrees(G.body_yaw(p, self.A.COMPRESSED, 3, self.v, self.A.COMPRESSED, 0)), 80.0,
                               delta=0.5)

    def test_quarter_turns_in_the_turn(self):
        for deg, want in ((-70.0, -90.0), (115.0, 90.0), (170.0, 180.0)):
            out = G.thrower_start(self.data, self.attempt(np.radians(deg)), 3, hold=3, ease=5)
            self.assertIsNotNone(out)
            w = self.A.decode(out, '>')['values'].astype(np.float64)
            d = (self.turn(w) - self.turn(self.v) + 180.0) % 360.0 - 180.0  # (a half turn: +-180)
            np.testing.assert_allclose(np.abs(d[:4]), abs(want), atol=0.2)  # the start turned to `hold`
            if abs(want) < 180.0:
                self.assertTrue(np.all(np.sign(d[:8]) == np.sign(want)))         # the way round
            self.assertTrue(np.all(np.diff(np.abs(d[3:9])) <= 1e-3))         # then back
            np.testing.assert_allclose(d[8:], 0.0, atol=0.2)                  # to the clip's own
            np.testing.assert_allclose(w[:, [0, 1] + list(range(3, w.shape[1]))],
                                       self.v[:, [0, 1] + list(range(3, w.shape[1]))], atol=1e-3)

    def test_no_turn_left_alone(self):
        self.assertIsNone(G.thrower_start(self.data, self.attempt(np.radians(30)), 3))


class VictimEndTurnTest(unittest.TestCase):
    """A victim clip ending a few tens of degrees off the down move it hands off to: the turn ends on that yaw (the
    facing takes it as the next move starts) and HARA_ROT1 on the next's turned by it; the body drawn the same."""

    def setUp(self):
        from test_retarget import RT, lying_next, smooth_values, ttt2_bon
        from ttt2char.ttt2 import animation
        self.RT, self.A = RT, animation
        self.sk = RT.ttt2_skeleton(ttt2_bon())
        v = smooth_values(60)
        v[:, 3] = 0.0
        v[:, 2, 2] = 0.0
        v[:, 6] = RT.SPINE_PARAMETER
        self.data = RT.encode(v)
        self.v = animation.decode(self.data, '>')['values'].astype(np.float64)
        self.nxt = lying_next(self.sk, self.v)

    def turned_next(self, deg):
        nxt = self.nxt.copy()
        Hn = G._about_up(np.radians(-deg)) @ self.A.local_rotation(self.nxt[3][None])[0]
        nxt[3] = self.A.axis_angle_from_matrix(Hn)
        return nxt, Hn

    def test_yaw_into_the_turn(self):
        for half in (False, True):
            nxt, Hn = self.turned_next(30.0)
            if half:
                nxt[3] = self.A.axis_angle_from_matrix(G._up_half() @ Hn)
            w = self.A.decode(G.victim_handoff(self.data, nxt, self.A.COMPRESSED, half=half), '>')['values']
            w = w.astype(np.float64)
            W0, P0 = self.RT.pose(self.sk, self.v, root_motion=False)
            W1, P1 = self.RT.pose(self.sk, w, root_motion=False)
            self.assertLess(self.RT.angle(W1[:, 1:22], W0[:, 1:22]).max(), 0.1)
            self.assertLess(np.abs(P1 - P0).max(), 5.0)
            T = self.A.local_rotation(w[-1, 2][None])[0]
            self.assertAlmostEqual(np.degrees(np.arctan2(T[0, 2], T[0, 0])), 30.0, delta=0.5)   # the facing takes it
            H = self.A.local_rotation(w[-1, 3][None])[0]
            self.assertLess(float(self.RT.angle(H, G._about_up(np.radians(30.0)) @ Hn)), 1.0)
            np.testing.assert_allclose(w[:30, 2], self.v[:30, 2], atol=1e-3)                  # before the window

    def test_none_when_it_lies_as_the_next(self):
        nxt = self.v[-1].copy()                                                 # the clip's last pose, no turn
        nxt[2] = (-np.pi / 2, 0.0, 0.0)
        self.assertIsNone(G.victim_handoff(self.data, nxt, self.A.COMPRESSED))


class LieChoiceTest(unittest.TestCase):
    """victim_lies: each victim move ends in the down move its clip's last frame lies nearest (half turned by its END
    row when that lies the other way round); two victims of one clip ending in different downs keep the first's
    hand-off; a tie between two downs is no error; downs lists each down move once, by its alias when one is named;
    end_in points the END row and the rows leaving the clip at its end at the down move, the half turn set or
    cleared."""

    def setUp(self):
        from test_retarget import RT, rot_about
        from ttt2char.ttt2 import animation
        self.A, self.RT = animation, RT
        self.up = rot_about((1, 0, 0), np.pi / 2)             # lying one way
        self.down = rot_about((1, 0, 0), -np.pi / 2)          # the other way up (no yaw of the first)
        v = np.zeros((40, 23, 3))
        v[:, 2] = (-np.pi / 2, 0.0, 0.0)
        v[:, 6] = RT.SPINE_PARAMETER
        v[:20, 3] = animation.axis_angle_from_matrix(self.up)
        v[20:, 3] = animation.axis_angle_from_matrix(self.down)
        self.data = RT.encode(v)

    def frame0(self, H):
        f = np.zeros((23, 3))
        f[2] = (-np.pi / 2, 0.0, 0.0)
        f[3] = self.A.axis_angle_from_matrix(H)
        f[6] = self.RT.SPINE_PARAMETER
        return f

    def graft(self, ends):
        A = self.A
        g = bare(fighter())
        g.T['moves'] = [dict(anim=0x4000, transition=0, cancel=0), dict(anim=0x4000, transition=0, cancel=2),
                        dict(anim=0x4001, transition=0, cancel=4)]
        end = dict(direction=G.LIST_END, button=0, req=ALWAYS, extradata=0, win_start=0, win_end=0, start_frame=0,
                   move_id=0x8001, option=0)
        g.T['cancels'] = [dict(end), dict(end), dict(end, direction=0x2, button=0x5, move_id=60), dict(end),
                          dict(end)]
        r1, r2 = Ref(False, 1), Ref(False, 2)
        g.victims = {r1: 0, r2: 0}
        g.newidx = {r1: 0, r2: 1}
        g.lying_connects = {}
        g.victim_of = lambda t: t
        g.anim_refs = lambda: {0x4000: 'k'}
        g.f = types.SimpleNamespace(end_row=lambda ref: ends.get(ref))
        up, down = self.frame0(self.up), self.frame0(self.down)
        g.downs = lambda: [(0x8004, G.lie_worlds([up], A.COMPRESSED, 0, turn=True), up, A.COMPRESSED),
                           (0x8008, G.lie_worlds([down], A.COMPRESSED, 0, turn=True), down, A.COMPRESSED)]
        return g, r1, r2

    def test_two_victims_of_one_clip(self):
        # the first victim's END at frame 10 (lying one way), the second plays the clip out (the other way up)
        g, r1, r2 = self.graft({Ref(False, 1): types.SimpleNamespace(cmd=X.END, win_start=10)})
        nexts, lies = g.victim_lies(lambda key: self.data)
        self.assertEqual(g.T['cancels'][0]['move_id'], 0x8004)                  # each move's own END row
        self.assertEqual(g.T['cancels'][3]['move_id'], 0x8008)
        self.assertEqual((g.T['moves'][0]['transition'], g.T['moves'][1]['transition']), (0x8004, 0x8008))
        self.assertEqual(nexts['k'][2], 10)                                     # the first one's hand-off
        self.assertEqual(g.stats['victim clips two victim moves end differently: the first one\'s hand-off'], 1)

    def test_a_tie_between_downs(self):
        g, r1, r2 = self.graft({})
        same = g.downs()[0]                                                     # lying as the clip starts
        g.downs = lambda: [same, (0x8009,) + same[1:]]                          # one lie twice
        g.lying_connects = {r1: True}
        nexts, lies = g.victim_lies(lambda key: self.data)
        self.assertIn('k', nexts)
        self.assertIn('k', lies)

    def test_downs_once_each(self):
        A = self.A
        g = bare(fighter())
        g.aliases = [0] * 12
        g.aliases[4] = 7
        r = [Ref(False, i) for i in range(4)]
        g.victims = {x: 0 for x in r}
        g.victim_next = lambda ref: {r[0]: 7, r[1]: 0x8004, r[2]: 8, r[3]: 8}[ref]
        g.T['moves'] = [dict(anim=0)] * 7 + [dict(anim=0x4000), dict(anim=0x4001)]
        g.pack0_count = 2
        frames = {0x4000: self.frame0(self.up), 0x4001: self.frame0(self.down)}
        enc = {aid: self.RT.encode(np.repeat(f[None], 2, 0)) for aid, f in frames.items()}
        g.animation_bytes = lambda aid: (enc[aid], '>', 0)
        out = g.downs()
        self.assertEqual([t for t, w, vals, k in out], [8, 0x8004])               # move 7 once, by its alias

    def test_end_in(self):
        g = bare(fighter())
        always = g.requirements([(0, 0)])
        end = dict(direction=G.LIST_END, button=0, req=always, extradata=0, win_start=0, win_end=0, start_frame=0,
                   move_id=0x8001, option=0)
        g.T['cancels'] = [dict(end, direction=0x2, button=0x5, win_start=1, win_end=5, move_id=60),     # a press
                          dict(end, direction=0, win_start=29, win_end=29, move_id=61),                # leaves
                          dict(end, direction=0, win_start=29, win_end=29, move_id=62),                # a victim
                          dict(end, direction=0, win_start=10, win_end=10, move_id=63),                # early
                          dict(end)]
        g.T['moves'] = [dict(cancel=0, transition=0x8001)]
        g.victims = {Ref(False, 9): 0}
        g.newidx = {Ref(False, 9): 62}
        g.end_in(0, 30, 0x8004, True)
        rows = g.T['cancels']
        self.assertEqual([r['move_id'] for r in rows], [60, 0x8004, 62, 63, 0x8004])
        value = lambda r: g.T['cancel_extras'][r['extradata']]['value']
        self.assertTrue(value(rows[1]) & G.TURN_ROW and value(rows[4]) & G.TURN_ROW)
        self.assertFalse(value(rows[0]) & G.TURN_ROW)
        self.assertEqual(g.T['moves'][0]['transition'], 0x8004)
        rows[1]['move_id'] = 61                                                  # once more, not half: cleared
        g.end_in(0, 30, 0x8008, False)
        self.assertEqual([r['move_id'] for r in rows], [60, 0x8008, 62, 63, 0x8008])
        self.assertFalse(value(rows[1]) & G.TURN_ROW or value(rows[4]) & G.TURN_ROW)


class VictimTurnTest(unittest.TestCase):
    """A throw connect's victim clip starts with its turn half round (TTT2's victim clips do) and turns back to its
    own after `hold` + `ease` frames; every other channel stays as it was."""

    def setUp(self):
        import numpy as np
        from test_retarget import RT, smooth_values
        from ttt2char.ttt2 import animation
        self.np, self.A, self.RT = np, animation, RT
        v = smooth_values(30)
        v[:, 6] = RT.SPINE_PARAMETER
        self.data = RT.encode(v)
        self.v = animation.decode(self.data, '>')['values'].astype(np.float64)

    def turned(self, data, **kw):
        out = G.victim_turned(data, **kw)
        self.assertIsNotNone(out)
        return self.A.decode(out, '>')['values'].astype(self.np.float64)

    def check(self, w, v, hold, ease):
        np = self.np
        self.assertEqual(w.shape, v.shape)
        T0, T1 = self.A.local_rotation(v[:, 2]), self.A.local_rotation(w[:, 2])
        half = np.diag([-1.0, 1.0, -1.0])
        np.testing.assert_allclose(T1[:hold + 1], half @ T0[:hold + 1], atol=1e-3)      # half round
        np.testing.assert_allclose(T1[hold + ease:], T0[hold + ease:], atol=1e-3)       # its own again
        others = [c for c in range(w.shape[1]) if c != 2]
        np.testing.assert_allclose(w[:, others], v[:, others], atol=1e-3)

    def test_turned_at_the_start(self):
        self.check(self.turned(self.data, hold=8, ease=10), self.v, 8, 10)

    def test_short_clip(self):
        self.check(self.turned(self.data), self.v, 10, 10)                 # 30 frames: a third each

    def test_turned_already(self):
        self.assertIsNone(G.victim_turned(G.victim_turned(self.data, hold=8, ease=10)))


class PushedTest(unittest.TestCase):
    """A hit's reaction row takes Tekken 3's pushbacks: each curve his reaction record names (frames, distance a
    frame, PUSH_STEPS steps) becomes one TTT2 pushback with its steps as extras, at the record's angles (made-up
    curves)."""

    CURVES = {0: (0, 0, (0,) * 8), 10: (20, 30, (300, 200, 100, 50, 0, 0, 0, 0)), 30: (12, -5, (100, -100) + (0,) * 6)}

    def setUp(self):
        rec = dict.fromkeys(X.REACTION_FIELDS, 3)
        rec.update(push0=0x4000, push1=10, push2=0, push3=30, push4=0x8000, guard_push0=10, guard_push1=0)
        exe = program(reactions={7: tuple(rec[k] for k in X.REACTION_FIELDS)}, pushbacks=self.CURVES)
        own = [move(), move(hit_type=moves3.MID, damage=12, active=(10, 10), reaction=7),
               move(hit_type=moves3.MID, damage=12, active=(10, 10))]
        ids = [NONE] * 64
        ids[3], ids[10], ids[11] = 0, 1, 2
        common = dfile(0, [move()], [record(X.END, move=3)], [NONE] * 64)
        self.f = moves3.Fighter(moves3.DFile(dfile(FID, own, [record(X.END, move=3)], ids)),
                                moves3.DFile(common), exe, CELL)
        self.g = bare(self.f)
        self.g.T.update(reactions=[reaction_row(0)], pushbacks=[], pushback_extras=[])

    def curve(self, i):
        pb = self.g.T['pushbacks'][i]
        steps = [x['value'] for x in self.g.T['pushback_extras'][pb['extradata']:pb['extradata'] + pb['loops']]]
        return pb['duration'], pb['displacement'], steps

    def test_curves_and_angles(self):
        g = self.g
        rr = g.pushed(Ref(False, 1), 0)
        self.assertNotEqual(rr, 0)
        row = g.T['reactions'][rr]
        hit = row['pb_front']
        self.assertEqual({row[k] for k in ('pb_front', 'pb_back', 'pb_left', 'pb_right', 'pb_downed')}, {hit})
        self.assertEqual(self.curve(hit), (20, 30, [300, 200, 100, 50, 0, 0, 0, 0]))
        self.assertEqual(self.curve(row['pb_front_ch']), (12, 0xFFFB, [100, 0xFF9C, 0, 0, 0, 0, 0, 0]))
        self.assertEqual(self.curve(row['pb_block']), (0, 0, [0] * 8))
        self.assertEqual({row[k] for k in ('dir_front', 'dir_back', 'dir_left', 'dir_right', 'dir_front_ch')},
                         {0x4000})
        self.assertEqual(row['dir_downed'], 0x8000)
        self.assertEqual(len(g.T['pushbacks']), 3)                              # one pushback a curve
        self.assertEqual(g.T['reactions'][0]['pb_front'], None)                 # the donor row is left alone

    def test_once(self):
        g = self.g
        rr = g.pushed(Ref(False, 1), 0)
        self.assertEqual(g.pushed(Ref(False, 1), 0), rr)
        self.assertEqual(g.pushed(Ref(False, 1), rr), rr)                       # already Tekken 3's
        self.assertEqual((len(g.T['reactions']), len(g.T['pushbacks'])), (2, 3))

    def test_no_record(self):
        self.assertEqual(self.g.pushed(Ref(False, 2), 0), 0)
        self.assertEqual(self.g.T['pushbacks'], [])


class HitboxTest(unittest.TestCase):
    """Hit parts -> TTT2 hit locations: matrix slots -> bones, the program's points -> still points, and a part
    hitting from a body bone (POINT_FROM) a line from that bone out to its point (made-up builtin shapes)."""

    def test_locations(self):
        own = [move(), move(hit_type=moves3.MID, active=(6, 9), hit_shape=0x7FF3),
               move(hit_type=moves3.MID, active=(5, 5), hit_shape=0x7FF0),
               move(hit_type=moves3.MID, active=(5, 5), hit_shape=0x7FF1)]
        ids = [NONE] * 64
        ids[3], ids[10], ids[11], ids[12] = 0, 1, 2, 3
        common = dfile(0, [move()], [record(X.END, move=3)], [NONE] * 64)
        exe = program(builtins={0: bytes(4), 0x7FF0: bytes([24, 0, 0, 0]), 0x7FF1: bytes([6, 0, 6, 5]),
                                0x7FF3: bytes([27, 0, 0, 0])})
        f = moves3.Fighter(moves3.DFile(dfile(FID, own, [record(X.END, move=3)], ids)), moves3.DFile(common), exe,
                           CELL)
        g = bare(f)
        self.assertEqual(g.hitbox(Ref(False, 1)), bytes([G.POINTS[27], G.POINT_FROM[27], 0, 0]))
        self.assertEqual(g.hitbox(Ref(False, 2)), bytes([G.POINTS[24], 0, 0, 0]))
        self.assertEqual(g.hitbox(Ref(False, 3)), bytes([G.SLOT_BONES[6], 0, G.SLOT_BONES[6], G.SLOT_BONES[5]]))
        self.assertEqual(g.stats['hits from a body bone out to a point (POINT_FROM)'], 1)


class ThrowTemplateTest(unittest.TestCase):
    """The throw template is the donor's plain 1+3 throw (its connects carry the camera), not a tag throw earlier in
    its table; a connect the template gives no damage row deals its own damage at his Tekken 3 damage frame."""

    def setUp(self):
        side = lambda c: [dict(condition=c, param=0), dict(condition=G.TT_END, param=0)]
        reqs = [dict(condition=0, param=0), dict(condition=G.TT_END, param=0)]
        for c in G.THROW_SIDES:
            reqs += side(c)                                      # side c's list at 2 + 2 (c - 3)
        row = lambda d, b, m, req=0: dict(direction=d, button=b, req=req, extradata=None, move_id=m, win_start=0)
        connects = lambda m: [row(0, 0, m, 2 + 2 * (c - 3)) for c in G.THROW_SIDES] + [row(G.LIST_END, 0, 0)]
        cancels = [row(0, G.PLAIN_THROW, 3), row(G.LIST_END, 0, 0)]              # 0: the stance: 1+3 -> 3
        cancels += connects(2)                                                   # 2: the tag throw's
        cancels += connects(4)                                                   # 7: the plain throw's
        cancels += [row(G.LIST_END, 0, 0)]                                       # 12: a connect's
        mv = lambda cancel, hitlevel=0, xp=None: dict(cancel=cancel, hitlevel=hitlevel, extraprops=xp, bitfield=0,
                                                      m_56=0, m_a8=0, distance=0, hit_condition=None)
        moves = [mv(0), mv(2, 0x400512), mv(12, G.THROW_LEVEL), mv(7, 0x400512), mv(12, G.THROW_LEVEL, 0)]
        self.donor = FakeMoveset(['S', 'tag', 'tag_n', 'plain', 'plain_n'], moves, [], [])
        self.donor.tables.update(cancels=cancels, requirements=reqs, group_cancels=[], cancel_extras=[],
                                 extra_move_properties=[dict(frame=1, id=G.THROW_CAMERA, value=1),
                                                        dict(frame=0, id=0, value=0)])
        self.donor.aliases[1] = 0

    def graft(self):
        g = object.__new__(G.Graft3)
        g.d, g.T = self.donor, {}
        g._templates()
        return g

    def test_plain_throw_first(self):
        g = self.graft()
        self.assertEqual(g.throw, 3)
        self.assertEqual(g.sides, {c: 4 for c in G.THROW_SIDES})

    def test_tag_throw_without_a_plain_one(self):
        self.donor.tables['cancels'][0] = dict(self.donor.tables['cancels'][1])  # the stance has no 1+3
        g = self.graft()
        self.assertEqual(g.throw, 1)

    def test_connect_deals_at_his_frame(self):
        g = self.graft()
        ref = Ref(False, 5)
        g.f = types.SimpleNamespace(voices=lambda r: [], sequence_voices=lambda r: [],
                                    props=lambda r: [(69, moves3.DAMAGE_PROP, 35)],
                                    end_row=lambda r: types.SimpleNamespace(win_start=90),
                                    move=lambda r: types.SimpleNamespace(throw_attempt=False))
        g.connects, g.T = {ref: 4}, {'extra_move_properties': []}
        g.stats, g.dropped = collections.Counter(), collections.Counter()
        start = g.props(ref, None)
        self.assertEqual([(x['frame'], x['id'], x['value']) for x in g.T['extra_move_properties'][start:]],
                         [(1, G.THROW_CAMERA, 1), (69, G.DAMAGE_DEAL, 0), (0, 0, 0)])
        g.f.props = lambda r: []                                 # no damage row of his: at his end
        start = g.props(ref, None)
        self.assertEqual(g.T['extra_move_properties'][start + 1]['frame'], 90)


class ThrowVoiceTest(unittest.TestCase):
    """His throw connects say what the Tekken 3 throw sequences they start have him say, at the sequences' frames (his
    shout n as TTT2's shout n, his damage voice n as TTT2's damage voice that plays that clip: numbered from the end
    of his own bank's entries); an entry past his list or past the move's clip is left out; any other move that
    starts a sequence keeps only its own voice."""

    CONNECT, OTHER = Ref(False, 5), Ref(False, 6)
    SEQ = [(13, 0x2002, 0xC008), (26, 0x2006, None), (69, 0x3001, 0xC00A), (117, 0x3000, 0xC009),
           (150, 0x2000, 0xC006)]

    def graft(self):
        g = object.__new__(G.Graft3)
        names, moves = ['S', 'tpl'], [dict(cancel=None, extraprops=None), dict(cancel=None, extraprops=None)]
        g.d = FakeMoveset(names, moves, [], [])
        g.f = types.SimpleNamespace(
            voices=lambda r: [(0x2001, 0xC007)], sequence_voices=lambda r: list(self.SEQ), props=lambda r: [],
            end_row=lambda r: types.SimpleNamespace(win_start=140),
            move=lambda r: types.SimpleNamespace(throw_attempt=False), anim_ref=lambda r: 'clip',
            animations={'clip': types.SimpleNamespace(frames=140)}, exe=None, fid=FID)
        g.connects, g.T = {self.CONNECT: 1}, {'extra_move_properties': []}
        g.stats, g.dropped = collections.Counter(), collections.Counter()
        return g

    def rows(self, g, ref):
        start = g.props(ref, None)
        return [(x['frame'], x['id'], x['value']) for x in g.T['extra_move_properties'][start:]
                if x['id'] == G.VOICE_PROP]

    def test_connect_says_his_sequence(self):
        g = self.graft()
        # his damage voices: entries 0 and 2 of his bank (0xC0..), entry 1 another's: his 0 -> TTT2's 1, his 2 -> 0
        lists = {X.VOICE_TYPES[1]: [0xC009, 0x0001, 0xC00A]}
        orig, G.X.voice_lists = G.X.voice_lists, lambda exe, fid: lists
        try:
            got = self.rows(g, self.CONNECT)
        finally:
            G.X.voice_lists = orig
        D3 = G.MS_DAMAGE_VOICE << 24
        self.assertEqual(got, [(G.LIST_VOICE_FRAME, G.VOICE_PROP, 0x2000001),                    # the move's own shout
                               (13, G.VOICE_PROP, 0x2000002), (117, G.VOICE_PROP, D3 | 1)])
        self.assertEqual(g.dropped['throw sequence voice past his voice list (silent in Tekken 3)'], 2)  # 26, 69
        self.assertEqual(g.dropped['throw sequence voice after the move\'s clip'], 1)                     # 150

    def lists(self):
        lists = {X.VOICE_TYPES[1]: [0xC009, 0x0001, 0xC00A]}
        orig, G.X.voice_lists = G.X.voice_lists, lambda exe, fid: lists
        self.addCleanup(setattr, G.X, 'voice_lists', orig)

    def test_other_moves_say_their_sequence(self):
        """(his f,f+1+2's roar, b+4's shouts ...: Tekken 3 says them through the sequences those moves start)"""
        g = self.graft()
        self.lists()
        self.assertEqual(self.rows(g, self.OTHER), [(G.LIST_VOICE_FRAME, G.VOICE_PROP, 0x2000001),
                                                    (13, G.VOICE_PROP, 0x2000002),
                                                    (117, G.VOICE_PROP, G.MS_DAMAGE_VOICE << 24 | 1)])
        self.assertEqual(g.stats['throw sequence voice rows on his other moves'], 2)

    def test_throw_victims_moves_say_nothing_of_it(self):
        """A move the opponent plays in his throw (its victim move and the moves it goes on to) says nothing of its
        sequence: Tekken 3's sequence speaks for the player playing it, the opponent then."""
        g = self.graft()
        self.lists()
        victim, after, end = Ref(False, 7), Ref(False, 8), Ref(False, 9)
        row = lambda cmd, to: types.SimpleNamespace(record=types.SimpleNamespace(cmd=cmd, move=to))
        g.f.rows = lambda r: {victim: [row(0, 'to after'), row(X.END, 'to end')]}.get(r, [])
        g.f.target = {'to after': after, 'to end': end}.get
        g.victims = {victim: None}
        self.assertEqual(g.victim_side(), {victim, after})          # (not the move after the throw: END)
        for ref in (victim, after):
            self.assertEqual(self.rows(g, ref), [(G.LIST_VOICE_FRAME, G.VOICE_PROP, 0x2000001)])
        self.assertEqual(len(self.rows(g, end)), 3)
        self.assertEqual(g.stats['throw victims\' moves whose throw sequence voices are left out (the opponent '
                                 'plays them)'], 2)

    def test_list_voice_on_frame_1(self):
        """Tekken 3 says a move's listed voice on its frame 1 only (a follow-up it enters later says nothing): a row
        on frame 1, which TTT2 fires for the move entered on frame 1 only; the 3DS look's moveset keeps START."""
        self.lists()
        for look_voice, frame in ((False, 1), (True, G.START)):
            g = self.graft()
            g.look_voice = look_voice
            self.assertEqual(self.rows(g, self.OTHER)[0], (frame, G.VOICE_PROP, 0x2000001))
        self.assertEqual(G.LIST_VOICE_FRAME, 1)

    def test_voice_value(self):
        g = self.graft()
        lists = {X.VOICE_TYPES[1]: [0xC009, 0x0001, 0xC00A]}
        orig, G.X.voice_lists = G.X.voice_lists, lambda exe, fid: lists
        try:
            self.assertEqual(g.voice_value(0x2005), 0x2000005)                       # shout n: TTT2's shout n
            self.assertEqual(g.voice_value(0x3000), G.MS_DAMAGE_VOICE << 24 | 1)
            self.assertEqual(g.voice_value(0x3002), G.MS_DAMAGE_VOICE << 24 | 0)
            self.assertIsNone(g.voice_value(0x3001))                                 # not his own bank's
            self.assertIsNone(g.voice_value(0x4000))                                 # a KO cry: not a move's
        finally:
            G.X.voice_lists = orig


VOICE_RATE = 32000
VOICE_LISTS = {2: [0xC006, 0xC007, 0xC008, 0xC009, 0xC00A, 0xC00E], 3: [0xC002, 0x0001, 0xC003]}


def voice_graft(test, clips=True, look_voice=False):
    """A converter with his voice (six 1.44 s shouts, damage voices of 0.5 and 0.2 s) for one_voice and
    pin_donor_shouts; exe.voice_lists patched for the test (undone by its cleanup)."""
    g = object.__new__(G.Graft3)
    g.f = types.SimpleNamespace(exe=None, fid=FID)
    g.stats = collections.Counter()
    g.look_voice = look_voice
    long = lambda s: np.ones((1, int(s * VOICE_RATE)), np.int16)
    g.voice_clips = types.SimpleNamespace(kinds={
        ('atk', 'm'): [('s%d' % k, VOICE_RATE, long(1.44)) for k in range(6)],
        ('dmg', 'm'): [('d0', VOICE_RATE, long(0.5)), ('d1', VOICE_RATE, long(0.2))]}) if clips else None
    g.voice_cuts = {}
    orig, G.X.voice_lists = G.X.voice_lists, lambda exe, fid: VOICE_LISTS
    test.addCleanup(setattr, G.X, 'voice_lists', orig)
    return g


def said(frame, value):
    return dict(frame=frame, id=G.VOICE_PROP, value=value)


class VoiceRecordTest(unittest.TestCase):
    """A fighter's voices are read by his voice table record (moves3.Fighter.voice_record), which a definition may
    set apart from his moveset id; without one it is his moveset id."""

    def test_default_is_the_moveset_id(self):
        self.assertEqual(fighter().voice_record, FID)
        data, common, exe = sample()
        f = moves3.Fighter(moves3.DFile(data), moves3.DFile(common), exe, CELL, voice_record=FID + 5)
        self.assertEqual((f.fid, f.voice_record), (FID, FID + 5))

    def test_voices_and_sequences_read_the_record(self):
        data, common, exe = sample()
        f = moves3.Fighter(moves3.DFile(data), moves3.DFile(common), exe, CELL, voice_record=FID + 5)
        orig, moves3.X.voice_entry = moves3.X.voice_entry, lambda exe_, record, v: (record, v)
        self.addCleanup(setattr, moves3.X, 'voice_entry', orig)
        f.sounds = lambda ref: [0x2001, 0x7044]
        self.assertEqual(f.voices(Ref(False, 0)), [(0x2001, (FID + 5, 0x2001))])
        f.sounds = lambda ref: [moves3.THROW_SEQUENCE << 12 | 3]
        f.throw_sequence = lambda n: [(8, moves3.SEQ_OWN, 0x2003), (9, moves3.SEQ_SOUND, 0x2004)]
        self.assertEqual(f.sequence_voices(Ref(False, 0)), [(8, 0x2003, (FID + 5, 0x2003))])

    def test_graft_lists_by_the_record(self):
        g = object.__new__(G.Graft3)
        orig, G.X.voice_lists = G.X.voice_lists, lambda exe, record: {'record': record}
        self.addCleanup(setattr, G.X, 'voice_lists', orig)
        g.f = types.SimpleNamespace(exe=None, fid=FID, voice_record=FID + 5)
        self.assertEqual(g.voice_lists(), {'record': FID + 5})
        g.f = types.SimpleNamespace(exe=None, fid=FID)                # (a fighter without one: his moveset id)
        self.assertEqual(g.voice_lists(), {'record': FID})


class OneVoiceTest(unittest.TestCase):
    """Tekken 3's one voice channel: a voice of his move the next one starts before its clip ends says a copy of the
    clip cut where the next starts (shout shouts_listed + i, one per cut), one the next starts on the same frame says
    nothing; the Tekken 3 look only (voice_clips set, no look_voice)."""

    def test_b4_shout_cut_where_the_next_starts(self):
        """(b+4: shout 1 on frame 8, shout 3 on 26: Tekken 3 stops shout 1 after 18 frames, before its buzz)"""
        g = voice_graft(self)
        out = g.one_voice([said(8, 0x2000001), said(26, 0x2000003)])
        self.assertEqual([(r['frame'], r['value']) for r in out], [(8, 0x2000006), (26, 0x2000003)])
        self.assertEqual(g.voice_cuts, {(2, 1, 18): 0})
        self.assertEqual(list(g._cut_rows.values()), [out[0]])

    def test_same_cut_shared_others_numbered_on(self):
        g = voice_graft(self)
        g.one_voice([said(8, 0x2000001), said(26, 0x2000003)])
        out = g.one_voice([said(1, 0x2000001), said(19, 0x2000005), said(30, 0x2000000)])
        self.assertEqual([r['value'] for r in out], [0x2000006, 0x2000007, 0x2000000])
        self.assertEqual(g.voice_cuts, {(2, 1, 18): 0, (2, 5, 11): 1})

    def test_unchanged_when_the_clip_ends_first(self):
        g = voice_graft(self)
        rows = [said(1, 0x2000001), said(1 + 87, 0x2000003)]        # (1.44 s: 86.4 frames)
        self.assertEqual(g.one_voice([dict(r) for r in rows]), rows)
        self.assertEqual(g.voice_cuts, {})

    def test_same_frame_the_later_alone(self):
        g = voice_graft(self)
        out = g.one_voice([said(5, 0x2000001), said(5, 0x2000003)])
        self.assertEqual([(r['frame'], r['value']) for r in out], [(5, 0x2000003)])
        self.assertEqual(g.voice_cuts, {})

    def test_damage_voice_cut(self):
        """(his damage voice j plays the (own - 1 - j)-th of his own bank's damage entries, voice_value)"""
        g = voice_graft(self)
        D3 = G.MS_DAMAGE_VOICE << 24
        out = g.one_voice([said(117, D3 | 1), said(127, 0x2000002)])
        self.assertEqual(out[0]['value'], 0x2000006)
        self.assertEqual(g.voice_cuts, {(3, 0, 10): 0})                 # TTT2's 1 of 2: his entry 0
        self.assertEqual(g.clip_of(D3 | 0), (3, 1))
        self.assertIsNone(g.clip_of(D3 | 2))
        self.assertIsNone(g.clip_of(0x4000000))

    def test_rows_as_entered_and_others_stay(self):
        g = voice_graft(self)
        rows = [said(G.START, 0x2000001), dict(frame=3, id=0x8145, value=1), said(10, 0x2000002)]
        self.assertEqual(g.one_voice([dict(r) for r in rows]), rows)

    def test_none_in_the_3ds_look_or_without_clips(self):
        for g in (voice_graft(self, look_voice=True), voice_graft(self, clips=False)):
            rows = [said(8, 0x2000001), said(26, 0x2000003)]
            self.assertEqual(g.one_voice([dict(r) for r in rows]), rows)
            self.assertEqual(g.voice_cuts, {})


class PinDonorShoutsTest(unittest.TestCase):
    """With cut copies after his shouts, the donor's shout rows of n >= his list say n mod the list (as TTT2 played
    them with his 6 shouts), one_voice's own rows keep theirs; nothing changes without cut copies."""

    def test_pins_donor_rows_only(self):
        g = voice_graft(self)
        ours = g.one_voice([said(8, 0x2000001), said(26, 0x2000003)])[0]
        donor = [said(20, 0x200000D), said(1, 0x2000007), said(1, 0x20003E7), said(1, 0x3000009),
                 said(1, 0x2000004), dict(frame=1, id=0x82FB, value=0x200000D)]
        g.T = {'extra_move_properties': donor[:2] + [ours] + donor[2:]}
        self.assertEqual(g.pin_donor_shouts(), 2)
        self.assertEqual([r['value'] for r in g.T['extra_move_properties']],
                         [0x2000001, 0x2000001, 0x2000006, 0x20003E7, 0x3000009, 0x2000004, 0x200000D])

    def test_nothing_without_cut_copies(self):
        g = voice_graft(self)
        g.T = {'extra_move_properties': [said(20, 0x200000D)]}
        self.assertEqual(g.pin_donor_shouts(), 0)
        self.assertEqual(g.T['extra_move_properties'][0]['value'], 0x200000D)

    def test_copied_cut_row_is_an_error(self):
        g = voice_graft(self)
        ours = g.one_voice([said(8, 0x2000001), said(26, 0x2000003)])[0]
        g.T = {'extra_move_properties': [dict(ours)]}
        with self.assertRaises(ValueError):
            g.pin_donor_shouts()


class CutTest(unittest.TestCase):
    """voice3.Cut: his voice with cut copies after his shouts (shout shouts_listed + i: the i-th cut), each the clip's
    first frames' samples faded out at the end; the shouts padded to shouts_listed first."""

    def base(self, shouts=6):
        from ttt2char.tekken3 import voice3
        clip = lambda name, n: (name, voice3.OUT_RATE, (np.arange(n, dtype=np.int64) % 2000 + 1000)
                                .astype(np.int16)[None, :])
        return types.SimpleNamespace(kinds={('atk', 'm'): [clip('s%d' % k, 46080) for k in range(shouts)],
                                            ('dmg', 'm'): [clip('d0', 16000)]}, shouts_listed=6, native={})

    def test_cut_copies_after_the_shouts(self):
        from ttt2char.tekken3 import voice3
        base = self.base()
        c = voice3.Cut(base, [(2, 1, 18), (3, 0, 8)], 'gon')
        kiai = c.kiai()
        self.assertEqual(len(kiai), 8)
        self.assertEqual(kiai[:6], base.kinds[('atk', 'm')])
        name, rate, a = kiai[6]
        self.assertEqual((name, rate, a.shape), ('s1_cut0', voice3.OUT_RATE, (1, round(18 * voice3.OUT_RATE / 60))))
        np.testing.assert_array_equal(a[:, :1000], base.kinds[('atk', 'm')][1][2][:, :1000])
        self.assertEqual(int(a[0, -1]), 0)                               # (faded out: no click)
        self.assertEqual(kiai[7][0], 'd0_cut1')
        self.assertEqual(kiai[7][2].shape[1], round(8 * voice3.OUT_RATE / 60))
        self.assertEqual(len(base.kinds[('atk', 'm')]), 6)                # (the base keeps its own)
        self.assertEqual(len(c.clips), 9)

    def test_padded_to_the_list(self):
        from ttt2char.tekken3 import voice3
        c = voice3.Cut(self.base(shouts=4), [(2, 1, 16)], 'gon')
        self.assertEqual([k[0] for k in c.kiai()[4:]], ['gon_none_4', 'gon_none_5', 's1_cut0'])

    def test_bad_cut(self):
        from ttt2char.tekken3 import voice3
        for cut in ((2, 6, 16), (3, 1, 8), (2, 0, 0), (4, 0, 8)):
            with self.assertRaises(ValueError):
                voice3.Cut(self.base(), [cut], 'gon')


class LookVoiceTest(unittest.TestCase):
    """The 3DS look's own shouts (the definition's LOOK_3DS voice 'moves') on the moves it names, in the 3DS look's
    moveset only (look_voice): shout (his Tekken 3 shouts' count + k) at the frame given (1: as the move starts,
    'hit': its first active frame). The Tekken 3 look's has none: TTT2 says shout n modulo the list's count."""

    def graft(self, moves, look_voice=True):
        g = object.__new__(G.Graft3)
        g.look_voice = look_voice
        g.defn = types.SimpleNamespace(LOOK_3DS={'voice': {'moves': moves}})
        g.f = types.SimpleNamespace(exe=None, fid=FID, move=lambda r: types.SimpleNamespace(first_active=r.index * 10))
        g.stats = collections.Counter()
        lists = {X.VOICE_TYPES[0]: [0xC001, 0x0002, 0xC003, 0xC004]}     # his shouts: 3 of his own bank's
        orig, G.X.voice_lists = G.X.voice_lists, lambda exe, fid: lists
        self.addCleanup(setattr, G.X, 'voice_lists', orig)
        return g

    def test_rows(self):
        g = self.graft({'m4': [(1, 'b' * 16), ('hit', 'a' * 16)], 'c2': [(30, 'a' * 16)], 'm0': [('hit', 'b' * 16)]})
        S = G.VOICE_TYPES[2] << 24
        self.assertEqual([(r['frame'], r['id'], r['value']) for r in g.look_voice_rows(Ref(False, 4))],
                         [(G.START, G.VOICE_PROP, S | 3), (40, G.VOICE_PROP, S | 4)])
        self.assertEqual([(r['frame'], r['value']) for r in g.look_voice_rows(Ref(True, 2))], [(30, S | 4)])
        self.assertEqual([r['frame'] for r in g.look_voice_rows(Ref(False, 0))], [G.START])   # no hit: its start
        self.assertEqual(g.look_voice_rows(Ref(False, 5)), [])
        self.assertEqual(g.stats['voice rows of the 3DS look\'s own shouts (its moveset only)'], 4)

    def test_none_in_the_tekken3_look(self):
        moves = {'m4': [(1, 'b' * 16), ('hit', 'a' * 16)], 'c2': [(30, 'a' * 16)]}
        g = self.graft(moves, look_voice=False)
        self.assertEqual(g.look_voice_rows(Ref(False, 4)), [])
        self.assertEqual(g.look_voice_rows(Ref(True, 2)), [])
        self.assertEqual(sum(g.stats.values()), 0)
        g = self.graft(moves)
        del g.look_voice                                            # (a converter made before: Tekken 3's look)
        self.assertEqual(g.look_voice_rows(Ref(False, 4)), [])

    def test_bad_entries(self):
        with self.assertRaises(ValueError):
            self.graft({'x4': [(1, 'a' * 16)]}).look_voice_rows(Ref(False, 4))
        with self.assertRaises(ValueError):
            self.graft({'m4': [(0, 'a' * 16)]}).look_voice_rows(Ref(False, 4))
        with self.assertRaises(ValueError):
            self.graft({'m4': [('later', 'a' * 16)]}).look_voice_rows(Ref(False, 4))

    def test_none_without_a_table(self):
        g = self.graft({})
        g.defn = None
        self.assertEqual(g.look_voice_rows(Ref(False, 4)), [])


class RandomShoutTest(unittest.TestCase):
    """TTT2 gives an attack whose voice clip list says no shout a random shout of the fighter's list; Tekken 3 never
    does. In the Tekken 3 look every move of his carries one shared list with TTT2's mark of saying nothing (shout
    999); the 3DS look's moveset keeps TTT2's random shouts (its own voice fills those slots)."""

    def graft(self, look_voice):
        g = object.__new__(G.Graft3)
        g.T = {'voiceclips': [{'value': 0x02000001}, {'value': G.VOICECLIP_END}]}        # (the donor's lists)
        g.stats = collections.Counter()
        if look_voice is not None:
            g.look_voice = look_voice
        return g

    def test_tekken3_look(self):
        for look_voice in (False, None):                    # (None: a converter made before the attribute)
            g = self.graft(look_voice)
            k = g.no_random_shout()
            self.assertEqual(k, 2)
            self.assertEqual(g.no_random_shout(), k)        # one list for all his moves
            self.assertEqual([v['value'] for v in g.T['voiceclips'][k:]], [0x020003E7, 0xFFFFFFFF])
            self.assertEqual(len(g.T['voiceclips']), 4)
            self.assertEqual(sum(g.stats.values()), 2)

    def test_mark_is_ttt2s_silent_shout(self):
        self.assertEqual(G.MS.SILENT_SHOUT, 2 << 24 | 999)

    def test_none_in_the_3ds_look(self):
        g = self.graft(True)
        self.assertIsNone(g.no_random_shout())
        self.assertEqual(len(g.T['voiceclips']), 2)
        self.assertEqual(sum(g.stats.values()), 0)


class BoundTest(unittest.TestCase):
    """The definition's bounds: the named moves get the donor's bound hit condition (its 467 requirement list, its
    most used bound reaction) before their own, which stays for every other hit; a name he has not, or a move that
    hits nothing, is an error."""

    def graft(self, bounds):
        g = object.__new__(G.Graft3)
        T = {'requirements': [dict(condition=0, param=0), dict(condition=G.TT_END, param=0),
                              dict(condition=467, param=0), dict(condition=G.TT_END, param=0),
                              dict(condition=466, param=0), dict(condition=G.TT_END, param=0),
                              dict(condition=G.TT_END, param=0)],
             'hit_conditions': [dict(req=2, damage=20, reactions=7), dict(req=4, damage=20, reactions=8),
                                dict(req=6, damage=20, reactions=9),               # 0-2: the donor's bound move
                                dict(req=6, damage=14, reactions=3)],              # 3: his move's (always)
             'moves': [dict(hit_condition=0), dict(hit_condition=3), dict(hit_condition=None)]}
        g.d = FakeMoveset(['B', 'his', 'still'], T['moves'][:1], [], T['hit_conditions'][:3])
        g.d.tables['requirements'] = T['requirements']
        g.T = T
        g.defn = types.SimpleNamespace(MOVESET={'bounds': bounds})
        g.kn = {'Go_m001': Ref(False, 1), 'Go_m002': Ref(False, 2)}
        g.newidx = {Ref(False, 1): 1, Ref(False, 2): 2}
        g.stats = collections.Counter()
        return g

    def test_bound_added_before_his_hit(self):
        from ttt2char.convert import tagsystem
        g = self.graft({'Go_m001': True})
        g.bounds()
        hits = tagsystem.hits(g.T, g.T['moves'][1]['hit_condition'])
        self.assertEqual([(tagsystem.reqs(g.T, h['req']), h['damage'], h['reactions']) for h in hits],
                         [([(467, 0)], 14, 7), ([], 14, 3)])
        self.assertEqual(g.T['moves'][0]['hit_condition'], 0)                          # the donor's untouched
        self.assertEqual(g.stats['explicit bound enabled'], 1)

    def test_errors_and_nothing_named(self):
        with self.assertRaises(ValueError):
            self.graft({'Go_m009': True}).bounds()                                     # not his
        with self.assertRaises(ValueError):
            self.graft({'Go_m002': True}).bounds()                                     # hits nothing
        g = self.graft({})
        g.bounds()
        self.assertEqual(g.T['moves'][1]['hit_condition'], 3)


class AnsweredTest(unittest.TestCase):
    def test_answered(self):
        g = bare(fighter())

        def row(direction, button=0, move_id=0):
            return dict(direction=direction, button=button, req=0, extradata=0, win_start=1, win_end=G.OPEN,
                        start_frame=1, move_id=move_id, option=0)
        g.T['group_cancels'] = [row(0x100), row(G.GROUP_END)]
        cl = [row(0x8, G.PRESS | 1), row(0x200), row(G.GROUP, 0, 0), row(G.DASH_FORWARD), row(G.LIST_END)]
        answered = g.answered_by(cl)
        self.assertTrue(answered(row(0x8, G.PRESS | 1)))
        self.assertFalse(answered(row(0x10, G.PRESS | 1)))
        self.assertFalse(answered(row(0, G.PRESS | 1)))           # any direction: he answers d/f only
        self.assertTrue(answered(row(0x200)))                       # his u/f direction row
        self.assertTrue(answered(row(0x100)))                       # his group's u
        self.assertFalse(answered(row(0x80)))
        self.assertTrue(answered(row(G.DASH_FORWARD)))
        self.assertFalse(answered(row(G.DASH_BACK)))
        self.assertFalse(answered(row(0)))                          # an automatic row (the tag system's)


class LearntTest(unittest.TestCase):
    def test_hitlevel(self):
        L = G.Learnt()
        L.hitlevels[moves3.HIGH].update({0x512: 3, 0x217: 1})
        L.flags.update({True: 2})
        x = moves3.Move(move(hit_type=moves3.HIGH), 0, 0)
        x.hit_flags = 0x40
        self.assertEqual(L.hitlevel(x), 0x400512)
        y = moves3.Move(move(hit_type=moves3.LOW), 0, 0)
        self.assertEqual(L.hitlevel(y), moves3.LOW)                  # nothing learnt: the same value
        L.flags.update({False: 5})
        self.assertEqual(L.hitlevel(x), 0x512)                       # flags disagree in most pairs: left out

    def test_vuln_and_extra(self):
        L = G.Learnt()
        self.assertEqual(L.vuln(0x842), 0x842)
        L.vulns[0x6042].update({0xC842: 2})
        self.assertEqual(L.vuln(0x6042), 0xC842)
        L.extradata[('press', 6)].update({386: 3})
        L.extradata[('press', 7)].update({150: 1})
        self.assertEqual(L.extra('press', 7), 150)
        self.assertEqual(L.extra('press', 9), 386)                   # the kind's
        self.assertIsNone(L.extra('auto', 6))
        L.extradata[('auto', 6)].update({0x1ADC: 5, 0x401: 1})
        self.assertEqual(L.extra('auto', 6), 0x1ADC)
        self.assertEqual(L.extra('auto', 6, lambda v: v & G.CAPTURE_BITS == 0x1ADC), 0x401)
        self.assertEqual(L.extra('auto', 9, lambda v: v == 0x1ADC), 0x401)         # the kind's, skipped too

    def test_reaction_keys(self):
        L = G.Learnt()
        rec = tuple(range(21))
        L.reactions[('standing', 0)]['default']['x'] += 1
        self.assertEqual(L.reaction_votes(rec, moves3.MID, 12)[0], 'standing')
        L.reactions[('record', rec[:G.REACTION_KEYS])]['default']['y'] += 1
        self.assertEqual(L.reaction_votes(rec, moves3.MID, 12)[0], 'record')
        self.assertEqual(L.reaction_votes((99,) * 21, moves3.LOW, 12), (None, None))


class FakeMoveset:
    """A made-up TTT2 moveset with what moveset3's reaction choice reads."""
    game = 'ttt2'

    def __init__(self, names, moves, reactions, hit_conditions):
        self.names, self.aliases = names, [0] * 56
        self.tables = {'moves': moves, 'reactions': reactions, 'hit_conditions': hit_conditions,
                       'requirements': [dict(condition=G.TT_END, param=0)]}

    def iter_list(self, table, i, last):
        t = self.tables[table]
        while i < len(t):
            yield i, t[i]
            if last(t[i]):
                break
            i += 1

    def move_name(self, i):
        return self.names[i]

    def resolve_alias(self, mid):
        return self.aliases[mid - 0x8000] if mid >= 0x8000 else mid


class ReactionTest(unittest.TestCase):
    def setUp(self):
        fields = G.REACTION_MOVE_FIELDS
        react = [{f: 0 for f in fields}, {f: 1 for f in fields}]                 # plays move A / move B
        still = dict(transition=G.STANDING, airborne_start=0, airborne_end=0)
        moves = [dict(still, hitlevel=0, hit_condition=None)] * 2 + [
            dict(still, hitlevel=0x217, hit_condition=0), dict(still, hitlevel=0x217, hit_condition=0),
            dict(still, hitlevel=0x217, hit_condition=1)]
        self.donor = FakeMoveset(['A', 'B', 'x', 'y', 'z'], moves, react,
                                 [dict(req=0, damage=10, reactions=0), dict(req=0, damage=10, reactions=1)])
        own = [move(), move(hit_type=moves3.MID, damage=12, active=(10, 10), reaction=7)]
        ids = [NONE] * 64
        ids[3], ids[10] = 0, 1
        data = dfile(FID, own, [record(X.END, move=3)], ids)
        common = dfile(0, [move()], [record(X.END, move=3)], [NONE] * 64)
        exe = program(reactions={7: tuple([10] * 21)})
        self.f = moves3.Fighter(moves3.DFile(data), moves3.DFile(common), exe, CELL)

    def pick(self, learnt):
        g = bare(self.f, learnt)
        g.d = self.donor
        return g.reaction(Ref(False, 1), 0x217)

    def test_most_used_without_votes(self):
        self.assertEqual(self.pick(G.Learnt()), 0)

    def test_votes_pick_the_row(self):
        L = G.Learnt()
        for f in ('default', 'ch', 'block'):
            L.reactions[('record', (10,) * G.REACTION_KEYS)][f]['B'] += 3
        self.assertEqual(self.pick(L), 1)

    def test_class_fallback(self):
        L = G.Learnt()
        L.reactions[('class', moves3.MID, 1)]['default']['B'] += 1
        self.assertEqual(self.pick(L), 1)



def reaction_row(move_id):
    """A TTT2 reaction row playing move_id in every field (no pushbacks)."""
    row = {}
    for name, _, _, link in G.LAYOUT['reactions'][1]:
        row[name] = None if link == 'pushbacks' else move_id if link == 'move' else 0
    return row


class KindTest(unittest.TestCase):
    """What a reaction does to the victim, in both games (made-up moves)."""

    def setUp(self):
        # TTT2: 0 the stance, 1 a hit that stands up, 2 a launch (47 frames up, then on the floor), 3 a crouching hit
        still = dict(airborne_start=0, airborne_end=0)
        moves = [dict(still, transition=G.STANDING), dict(still, transition=G.STANDING),
                 dict(transition=2, airborne_start=1, airborne_end=48), dict(still, transition=G.CROUCHING),
                 dict(still, transition=G.CROUCHING)]
        self.m = FakeMoveset(['S', 'H', 'L', 'C', 'K'], moves, [], [])
        self.m.aliases[1], self.m.aliases[2] = 0, 4
        # Tekken 3: own 0 the stance (gid 3), 1 a stagger back to it (gid 10), 2 a launch (gid 11: 47 up, gid 12 on
        # the floor for good), 3 the floor (gid 12); the victim's map leaves gid 11 out (the attacker's plays it)
        own = [move(), move(transition=3), move(air=(1, 48, 0), transition=12), move(transition=12)]
        ids = [NONE] * 64
        ids[3], ids[10], ids[11], ids[12] = 0, 1, 2, 3
        common = dfile(0, [move()], [record(X.END, move=3)], [NONE] * 64)
        exe = program()
        self.attacker = moves3.Fighter(moves3.DFile(dfile(FID, own, [record(X.END, move=3)], ids)),
                                       moves3.DFile(common), exe, CELL)
        vids = list(ids)
        vids[11] = NONE
        self.victim = moves3.Fighter(moves3.DFile(dfile(0, own, [record(X.END, move=3)], vids)),
                                     moves3.DFile(common), exe, CELL)

    def test_ttt2_kinds(self):
        self.assertEqual(G.ttt2_reaction_kind(self.m, 0), (G.NONE_END, 0, None))
        self.assertEqual(G.ttt2_reaction_kind(self.m, 1), (G.STAND, 0, None))      # no END row: stun not known
        self.assertEqual(G.ttt2_reaction_kind(self.m, 2), (G.DOWN, 47, None))
        self.assertEqual(G.ttt2_reaction_kind(self.m, 3), (G.CROUCH_END, 0, None))
        self.assertIsNone(G.ttt2_reaction_kind(self.m, 9))

    def test_tekken3_kinds(self):
        self.assertEqual(G.t3_reaction_kind(self.victim, self.attacker, 10), (G.STAND, 0, 1))  # END at 1 -> stance
        self.assertEqual(G.t3_reaction_kind(self.victim, self.attacker, 11), (G.DOWN, 47, None))   # the attacker's
        self.assertEqual(G.t3_reaction_kind(self.victim, self.attacker, 12), (G.DOWN, 0, None))
        self.assertIsNone(G.t3_reaction_kind(self.victim, self.attacker, 20))

    def test_cost(self):
        self.assertEqual(G.kind_cost((G.STAND, 0), (G.STAND, 0)), 0)
        self.assertEqual(G.kind_cost((G.STAND, 0), (G.DOWN, 0)), 1)
        self.assertEqual(G.kind_cost((G.DOWN, 60), (G.DOWN, 52)), 0.5)   # both launch: 8 frames
        self.assertEqual(G.kind_cost((G.DOWN, 47), (G.DOWN, 46)), 1 / 16 + 1)  # one launches, the other not
        self.assertEqual(G.kind_cost(None, (G.STAND, 0)), 0.5)
        record = (11,) * 21
        kinds = G.record_kinds(self.victim, self.attacker, record)
        self.assertEqual([f for f, _, _ in kinds][:3], ['default', 'ch', 'crouch'])
        self.assertEqual(G.row_cost(kinds, self.m, reaction_row(2)), 0)
        self.assertGreater(G.row_cost(kinds, self.m, reaction_row(1)), G.row_cost(kinds, self.m, reaction_row(2)))


class StunTest(unittest.TestCase):
    """How long a reaction keeps the victim from acting, in both games, and the reaction choice by it (made-up
    moves)."""

    def setUp(self):
        # TTT2: 0 the stance, 1 and 2 hits that stand up after 23 / 29 frames (END rows), 3 one with no END row,
        # 4 a hit of 13 frames into 5, 8 more frames, then the stance
        still = dict(airborne_start=0, airborne_end=0, transition=G.STANDING)
        moves = [dict(still, cancel=None), dict(still, cancel=0), dict(still, cancel=1), dict(still, cancel=None),
                 dict(still, cancel=2, transition=5), dict(still, cancel=3)]
        self.m = FakeMoveset(['S', 'A', 'B', 'N', 'P', 'Q'], moves, [], [])
        self.m.tables['cancels'] = [dict(direction=G.LIST_END, win_start=n, move_id=to)
                                    for n, to in ((23, G.STANDING), (29, G.STANDING), (13, 5), (8, G.STANDING))]
        self.m.aliases[1] = 0
        # Tekken 3: own 0 the stance (gid 3), 1 a stagger whose END comes at 23 (gid 10), 2 one whose END at 0 has no
        # frame (gid 11)
        own = [move(), move(transition=3, cancel=1), move(transition=3, cancel=2)]
        ids = [NONE] * 64
        ids[3], ids[10], ids[11] = 0, 1, 2
        cancels = [record(X.END, move=3), record(X.END, move=3, win=(23, 255)), record(X.END, move=3, win=(0, 255))]
        common = dfile(0, [move()], [record(X.END, move=3)], [NONE] * 64)
        self.f = moves3.Fighter(moves3.DFile(dfile(FID, own, cancels, ids)), moves3.DFile(common), program(), CELL)

    def test_ttt2_stun(self):
        self.assertEqual(G.ttt2_stun(self.m, 1), 23)
        self.assertEqual(G.ttt2_stun(self.m, 4), 21)         # followed through the next move's END
        self.assertIsNone(G.ttt2_stun(self.m, 3))
        self.assertEqual(G.ttt2_reaction_kind(self.m, 2), (G.STAND, 0, 29))

    def test_tekken3_stun(self):
        self.assertEqual(G.t3_stun(self.f, self.f, 10), 23)
        self.assertIsNone(G.t3_stun(self.f, self.f, 11))      # an END with no frame
        self.assertEqual(G.t3_reaction_kind(self.f, self.f, 10), (G.STAND, 0, 23))

    def test_cost_prefers_the_same_stun(self):
        want = (G.STAND, 0, 23)
        self.assertEqual(G.kind_cost(want, (G.STAND, 0, 23)), 0)
        self.assertEqual(G.kind_cost(want, (G.STAND, 0, 29)), 6 / G.STUN_SCALE)
        self.assertEqual(G.kind_cost(want, (G.STAND, 0, None)), G.STUN_MOST)   # not known: as far as it gets
        self.assertEqual(G.kind_cost(want, (G.STAND, 0, 99)), G.STUN_MOST)
        self.assertLess(G.kind_cost(want, (G.STAND, 0, 99)), G.kind_cost(want, (G.CROUCH_END, 0, 23)))
        self.assertEqual(G.kind_cost((G.STAND, 0, None), (G.STAND, 0, 29)), 0)  # Tekken 3's not known: no cost
        kinds = G.record_kinds(self.f, self.f, (10,) * 21)
        self.assertEqual(G.row_cost(kinds, self.m, reaction_row(1)), 0)
        self.assertGreater(G.row_cost(kinds, self.m, reaction_row(2)), 0)
        self.assertGreater(G.row_cost(kinds, self.m, reaction_row(3)), G.row_cost(kinds, self.m, reaction_row(2)))

    def test_air_entry_of_the_row_without_the_stuns(self):
        # the donor: row 0 plays A (23 frames, as his record's victim move), row 1 plays B (29) and its attacks y and z
        # carry the air entry row 2; x plays row 0 with none. The stun picks row 0; without it, rows 0 and 1 cost the
        # same and row 1 is the more used: the attack plays row 0, and row 1's air entry
        t = self.m.tables
        moves = [dict(mv, hitlevel=0, hit_condition=None) for mv in t['moves']]
        atk = lambda hc: dict(moves[0], hitlevel=0x217, hit_condition=hc)               # noqa: E731
        t['moves'] = moves + [atk(0), atk(1), atk(1)]
        self.m.names += ['x', 'y', 'z']
        t['reactions'] = [reaction_row(1), reaction_row(2), reaction_row(3)]
        t['requirements'] = [dict(condition=G.TT_END, param=0), dict(condition=G.tagsystem.AIR, param=0),
                             dict(condition=G.TT_END, param=0)]
        t['hit_conditions'] = [dict(req=0, damage=10, reactions=0), dict(req=1, damage=10, reactions=2),
                               dict(req=0, damage=10, reactions=1)]
        own = [move(), move(transition=3, cancel=1), move(hit_type=moves3.MID, damage=12, active=(10, 10), reaction=7)]
        ids = [NONE] * 64
        ids[3], ids[10] = 0, 1
        cancels = [record(X.END, move=3), record(X.END, move=3, win=(23, 255))]
        common = dfile(0, [move()], [record(X.END, move=3)], [NONE] * 64)
        f = moves3.Fighter(moves3.DFile(dfile(FID, own, cancels, ids)), moves3.DFile(common),
                           program(reactions={7: (10,) * 21}), CELL)
        g = bare(f)
        g.d, g.dn_first = self.m, {n: i for i, n in enumerate(self.m.names)}
        g.T.update(reactions=[dict(r) for r in t['reactions']], pushbacks=[], pushback_extras=[], hit_conditions=[])
        g.is_attack, g.pushed, g.reactions_used = (lambda ref: True), (lambda ref, rr: rr), collections.Counter()
        start = g.hit_conditions(Ref(False, 2), dict(hitlevel=0x217, hit_condition=None))
        self.assertEqual([h['reactions'] for h in g.T['hit_conditions'][start:]], [2, 0])
        self.assertEqual(g.air_source[Ref(False, 2)], (self.m, 1))
        self.assertIsNone(g.air_reaction(0))             # row 0's own attacks carry none


class PoolTest(unittest.TestCase):
    """A launcher's record when the donor has no launching row: another TTT2 fighter's row, its moves the donor's."""

    def setUp(self):
        still = dict(airborne_start=0, airborne_end=0)
        moves = [dict(still, transition=G.STANDING, hitlevel=0, hit_condition=None),
                 dict(still, transition=G.STANDING, hitlevel=0, hit_condition=None),
                 dict(transition=2, airborne_start=1, airborne_end=48, hitlevel=0, hit_condition=None),
                 dict(still, transition=G.STANDING, hitlevel=0x217, hit_condition=0)]
        hc = [dict(req=0, damage=10, reactions=0)]
        self.donor = FakeMoveset(['S', 'H', 'L', 'x'], moves, [reaction_row(1)], hc)       # its attack: a stagger
        self.other = FakeMoveset(['S', 'H', 'L', 'y'], moves, [reaction_row(2)], hc)       # its attack: a launch
        for m in (self.donor, self.other):
            m.aliases[1] = m.aliases[2] = 0
        own = [move(), move(hit_type=moves3.MID, damage=12, active=(10, 10), reaction=7),
               move(air=(1, 48, 0), transition=12), move(transition=12)]
        ids = [NONE] * 64
        ids[3], ids[20], ids[11], ids[12] = 0, 1, 2, 3
        common = dfile(0, [move()], [record(X.END, move=3)], [NONE] * 64)
        exe = program(reactions={7: (11,) * 21})
        self.f = moves3.Fighter(moves3.DFile(dfile(FID, own, [record(X.END, move=3)], ids)),
                                moves3.DFile(common), exe, CELL)

    def graft(self, pool):
        g = bare(self.f)
        g.d, g.pool, g.dn_first = self.donor, pool, {'S': 0, 'H': 1, 'L': 2, 'x': 3}
        g.T.update(reactions=[], pushbacks=[], pushback_extras=[])
        return g

    def test_donor_row_without_a_pool(self):
        g = self.graft([])
        self.assertEqual(g.reaction(Ref(False, 1), 0x217), 0)
        self.assertGreater(g.reaction_choice[Ref(False, 1)][2], 0)

    def test_borrowed_launch(self):
        g = self.graft([self.other])
        rr = g.reaction(Ref(False, 1), 0x217)
        row = g.T['reactions'][rr]
        self.assertEqual(row['default'], 2)                     # the donor's own move of that name
        self.assertEqual(row['wallslump'], 2)
        self.assertEqual(g.reaction_choice[Ref(False, 1)][2], 0)
        self.assertEqual(g.reaction(Ref(False, 1), 0x217), rr)  # one copy
        self.assertEqual(len(g.T['reactions']), 1)

    def test_pool_rows_need_the_donors_moves(self):
        self.other.names[2] = 'Z'                                # a move the donor does not have
        g = self.graft([self.other])
        self.assertEqual(g.reaction(Ref(False, 1), 0x217), 0)


class AirEntryTest(unittest.TestCase):
    """An attack's air entry: the row TTT2's own attacks of its reaction row play on an airborne opponent, the one
    most of them carry (throws not counted; a tie, between two rows or a row and none: none). Made-up donor: rows 0
    and 1 hit on the ground, row 2 in the air, row 3 is a bound's."""

    def setUp(self):
        still = dict(transition=G.STANDING, airborne_start=0, airborne_end=0)
        atk = lambda hc, level=0x217: dict(still, hitlevel=level, hit_condition=hc)     # noqa: E731
        hit = lambda req, rr: dict(req=req, damage=10, reactions=rr)                    # noqa: E731
        # requirement lists: 0 always, 1 the opponent airborne, 3 a bound
        reqs = [dict(condition=G.TT_END, param=0), dict(condition=G.tagsystem.AIR, param=0),
                dict(condition=G.TT_END, param=0), dict(condition=G.tagsystem.BOUND, param=0),
                dict(condition=G.TT_END, param=0)]
        # hit lists: 0 [air -> 2][-> 0]; 2 [-> 1]; 3 [air -> 2][-> 1]; 5 [bound -> 3][air -> 2][-> 0]
        hcs = [hit(1, 2), hit(0, 0), hit(0, 1), hit(1, 2), hit(0, 1), hit(3, 3), hit(1, 2), hit(0, 0)]
        moves = [dict(still, hitlevel=0, hit_condition=None), atk(0), atk(5), atk(2), atk(3),
                 atk(3, level=G.THROW_LEVEL)]
        self.donor = FakeMoveset(['S', 'p', 'q', 'r', 't', 'w'], moves, [reaction_row(n) for n in (0, 1, 2, 3)],
                                 hcs)
        self.donor.tables['requirements'] = reqs
        self.other = FakeMoveset(['S', 'p', 'q', 'r', 't', 'w'], moves, [reaction_row(n) for n in (0, 1, 2, 3)],
                                 hcs)
        self.other.tables['requirements'] = reqs
        own = [move(), move(hit_type=moves3.MID, damage=12, active=(10, 10), reaction=7)]
        ids = [NONE] * 64
        ids[3], ids[10] = 0, 1
        common = dfile(0, [move()], [record(X.END, move=3)], [NONE] * 64)
        self.f = moves3.Fighter(moves3.DFile(dfile(FID, own, [record(X.END, move=3)], ids)), moves3.DFile(common),
                                program(reactions={7: tuple([10] * 21)}), CELL)

    def graft(self):
        g = bare(self.f)
        g.d = self.donor
        g.dn_first = {n: i for i, n in enumerate(self.donor.names)}
        g.T.update(reactions=[dict(r) for r in self.donor.tables['reactions']], pushbacks=[], pushback_extras=[],
                   hit_conditions=[])
        return g

    def test_majority_of_the_rows_attacks(self):
        g = self.graft()
        self.assertEqual(g.air_reaction(0), 2)          # p and q (a bound move too): their air entry
        self.assertIsNone(g.air_reaction(1))            # r none, t row 2: a tie (the throw w is not counted)
        self.assertIsNone(g.air_reaction(3))            # no attack's unconditional hit plays it

    def test_a_tie_between_two_rows_gives_none(self):
        g = self.graft()
        t = self.donor.tables
        n = len(t['hit_conditions'])
        # two more attacks whose unconditional hit plays row 3: [air -> 0][-> 3] and [air -> 1][-> 3]
        t['hit_conditions'] += [dict(req=1, damage=10, reactions=0), dict(req=0, damage=10, reactions=3),
                                dict(req=1, damage=10, reactions=1), dict(req=0, damage=10, reactions=3)]
        t['moves'] = t['moves'] + [dict(t['moves'][1], hit_condition=n), dict(t['moves'][1], hit_condition=n + 2)]
        self.assertIsNone(g.air_reaction(3))            # row 0 once, row 1 once: no row most of them carry
        self.assertEqual(sum(g.stats.values()), 1)      # (counted)
        t['moves'].append(dict(t['moves'][1], hit_condition=n))
        g._air.clear()
        self.assertEqual(g.air_reaction(3), 0)          # row 0 twice, row 1 once

    def test_hit_conditions_lead_with_the_air_entry(self):
        g = self.graft()
        g.is_attack, g.pushed, g.reactions_used = (lambda ref: True), (lambda ref, rr: rr), collections.Counter()
        g.reaction = lambda ref, level: 0
        start = g.hit_conditions(Ref(False, 1), dict(hitlevel=0x217, hit_condition=None))
        air, ground = g.T['hit_conditions'][start:start + 2]
        self.assertEqual([(r['condition'], r['param']) for r in g.T['requirements'][air['req']:air['req'] + 2]],
                         [(G.tagsystem.AIR, 0), (G.TT_END, 0)])
        self.assertEqual((air['reactions'], air['damage']), (2, 12))
        always = g.requirements([])
        self.assertEqual((ground['req'], ground['reactions'], ground['damage']), (always, 0, 12))
        g.reaction = lambda ref, level: 1                # a row without one: the single entry, as before
        start = g.hit_conditions(Ref(False, 1), dict(hitlevel=0x217, hit_condition=None))
        self.assertEqual(g.T['hit_conditions'][start:], [dict(req=always, damage=12, reactions=1)])

    def test_borrowed_row_borrows_its_air_entry(self):
        g = self.graft()
        rr = g._borrow_reaction(self.other, 0)
        air = g.air_reaction(rr)
        self.assertNotIn(air, (None, 2))                 # a copy of the other moveset's air row
        self.assertEqual(g.T['reactions'][air]['default'], 2)       # its move the donor's of that name
        self.other.names[2] = 'Z'                        # its air row names a move the donor lacks: none
        g = self.graft()
        self.assertIsNone(g.air_reaction(g._borrow_reaction(self.other, 0)))
        self.assertEqual(sum(g.dropped.values()), 1)


class LoopTest(unittest.TestCase):
    """A string of his that runs back into itself with every link natural (open_loops): its closing row starts on its
    move's last frame, its window kept. Made-up moves: S his stance, R a reaction whose move ends at frame 26 (the
    recovery), A, B, C his attacks (first active 6, 12, 19; END 21, 40, 45) in the string A > B > C > A, its rows at
    6, 14 and 20 (hit to hit 12, 21 and 7 frames: all under 26)."""

    @staticmethod
    def row(move_id, start, direction=0, button=G.PRESS | 1, win=(1, 20)):
        return dict(direction=direction, button=button, req=0, extradata=0, win_start=win[0], win_end=win[1],
                    start_frame=start, move_id=move_id, option=0)

    def graft(self, c_start=20, c_end=45, share=False, a_rows=(), c_rows=None, group=False):
        g = bare(fighter())
        g.T['requirements'] = [dict(condition=G.TT_END, param=0)]
        end = lambda f: self.row(G.STANDING, f, G.LIST_END, 0, (f, G.OPEN))      # noqa: E731
        closing = [self.row(1, c_start)] if c_rows is None else list(c_rows)
        groups = []
        if group:                                        # C's closing rows in a group of its list
            groups = closing + [dict(self.row(0, 0, G.GROUP_END, 0, (0, 0)))]
            closing = [self.row(0, 0, G.GROUP, 0, (0, 0))]
        cancels = [self.row(1, 1), end(1),                                           # 0: S
                   end(26)]                                                          # 2: R
        a = len(cancels)
        cancels += list(a_rows) + [self.row(2, 6, win=(1, 10)), end(21)]             # A
        b = len(cancels)
        cancels += [self.row(3, 14, win=(1, 14)), end(40)]                           # B
        c = len(cancels)
        cancels += closing + [end(c_end)]                                            # C
        atk = lambda cl, fa: dict(cancel=cl, transition=G.STANDING, hitlevel=0x217, hit_condition=0,  # noqa: E731
                                  first_active=fa)
        moves = [dict(cancel=0, transition=G.STANDING, hitlevel=0, hit_condition=None, first_active=0),
                 atk(a, 6), atk(b, 12), atk(c, 19),
                 dict(cancel=2, transition=G.STANDING, hitlevel=0, hit_condition=None, first_active=0)]
        if share:
            moves.append(atk(c, 19))                     # D: another move with C's list
        g.T.update(moves=moves, cancels=cancels, group_cancels=groups,
                   hit_conditions=[dict(req=0, damage=9, reactions=0)],
                   reactions=[{f: 4 for f in G.STANDING_FIELDS}])
        g.newidx = {Ref(False, i): i for i in range(4)}
        g.aliases = [0, 0, 0] + [0] * 53
        return g

    def closing(self, g):
        return G.tagsystem.cancels(g.T, g.T['moves'][3]['cancel'])

    def test_closing_row_starts_on_the_last_frame(self):
        g = self.graft()
        self.assertEqual(g.recovery(0), 26)
        links, rec = g.natural_links()
        self.assertEqual(sorted((a, b, gap) for a in links for _, b, gap in links[a]),
                         [(1, 2, 12), (2, 3, 21), (3, 1, 7)])
        self.assertEqual(g.open_loops(), 1)
        rows = self.closing(g)
        # C's last frame (its END at 45): hit to hit 44 - 19 + 6 = 31; the window as it was
        self.assertEqual((rows[0]['move_id'], rows[0]['start_frame'], rows[0]['win_end']), (1, 44, 20))
        self.assertEqual([r['start_frame'] for r in G.tagsystem.cancels(g.T, 3)], [6, 21])   # A, B as they were
        self.assertEqual([r['start_frame'] for r in G.tagsystem.cancels(g.T, 5)], [14, 40])
        self.assertEqual(g.loop_rows(g.natural_links()[0]), [])
        self.assertEqual(g.open_loops(), 0)

    def test_open_already(self):
        g = self.graft(c_start=40)                       # hit to hit 27: one frame over the recovery, no natural link
        self.assertNotIn(3, g.natural_links()[0])
        self.assertEqual(g.open_loops(), 0)
        g = self.graft(c_start=39)                       # 26: on the frame he could act again, natural
        self.assertEqual(g.open_loops(), 1)

    def test_dropped_when_the_move_ends_first(self):
        g = self.graft(c_end=35)                         # at frame 34, hit to hit 21: still under 26
        self.assertEqual(g.open_loops(), 1)
        self.assertEqual([r['direction'] for r in self.closing(g)], [G.LIST_END])
        g = self.graft(c_end=40)                         # at frame 39, hit to hit 26: as long as the recovery
        self.assertEqual(g.open_loops(), 1)
        self.assertEqual([r['direction'] for r in self.closing(g)], [G.LIST_END])
        g = self.graft(c_end=41)                         # at frame 40, hit to hit 27: kept
        self.assertEqual(g.open_loops(), 1)
        self.assertEqual(self.closing(g)[0]['start_frame'], 40)

    def test_shared_list_is_copied(self):
        g = self.graft(share=True)
        g.open_loops()
        self.assertNotEqual(g.T['moves'][3]['cancel'], 7)
        self.assertEqual(G.tagsystem.cancels(g.T, g.T['moves'][5]['cancel'])[0]['start_frame'], 20)

    def test_row_before_the_hit_is_no_link(self):
        # A's row into B taken at frame 4, before A's first active frame 6: A never hits; the press row of A at 6
        # comes after it in the list and is the link
        g = self.graft(a_rows=[self.row(2, 4, win=(1, 4))])
        links, _ = g.natural_links()
        self.assertEqual([r['start_frame'] for r, _, _ in links[1]], [6])

    def test_closing_row_in_a_group(self):
        g = self.graft(group=True)
        self.assertEqual(g.open_loops(), 1)
        rows = self.closing(g)
        self.assertEqual(rows[0]['direction'], G.GROUP)
        self.assertNotEqual(rows[0]['move_id'], 0)       # a copy of the group with the row moved
        new = G.tagsystem.chain(g.T['group_cancels'], rows[0]['move_id'], lambda x: x['direction'] == G.GROUP_END)
        self.assertEqual([x['start_frame'] for x in new], [44, 0])
        self.assertEqual(g.T['group_cancels'][0]['start_frame'], 20)     # the group as it was
        self.assertEqual(g.T['cancels'][7]['move_id'], 0)                # C's old list as it was

    def test_two_closing_rows_in_one_list(self):
        # C goes back to A by 1 and by 2: both rows move, each counted once
        g = self.graft(c_rows=[self.row(1, 20), self.row(1, 20, button=G.PRESS | 2)])
        self.assertEqual(g.open_loops(), 2)
        self.assertEqual([r['start_frame'] for r in self.closing(g)[:2]], [44, 44])


class FloorAirTest(unittest.TestCase):
    """Attacks a mashed input repeats on a wall-splatted opponent get the knock-down air entry (floor_air_hits).
    Made-up moveset: S his stance; G the move of the generic air slot (a row naming WALL, its END at 42); K a
    knock-down air move (no wall rows); his attacks A (first active 5, a row by 4 into B at 9, END 20), B (first
    active 4, END 16), C (by 3; first active 5, END 60), H (a high by 1, first active 4, a row by 1 into L at 8,
    END 29), L (first active 6, END 26), P (by f+2; first active 7, a row by 2 into Q at 1, window 1-5, END 24) and Q
    (first active 5, END 52). The donor's air entries: row 2 (G) on three attacks, row 1 (K) on two."""

    @staticmethod
    def row(move_id, start, direction=0, button=0, win=(1, G.OPEN), req=0):
        return dict(direction=direction, button=button, req=req, extradata=0, win_start=win[0], win_end=win[1],
                    start_frame=start, move_id=move_id, option=0)

    def graft(self, g_end=42):
        g = bare(fighter())
        end = lambda f, to=G.STANDING: self.row(to, f, G.LIST_END, 0, (f, G.OPEN))    # noqa: E731
        press = lambda to, b, f=1, win=(1, G.OPEN): self.row(to, f, 0, G.PRESS | b, win)  # noqa: E731
        # requirement lists: 0 [(0, 0)] (rows), 1 none (an unconditional hit), 2 the opponent airborne, 4 WALL
        g.T['requirements'] = [dict(condition=0, param=0), dict(condition=G.TT_END, param=0),
                               dict(condition=G.tagsystem.AIR, param=0), dict(condition=G.TT_END, param=0),
                               dict(condition=G.WALL, param=4), dict(condition=G.TT_END, param=0)]
        g.req_index = G.Graft3._index_lists(g.T['requirements'], lambda r: r['condition'] == G.TT_END,
                                            lambda r: (r['condition'], r['param']))
        S, Gm, K, A, B, C, H, L, W, P, Q = range(11)
        cancels = [press(A, 8), press(C, 4), press(H, 1), self.row(P, 1, 1 << 6, G.PRESS | 2), end(0, S),  # 0: S
                   self.row(W, 1, req=4), end(g_end),                               # 5: G
                   end(37),                                                         # 7: K
                   press(B, 8, 9, (1, 9)), end(20),                                 # 8: A
                   end(16),                                                         # 10: B
                   end(60),                                                         # 11: C
                   press(L, 1, 8, (1, 8)), end(29),                                 # 12: H
                   end(26),                                                         # 14: L
                   end(10),                                                         # 15: W
                   press(Q, 2, 1, (1, 5)), end(24),                                 # 16: P
                   end(52)]                                                         # 18: Q
        still = lambda cl: dict(cancel=cl, transition=G.STANDING, hitlevel=0, hit_condition=None,  # noqa: E731
                                first_active=0)
        atk = lambda cl, fa, hc=0: dict(cancel=cl, transition=G.STANDING, hitlevel=0x217, hit_condition=hc,  # noqa
                                        first_active=fa)
        g.T.update(moves=[still(0), still(5), still(7), atk(8, 5), atk(10, 4), atk(11, 5), atk(12, 4), atk(14, 6),
                          still(15), atk(16, 7), atk(18, 5)],
                   cancels=cancels, group_cancels=[], cancel_extras=[dict(value=0), dict(value=G.KEEP_FRAME)],
                   hit_conditions=[dict(req=1, damage=7, reactions=0)],
                   reactions=[reaction_row(S), reaction_row(K), reaction_row(Gm)])
        g.newidx = {Ref(False, i): i for i in (S, A, B, C, H, L, P, Q)}
        g.aliases = [0] * 56
        g.aliases[G.STANDING - 0x8000], g.aliases[G.GENERIC_AIR - 0x8000] = S, Gm
        types_ = {H: moves3.HIGH}
        g.f = types.SimpleNamespace(move=lambda ref: types.SimpleNamespace(hit_type=types_.get(ref.index, moves3.MID)))
        donor_moves = [dict(hitlevel=0x217, hit_condition=h, first_active=5) for h in (0, 0, 2, 2, 2)]
        g.d = FakeMoveset(['a', 'b', 'c', 'd', 'e'], donor_moves, [reaction_row(0)] * 3,
                          [dict(req=2, damage=7, reactions=1), dict(req=1, damage=7, reactions=0),
                           dict(req=2, damage=7, reactions=2), dict(req=1, damage=7, reactions=0)])
        g.d.tables['requirements'] = g.T['requirements']
        return g

    def test_mashed_rounds(self):
        g = self.graft()
        # 4: A hits at 5, B at 13 (row at 9), A again after B's END and the stance's row: 30
        self.assertEqual(g.mashed(1 << 6, 8), ([(5, 3), (13, 4)], 30))
        self.assertEqual(g.mashed(G.NEUTRAL, 4), ([(5, 5)], 65))         # C: every 60 frames
        self.assertEqual(g.mashed(G.NEUTRAL, 1), ([(4, 6), (14, 7)], 38))  # H > L (row at 8)
        self.assertIsNone(g.mashed(G.NEUTRAL, 2))                          # 2: nothing
        # f+2 on every frame: P's row into Q taken at frame 1, before P's hit: Q alone, 53 frames apart
        self.assertEqual(g.mashed(1 << 6, 2), ([(6, 10)], 59))
        # once a round: P alone (its row needs a press), every 24 frames; A alone (B's row not taken), every 20
        self.assertEqual(g.mashed(1 << 6, 2, once=True), ([(7, 9)], 31))
        self.assertEqual(g.mashed(1 << 6, 8, once=True), ([(5, 3)], 25))

    def test_kept_frame_count(self):
        g = self.graft()
        g.T['moves'][4]['first_active'] = 12             # B from its frame 1: its hit 12 frames after A's row
        self.assertEqual(g.mashed(1 << 6, 8), ([(5, 3), (21, 4)], 30))
        g.T['cancels'][8]['extradata'] = 1               # A's row into B keeps the frame count: B goes on from 10
        self.assertEqual(g.mashed(1 << 6, 8), ([(5, 3), (12, 4)], 21))
        g.T['moves'][4]['first_active'] = 8              # entered after its first active frame: no hit of B
        self.assertEqual(g.mashed(1 << 6, 8), ([(5, 3)], 21))

    def test_knock_down_air_row(self):
        g = self.graft()
        self.assertEqual(g.knock_down_air(), 1)          # row 2 (more votes) puts him on the wall: not it
        self.assertTrue(g.wall_rows(g.slot_target(g.T['reactions'][2]['default'])))
        self.assertFalse(g.wall_rows(g.slot_target(g.T['reactions'][1]['default'])))
        g.d.tables['hit_conditions'] = g.d.tables['hit_conditions'] + [dict(req=2, damage=7, reactions=0),
                                                                       dict(req=1, damage=7, reactions=0)]
        g.d.names += ['f', 'g']                          # two more attacks with row 0 (the stance): a tie with row 1
        g.d.tables['moves'] = g.d.tables['moves'] + [dict(hitlevel=0x217, hit_condition=4, first_active=5)] * 2
        g._air = {}                                      # air_entries counted again
        votes = collections.Counter()
        for c in g.air_entries(g.d).values():
            votes.update({rr: n for rr, n in c.items() if rr is not None})
        self.assertEqual((votes[0], votes[1], votes[2]), (2, 2, 3))
        self.assertIsNone(g.knock_down_air())

    def test_held_on_the_wall(self):
        g = self.graft()
        # 4: 8 and 17 frames between hits, under G's 42: A and B; C 60 apart: not; H > L: the high left out, L
        # alone every 34 frames: L, not H; f+2: Q 53 apart, not; once a round P alone every 24: P
        self.assertEqual(g.held_on_the_wall(), [3, 4, 7, 9])
        self.assertEqual(self.graft(g_end=34).held_on_the_wall(), [3, 4, 9])
        self.assertEqual(self.graft(g_end=17).held_on_the_wall(), [])

    def test_pop_frames(self):
        g = self.graft()
        # the move a hit plays on a slumped opponent (its reaction row's wallslump field): END 21, so a next hit up to
        # 22 frames later still finds him in the air
        g.T['moves'].append(dict(cancel=len(g.T['cancels']), transition=G.STANDING, hitlevel=0, hit_condition=None,
                                 first_active=0))
        g.T['cancels'].append(self.row(G.STANDING, 21, G.LIST_END, 0, (21, G.OPEN)))
        g.T['reactions'][0] = dict(g.T['reactions'][0], wallslump=11)
        self.assertEqual(g.pop_frames(3), 22)
        # A > B 8 and 17 apart, A alone 20: A and B; L alone every 34, P alone every 24: two in a row over 22, not
        self.assertEqual(g.held_on_the_wall(), [3, 4])

    def test_floor_air_hits(self):
        g = self.graft()
        self.assertEqual(g.floor_air_hits(), [3, 4, 7, 9])
        for i in (3, 4, 7, 9):
            air, ground = G.tagsystem.hits(g.T, g.T['moves'][i]['hit_condition'])
            self.assertEqual([c for c, _ in G.tagsystem.reqs(g.T, air['req'])], [G.tagsystem.AIR])
            self.assertEqual((air['reactions'], air['damage']), (1, 7))
            self.assertEqual(ground, dict(req=1, damage=7, reactions=0))
        self.assertEqual(g.T['moves'][5]['hit_condition'], 0)            # C as it was
        self.assertEqual(g.T['moves'][10]['hit_condition'], 0)           # Q as it was
        self.assertEqual(g.T['hit_conditions'][0], dict(req=1, damage=7, reactions=0))
        self.assertEqual(g.held_on_the_wall(), [])       # their air hit knocks down now: none left
        self.assertEqual(g.floor_air_hits(), [])

    def test_wall_air_entry_replaced(self):
        g = self.graft()
        g.T['hit_conditions'] += [dict(req=2, damage=7, reactions=2), dict(req=1, damage=7, reactions=0)]
        g.T['moves'][4]['hit_condition'] = 1             # B already has an air entry, into G's row: replaced
        self.assertIn(4, g.held_on_the_wall())
        g.floor_air_hits()
        self.assertEqual([h['reactions'] for h in G.tagsystem.hits(g.T, g.T['moves'][4]['hit_condition'])], [1, 0])


class StanceRestartTest(unittest.TestCase):
    """Attacks a mashed input repeats through the stance, every hit before the opponent can act, get a later END
    (stance_restarts). Made-up moveset: S his stance; R a hit reaction whose END is at 19 (every hit's: recovery 19);
    his attacks A (by 1; first active 6, END 19), B (by 8; first active 5, END 26), X (by 2; first active 4, a row by
    2 into Y at 7, window 1-7, END 33), Y (first active 3, END 18) and Z (by 4; first active 5, a row by 4 into
    itself at 15, window 1-15, END 40)."""

    row = staticmethod(FloorAirTest.row)

    def graft(self):
        g = bare(fighter())
        g.T['requirements'] = [dict(condition=0, param=0), dict(condition=G.TT_END, param=0)]
        g.req_index = G.Graft3._index_lists(g.T['requirements'], lambda r: r['condition'] == G.TT_END,
                                            lambda r: (r['condition'], r['param']))
        S, R, A, B, X, Y, Z = range(7)
        end = lambda f, to=G.STANDING: self.row(to, f, G.LIST_END, 0, (f, G.OPEN))    # noqa: E731
        press = lambda to, b, f=1, win=(1, G.OPEN): self.row(to, f, 0, G.PRESS | b, win)  # noqa: E731
        cancels = [press(A, 1), press(B, 8), press(X, 2), press(Z, 4), end(0, S),     # 0: S
                   end(19),                                                         # 5: R
                   end(19),                                                         # 6: A
                   end(26),                                                         # 7: B
                   press(Y, 2, 7, (1, 7)), end(33),                                 # 8: X
                   end(18),                                                         # 10: Y
                   press(Z, 4, 15, (1, 15)), end(40)]                               # 11: Z
        still = lambda cl: dict(cancel=cl, transition=G.STANDING, hitlevel=0, hit_condition=None,  # noqa: E731
                                first_active=0)
        atk = lambda cl, fa: dict(cancel=cl, transition=G.STANDING, hitlevel=0x217, hit_condition=0,  # noqa: E731
                                  first_active=fa)
        g.T.update(moves=[still(0), still(5), atk(6, 6), atk(7, 5), atk(8, 4), atk(10, 3), atk(11, 5)],
                   cancels=cancels, group_cancels=[], cancel_extras=[dict(value=0)],
                   hit_conditions=[dict(req=1, damage=9, reactions=0)], reactions=[reaction_row(R)])
        g.newidx = {Ref(False, i): i for i in (S, A, B, X, Y, Z)}
        g.aliases = [0] * 56
        g.aliases[G.STANDING - 0x8000] = S
        return g

    def end(self, g, i):
        return g.move_end(i)[0]

    def test_later_ends(self):
        g = self.graft()
        _, rec = g.natural_links()
        self.assertEqual(rec[2], 19)
        # A alone every 19 frames = its recovery: one more; X > Y, Y's END round to X 19 after Y's hit: Y's one more;
        # B every 26: free; Z goes round by its own row (open_loops' business): as it was
        self.assertEqual(g.stance_restarts(), {2: 1, 5: 1})
        self.assertEqual([self.end(g, i) for i in range(2, 7)], [20, 26, 33, 19, 40])
        self.assertEqual(self.end_row(g, 2)['start_frame'], 20)
        self.assertEqual(g.T['cancels'][6]['win_start'], 19)                      # A's old list as it was
        self.assertEqual(g.stance_restarts(), {})                                 # none left

    def test_recovery_by_more_frames(self):
        g = self.graft()
        g.T['cancels'][6] = dict(g.T['cancels'][6], win_start=9, start_frame=9)    # A every 9: 10 under 19
        self.assertEqual(g.stance_restarts()[2], 11)
        self.assertEqual(self.end(g, 2), 20)

    @staticmethod
    def end_row(g, i):
        return [r for r in G.tagsystem.cancels(g.T, g.T['moves'][i]['cancel']) if r['direction'] == G.LIST_END][-1]

    def clip(self, g, i, frames):
        """Move i's clip: `frames` long (the END at frame 0, or no list, ends with it)."""
        orig = g.move_end
        g.move_end = lambda j: (frames, g.slot_target(G.STANDING)) if j == i and (
            g.T['moves'][i]['cancel'] is None or self.end_row(g, i)['win_start'] == 0) else orig(j)

    def test_end_at_the_clips_end(self):
        g = self.graft()
        g.T['cancels'][6] = dict(g.T['cancels'][6], win_start=0, start_frame=0)    # A's END: the clip's end, 19
        self.clip(g, 2, 19)
        self.assertEqual(g.stance_restarts(), {2: 1, 5: 1})
        self.assertEqual((self.end_row(g, 2)['win_start'], self.end_row(g, 2)['start_frame']), (20, 20))

    def test_no_list(self):
        g = self.graft()
        g.T['moves'][2]['cancel'] = None                                           # A: no list, a clip of 19
        self.clip(g, 2, 19)
        self.assertEqual(g.stance_restarts(), {2: 1, 5: 1})
        end = self.end_row(g, 2)
        self.assertEqual((end['win_start'], end['start_frame'], end['move_id']), (20, 20, G.STANDING))


class TTT2RowsTest(unittest.TestCase):
    """TTT2's rows in his states keep TTT2's own inputs (none, the tag button, an item) and leave a press Tekken 3
    has to him: the donor's rows merged into his states (merge_donor_extras), the rows of the donor's table into the
    donor's own moves (foreign_presses). Made-up donor: S and G TTT2 common moves, J and K the donor's own, V a move
    only his opponents play (no row or slot goes to it)."""

    @staticmethod
    def row(direction, button=0, move_id=0, req=0):
        return dict(direction=direction, button=button, req=req, extradata=0, win_start=1, win_end=G.OPEN,
                    start_frame=1, move_id=move_id, option=0)

    def graft(self, cancels, groups):
        g = bare(fighter())
        # requirement lists: 0 always, 2 an item worn, 4 the CPU plays, 6 a player plays
        g.T['requirements'] = [dict(condition=0, param=0), dict(condition=G.TT_END, param=0),
                               dict(condition=G.ITEM, param=5), dict(condition=G.TT_END, param=0),
                               dict(condition=G.CPU, param=1), dict(condition=G.TT_END, param=0),
                               dict(condition=G.CPU, param=0), dict(condition=G.TT_END, param=0)]
        moves = [dict(cancel=c, transition=0) for c in (0, 0, 7, 7, 0)]
        g.d = FakeMoveset(['S', 'J', 'K', 'G', 'V'], moves, [], [])
        g.d.tables.update(cancels=[dict(r) for r in cancels], group_cancels=[dict(r) for r in groups])
        g.T.update(moves=[dict(m) for m in moves] + [dict(cancel=9, transition=5)], cancels=[dict(r) for r in cancels],
                   group_cancels=[dict(r) for r in groups])
        g.ttt2_only_generic = {'S', 'G'}
        g.newidx = {Ref(False, 0): 5}                    # his own move 5 (list 9)
        g.aliases = [0, 5, 5, 1] + [0] * 52             # slot 3: J
        g.cache = {}
        return g

    def test_ttt2_input(self):
        row = self.row
        g = self.graft([], [])
        for r in (row(0), row(G.LIST_END, 0, 1), row(0, G.tagsystem.TAG_BUTTON), row(0x8, G.PRESS | 1 | 0x20000),
                  row(0x100, G.PRESS | 6, req=2), row(0x100, req=4)):
            self.assertTrue(g.ttt2_input(r), r)
        for r in (row(0x8003), row(0x20), row(0, G.PRESS | 3), row(G.DASH_FORWARD), row(G.SEQ0 + 1),
                  row(0x100, G.PRESS | 6), row(0x100, req=6)):
            self.assertFalse(g.ttt2_input(r), r)

    def test_merged_rows_keep_ttt2s_own(self):
        row = self.row
        tag = G.tagsystem.TAG_BUTTON
        groups = [row(0x2, G.PRESS | 1, 0), row(0, tag, 3), row(G.GROUP_END)]
        g = self.graft([], groups)
        cl = [row(0x8, G.PRESS | 1, 5), row(G.LIST_END, 0, 5)]
        dc = [row(0x8003, 0, 0), row(0, tag, 3), row(G.GROUP, 0, 0), row(0, 0, 3), row(G.LIST_END, 0, 0)]
        out = g.merge_donor_extras(cl, dc)
        self.assertEqual([(r['direction'], r['button'], r['move_id']) for r in out],
                         [(0, tag, 3), (G.GROUP, 0, 3), (0, 0, 3), (0x8, G.PRESS | 1, 5), (G.LIST_END, 0, 5)])
        self.assertEqual(g.T['group_cancels'][3:], [groups[1], groups[2]])        # the group's tag row: a copy
        self.assertEqual(g.T['group_cancels'][:3], groups)
        self.assertEqual(sum(g.stats.values()), 2)                                  # the up tap, the d/b+1

    def test_donor_table_presses_into_the_donors_moves(self):
        row = self.row
        tag = G.tagsystem.TAG_BUTTON
        cancels = [row(0, G.PRESS | 3, 1),              # 1+2 into J: dropped
                   row(0, G.PRESS | 3, 3),              # 1+2 into G (common): kept
                   row(0, tag, 1),                      # the tag button into J: kept
                   row(G.GROUP, 0, 0),                  # a copy of the group without its d/f+1
                   row(0x8003, 0, 0x8003),              # an up tap into slot 3 (J): dropped
                   row(0x100, G.PRESS | 6, 2, req=2),   # an item's row into K: kept
                   row(G.LIST_END, 0, 1),               # the END into J: kept
                   row(0, G.PRESS | 2, 3), row(G.LIST_END, 0, 0),               # 7: K's and G's, unchanged
                   row(0, G.PRESS | 1, 1), row(G.LIST_END, 0, 5)]               # 9: his own move's (not his to drop)
        groups = [row(0x8, G.PRESS | 1, 1), row(0, 0, 1), row(G.GROUP_END)]
        g = self.graft(cancels, groups)
        self.assertEqual(g.his_states(), {0, 1, 2, 3, 5})
        self.assertEqual(g.foreign_presses(5), 3)
        new = len(cancels)
        self.assertEqual([m['cancel'] for m in g.T['moves']], [new, new, 7, 7, 0, 9])     # V keeps the donor's
        self.assertEqual([(r['direction'], r['button'], r['move_id']) for r in g.T['cancels'][new:]],
                         [(0, G.PRESS | 3, 3), (0, tag, 1), (G.GROUP, 0, 3), (0x100, G.PRESS | 6, 2),
                          (G.LIST_END, 0, 1)])
        self.assertEqual(g.T['group_cancels'][3:], [groups[1], groups[2]])
        self.assertEqual(g.T['cancels'][:new], cancels)                             # the donor's left as they were
        self.assertEqual(g.T['group_cancels'][:3], groups)


class RunRowsTest(unittest.TestCase):
    """The donor's run rows (a run's input, then a button, into its run attacks; TTT2's tag-ins and movement states
    carry them too) play his run's answer to that press, in his states and in TTT2's. Made-up donor: S and G TTT2
    common moves, J and K the donor's own, R its run (a move of the run's role); his stance 5, his run 6, 7 and 8,
    his attacks 9, 10, 11."""

    @staticmethod
    def row(direction, button=0, move_id=0, req=0):
        return dict(direction=direction, button=button, req=req, extradata=0, win_start=1, win_end=G.OPEN,
                    start_frame=1, move_id=move_id, option=0)

    def graft(self, runs=(6, 7, 8)):
        row, seq = self.row, G.SEQ0
        g = bare(fighter())
        # requirement lists: 0 always, 2 the carry (a made-up moveset variable test), 4 turned to a side
        g.T['requirements'] = [dict(condition=0, param=0), dict(condition=G.TT_END, param=0),
                               dict(condition=50, param=1), dict(condition=G.TT_END, param=0),
                               dict(condition=G.TURNED[0], param=0), dict(condition=G.TT_END, param=0)]
        g.req_index = G.Graft3._index_lists(g.T['requirements'], lambda r: r['condition'] == G.TT_END,
                                            lambda r: (r['condition'], r['param']))
        # input sequences: 0 = f, N, f+1; 1 = f, N, f+3+4
        g.T['inputs'] = [dict(direction=0x40, button=G.RELEASED), dict(direction=G.NEUTRAL, button=G.RELEASED),
                         dict(direction=0x40, button=G.PRESS | 1), dict(direction=0x40, button=G.RELEASED),
                         dict(direction=G.NEUTRAL, button=G.RELEASED), dict(direction=0x40, button=G.PRESS | 0xC)]
        g.T['input_sequences'] = [dict(s_00=0, window=99, amount=3, inputs=0),
                                  dict(s_00=0, window=99, amount=3, inputs=3)]
        cancels = [row(G.LIST_END, 0, 0),                                           # 0: the END
                   row(seq, 0, 1, 2), row(seq + 1, 0, 3, 2), row(0, G.PRESS | 2, 2),      # 1: S, a TTT2 state
                   row(0, G.tagsystem.TAG_BUTTON, 1), row(G.LIST_END, 0, 0),
                   row(seq, 0, 1, 2), row(seq + 1, 0, 3, 2), row(0x20, G.PRESS | 1, 2),   # 6: R, the donor's run
                   row(G.LIST_END, 0, 0),
                   row(seq, 0, 1, 2), row(seq + 1, 0, 2, 2), row(0x40, G.PRESS | 1, 9),   # 10: his stance
                   row(G.LIST_END, 0, 5),
                   row(0x40, G.PRESS | 1, 9, 4), row(0x70, G.PRESS | 1, 10),              # 14: his run
                   row(G.LIST_END, 0, 6),
                   row(0x40, G.PRESS | 1, 11), row(G.LIST_END, 0, 8)]                    # 17: his run, other
        moves = [dict(cancel=c, transition=0) for c in (1, 0, 0, 0, 6)]
        g.d = FakeMoveset(['S', 'J', 'K', 'G', 'Dn_' + G.RUN], moves, [], [])
        g.d.tables.update(cancels=[dict(r) for r in cancels], group_cancels=[],
                          requirements=[dict(r) for r in g.T['requirements']])
        g.T.update(moves=[dict(m) for m in moves] + [dict(cancel=c, transition=5) for c in (10, 14, 14, 17, 0, 0, 0)],
                   cancels=[dict(r) for r in cancels], group_cancels=[])
        g.ttt2_only_generic = {'S', 'G'}
        g.newidx = {Ref(False, k): 5 + k for k in range(7)}
        g.labels = {Ref(False, k - 5): G.RUN for k in runs}
        g.aliases = [0, 5, 5] + [0] * 53
        g.cache = {}
        return g

    def test_run_rows(self):
        row, seq = self.row, G.SEQ0
        g = self.graft()
        self.assertTrue(g.run_row(row(seq, 0, 1, 2)))               # the run's f, N, f+1 into J
        self.assertFalse(g.run_row(row(seq, 0, 1, 0)))              # ... without the run's requirement
        self.assertFalse(g.run_row(row(seq + 1, 0, 3, 2)))          # into G, a common move
        self.assertTrue(g.run_row(row(seq + 1, 0, 2, 2)))           # into K
        self.assertFalse(g.run_row(row(0x20, G.PRESS | 1, 2)))      # a plain press
        self.assertEqual(g.ttt2_own(row(seq, 0, 1, 2))['move_id'], 1)  # merged into his state: kept for now
        self.assertIsNone(g.ttt2_own(row(seq + 1, 0, 3, 2)))

    def test_his_runs_answer(self):
        g = self.graft()
        turned = ((G.TURNED[0], 0),)
        self.assertEqual(g.run_answer(G.SEQ0), [(turned, 9), ((), 10)])    # 6 and 7 against 8's
        self.assertIsNone(g.run_answer(G.SEQ0 + 1))                        # no row of his run takes 3+4
        self.assertIsNone(self.graft(runs=(6, 8)).run_answer(G.SEQ0))     # a tie

    def test_run_rows_play_his_runs_answer(self):
        g = self.graft()
        new = len(g.T['cancels'])
        self.assertEqual(g.foreign_presses(5), 2)       # K's 2 in S; his stance's 3+4 run row (no answer)
        carry_turned, carry = g.requirements([(50, 1), (G.TURNED[0], 0)]), g.requirements([(50, 1)])
        lists = [g.T['moves'][i]['cancel'] for i in range(12)]
        self.assertEqual(lists[1:], [0, 0, 0, 6, lists[5], 14, 14, 17, 0, 0, 0])
        rows = lambda start: [(r['direction'], r['button'], r['req'], r['move_id'])               # noqa: E731
                              for r in G.tagsystem.cancels(g.T, start)]
        seq = G.SEQ0
        self.assertEqual(rows(lists[0]), [(seq, 0, carry_turned, 9), (seq, 0, carry, 10), (seq + 1, 0, 2, 3),
                                          (0, G.tagsystem.TAG_BUTTON, 0, 1), (G.LIST_END, 0, 0, 0)])
        self.assertEqual(rows(lists[5]), [(seq, 0, carry_turned, 9), (seq, 0, carry, 10),
                                          (0x40, G.PRESS | 1, 0, 9), (G.LIST_END, 0, 0, 5)])
        self.assertGreaterEqual(min(lists[0], lists[5]), new)                           # copies
        self.assertEqual(g.T['cancels'][:new], g.d.tables['cancels'])                     # the donor's left


class PoseTest(unittest.TestCase):
    def test_pose_kinds(self):
        kind = G.Graft3.POSE_KIND
        self.assertEqual([kind.match(n).group(1) for n in ('zz_srm', 'xx_sls', 'ab_slm_02', 'zz_wnm_1', 'qq_wes_1')],
                         ['s', 's', 's', 'w', 'w'])
        for n in ('ZZ_sIDLE9', 'zz_sm_contQ2', 'ab_s00', 'ab_w03', 'Zz_IDLE'):
            self.assertIsNone(kind.match(n), n)

    def test_voice_types(self):
        self.assertEqual(G.VOICE_TYPES, {2: 2})                  # shouts; damage voices are numbered from the end

    def test_pose_parts_show_his_face_in_place_of_the_donors(self):
        from ttt2char.tekken3 import face3
        g = object.__new__(G.Graft3)
        g.stats = collections.Counter()
        row = lambda f, i, v: dict(frame=f, id=i, value=v)      # noqa: E731
        g.T = {'moves': [dict(extraprops=0), dict(extraprops=0)],
               'extra_move_properties': [row(G.START, face3.ANIMATION_PROP, 0x4007), row(3, 0x1234, 9),
                                         row(5, face3.EXPRESSION_PROP, 0x500), row(40, 0x1235, 1), row(0, 0, 0)]}
        g.T['extra_move_properties'][2:2] = [row(30, G.VOICE_PROP, 0x2000004)]
        made = [(30, face3.ANIMATION_PROP, 0x4021)]
        seen = []
        g.face = types.SimpleNamespace(pose_rows=lambda ref, frames, hold=False, voices=(): seen.append(voices) or made)
        g.pose_face(0, Ref(False, 1), 50)
        xp = g.T['extra_move_properties']
        k = g.T['moves'][0]['extraprops']
        self.assertEqual(seen, [[30]])                           # (the part's voice frames)
        self.assertEqual(xp[k:], [row(3, 0x1234, 9), row(30, G.VOICE_PROP, 0x2000004),
                                  row(30, face3.ANIMATION_PROP, 0x4021), row(40, 0x1235, 1), row(0, 0, 0)])
        # (the donor's face rows gone, his in frame order: after the voice row of its frame)
        made[:] = []                                             # his face neutral: the part keeps its own rows
        g.pose_face(1, Ref(False, 1), 50, hold=True)
        self.assertEqual(g.T['moves'][1]['extraprops'], 0)


if __name__ == '__main__':
    unittest.main()
