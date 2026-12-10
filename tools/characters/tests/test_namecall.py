"""convert/namecall.py: a name call cut from a recording (the last word of a line), its loudness and its rate, and
one joined from two calls, on made-up signals (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import os
import sys
import types
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import namecall   # noqa: E402


def sine(f, n, rate, level=0.5):
    return level * np.sin(2 * np.pi * f * np.arange(n) / rate)


class LastWord(unittest.TestCase):
    def test_after_the_last_pause(self):
        word = np.arange(1, 501, dtype=np.int16)
        line = np.concatenate([np.full(100, 9), np.zeros(400), np.full(50, 7), np.zeros(1000), word, np.zeros(300)])
        np.testing.assert_array_equal(namecall.last_word(line.astype(np.int16), 1000, 0.3), word)

    def test_a_short_pause_is_not_one(self):
        # (inside the word: shorter pauses than `pause` stay in it)
        word = np.concatenate([np.full(20, 5), np.zeros(200), np.full(20, 6)])
        line = np.concatenate([np.full(100, 9), np.zeros(300), word]).astype(np.int16)
        np.testing.assert_array_equal(namecall.last_word(line, 1000, 0.3), word)
        self.assertIsNone(namecall.last_word(np.concatenate([np.full(9, 3), np.zeros(299), np.full(9, 3)]), 1000))

    def test_silence(self):
        self.assertIsNone(namecall.last_word(np.zeros(5000, np.int16), 1000))
        self.assertIsNone(namecall.last_word(np.full(5000, 4, np.int16), 1000))


class Resample(unittest.TestCase):
    def test_a_tone_stays_itself(self):
        # 1 kHz at 48 kHz -> 44.1 kHz: the same tone, far closer than a linear interpolation gets
        x = sine(1000, 4800, 48000)
        y = namecall.sinc_resample(x, 48000, 44100)
        self.assertEqual(len(y), 4410)
        want = sine(1000, 4410, 44100)
        self.assertLess(np.abs(y[200:-200] - want[200:-200]).max(), 1e-3)

    def test_same_rate(self):
        x = sine(300, 100, 8000)
        y = namecall.sinc_resample(x, 8000, 8000)
        np.testing.assert_array_equal(x, y)
        self.assertIsNot(x, y)

    def test_true_peak(self):
        # a tone at a quarter of the rate sampled off its crests: the true peak is above the samples'
        x = 0.5 * np.sin(2 * np.pi * 12000 * np.arange(4800) / 48000 + np.pi / 4)
        x[:480] *= np.hanning(960)[:480]                # (faded in and out: no edges to ring)
        x[-480:] *= np.hanning(960)[480:]
        self.assertAlmostEqual(namecall.true_peak_db(x, 48000), 20 * np.log10(0.5), delta=0.1)
        self.assertLess(20 * np.log10(np.abs(x).max()), namecall.true_peak_db(x, 48000) - 2.5)


class Loudness(unittest.TestCase):
    def test_limiter_ceiling(self):
        x = sine(200, 4800, 48000, 0.9)
        x[2000:2010] = 1.0                              # a peak
        y, boost, gr = namecall.peak_limit(x, 48000, -1.0, 2.0, 3.0)
        self.assertLessEqual(np.abs(y).max(), 10 ** (-1.0 / 20) + 1e-9)
        self.assertEqual(boost, 2.0)
        self.assertGreater(gr, 0)
        # asked for more than max_gr_db allows: the boost comes down
        y, boost, gr = namecall.peak_limit(x, 48000, -1.0, 6.0, 3.0)
        self.assertLess(boost, 6.0)
        self.assertLessEqual(gr, 3.0 + 1e-6)

    def test_called(self):
        word = np.round(sine(220, 9600, 48000, 0.25) * 32768).astype(np.int16)
        # a small gain: gain alone, no limiting
        a = namecall.called(word, 48000, 3.0)
        self.assertEqual((a.dtype, len(a)), (np.int16, 8820))
        self.assertAlmostEqual(20 * np.log10(np.abs(a[400:-400]).max() / np.abs(word).max()), 3.0, delta=0.05)
        # more gain than the peak allows: the true peak to PEAK, the rest by the limiter under its ceiling
        a = namecall.called(word, 48000, 20.0)
        self.assertLessEqual(np.abs(a).max() / 32768, 10 ** ((namecall.LIMIT + 0.3) / 20))
        self.assertGreater(np.abs(a).max() / 32768, 10 ** ((namecall.LIMIT - 0.3) / 20))
        # at the select bank's rate already: not resampled
        self.assertEqual(len(namecall.called(word[:4410], namecall.RATE, 0.0)), 4410)


class Joined(unittest.TestCase):
    RATE = 44100

    def test_crossing(self):
        t = np.arange(10) / 10.0
        v = np.array([1.0, 1, 1, 1, 0, 0, 0, 0, 0, 0])
        self.assertAlmostEqual(namecall.crossing(t, v, 0.5, 0.0, smooth=1), 0.35)
        self.assertIsNone(namecall.crossing(t, v, 0.5, 0.5, smooth=1))             # (none after 0.5 s)
        self.assertAlmostEqual(namecall.crossing(t, 1 - v, 0.5, 0.0, down=False, smooth=1), 0.35)

    def test_a_join_of_one_sound_with_itself(self):
        # the windows sum to 1, the levels match and the best shift is none: x itself
        x = 0.3 * np.sin(2 * np.pi * 150 * np.arange(self.RATE) / self.RATE)
        y = namecall.join(x, x, self.RATE, 0.4, 0.4, 0.8, 0.045, 0.004)
        self.assertEqual(len(y), int(round(0.8 * self.RATE)) + 1)
        np.testing.assert_allclose(y, x[:len(y)], atol=1e-9)

    def test_level_matched_at_the_join(self):
        x = 0.4 * np.sin(2 * np.pi * 200 * np.arange(self.RATE) / self.RATE)
        y = namecall.join(x, x * 0.25, self.RATE, 0.3, 0.3, 0.6, 0.03, 0.004)
        np.testing.assert_allclose(y, x[:len(y)], atol=1e-3)     # (the level windows end on whole samples)

    def test_no_call_without_takes(self):
        def calls(code):
            raise KeyError(code)
        self.assertIsNone(namecall.joined(calls, {'start': ('gan', 0.04), 'end': ('lee', 0.03), 'crossfade': 0.045}))
        self.assertIsNone(namecall.made_call(types.SimpleNamespace(CODE='tst'), b''))

    def test_silence_has_no_cuts(self):
        def calls(code):
            return self.RATE, np.zeros(self.RATE, np.int16)
        self.assertIsNone(namecall.joined(calls, {'start': ('gan', 0.04), 'end': ('lee', 0.03), 'crossfade': 0.045}))



class WordsJoined(unittest.TestCase):
    """Angel Jin's call: one call whole, then another call's first or last word, found by their sound."""
    RATE = 44100

    def call(self, *spans):
        """A made-up call: per (start s, end s, kind) a 150 Hz voice or a 'hiss' (noise above 2.5 kHz), the rest
        silence -> int16."""
        x = np.zeros(int(1.2 * self.RATE))
        rng = np.random.default_rng(7)
        for a, b, kind in spans:
            n = int((b - a) * self.RATE)
            if kind == 'hiss':
                noise = rng.standard_normal(n)
                part = namecall.fft_filter(noise, self.RATE, lambda f: (f > 3000).astype(float)) * 0.2
            else:
                part = sine(150, n, self.RATE, 0.4)
            x[int(a * self.RATE):int(a * self.RATE) + n] = part
        return np.round(x * 32767).astype(np.int16)

    def test_the_first_word_ends_at_the_dip_before_the_second(self):
        x = self.call((0.05, 0.40, 'voice'), (0.45, 0.9, 'voice')).astype(np.float64) / 32768
        self.assertTrue(0.40 <= namecall.first_word_end(x, self.RATE) <= 0.45)     # (in the silence between)

    def test_the_last_word_starts_at_its_hiss(self):
        x = self.call((0.05, 0.50, 'voice'), (0.50, 0.58, 'hiss'), (0.58, 0.9, 'voice')).astype(np.float64) / 32768
        self.assertAlmostEqual(namecall.last_word_start(x, self.RATE), 0.50 - namecall.LAST_WORD_LEAD, delta=0.012)
        self.assertIsNone(namecall.last_word_start(self.call((0.05, 0.9, 'voice')).astype(np.float64) / 32768,
                                                   self.RATE))

    def test_the_words_one_after_another_without_silence(self):
        made = {'one': self.call((0.05, 0.6, 'voice')),
                'two': self.call((0.05, 0.50, 'voice'), (0.50, 0.58, 'hiss'), (0.58, 0.9, 'voice'))}
        # (the first word with a long quiet tail, as a name's end: the join cuts it where it falls 12 dB)
        one = made['one'].astype(np.float64)
        one[int(0.6 * self.RATE):int(0.8 * self.RATE)] = sine(150, int(0.2 * self.RATE), self.RATE, 0.4) * 32767 * \
            np.geomspace(0.1, 0.001, int(0.2 * self.RATE))
        made['one'] = np.round(one).astype(np.int16)
        y = namecall.words_joined(lambda code: (self.RATE, made[code]),
                                  {'words': [('one', 'whole'), ('two', 'last')], 'crossfade': 0.015})
        self.assertIsNotNone(y)
        # (0.55 s of the first, crossfaded 15 ms into the second's 0.42 s from 20 ms before its hiss: about 0.98 s)
        self.assertAlmostEqual(len(y) / self.RATE, 0.98, delta=0.03)
        t, rms = namecall.frames_rms(y.astype(np.float64) / 32768, self.RATE, 0.001)
        inside = (t > 0.1) & (t < len(y) / self.RATE - 0.1)
        self.assertFalse(np.any(rms[inside] < rms.max() - 20))          # (no silence between the words)
        self.assertEqual(namecall.joined_codes({'words': [('one', 'whole'), ('two', 'last')]}), ['one', 'two'])
        self.assertIsNone(namecall.words_joined(lambda code: (self.RATE, made[code]),
                                                {'words': [('one', 'last')], 'crossfade': 0.015}))


if __name__ == '__main__':
    unittest.main()
