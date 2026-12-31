"""Unit tests of ttt2char.convert.talk (an added fighter's mouth moves with the lines it says), on made-up sounds and
data (no game files needed).

    python3 -m pytest -q tools/characters/tests/test_talk.py
"""
import collections
import os
import struct
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import face, idmaps, moveset as M, skeleton, talk, voice   # noqa: E402
from ttt2char.movesets import TABLE_ORDER, TTT2      # noqa: E402
from ttt2char.ttt2 import animation as A, dsp, motbin, motion   # noqa: E402
from ttt2char.ttt2.nus3bank import wave              # noqa: E402

RATE = 32000
EMPTY = b'MOTA\0\1\0\0' + struct.pack('>III', 0x14, 0, 0)
JAW, LIP, EYE = (2 * skeleton.FACE.index(n) for n in ('Jaw_Joint', 'M_LipD_Joint', 'L_Eye_Joint'))
END = dict(frame=0, id=0, value=0)


def seconds(n):
    return np.arange(int(n * RATE)) / RATE


def vowel(n, pitch=150, level=0.3):
    """A made-up voice: a pitch's harmonics, the strongest round 700 and 1200 Hz."""
    t = seconds(n)
    y = sum(np.sin(2 * np.pi * k * pitch * t) * (np.exp(-((k * pitch - 700) / 250) ** 2)
                                                 + 0.5 * np.exp(-((k * pitch - 1200) / 250) ** 2))
            for k in range(1, 16))
    return level * y / np.abs(y).max()


def noise(n, level=0.3, seed=1):
    return level * np.clip(np.random.default_rng(seed).normal(size=len(seconds(n))) / 3, -1, 1)


def silence(n):
    return np.zeros(len(seconds(n)))


def pcm(*parts, sides=None):
    """int16 (channels, samples) of the parts one after the other; sides: another sound, only in the sides."""
    x = np.concatenate(parts)
    x = x[None] if sides is None else np.stack([x + sides[:len(x)], x - sides[:len(x)]])
    return (np.clip(x, -1, 1) * 32767).astype(np.int16)


def rest_values(frames=30):
    """A made-up expression library: every joint at its place, turned a little, with a blink in frames 4 to 26."""
    v = np.zeros((frames, len(talk.DESCRIPTORS), 3))
    for c, d in enumerate(talk.DESCRIPTORS):
        v[:, c] = (0.0, np.pi / 2, 0.05) if A.is_rotation(d) else (c - 30.0, 40.0 - c, 60.0)
    v[:, JAW], v[:, LIP] = (0, -20, 20), (0, -50, 95)
    v[4:27, EYE + 1, 2] = 0.4
    return v


def turned(values, channel, rest):
    """The degrees an animation's rotation channel is away from the rest, a frame."""
    R, R0 = A.local_rotation(values[:, channel]), A.local_rotation(rest[channel])
    return np.degrees(np.arccos(np.clip((np.trace(R @ R0.T, axis1=1, axis2=2) - 1) / 2, -1, 1)))


class FromTheSound(unittest.TestCase):
    def open_at(self, audio, *at, **how):
        opened, spread = talk.opening(audio, RATE, **how)
        self.assertEqual(len(opened), -(-audio.shape[1] * 60 // RATE))
        self.assertEqual(len(spread), len(opened))
        return [float(opened[int(t * 60)]) for t in at]

    def test_opens_with_a_voice_and_shuts_in_the_pause(self):
        audio = pcm(silence(0.5), vowel(0.4), silence(0.5), vowel(0.4, 180), silence(0.5))
        before, first, pause, second, after = self.open_at(audio, 0.3, 0.7, 1.25, 1.6, 2.2)
        self.assertGreater(min(first, second), 0.7)
        self.assertEqual([before, pause, after], [0, 0, 0])

    def test_noise_is_no_voice(self):
        voice, step = self.open_at(pcm(vowel(0.5), silence(0.5), noise(0.4), silence(0.5)), 0.25, 1.2)
        self.assertGreater(voice, 0.7)
        self.assertEqual(step, 0)
        self.assertEqual(talk.opening(pcm(silence(0.4), noise(0.5), silence(0.4), noise(0.2, 0.5)), RATE)[0].max(), 0)

    def test_a_whistle_or_a_rumble_is_no_voice(self):
        t = seconds(1)
        for pitch in (1700, 60):
            sound = pcm(silence(0.3), 0.4 * np.sin(2 * np.pi * pitch * t) + noise(1, 0.02), silence(0.3))
            self.assertEqual(talk.opening(sound, RATE)[0].max(), 0, pitch)

    def test_a_high_voice_with_little_low_down_is_a_voice(self):
        t = seconds(0.6)
        high = sum(np.sin(2 * np.pi * 480 * k * t + k) * a for k, a in enumerate((0.03, 0.05, 0.3, 0.3, 0.2, 0.1), 1))
        self.assertGreater(self.open_at(pcm(silence(0.4), 0.8 * high, silence(0.4)), 0.7)[0], 0.7)

    def test_a_rough_voice_is_measured_against_its_own_shouts(self):
        rough = [pcm(silence(0.2), vowel(0.6, 110, 0.12) + noise(0.6, 0.3, k), silence(0.2)) for k in range(3)]
        own = talk.usual_voice([(x, RATE) for x in rough])
        self.assertLess(own, 0.95 * talk.USUAL_VOICE)
        self.assertGreater(talk.opening(rough[0], RATE, own)[0].mean(), talk.opening(rough[0], RATE)[0].mean())
        self.assertEqual(talk.usual_voice([(pcm(vowel(0.5)), RATE)]), talk.USUAL_VOICE)      # (no more is asked for)
        self.assertEqual(talk.usual_voice([]), talk.USUAL_VOICE)

    def test_what_lies_in_the_sides_moves_nothing(self):
        beside = np.concatenate([silence(0.8), vowel(0.4, 200)])
        voice, effect = self.open_at(pcm(vowel(0.5), silence(0.7), sides=beside), 0.25, 1.0)
        self.assertGreater(voice, 0.7)
        self.assertEqual(effect, 0)

    def test_nothing_and_too_short(self):
        for audio in (pcm(silence(1)), pcm(vowel(0.02))):
            self.assertEqual(talk.opening(audio, RATE)[0].max(), 0)

    def test_decoded_reads_both_kinds_of_tones(self):
        audio = pcm(vowel(0.2))
        for data in (dsp.idsp(list(audio), RATE), wave(list(audio), RATE)):
            back, rate = talk.decoded(data)
            self.assertEqual((rate, back.shape), (RATE, audio.shape))
            self.assertLess(np.abs(back.astype(int) - audio).mean(), 200)


class Faces(unittest.TestCase):
    def setUp(self):
        self.library = rest_values()

    def values(self, data):
        self.assertEqual(A.header(data, '>')['type'], 0x64)
        return A.decode(data, '>')['values'].astype(np.float64)

    def test_the_jaw_opens_down_and_the_lip_goes_with_it(self):
        n = 40
        track = talk.mouth(np.sin(np.linspace(0, np.pi, n)), np.zeros(n), self.library)
        v = self.values(talk.encode(track, None, self.library, 80))
        jaw = turned(v, JAW + 1, self.library[0])
        self.assertAlmostEqual(jaw.max(), talk.WIDE, delta=0.2)
        self.assertLess(v[n // 2, LIP, 1], self.library[0, LIP, 1] - 5)
        self.assertLess(jaw[n + talk.SETTLE:].max(), 0.1)                        # (shut past the track)
        np.testing.assert_allclose(v[n + talk.SETTLE:, LIP], np.tile(self.library[0, LIP], (80 - n - talk.SETTLE, 1)),
                                   atol=0.05)

    def test_an_open_end_shuts_smoothly(self):
        track = talk.mouth(np.ones(20), np.zeros(20), self.library)
        jaw = turned(self.values(talk.encode(track, None, self.library, 40)), JAW + 1, self.library[0])
        self.assertGreater(jaw[19], 0.95 * talk.WIDE)
        self.assertLess(np.abs(np.diff(jaw[19:])).max(), 0.3 * talk.WIDE)
        self.assertLess(jaw[20 + talk.SETTLE], 0.1)

    def test_everything_else_is_the_donors(self):
        base = rest_values(50)
        base[:, EYE + 1, 2] = np.linspace(0, 0.5, 50)
        base[:, JAW + 1, 2] = 0.5                                                # (its mouth says another line)
        v = self.values(talk.encode(talk.mouth(np.zeros(5), np.zeros(5), self.library), base, self.library, 50))
        np.testing.assert_allclose(turned(v, EYE + 1, base[0]), turned(base, EYE + 1, base[0]), atol=0.1)
        self.assertLess(turned(v, JAW + 1, self.library[0]).max(), 0.1)

    def test_longer_than_the_donors_goes_to_rest_and_blinks(self):
        base = rest_values(10)
        base[:, EYE + 1, 2] = 0.3
        v = self.values(talk.encode(talk.Track(0, {}), base, self.library, 400))
        lid = turned(v, EYE + 1, self.library[0])
        self.assertEqual(len(v), 400)
        self.assertGreater(lid[5], 10)
        self.assertLess(lid[10 + talk.BLEND:60].max(), 0.1)
        self.assertGreater(lid[60:200].max(), 15)
        longest = talk.encode(talk.Track(0, {}), None, self.library, 5000)
        self.assertEqual(A.header(longest, '>')['frames'], talk.LONGEST)

    def test_eyes_kept_shut_are_open(self):
        """A blink stays; eyes shut for longer open as they are afterwards, and blink."""
        lid = 2 * skeleton.FACE.index('L_UwaMabuta_Joint') + 1
        other = 2 * skeleton.FACE.index('R_UwaMabuta_Joint') + 1
        library = rest_values()
        library[8:20, [lid, other], 0] += 0.5
        v = rest_values(400)
        v[:200, [lid, other], 0] += 0.5
        v[300:312, [lid, other], 0] += 0.5
        v[:, 40, 1] += 3
        out = talk.awake(v, library)
        shut = np.abs(out[:, lid, 0] - rest_values()[0, lid, 0]) > 0.3
        self.assertFalse(shut[:50].any())
        self.assertTrue(10 <= shut[50:200].sum() <= 24)
        np.testing.assert_array_equal(out[200:], v[200:])
        np.testing.assert_array_equal(np.delete(out, [c + k for n in talk.EYES for c in [2 * skeleton.FACE.index(n)]
                                                      for k in (0, 1)], 1)[:, :, :],
                                      np.delete(v, [c + k for n in talk.EYES for c in [2 * skeleton.FACE.index(n)]
                                                    for k in (0, 1)], 1))

    def test_a_track_is_checked(self):
        t, R = np.zeros((4, 3)), np.tile(np.eye(3), (4, 1, 1))
        with self.assertRaises(ValueError):
            talk.Track(4, {'MUNE_Joint': (t, R)})
        with self.assertRaises(ValueError):
            talk.Track(5, {'Jaw_Joint': (t, R)})


class Voices:
    """A stand-in of talk.Tones: {(bank, tone): audio}."""

    def __init__(self, sounds):
        self.sounds = sounds

    def sound(self, bank, tone):
        audio = self.sounds.get((bank, tone))
        return None if audio is None else (audio, RATE)


def files(poses):
    """(moveset, pack) of made-up moves, each with a body of 90 frames and the rows [(frame, id, value)] of `poses`;
    the pack has two face animations of 60 frames, the moveset the expression library and a shout's face."""
    rows, moves = [], []
    for k, props in enumerate(poses):
        move = {name: (b'\0' * 4 if fmt == '4s' else None if link in ('cancels', 'hit_conditions', 'voiceclips',
                                                                      'move_begin_props', 'move_end_props') else 0)
                for name, _, fmt, link in TTT2['moves'][1]}
        move.update(anim=0x4000, extraprops=len(rows))
        moves.append(move)
        rows += [dict(frame=f, id=i, value=v) for f, i, v in props] + [END]
    tables = {t: [] for t in TABLE_ORDER}
    tables.update(moves=moves, extra_move_properties=rows)
    lib = [A.encode_compressed(talk.DESCRIPTORS, v) for v in (rest_values(), rest_values(12))]
    theirs = [A.encode_compressed(talk.DESCRIPTORS, rest_values(60)) for _ in range(2)]
    header = bytearray(motbin.BASE)
    header[4:8] = b'COM\0'
    slots = [0, None, None, None, len(EMPTY)] + [None] * 8
    moveset = motbin.build(header, b'[X]\0', tables, EMPTY + face._mota(EMPTY, [0, 1], lib), slots)
    body = face._mota(EMPTY, [0], [A.encode_compressed(talk.DESCRIPTORS, rest_values(90))])
    return moveset, motion.build_pack([body, b'', face._mota(EMPTY, [0, 1], theirs), EMPTY, EMPTY, EMPTY])


INTRO = [(0x8001, talk.STREAM, 0x0D000000), (0x8001, talk.FACE, 0x4000)]
WIN = [(0x8001, 0x82F9, 0x0E003002), (0x8001, talk.FACE, 0x4001)]


class Lines(unittest.TestCase):
    def faces(self, moveset):
        return [r['value'] for r in motbin.read(moveset).tables['extra_move_properties'] if r['id'] == talk.FACE]

    def pack_face(self, pack, n):
        at = motion.pack_items(pack)[face.PACK_ITEM][0]
        endian, offsets = motion.mota_offsets(pack, at)
        return A.decode(pack, endian, at + offsets[n])['values'].astype(np.float64)

    def test_every_line_gets_a_face(self):
        moveset, pack = files([INTRO, WIN, WIN, [(0x8001, talk.FACE, 0x4001)], [(5, talk.FACE, 7)]])
        voices = Voices({('rm_Dst', 0): pcm(silence(1), vowel(0.5)), ('se_Dwi', 2): pcm(vowel(2.5))})
        new, more, stats = talk.talking(moveset, pack, voices)
        self.assertEqual(self.faces(new), [0x4002, 0x4003, 0x4003, 0x4001, 7])       # (what says no line stays)
        self.assertEqual((stats['lines'], stats['faces'], stats['own'], stats['silent']), (3, 2, 0, 0))
        self.assertEqual(len(new), len(moveset))
        jaw = turned(self.pack_face(more, 2), JAW + 1, rest_values()[0])
        self.assertEqual(len(jaw), 98)                             # (the line's 90 frames and the mouth's shutting)
        self.assertLess(jaw[:50].max(), 0.1)
        self.assertGreater(jaw[60:90].max(), 5)
        self.assertGreater(len(self.pack_face(more, 3)), 150)      # (a line longer than its pose)
        for (a, n), (b, k) in list(zip(motion.pack_items(pack), motion.pack_items(more)))[:1]:
            self.assertEqual(pack[a:a + n], more[b:b + k])
        for n in (0, 1):
            np.testing.assert_array_equal(self.pack_face(pack, n), self.pack_face(more, n))

    def test_a_silent_line_shuts_the_mouth(self):
        moveset, pack = files([INTRO, WIN])
        new, more, stats = talk.talking(moveset, pack, Voices({('rm_Dst', 0): pcm(silence(0.5), noise(1))}))
        self.assertEqual((stats['lines'], stats['silent']), (2, 2))
        for n in (2, 3):
            self.assertLess(turned(self.pack_face(more, n), JAW + 1, rest_values()[0]).max(), 0.1)

    def test_a_shout_after_the_line_counts_and_a_shout_alone_does_not(self):
        shout = (61, 0x82FA, 0x02000001)
        moveset, pack = files([WIN + [shout], [shout, (0x8001, talk.FACE, 0x4001)]])
        voices = Voices({('se_Dwi', 2): pcm(vowel(0.3)), ('se_Chr', 9): pcm(vowel(0.4))})
        new, more, stats = talk.talking(moveset, pack, voices, shouts=(4, 9))
        self.assertEqual(self.faces(new), [0x4002, 0x4001])
        jaw = turned(self.pack_face(more, 2), JAW + 1, rest_values()[0])
        self.assertGreater(jaw[:18].max(), 5)
        self.assertLess(jaw[35:55].max(), 0.1)
        self.assertGreater(jaw[60:84].max(), 5)

    def test_the_games_own_face_first(self):
        track = talk.mouth(np.ones(30), np.zeros(30), rest_values())
        asked = []

        class Own:
            def line_track(self, name, audio, rate):
                asked.append((name, audio.shape, rate))
                return track if name == 'intro_0' else None

        voices = Voices({('rm_Dst', 0): pcm(silence(1), vowel(0.5)), ('se_Dwi', 2): pcm(vowel(0.5))})
        moveset, pack = files([INTRO, WIN])
        _, more, stats = talk.talking(moveset, pack, voices, faces=Own(),
                                      said={('rm_Dst', 0): 'intro_0', ('se_Dwi', 2): 'win_2'})
        self.assertEqual([a[0] for a in asked], ['intro_0', 'win_2'])
        self.assertEqual((stats['faces'], stats['own']), (2, 1))
        self.assertGreater(turned(self.pack_face(more, 2), JAW + 1, rest_values()[0])[:30].min(), 0.95 * talk.WIDE)
        self.assertGreater(turned(self.pack_face(more, 3), JAW + 1, rest_values()[0])[10:28].max(), 5)

    def test_the_line_of_the_select_animation(self):
        """Each side's tone gets a face of the moveset's own: its game's, else one made from the sound."""
        track = talk.mouth(np.ones(20), np.zeros(20), rest_values())

        class Own:
            def __init__(self, *sides):
                self.sides = sides

            def select_tracks(self):
                return {side: track for side in self.sides}

        voices = Voices({('se_Chr', 8): pcm(silence(0.5), vowel(0.5)), ('se_Chr', 9): pcm(silence(0.5), vowel(0.5))})
        moveset, pack = files([])
        for own, first in ((None, (0.0, 0.1)), (Own(), (0.0, 0.1)), (Own('l', 'r'), (0.95 * talk.WIDE, 90))):
            new, more, stats = talk.talking(moveset, pack, voices, faces=own, select=(8, 9))
            self.assertEqual((stats['voice_faces'], more), ({8: 1, 9: 2}, pack))    # (behind the library and a shout's)
            endian, entries, anims = face._animations(new, *face._moveset_mota(new))
            self.assertEqual(entries, [0, 1, 2, 3])
            for data in anims[2:]:
                jaw = turned(A.decode(data, endian)['values'].astype(np.float64), JAW + 1, rest_values()[0])
                self.assertTrue(first[0] <= jaw[:15].max() <= first[1], jaw[:15].max())
                self.assertLess(jaw[-1], 0.5)
        self.assertEqual(talk.talking(moveset, pack, Voices({}), select=(8, 9))[2]['voice_faces'], {})

    def test_a_clip_without_words_moves_nothing(self):
        voices = Voices({('rm_Dst', 0): pcm(vowel(1)), ('se_Dwi', 2): pcm(vowel(1))})
        _, more, stats = talk.talking(*files([INTRO, WIN]), voices, wordless=('blows',),
                                      said={('rm_Dst', 0): 'blows', ('se_Dwi', 2): 'win_2'})
        self.assertEqual((stats['lines'], stats['silent']), (2, 1))
        self.assertLess(turned(self.pack_face(more, 2), JAW + 1, rest_values()[0]).max(), 0.1)
        self.assertGreater(turned(self.pack_face(more, 3), JAW + 1, rest_values()[0]).max(), 5)

    def test_a_shout_that_is_a_line_has_a_face_of_its_own(self):
        """One said without its face where no other is played (it is said with it then), and a long whistled one."""
        without, with_face = (0x8001, 0x82FA, 0x02000000), (0x8001, 0x82F9, 0x02000001)
        poses = [[without], [without, (0x8001, talk.FACE, 0x4001)], [with_face], [(9, 0x82F9, 0x02000002)]]
        whistle = (np.sin(2 * np.pi * 1500 * np.arange(2 * RATE) / RATE) * 9000).astype(np.int16)[None]
        voices = Voices({('se_Chr', 4): pcm(vowel(0.6)), ('se_Chr', 5): pcm(vowel(2)), ('se_Chr', 6): whistle})
        moveset, pack = files(poses)
        new, more, stats = talk.talking(moveset, pack, voices, shouts=(4, 5, 6))
        self.assertEqual((stats['voice_faces'], more), ({4: 1, 6: 2}, pack))
        self.assertEqual([r['id'] for r in motbin.read(new).tables['extra_move_properties'] if r['value'] >> 24 == 2],
                         [0x82F9, 0x82FA, 0x82F9, 0x82F9])
        endian, _, anims = face._animations(new, *face._moveset_mota(new))
        jaws = [turned(A.decode(a, endian)['values'].astype(np.float64), JAW + 1, rest_values()[0]) for a in anims[2:]]
        self.assertGreater(jaws[0].max(), 5)
        self.assertLess(jaws[1].max(), 0.1)

    def test_no_line_no_change(self):
        moveset, pack = files([[(0x8001, talk.FACE, 0x4001)]])
        self.assertEqual(talk.talking(moveset, pack, Voices({}))[:2], (moveset, pack))


class Shortened(unittest.TestCase):
    def test_a_stretch_is_left_out_of_a_line(self):
        class Clips:
            kinds = {('intro', None): [('a', 1000, np.full((2, 5000), 1000, np.int16)),
                                       ('b', 1000, np.full((2, 5000), 1000, np.int16))]}

        voice.shorten(Clips, {'b': (1.0, 3.5)})
        (_, _, a), (_, _, b) = Clips.kinds[('intro', None)]
        self.assertEqual((a.shape, b.shape), ((2, 5000), (2, 2500)))
        self.assertTrue((b[:, :970] == 1000).all() and (b[:, 1030:] == 1000).all() and b[:, 995:1005].max() < 400)
        with self.assertRaises(ValueError):
            voice.shorten(Clips, {'a': (1.0, 9.0)})


class Tekken7Faces(unittest.TestCase):
    def test_a_face_number_of_its_own_pack_is_left_out(self):
        """Tekken 7's 0x84c2 (the id maps' 0x82f7) names a face of its own motion pack, not of the donor's."""
        c = object.__new__(M.Converter)
        c.game, c.gauge, c.opt_anims, c.flag_props = 't7', None, None, {}
        c.defn = type('D', (), {'MOVESET': {}})
        c.stats = collections.Counter()
        c.prop_map = type('P', (), {'lookup': lambda self, p: (0x82F7, idmaps.MAPPED[0])})()
        self.assertIsNone(c.map_prop(0x84C2))
        self.assertEqual(sum(c.stats.values()), 1)


if __name__ == '__main__':
    unittest.main()
