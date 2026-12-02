"""A name call for a fighter no announcer ever called, made from the player's own recordings (numpy only).

The select screen calls each fighter's name (convert/voice.name_call). Tekken 8's announcer has no call of Azazel
(no Play_syvo_name_GOT): his is his name as another fighter says it alone at the end of a line (Claudio's intro line
against him, tekken8/voice.Clips): last_word() finds it after the line's last pause, called() brings it to the
loudness of TTT2's own calls and the select bank's sample rate (RATE: no further resampling by voice._audio).

Nothing here is a voice of its own: every sample comes from the game's recording, only cut, turned up and resampled.

Written for this project (no third-party code).
"""
import numpy as np

RATE = 44100            # the select bank's name calls' sample rate (se_Slt_StartChar: 44.1 kHz IDSP, every one)
PEAK = -0.1             # dBFS: the highest a call's true peak is turned up to by gain alone
LIMIT = -0.8            # dBFS: the limiter's ceiling (room for the overs between samples a resampling makes)
MOST_LIMITED = 3.0      # dB: the most the limiter takes off a peak (more boost than that is given up)
PAUSE = 0.3             # s of digital silence that end a line's last word but one


def last_word(samples, rate, pause=PAUSE):
    """The last stretch of sound of a mono int16 line after its last pause (`pause` s or more of exact zeros: the
    silence Tekken 8's lines are padded with), as int16; None when the line has no such pause before its last
    sound."""
    x = np.asarray(samples).reshape(-1)
    loud = np.nonzero(x)[0]
    if not len(loud):
        return None
    end = loud[-1] + 1
    gaps = np.nonzero(np.diff(loud) >= int(round(pause * rate)) + 1)[0]
    if not len(gaps):
        return None
    return x[loud[gaps[-1] + 1]:end].astype(np.int16)


def sinc_resample(x, rate_in, rate_out, zeros=32, beta=9.0, cutoff=0.95):
    """x (float) at rate_out by windowed-sinc interpolation (a Kaiser window, `zeros` zero crossings each side of the
    lower rate's Nyquist frequency; cutoff the fraction of it kept): band-limited, unlike a linear one."""
    x = np.asarray(x, np.float64)
    if rate_in == rate_out:
        return x.copy()
    ratio = float(rate_out) / float(rate_in)
    fc = cutoff * min(1.0, ratio)
    half = zeros / fc
    K = 2 * int(np.ceil(half)) + 2
    M = int(round(len(x) * ratio))
    xp = np.concatenate([np.zeros(K), x, np.zeros(K)])
    y = np.empty(M)
    norm = np.i0(beta)
    for s in range(0, M, 2048):
        m = np.arange(s, min(M, s + 2048))
        u = m / ratio
        n0 = np.floor(u).astype(np.int64) - K // 2 + 1
        idx = n0[:, None] + np.arange(K)[None, :]
        d = u[:, None] - idx
        z = d / half
        w = np.where(np.abs(z) < 1, np.i0(beta * np.sqrt(np.clip(1 - z * z, 0, None))) / norm, 0.0)
        h = fc * np.sinc(fc * d) * w
        y[s:s + len(m)] = (xp[np.clip(idx + K, 0, len(xp) - 1)] * h).sum(1)
    return y


def true_peak_db(x, rate):
    """The highest level (dBFS) of x between its samples too (four times oversampled)."""
    return 20 * np.log10(np.abs(sinc_resample(x, rate, rate * 4)).max() + 1e-12)


def peak_limit(x, rate, ceiling_db=LIMIT, boost_db=0.0, max_gr_db=MOST_LIMITED, attack=0.0015, release=0.06):
    """x turned up by boost_db under a gain that keeps it below the ceiling: it comes down over `attack` s before a
    peak (looking ahead) and recovers over `release` s; it takes at most max_gr_db off (the boost is lowered by
    0.25 dB steps until it fits) -> (y, the boost given in dB, the most taken off in dB)."""
    c = 10 ** (ceiling_db / 20)
    for _ in range(20):
        y = x * 10 ** (boost_db / 20)
        need = np.minimum(1.0, c / np.maximum(np.abs(y), 1e-12))
        a = max(1, int(attack * rate))
        pad = np.concatenate([need, np.ones(a)])
        mins = np.array([pad[i:i + a + 1].min() for i in range(len(need))])
        g = np.empty_like(mins)
        k = np.exp(-1.0 / (release * rate))
        cur = 1.0
        for i, m in enumerate(mins):
            cur = m if m < cur else (1 - k) * m + k * cur
            g[i] = cur
        # the attack: the gain smoothed over its window (no clicks), never above the gain needed
        ker = np.ones(a) / a
        g2 = np.minimum(np.convolve(np.concatenate([np.ones(a), g]), ker, 'valid')[:len(g)], g)
        gr = -20 * np.log10(g2.min())
        if gr <= max_gr_db + 1e-6 or boost_db <= 0:
            return np.clip(y * g2, -c, c), boost_db, gr
        boost_db -= 0.25
    return np.clip(x, -c, c), 0.0, 0.0


def called(word, rate, gain_db):
    """A word (int16) as a name call: turned up by gain_db (what brings it to TTT2's calls' loudness, their median
    -13.2 LUFS), by gain alone as far as its true peak reaches PEAK, the rest by peak_limit; 16-bit at the call's
    rate, then at RATE -> int16."""
    x = np.asarray(word, np.float64) / 32768.0
    g = min(gain_db, PEAK - true_peak_db(x, rate))
    y = x * 10 ** (g / 20)
    if gain_db - g > 0:
        y, _, _ = peak_limit(y, rate, LIMIT, min(gain_db - g, MOST_LIMITED), MOST_LIMITED)
    y = np.clip(np.round(y * 32768), -32768, 32767)
    if rate != RATE:
        y = np.clip(np.round(sinc_resample(y / 32768.0, rate, RATE) * 32768), -32768, 32767)
    return y.astype(np.int16)
