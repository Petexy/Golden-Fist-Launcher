"""The added fighter's mouth moves with the lines it says.

An intro line or a win quote never moves a face by itself: a pose has two property rows as it starts, one that says the
line (STREAM or SAY: a tone of its sound banks) and one that plays a face animation of the motion pack's item 2 (FACE,
0x4000 | its number), and TTT2's own were made for each other. The added fighter's poses are its donor's, so their face
row named the face of the DONOR's line: the mouth moved to another text, or stayed shut where the donor says nothing
(most of the donors' win poses have only wind and steps). talking() gives every line a face animation of its own,
appended to the pack's, and has the pose's row play it: the donor's face for everything but the mouth (its eyes, lids
and brows go on as they did), the mouth a Track. The line of a Tekken 8 fighter's select animation is a shout of the
voice list, and those bring the face the list's entry names, one of the moveset's own: its face is appended there, and
the pack's character.ini tells the port which entry plays it (voice_faces).

The donor's eyes are shut through whole seconds of some of its intros (Jun prays, Lars looks down), under a line that
starts at once: the added fighter spoke with its eyes closed. They stay open there (awake()).

Two kinds of shouts are lines, too, and their voice list entry's face, that of a donor's shout, was not made for them:
one said without its face (0x82FA) in a move whose own face row was of the source game's pack and is left out (Noctis's
taunt), and a long one that is only whistled (Negan's). They get a face of their own as a select animation's line does.

A Track is a mouth's movement on the fighter's own face joints. It comes from the source game where that has a face for
the line (`faces`: Tekken 8's clips, tekken8/faces.py), else it is made from the line's sound as it lies in the
finished bank (made()): what is heard is what the mouth follows.

How a mouth is made from the sound. TTT2's own talking faces are the measure (the 86 lines of its fighters whose sound
holds a voice and whose jaw moves, between them 34 fighters):
* The jaw follows the voice's strength between 500 and 1600 Hz, where an open vowel is strong and a shut one and most
  consonants are weak: r = 0.64 with TTT2's own jaws in the mean (0.67 in the middle; the whole sound's level 0.57), as
  its square root, falling slower than it rises. It opens as far as theirs in the middle (WIDE), 2.7 times a second
  (theirs 2.5), and is shut in the pauses.
* The clips of Tekken 7's poses hold their steps, cloth and wind too. A voice stands in the middle of a stereo clip, so
  the sides are taken off; its vowels are periodic, so the level counts by how periodic the sound is there, measured
  against the line's own voiced part, and a sound that is neither periodic nor loud moves nothing.
* One clip in twenty has no voice at all, only cloth, blows or a whistle, and Tekken 7's own jaws stand still in it;
  others have a second of those before the words. How periodic the fighter's shouts are, which hold nothing but the
  voice, says what its voice is like (0.8 for most, 0.6 for Gigas, who roars): a stretch that is far from that is none
  (OWN_VOICE). It halves the time a mouth moves where Tekken 7's stands still, and goes with TTT2's jaws as well.
* The lips. The lower lip goes with the jaw (face.JAW_SHARES) and rolls with it, the upper lip rises a little and shows
  the teeth, the corners come in: by the degree of the jaw's turn as in TTT2's own (UPPER_LIP, CORNERS). Beyond that a
  mouth is spread for e and i and round for o and u: the largest part of what TTT2's lips do beside the jaw is just
  that (SPREAD, its first principal component), and it follows how much of the sound lies between 1600 and 4000 Hz
  (r = 0.26: a hint of the vowels, not their reading).

Written for this project from the games' data (no third-party code).
"""
import collections
import struct

import numpy as np

from . import face, skeleton
from ..ttt2 import animation, dsp, motbin, motion
from ..ttt2.nus3bank import Bank

FPS = 60
# --- the poses' rows ---------------------------------------------------------------------------------------------
STREAM = 0x8300                 # a line of a streamed bank: 0x0D000000 | tone of rm_Dst, 0x0D001000 | tone of rm_Dwi
SAY = (0x82F9, 0x82FA)          # a voice: 0x0E003000 | tone of se_Dwi, 0x02000000 | shout (0x82FA: without its face)
WITH_FACE, STILL_FACE = SAY
FACE = 0x82F7                   # a face animation from its first frame: 0x4000 | entry of the pack's item 2
PACK_FACE = 0x4000
AT_ENTRY = 0x8000               # a row's frame has this bit: as the move starts (its frame 1)
STREAMS = {0x0D000: 'rm_Dst', 0x0D001: 'rm_Dwi'}        # (the other files' lines are TTT2's story's)
WIN_QUOTE, SHOUT = 0x0E003, 0x02000
# --- a face animation --------------------------------------------------------------------------------------------
# the joints a line moves. A track that does not hold one of them leaves it at rest (the donor's is of another line);
# the Chobo joints lie by the mouth's corners and move with them
MOUTH = ('Jaw_Joint', 'M_LipU_Joint', 'L_LipU_Joint', 'R_LipU_Joint', 'M_LipD_Joint', 'L_LipD_Joint', 'R_LipD_Joint',
         'L_LipE_Joint', 'R_LipE_Joint', 'Bero1_Joint', 'Bero2_Joint', 'L_Chobo_Joint', 'R_Chobo_Joint')
# its channels: the joints' (translation, rotation), then 2 x 3 and 6 x 11 that are no joint's
DESCRIPTORS = (animation.TRANSLATION, animation.ROTATION) * len(skeleton.FACE) + (3, 3) + (animation.TRANSLATION,) * 6
LONGEST = 900                   # frames: no face animation made here is longer
NEUTRAL = 0                     # the expression library's frame that holds the resting face
BLINK = (4, 26)                 # its first and last frame of a blink (the game's expression 1, every fighter's)
BLINK_EVERY = 200               # frames from one blink to the next past the end of the donor's face
BLEND = 12                      # frames the donor's face takes to go to rest there
SETTLE = 8                      # frames a mouth that is still open where its track ends takes to shut
EYES = ('L_Eye_Joint', 'R_Eye_Joint') + face.LIDS
SHUT, LONG_SHUT = 0.6, 40       # upper lids turned this far of a blink's turn for so many frames are eyes kept shut ...
OPEN, WAKING = 0.2, 30          # ... from and to where they are no further than this, or so many frames off
WHISTLED = 1.5, 0.15            # a shout so many seconds long with a voice in less than this share of it is whistled
# --- a mouth made from the sound --------------------------------------------------------------------------------
WINDOW = 0.04                   # seconds of sound a frame is measured over
BANDS = np.geomspace(80, 9600, 29)      # Hz: the edges of the bands (a quarter of an octave each)
OPEN_BAND = (500, 1600)         # Hz: how strong the voice is here opens the jaw
SPREAD_BAND = (1600, 4000)      # Hz: how much of the sound is here spreads the lips
PITCH = (75, 420)               # Hz: a voice's
VOICE_BAND = (200, 1200)        # Hz: where it is looked for (its harmonics; a rumble is below)
WHISTLE = (0.05, 0.93)          # a whistle: less than this share of its power there, and more than this in one line
SIDES, FLOOR = 2.0, 2.0         # times the sides' power, and each band's own noise (its 10th percentile), are taken off
PERIODIC = (0.4, 0.8)           # a sound this periodic against the line's voiced part counts nothing .. all
OWN_VOICE = (0.65, 0.8)         # ... and this periodic, within NEAR frames, against the fighter's shouts, too
NEAR = 6
USUAL_VOICE = 0.8               # how periodic most fighters' shouts are (a purer voice is not asked for more)
UNVOICED, SURE = 0.9, 0.5       # a stretch that gets nowhere so periodic, nor so loud, is no voice ...
STRETCH, PAUSE = 0.03, 6        # ... a stretch: louder than this, with no pause of so many frames
TOP = 95                        # the percentile of the line's strength that opens the mouth WIDE
LEVELLED, AROUND = 0.5, 25      # how far a softer phrase is brought up to the line's loudest (what is loudest within so
SOFTEST = 0.15                  # many frames counts, a phrase below this share of it no further)
FALL, SMOOTH = 5, 7             # frames in which the opening falls to 1/e, and over which it is smoothed
GATE = 0.12                     # openings below this share of WIDE are a shut mouth
WIDE = 10.0                     # degrees the jaw opens at TOP (TTT2's own at their widest: 6.9, 9.6, 13.4 by quarters)
LIP_REACH = 83.3                # mm from the jaw's joint to the lower lip in TTT2's fighters: UPPER_LIP, CORNERS and
                                # SPREAD are of a face this large
ROLL = 0.9                      # the lower lip turns by this share of the jaw's turn (TTT2's own 1.1)
# mm a joint moves by each degree of the jaw (x: away from the middle, y: up, z: forward; TTT2's own, least squares, but
# the upper lip rises a little more than theirs, 0.35 for 0.25: the added fighters' teeth show as theirs do with that)
UPPER_LIP = {'M_LipU_Joint': (0.0, 0.35, 0.06), 'L_LipU_Joint': (0.08, 0.22, -0.15)}
CORNERS = {'L_LipE_Joint': (-0.16, 0.0, 0.0)}
# mm a joint moves as the lips spread by one (its standard deviation in a line; rounded: the other way)
SPREAD = {'M_LipU_Joint': (0.0, 0.3, -0.8), 'L_LipU_Joint': (0.9, 0.7, -1.0), 'M_LipD_Joint': (0.0, 0.0, -1.1),
          'L_LipD_Joint': (0.6, 0.1, -1.3), 'L_LipE_Joint': (1.3, 1.0, -2.0)}
MOST_SPREAD = 1.5


# ------------------------------------------------------------------------------------------------ a mouth's movement
class Track:
    """How a mouth moves while its fighter says a line, 60 frames a second, frame 0 the one the line starts on.
    frames: how many (past them the mouth is at rest); joints: {face joint (skeleton.FACE): (t (frames, 3), R (frames,
    3, 3))}: its local translation (mm) and rotation (column vectors, v_parent = R v + t) in the fighter's skeleton,
    absolute, as a face animation sets them. Joints it does not hold are at rest (MOUTH) or as the donor's face has
    them (the others)."""

    def __init__(self, frames, joints):
        self.frames = int(frames)
        self.joints = {name: (np.asarray(t, np.float64), np.asarray(R, np.float64)) for name, (t, R) in joints.items()}
        for name, (t, R) in self.joints.items():
            if name not in skeleton.FACE:
                raise ValueError('%s is no face joint' % name)
            if t.shape != (self.frames, 3) or R.shape != (self.frames, 3, 3):
                raise ValueError('%s: %d frames wanted, not %s and %s' % (name, self.frames, t.shape, R.shape))


def turns(vectors):
    """The rotation matrices (frames, 3, 3) of rotation vectors (frames, 3), in radians."""
    v = np.asarray(vectors, np.float64)
    angle = np.linalg.norm(v, axis=1)
    k = np.zeros((len(v), 3, 3))
    k[:, 0, 1], k[:, 0, 2], k[:, 1, 2] = -v[:, 2], v[:, 1], -v[:, 0]
    k -= np.swapaxes(k, 1, 2)
    return (np.eye(3) + np.sinc(angle / np.pi)[:, None, None] * k +
            (0.5 * np.sinc(angle / (2 * np.pi)) ** 2)[:, None, None] * (k @ k))


def _vectors(R):
    """The rotation vectors (frames, 3), in radians, of rotation matrices (frames, 3, 3) of less than half a turn."""
    angle = np.arccos(np.clip((np.trace(R, axis1=1, axis2=2) - 1) / 2, -1, 1))
    axis = np.stack([R[:, 2, 1] - R[:, 1, 2], R[:, 0, 2] - R[:, 2, 0], R[:, 1, 0] - R[:, 0, 1]], 1)
    return angle[:, None] * axis / np.maximum(np.linalg.norm(axis, axis=1, keepdims=True), 1e-12)


def _ease(n):
    """n shares from 0 to 1, slow at both ends (neither end among them)."""
    x = np.arange(1, n + 1) / (n + 1)
    return x * x * (3 - 2 * x)


def awake(values, library):
    """The donor's face `values` (frames, channels, 3) with its eyes open where it keeps them shut (its blinks stay): as
    they are where they open again and where they shut, with a blink of the library's (its values) from time to time."""
    rest, blink = library[NEUTRAL], library[BLINK[0]:BLINK[1] + 1]
    at_rest = {name: animation.local_rotation(rest[2 * skeleton.FACE.index(name) + 1]) for name in EYES}

    def moved(v):
        """{joint: (frames, 6)}: how far it is from where it rests: its place (mm), its turn (a rotation vector)."""
        c = {name: 2 * skeleton.FACE.index(name) for name in EYES}
        return {name: np.concatenate([v[:, c[name]] - rest[c[name]], _vectors(
            animation.local_rotation(v[:, c[name] + 1]) @ at_rest[name].T)], 1) for name in EYES}

    now, blinks = moved(values), moved(blink)
    shut = np.min([np.linalg.norm(now[name][:, 3:], axis=1) /
                   max(np.linalg.norm(blinks[name][:, 3:], axis=1).max(), 1e-6) for name in face.LIDS if 'Uwa' in name],
                  axis=0)
    out = values.copy()
    edges = np.flatnonzero(np.diff(np.concatenate([[0], (shut > SHUT).astype(int), [0]])))
    for first, past in zip(edges[::2], edges[1::2]):
        if past - first < LONG_SHUT:
            continue
        # (from the last frame they are open before it, a, to the first after it, b; None: the animation's end)
        a = next((k for k in range(first, max(first - WAKING, -1), -1) if shut[k] <= OPEN),
                 first - WAKING if first >= WAKING else None)
        b = next((k for k in range(past, min(past + WAKING, len(values))) if shut[k] <= OPEN),
                 past + WAKING if past + WAKING < len(values) else None)
        frames = np.arange(0 if a is None else a + 1, len(values) if b is None else b)
        for name in EYES:
            c = 2 * skeleton.FACE.index(name)
            after = np.zeros(6) if b is None else now[name][b]
            before = after if a is None else now[name][a]           # (shut from the start: open as they will be)
            eye = before + _ease(len(frames))[:, None] * (after - before)
            for at in range(BLINK_EVERY // 4, len(frames) - len(blink), BLINK_EVERY // 2):
                eye[at:at + len(blink)] += blinks[name]
            out[frames, c] = rest[c] + eye[:, :3]
            out[frames, c + 1] = animation.axis_angles(turns(eye[:, 3:]) @ at_rest[name], prev=rest[c + 1])
    return out


def _held(values, library, frames):
    """The donor's face `values` (frames, channels, 3) for so many frames: cut, or past its end its last frame going to
    rest and a blink of the library's from time to time."""
    if frames <= len(values):
        return values[:frames].copy()
    rest = library[NEUTRAL]
    more = np.repeat(rest[None], frames - len(values), 0)
    blink = library[BLINK[0]:BLINK[1] + 1]
    for at in range(BLINK_EVERY // 2, len(more) - len(blink), BLINK_EVERY):
        more[at:at + len(blink)] = blink
    n = min(BLEND, len(more))
    share = _ease(BLEND)[:n, None, None]
    more[:n] = values[-1] + share * (more[:n] - values[-1])
    return np.concatenate([values, more])


def _over_to(t, R, there_t, there_R):
    """The frames, SETTLE at most, in which a joint goes over from (t, R) to where it is to be (there_t (frames, 3),
    there_R (frames, 3, 3)): a track may end with the mouth open, or a brow up."""
    n = min(SETTLE, len(there_t))
    share, there_t, there_R = 1 - _ease(SETTLE)[:n], there_t[:n], there_R[:n]
    return there_t + share[:, None] * (t - there_t), \
        turns(share[:, None] * _vectors(R @ np.swapaxes(there_R, 1, 2))) @ there_R


def encode(track, base, library, frames=None):
    """A face animation (big-endian bytes, type 0x64) of `frames` frames (None: the track's): the mouth by the track,
    at rest past its end, everything else by base. base: the values (frames, 70, 3) of the donor's face for the pose
    as face.retarget has moved it, or None for the resting face; library: the values of the fighter's expression library
    (its moveset's face animation 0): what is at rest is as its frame NEUTRAL has it."""
    library = np.asarray(library, np.float64)
    frames = max(1, min(track.frames if frames is None else frames, LONGEST))
    v = _held(library[:1] if base is None else np.asarray(base, np.float64), library, frames)
    for name in MOUTH:
        c = 2 * skeleton.FACE.index(name)
        v[:, c:c + 2] = library[NEUTRAL, c:c + 2]
    for name, (t, R) in track.joints.items() if track.frames else ():
        c = 2 * skeleton.FACE.index(name)
        if frames > len(t):                 # (past the track: the mouth at rest, the others as the donor's go on)
            after = _over_to(t[-1], R[-1], v[len(t):, c], animation.local_rotation(v[len(t):, c + 1]))
            t, R = np.concatenate([t, after[0]]), np.concatenate([R, after[1]])
        n = min(frames, len(t))
        v[:n, c] = t[:n]
        v[:n, c + 1] = animation.axis_angles(R[:n], prev=library[NEUTRAL, c + 1])
    return animation.encode_compressed(DESCRIPTORS, v)


# ------------------------------------------------------------------------------------------------ from the sound
def _smooth(x, n):
    """x smoothed over n frames (a triangle), as long as it was."""
    w = np.bartlett(n + 2)[1:-1]
    return np.convolve(x, w / w.sum())[n // 2:n // 2 + len(x)]


def _most(x, n):
    """The largest of x within n frames to both sides."""
    return np.lib.stride_tricks.sliding_window_view(np.pad(x, n, mode='edge'), 2 * n + 1).max(1)


def _stretches(on):
    """[(first, past the last)] of the frames where `on` is true, joined over pauses shorter than PAUSE."""
    d = np.flatnonzero(np.diff(np.concatenate([[0], np.asarray(on, int), [0]])))
    out = []
    for a, b in zip(d[::2], d[1::2]):
        if out and a - out[-1][1] < PAUSE:
            out[-1] = (out[-1][0], b)
        else:
            out.append((a, b))
    return out


def _spectrum(audio, rate):
    """A clip's sound a frame (60 a second): the power in BANDS of its middle and of its sides (frames, bands), and how
    periodic it is at a voice's pitches (0..1)."""
    x = np.asarray(audio, np.float64) / 32768
    if x.ndim == 1:
        x = x[None]
    size = int(WINDOW * rate)
    n = 1 << int(np.ceil(np.log2(2 * size)))
    frames = int(np.ceil(x.shape[1] * FPS / rate))
    window = np.hanning(size)
    at = np.round((np.arange(frames) + 0.5) * rate / FPS).astype(int) + size - size // 2
    f = np.fft.rfftfreq(n, 1 / rate)
    band = np.searchsorted(BANDS, f) - 1
    out = []
    for y in (x.mean(0), (x[0] - x[1]) / 2 if len(x) == 2 else None):
        if y is None:
            out.append(np.zeros_like(out[0]))
            continue
        y = np.concatenate([np.zeros(size), y, np.zeros(2 * size)])
        power = np.abs(np.fft.rfft(y[at[:, None] + np.arange(size)] * window, n)) ** 2 / (window ** 2).sum() / n * 2
        out.append(np.stack([power[:, band == b].sum(1) for b in range(len(BANDS) - 1)], 1))
        if len(out) == 1:
            # (the autocorrelation of VOICE_BAND, over the window's own)
            first, last = int(rate / PITCH[1]), int(min(rate / PITCH[0], 0.8 * size))
            r = np.fft.irfft(power * ((f > VOICE_BAND[0]) & (f < VOICE_BAND[1])), n, axis=1)
            own = np.fft.irfft(np.abs(np.fft.rfft(window, n)) ** 2)
            periodic = np.clip((r[:, first:last] / np.maximum(r[:, :1], 1e-15) / (own[first:last] / own[0])).max(1),
                               0, 1)
            # (a whistle is as periodic as anything: one line above the band. A high voice's e has little below, too, but
            # many lines)
            bands, heard = out[0], power[:, f > VOICE_BAND[0]].sum(1)
            line = (bands[:, 1:] + bands[:, :-1]).max(1)
            inside = power[:, (f > VOICE_BAND[0]) & (f < VOICE_BAND[1])].sum(1)
            periodic[(inside < WHISTLE[0] * heard) & (line > WHISTLE[1] * heard)] = 0
    return out[0], out[1], periodic


def _within(power, low, high):
    """The power (frames, bands) of the BANDS between two frequencies."""
    return power[:, (BANDS[:-1] >= 0.99 * low) & (BANDS[1:] <= 1.01 * high)].sum(1)


def _voiced(periodic, power, over, share=0.5):
    """(periodic, smoothed over so many frames; what it is in the sound's voiced part: the median by power)."""
    s = _smooth(periodic, over)
    order = np.argsort(s)
    c = np.cumsum(power[order])
    return s, max(s[order[np.searchsorted(c, share * c[-1])]], 1e-6)


def usual_voice(sounds):
    """How periodic a fighter's voice is, from its shouts [(int16 (channels, samples), rate)]: the middle one's, no more
    than USUAL_VOICE."""
    out = []
    for audio, rate in sounds:
        middle, _, periodic = _spectrum(audio, rate)
        power = _within(middle, *OPEN_BAND)
        if len(middle) >= SMOOTH and power.sum() > 1e-9:
            out.append(_voiced(periodic, power, 9)[1])
    return min(float(np.median(out)), USUAL_VOICE) if out else USUAL_VOICE


def opening(audio, rate, voice_is=USUAL_VOICE):
    """How the mouth of a line's sound (int16 (channels, samples)) moves: (how far it is open, 0..1 of WIDE and a little
    more, how far its lips are spread (above 0) or rounded (below)), a value a frame. voice_is: usual_voice of the
    fighter who says it."""
    middle, sides, periodic = _spectrum(audio, rate)
    if len(middle) < SMOOTH:
        return np.zeros(len(middle)), np.zeros(len(middle))

    voice = np.clip(middle - SIDES * sides, 0, None)
    low, high = np.percentile(voice, (10, 90), axis=0)
    voice = np.clip(voice - np.minimum(FLOOR * low, high / 4), 0, None)     # (a line without a pause keeps its voice)
    strength = np.sqrt(_within(voice, *OPEN_BAND))
    if not strength.max() > 1e-5:
        return np.zeros(len(middle)), np.zeros(len(middle))
    s, own = _voiced(periodic, strength ** 2, 9)
    strength = strength * np.clip((s / own - PERIODIC[0]) / (PERIODIC[1] - PERIODIC[0]), 0, 1)
    strength *= np.clip((_most(s, NEAR) / voice_is - OWN_VOICE[0]) / (OWN_VOICE[1] - OWN_VOICE[0]), 0, 1)
    if not strength.max() > 0:
        return np.zeros(len(middle)), np.zeros(len(middle))
    top = np.percentile(strength[strength > 0.05 * strength.max()], TOP)
    s, own = _voiced(periodic, strength ** 2, 7)
    for a, b in _stretches(strength > STRETCH * top):
        if s[a:b].max() < UNVOICED * own and strength[a:b].max() < SURE * top:
            strength[a:b] = 0
    phrase = np.clip(_smooth(_most(_smooth(strength, 5), AROUND), 15) / top, SOFTEST, 1) ** LEVELLED
    opened = np.sqrt(np.clip(strength / (top * phrase), 0, 1.15))
    for k in range(1, len(opened)):
        opened[k] = max(opened[k], opened[k - 1] * np.exp(-1 / FALL))
    opened = np.clip(_smooth(opened, SMOOTH) - GATE, 0, None) / (1 - GATE)

    weight = np.clip(strength / strength.max() - 0.1, 0, 0.4) / 0.4
    share = 10 * np.log10((_within(middle, *SPREAD_BAND) + 1e-9) / (middle.sum(1) + 1e-9))
    mean = (share * weight).sum() / max(weight.sum(), 1e-9)
    sd = np.sqrt((weight * (share - mean) ** 2).sum() / max(weight.sum(), 1e-9))
    spread = _smooth(np.clip((share - mean) / max(sd, 1.0), -MOST_SPREAD, MOST_SPREAD) * weight, SMOOTH)
    return opened, spread


def _mirrored(table):
    """{joint: (3,)} with the right side's joints, whose x is the left ones' the other way."""
    out = {name: np.array(v, np.float64) for name, v in table.items()}
    out.update({'R' + name[1:]: v * (-1, 1, 1) for name, v in out.items() if name.startswith('L_')})
    return out


def mouth(opened, spread, library):
    """The Track of a mouth that opens and spreads as opening() says, on the face whose rest is library's frame
    NEUTRAL (face animation values)."""
    last = np.flatnonzero((opened > 0) | (np.abs(spread) > 1e-3))
    frames = int(last[-1]) + 1 if len(last) else 0
    opened, spread = opened[:frames], spread[:frames]
    channel = {name: 2 * k for k, name in enumerate(skeleton.FACE)}
    rest = {name: np.asarray(library[NEUTRAL, channel[name]], np.float64) for name in MOUTH}
    degrees = WIDE * opened
    axis = np.array([1.0, 0.0, 0.0])                    # (the head's left: the jaw goes down)
    turned = {share: turns(np.radians(share * degrees)[:, None] * axis) for share in (1.0, ROLL)}
    size = float(np.linalg.norm(rest['M_LipD_Joint'] - rest['Jaw_Joint'])) / LIP_REACH
    joints = {}
    by_jaw, by_spread = _mirrored({**UPPER_LIP, **CORNERS}), _mirrored(SPREAD)
    for name in MOUTH:
        if name != 'Jaw_Joint' and name not in face.JAW_SHARES and name not in by_jaw and name not in by_spread:
            continue
        t = np.repeat(rest[name][None], frames, 0)
        if name in face.JAW_SHARES:
            t += face.JAW_SHARES[name] * ((turned[1.0] - np.eye(3)) @ (rest[name] - rest['Jaw_Joint']))
        t += size * (degrees[:, None] * by_jaw.get(name, np.zeros(3)) + spread[:, None] * by_spread.get(name,
                                                                                                     np.zeros(3)))
        R = np.repeat(animation.local_rotation(library[NEUTRAL, channel[name] + 1])[None], frames, 0)
        if name == 'Jaw_Joint' or 'LipD' in name:
            R = turned[1.0 if name == 'Jaw_Joint' else ROLL] @ R
        joints[name] = (t, R)
    return Track(frames, joints)


def made(sounds, library, voice_is=USUAL_VOICE):
    """The Track of the mouth that says sounds [(the frame it starts on, int16 (channels, samples), rate)] (two lines at
    once: the wider open mouth of both), on the face of the expression library `library` (its values). voice_is:
    usual_voice of the fighter."""
    parts = []
    for at, audio, rate in sounds:
        o, s = opening(audio, rate, voice_is)
        parts.append((np.concatenate([np.zeros(max(at, 0)), o[max(-at, 0):]]),
                      np.concatenate([np.zeros(max(at, 0)), s[max(-at, 0):]])))
    frames = max([len(o) for o, _ in parts], default=0)
    opened, spread = np.zeros(frames), np.zeros(frames)
    for o, s in parts:
        wider = o > opened[:len(o)]
        opened[:len(o)][wider], spread[:len(s)][wider] = o[wider], s[wider]
    return mouth(opened, spread, library)


def decoded(data):
    """(int16 (channels, samples), rate) of a tone's audio (IDSP or WAVE bytes)."""
    if data[:4] == b'IDSP':
        rate, channels = dsp.read_idsp(data)
        return np.stack(channels), rate
    if data[:4] != b'RIFF':
        raise ValueError('a tone is neither IDSP nor WAVE')
    at, channels, rate = 12, 1, 0
    while at + 8 <= len(data):
        tag, size = data[at:at + 4], struct.unpack_from('<I', data, at + 4)[0]
        if tag == b'fmt ':
            channels, rate = struct.unpack_from('<HI', data, at + 10)
        elif tag == b'data':
            pcm = np.frombuffer(data[at + 8:at + 8 + size], '<i2')
            return pcm[:len(pcm) // channels * channels].reshape(-1, channels).T, rate
        at += 8 + size + (size & 1)
    raise ValueError('a WAVE tone without data')


# ------------------------------------------------------------------------------------------------ the fighter's lines
class Tones:
    """The fighter's finished banks {'rm_Dst' | 'rm_Dwi' | 'se_Chr': bytes} by tone: sound(bank, tone) -> (int16
    (channels, samples), rate) or None for a tone without any. first_win: where se_Dwi's tones begin in se_Chr's bank
    (voice.merge)."""

    def __init__(self, banks, first_win=None):
        self.banks = {name: Bank(data) for name, data in banks.items() if data}
        self.first_win = first_win
        self._sounds = {}

    def sound(self, bank, tone):
        if bank == 'se_Dwi' and self.first_win is not None:
            bank, tone = 'se_Chr', self.first_win + tone
        if (bank, tone) not in self._sounds:
            b, data = self.banks.get(bank), None
            if b is not None and 0 <= tone < len(b.tones) and b.name(tone) is not None:
                links = [] if b.has_audio(tone) else b.links(tone)      # (a link tone plays others: its first)
                data = b.audio[links[0][1] if links else tone]
            self._sounds[bank, tone] = decoded(data) if data else None
        return self._sounds[bank, tone]


def _said(row, shouts):
    """(bank, tone) of the line a property row says, or None (not one of the fighter's own)."""
    kind, n = row['value'] >> 12, row['value'] & 0xFFF
    if row['id'] == STREAM and kind in STREAMS:
        return STREAMS[kind], n
    if row['id'] in SAY and kind == WIN_QUOTE:
        return 'se_Dwi', n
    if row['id'] in SAY and kind == SHOUT and n < len(shouts):
        return 'se_Chr', shouts[n]
    return None


def _at(row):
    """The frame of the move a property row fires on (its first is 1)."""
    return 1 if row['frame'] & AT_ENTRY else row['frame']


Pose = collections.namedtuple('Pose', 'row face says')      # the face row's number, its face, [(frames after it, bank,
                                                            # tone)]


def poses(m, shouts=()):
    """{Pose: the moves that are one, in order}: the property lists of moveset m (motbin.read) that play a face
    animation of the pack and say an intro line or a win quote (and what else is said there: a shout after it)."""
    rows, out = m.tables['extra_move_properties'], {}
    for i, move in enumerate(m.tables['moves']):
        k, face_row, says = move['extraprops'], None, []
        while k is not None and k < len(rows) and (rows[k]['frame'], rows[k]['id']) != (0, 0):
            if rows[k]['id'] == FACE and rows[k]['value'] & PACK_FACE:
                face_row = k
            line = _said(rows[k], shouts)
            if line is not None:
                says.append((_at(rows[k]),) + line)
            k += 1
        if face_row is not None and any(bank != 'se_Chr' for _, bank, _ in says):
            at = _at(rows[face_row])
            pose = Pose(face_row, rows[face_row]['value'] & 0x3FFF,
                        tuple((f - at, bank, tone) for f, bank, tone in says))
            out.setdefault(pose, []).append(i)
    return out


def _shouted_lines(m, moveset, shouts, tones, library, voice_is):
    """The moveset with a face for each shout that is a line (the module notes): one said without a face where none is
    played, whose rows then say it with it, and a whistled one -> (moveset, {its tone: k} (stats' voice_faces))."""
    still, out = _shouted(m, shouts, True), bytearray(moveset)
    mouths = {}
    for n in sorted(set(still) | set(_shouted(m, shouts, False))):
        sound = tones.sound('se_Chr', shouts[n])
        if sound is None or not np.any(sound[0]):
            continue
        opened, spread = opening(*sound, voice_is)
        whistled = len(opened) >= WHISTLED[0] * FPS and np.mean(opened > 0) < WHISTLED[1]
        if n in still or whistled:
            track = mouth(opened * (not whistled), spread * (not whistled), library)
            mouths[shouts[n]] = encode(track, None, library, track.frames + SETTLE)
    if not mouths:
        return moveset, {}
    rows = m.table_info['extra_move_properties'][0]
    for n, of in still.items():
        for k in of if shouts[n] in mouths else ():
            struct.pack_into('>I', out, motbin.BASE + rows + 12 * k + 4, WITH_FACE)
    moveset, numbers = face.add_voice_faces(bytes(out), list(mouths.values()))
    return moveset, dict(zip(mouths, numbers))


def _lengths(m, pack):
    """A function: how many frames move i's body animation has (0: one of the common ones, not in the pack)."""
    at, _ = motion.pack_items(pack)[0]
    endian, offsets = motion.mota_offsets(pack, at)

    def frames(i):
        n = m.tables['moves'][i]['anim']
        if not n & 0x4000 or n & 0x3FFF >= len(offsets):
            return 0
        return animation.header(pack, endian, at + offsets[n & 0x3FFF])['frames']
    return frames


def _shouted(m, shouts, still):
    """{the n-th of the shouts: the property rows that say it}: still: those said without their face (0x82FA) in moves
    of moveset m (motbin.read) that play no face either; else those said with it."""
    rows, out = m.tables['extra_move_properties'], {}
    for move in m.tables['moves']:
        k, says, faced = move['extraprops'], [], False
        while k is not None and k < len(rows) and (rows[k]['frame'], rows[k]['id']) != (0, 0):
            row = rows[k]
            faced = faced or row['id'] == FACE
            if row['id'] == (STILL_FACE if still else WITH_FACE) and row['value'] >> 12 == SHOUT and \
                    row['value'] & 0xFFF < len(shouts):
                says.append((row['value'] & 0xFFF, k))
            k += 1
        for n, k in says if not (still and faced) else ():
            out.setdefault(n, set()).add(k)
    return out


def talking(moveset, pack, tones, said=None, faces=None, shouts=(), select=None, log=None, wordless=()):
    """The finished moveset (motbin bytes) and motion pack with a face animation for each line the fighter says ->
    (moveset, pack, stats). To run after face.retarget; nothing but the poses' face rows, the pack's face animations and
    (for a select line) the moveset's changes.

    tones: Tones, the finished banks; said: {(bank, tone): the name of the clip it plays} (voice.build's); shouts: the
    se_Chr tones of the voice list's shouts in order, the appended ones after them; select: the se_Chr tones of the line
    of its select animation, the left side's and the right side's (voice.append_select), None without one.
    wordless: names of clips that hold nobody's voice, only blows, steps or breath that sound like one (the mouth stays
    shut); a fighter of Tekken 7's (faces None) has its shouts that are lines looked for as well (_shouted).
    faces: where its lines' own faces come from (tekken8/faces.py), None: every track is made from the sound. It has
        line_track(clip name, audio int16 (channels, samples), rate) -> Track or None (none of its own that fits)
        select_tracks() -> {'l' | 'r': Track} ({}: none), the select animation's sides, frame 0 as its line starts
    stats: {'lines': the poses given a face, 'faces': the face animations made for them, 'own': those of their game's,
    'silent': those whose line has no voice (the mouth stays shut), 'voice_faces': {tone of se_Chr: k}: that tone's
    voice list entry plays animation k + 1 of the moveset's face MOTA (character.ini's voice_faces)}."""
    m = motbin.read(moveset)
    library = face.library(moveset)
    stats = dict(lines=0, faces=0, own=0, silent=0, voice_faces={})
    if library is None:
        return moveset, pack, stats
    at, size = motion.pack_items(pack)[face.PACK_ITEM]
    pack_endian, pack_entries, pack_anims = face._animations(pack, at, at + size)
    frames, names = _lengths(m, pack), said or {}
    voice_is = usual_voice([sound for sound in (tones.sound('se_Chr', tone) for tone in sorted(set(shouts)))
                            if sound is not None])

    def track(says):
        """The Track of lines [(frames after the face's first, bank, tone)], and whether it is their game's own."""
        sounds = [(f, bank, tone, tones.sound(bank, tone)) for f, bank, tone in says]
        sounds = [s for s in sounds if s[3] is not None and np.any(s[3][0]) and names.get(s[1:3]) not in wordless]
        if faces is not None and len(sounds) == 1 and sounds[0][0] == 0 and sounds[0][1:3] in names:
            own = faces.line_track(names[sounds[0][1:3]], *sounds[0][3])
            if own is not None:
                return own, True
        own = made([(f,) + sound for f, _, _, sound in sounds], library, voice_is)
        stats['silent'] += not own.frames
        return own, False

    new, todo = [], {}                          # todo: {(the donor's face, what is said): [(pose, its frames)]}
    for pose, moves in poses(m, shouts).items():
        if pose.face < len(pack_entries):
            key = (pack_entries[pose.face], pose.says)
            todo.setdefault(key, []).append((pose, max(map(frames, moves))))
    rows, out = m.table_info['extra_move_properties'][0], bytearray(moveset)
    for (base, says), all_of in todo.items():
        own, theirs = track(says)
        values = awake(np.asarray(animation.decode(pack_anims[base], pack_endian)['values'], np.float64), library)
        number = len(pack_entries) + len(new)
        new.append(encode(own, values, library, max([own.frames + SETTLE] + [n for _, n in all_of])))
        stats['faces'] += 1
        stats['own'] += theirs
        for pose, _ in all_of:
            struct.pack_into('>I', out, motbin.BASE + rows + 12 * pose.row + 8, PACK_FACE | number)
            stats['lines'] += 1
    if new:
        items = [pack[o:o + n] for o, n in motion.pack_items(pack)]
        items[face.PACK_ITEM] = motion.extend_mota(items[face.PACK_ITEM], new)
        pack, moveset = motion.build_pack(items), bytes(out)
    if faces is None:
        moveset, lines = _shouted_lines(m, moveset, shouts, tones, library, voice_is)
        stats['voice_faces'].update(lines)
    if select is not None:
        own = faces.select_tracks() if faces is not None else {}
        for side, tone in zip('lr', select):
            sound = tones.sound('se_Chr', tone)
            if side not in own and sound is not None:
                own[side] = made([(0,) + sound], library, voice_is)
        added = [encode(own[side], None, library, own[side].frames + SETTLE) for side in 'lr' if side in own]
        if added:
            moveset, numbers = face.add_voice_faces(moveset, added)
            stats['voice_faces'].update(zip([tone for side, tone in zip('lr', select) if side in own], numbers))
    if log and stats['lines']:
        log('mouths: %d poses say their lines with %d faces of their own%s%s%s' % (
            stats['lines'], stats['faces'],
            ' (%d of them its game\'s, the others made from the sound)' % stats['own'] if stats['own']
            else ' made from the sound', ', %d of them with nothing said' % stats['silent'] if stats['silent'] else '',
            '; %d of its shouts have one too' % len(stats['voice_faces']) if stats['voice_faces'] else ''))
    return moveset, pack, stats
