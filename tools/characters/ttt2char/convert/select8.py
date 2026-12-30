"""A Tekken 8 fighter's animation on the character select screen, as he is chosen -> two moves at the end of his
moveset, which the port's own select screen plays (title/select_models.cpp): SIDES, one for each side of the picture.
No other move leads to them, and nothing else of the moveset changes (every index stays).

* CLIPS. Content/cinematics/chara_select/[polarisNN/]motion/<code>_cha_select02 and .._select02_2p, for the left and the
  right side; Tekken 8's own select screen (the level sequences <code>_chs_00/01_AnimDecision) plays them once, whole,
  from the moment he is chosen, and goes over into .._select03, the pose held (it starts with the last frame of this
  one). A fighter without both has no such moves (Azazel, Angel Jin): the game shows what it shows for everyone else.
* POSE. They are Unreal animations on the skeleton all fighters share (SKT_CH_base_msl), not PANM clips: the same
  joints with the same axes, mirrored in y as a whole (Clip: a translation (x, y, z) is (x, -y, z) in a PANM clip, a
  rotation (x, y, z, w) is (x, -y, z, -w)), under a joint of their own, Root, that turns Unreal's up to it. A joint
  whose track has no keys stands at 0 / the identity. Then they are converted as his moves' clips are (tekken8/anim.py).
* LENGTHS. Every bone of that skeleton takes the clip's translations, so Tekken 8 shows him with the lengths of the
  clip's rig, up to a tenth off his own (Victor's 97 cm leg, 88 in his model). Only the root moves in TTT2: it is
  measured against the clip's leg (Clip.leg), else Victor stands 11 cm over the floor.
* FLOOR. What is left is the rig's shoes, and Clive's goes up a slope as he walks: his soles rise from 1 to 6 cm. The
  floor under a clip is where its lowest sole stays (floor()), and it is brought down to 0 (channels' lift).
* PLACE. He looks along +z, towards the camera (the eyes of 39 fighters who hold their pose: 5 degrees off it, to the
  middle of the picture), and the origin is his place. Some fighters' second clip stands beside the first by the width
  of the artists' scene (Victor's by 120 cm): taken out (aside()).
* THE RIGHT SIDE. Tekken 8's sequence for it plays the first clip, and the second one in the slot for the face alone, so
  a body gone wrong in the second is seen by nobody there: Miary Zo's is the first one mirrored to a hundredth of a
  degree, but for the arms, one of which stands stiffly up all through (its elbow has no keys), far from the lemur she
  holds in both. A second clip that is the first one mirrored but for some joints gives way to the first one, mirrored
  (right_side()). Victor's and Clive's are poses of their own for that side, the weapon in the same hand, and stay.
* HANDS. The fingers' tracks are the ones Tekken 8's hand clips have (anim.HandFrames), so each hand is a hand animation
  of the same length, started with the move.
* VOICE. What he says is the voice step's: Converter.select_voice, (the left side's property value, the frame it is said
  at) or None; the right side's value is the next. A shout's face comes with it (convert/face.py add_voice_faces).

Written for this project from the files themselves (no third-party code).
"""
import collections
import copy

import numpy as np

from ..ttt2 import animation, motion
from ..ttt2.animation import _qmul as turned           # (p, q): the turn q in a frame turned by p
from . import retarget, tagsystem

# (the move, the ending of its clip): the game finds them by these names
SIDES = (('T8_select_l', ''), ('T8_select_r', '_2p'))
CLIPS = 'Polaris/Content/cinematics/chara_select/*/%s_cha_select02%s.uasset'
SKELETON = 'Polaris/Content/Character/Item/shared/skeleton/SKT_CH_base_msl'
ROOT = 'Root'                               # Unreal's joint over a PANM clip's
STANCE = 0x8001                             # the stance's alias: what the moves end in
AT_START = 0x8001                           # a property frame: the move's first
PACK = 0x4000                               # an animation of his own pack
STANDING = 0x842                            # `vuln` of a move that stands (the taunts')
SAY = 0x82F9                                # the property that plays a voice
HAND_PROPS = {'L': 0x82db, 'R': 0x82dc}     # ... and a hand's animation
BESIDE = 500.0                              # mm: from here on the second clip stands beside the first, not a step off
STEP = 20                                   # frames to both sides over which the lowest sole is the floor
NO_FLOOR = 100.0                            # mm: a sole that stays higher stands on none (a jump, a seat)
HEEL = 40.0                                 # mm the heel is behind the ankle
OVER = np.array([1.0, -1.0, -1.0, 1.0])     # a turn (x, y, z, w) with left and right changed over
BACK = np.array([-1.0, -1.0, -1.0, 1.0])    # ... and turned back
MIRRORED = 5.0                              # degrees: a joint further off the first clip's, mirrored, is not that
Move = collections.namedtuple('Move', 'name frames body hands')     # (body, hands {'L' / 'R'}: the animations' bytes)


class Clip:
    """A clip of the select screen (ue5anim.Clip) on Unreal's skeleton (ue5anim.read_skeleton) as a panm.Animation:
    what tekken8/anim.py asks of one."""
    legacy = False

    def __init__(self, clip, skeleton, beside=0.0):
        """beside: how far (mm) it stands beside its place (aside())."""
        from ..tekken8 import anim, panm
        self.frames = F = clip.frames
        self._joints = {}
        for b, (at, turn, scale) in clip.tracks.items():
            name = skeleton['names'][b]
            if name == ROOT:
                continue
            v = np.zeros((F, panm.SAMPLE))
            v[:, 0:3] = 1.0 if scale is None else scale
            v[:, 3:7] = (0.0, 0.0, 0.0, 1.0) if turn is None else np.asarray(turn) * (1, -1, 1, -1)
            v[:, 7:10] = 0.0 if at is None else np.asarray(at) * (1, -1, 1)
            if name == anim.TOP:
                v[:, 7] -= beside / anim.CM
            self._joints[name] = panm.Joint(v, 0, panm.RAW)
        # the leg of its rig (anim.bind_leg's), mm: what its root is measured against
        self.leg = anim.CM * float(np.mean([sum(np.linalg.norm(self._joints[j].translation[0]) for j in leg)
                                            for leg in anim.LEGS]))

    def joints(self):
        return self._joints

    def path(self):
        """(frames, 3) mm: where his place is."""
        from ..tekken8 import anim
        return self._joints[anim.TOP].translation * anim.CM

    def mirrored(self, skeleton):
        """The same clip for the other side: each joint does what its counterpart does here (sides())."""
        from ..tekken8 import panm
        out, turns = copy.copy(self), sides(skeleton)
        out._joints = {}
        for name, (other, up, turn) in turns.items():
            j = self._joints.get(other)
            if j is None:
                continue
            q = turned(turned(up * BACK, j.rotation * OVER), turn)      # (never by a matrix: one of 180 degrees, a
                                                                        # thigh's, does not say which way round)
            v = np.concatenate([j.scale, q, (j.translation * (-1, 1, 1)) @ animation.quaternion_to_matrix(up)], 1)
            out._joints[name] = panm.Joint(v, 0, panm.RAW)
        return out

    def hand(self, sk, side):
        """The joints of one hand ('L' / 'R') of the fighter's skeleton sk, as a hand clip has them (None: none)."""
        wrist = sk.index['%s_Hand' % side]
        under = {wrist}
        for i in sk.order:
            if sk.parents[i] in under:
                under.add(i)
        found = {n: j for n, j in self._joints.items() if n[:2] == side + '_' and sk.index.get(n) in under - {wrist}}
        return Hand(self.frames, found) if found else None


class Hand:
    legacy = False

    def __init__(self, frames, joints):
        self.frames, self._joints = frames, joints

    def joints(self):
        return self._joints


def rotations(joint):
    """(F, 3, 3) of a panm.Joint."""
    q = np.asarray(joint.rotation, np.float64)
    return animation.quaternion_to_matrix(q / np.linalg.norm(q, axis=-1, keepdims=True))


def sides(skeleton):
    """{joint: (its counterpart on the other side, or itself in the middle; the turn of the joint it hangs from; its
    own)} of Unreal's skeleton (ue5anim.read_skeleton). The turn (x, y, z, w): its frame is its counterpart's, mirrored,
    and turned by it, as the reference pose has them, which is the same on both sides."""
    names, parents = skeleton['names'], skeleton['parents']
    number = {n: i for i, n in enumerate(names)}
    other = [number.get('_'.join({'L': 'R', 'R': 'L'}.get(x, x) for x in n.split('_'))) for n in names]
    world = np.zeros((len(names), 4)) + (0.0, 0.0, 0.0, 1.0)
    for i, n in enumerate(names):                   # (parents first; Root turns Unreal's up: no joint of a PANM clip)
        if n != ROOT and parents[i] >= 0:
            q = np.asarray(skeleton['pose'][i][:4], np.float64) * (1, -1, 1, -1)
            world[i] = turned(world[parents[i]], q / np.linalg.norm(q))
    turns = [None if k is None else turned(world[k] * OVER * BACK, world[i]) for i, k in enumerate(other)]
    out = {}
    for i, n in enumerate(names):
        k, up = other[i], parents[i]
        if n != ROOT and k is not None and up >= 0 and other[up] == parents[k]:
            out[n] = (names[k], turns[up], turns[i])
    return out


def right_side(first, second, skeleton, log=print):
    """The right side's clip: the second one, or the first one mirrored when the second is that but for some joints of
    the body (Miary Zo's arms)."""
    from ..tekken8 import anim
    if first.frames != second.frames:
        return second
    mirrored = first.mirrored(skeleton)
    a, b = mirrored.joints(), second.joints()
    body = [j for j in sorted(set(anim.DRIVERS.values())) if j in a and j in b]
    off = [j for j in body if retarget.angle(rotations(a[j]), rotations(b[j])).max() > MIRRORED]
    if not off or 2 * len(off) >= len(body):
        return second
    log('select animation: the right side\'s is the left one mirrored but for %s: mirrored as a whole' % ', '.join(off))
    return mirrored


def aside(first, second):
    """How far (mm, to his left) the second side's clip stands beside its place: 0, unless it was made beside the
    first one's. The second is the first one mirrored, or the same body for the other side's camera: whichever fits."""
    n = min(first.frames, second.frames)
    a, b = first.path()[:n, 0], second.path()[:n, 0]
    x = min((b + a, b - a), key=np.std).mean()
    return float(x) if abs(x) > BESIDE else 0.0


def soles(target, values):
    """(F, 4) mm: how high the heel and the ball of each foot of a TTT2 skeleton (retarget.ttt2_skeleton) are over the
    floor, posed by body channels: the points of the floor under them in its bind."""
    BR, BP = target.bind_world()
    WR, Wp = retarget.pose(target, values)
    out = []
    for s in 'RL':
        ankle, ball = (target.index[n % s] for n in ('ASHI_%s_jnt', 'TSUMASAKI_%s_jnt'))
        for x, z in ((BP[ankle, 0], BP[ankle, 2] - HEEL), (BP[ball, 0], BP[ball, 2])):
            local = BR[ankle].T @ (np.array([x, 0.0, z]) - BP[ankle])
            out.append(Wp[:, ankle, 1] + WR[:, ankle, 1] @ local)
    return np.stack(out, 1)


def floor(low):
    """(F,) the floor's height under a clip whose lowest sole is at low (F,): the lowest within STEP frames, evened out
    over as many. A sole that stays above NO_FLOOR stands on none: the floor goes on from where there is one."""
    low = np.asarray(low, np.float64)

    def around(x):
        return np.lib.stride_tricks.sliding_window_view(np.pad(x, STEP, mode='edge'), 2 * STEP + 1)
    out = around(low).min(1)
    on = np.flatnonzero(np.abs(out) < NO_FLOOR)
    if not len(on):
        return np.zeros(len(low))
    return around(np.interp(np.arange(len(low)), on, out[on])).mean(1)


def channels(converter, target, clip):
    """The clip's body channels, its feet on the floor (converter: anim.Converter; target: its TTT2 skeleton)."""
    values, info = converter.channels(clip)
    low = floor(soles(target, values[:, :23]).min(1))
    return converter.channels(clip, lift=-low / (info['root_scale'] * target.scale))[0], low


def moves(store, code, converter, target, log=print):
    """The moves (Move) of Tekken 8 fighter `code` from the player's Tekken 8 (store.Store), for append(): both sides',
    or none. converter: the anim.Converter of his moves; target: bone.read() of the skeleton they play on."""
    from ..tekken8 import ue5anim
    paths = [store.find(CLIPS % (code, ending)) for _, ending in SIDES]
    if not all(paths):
        return []
    skeleton = ue5anim.read_skeleton(store, SKELETON)
    read = [ue5anim.read_clip(store, p[0]) for p in paths]
    clips = [Clip(c, skeleton) for c in read]
    beside = aside(*clips)
    if beside:
        clips[1] = Clip(read[1], skeleton, beside)
        log('select animation: the right side\'s stands %.0f cm beside its place in Tekken 8: moved there'
            % (beside / 10))
    clips[1] = right_side(*clips, skeleton, log=log)
    target = retarget.ttt2_skeleton(target)
    out = []
    for (name, _), clip in zip(SIDES, clips):
        values, low = channels(converter, target, clip)
        hands = {}
        for side in HAND_PROPS:
            hand = clip.hand(converter.sk, side) if converter.hands else None
            if hand is not None:
                hands[side] = motion.encode_hand_animation(converter.hands.values(hand).tolist())
        out.append(Move(name, clip.frames, retarget.encode(values, converter.kind), hands))
        log('select animation %s: %d frames, %d channels, brought down by %.0f to %.0f mm, %d KB' % (
            name, clip.frames, values.shape[1], low.min(), low.max(),
            (len(out[-1].body) + sum(map(len, hands.values()))) // 1024))
    return out


def append(c):
    """Add c.select_moves (moves()) to moveset.Converter c, whose own moves are finished: each stands, hits nothing,
    can not be left before its end, and ends in the stance."""
    if not c.select_moves:
        return
    T = c.T
    stance = T['moves'][tagsystem.resolve(c.aliases, STANCE)]
    end = tagsystem.cancels(T, stance['cancel'])[-1]
    for side, m in enumerate(c.select_moves):
        if any(c.move_name(i) == m.name for i in range(len(T['moves']))):
            raise ValueError('the moveset has a move %s already' % m.name)
        rows = [dict(frame=AT_START, id=HAND_PROPS[hand], value=c.hand8_number(a))
                for hand, a in sorted(m.hands.items())]
        # VOICE: the row that says his line
        if c.select_voice is not None:
            value, frame = c.select_voice
            rows.append(dict(frame=frame, id=SAY, value=value + side))
        name, number = c.string(m.name), PACK | (c.pack0_count + len(c.new_anims))
        c.new_anims.append(m.body)
        c.add('moves', dict(
            stance, name=name, anim_name=name, anim=number, vuln=STANDING, hitlevel=0,
            cancel=tagsystem.write(T, 'cancels', [dict(end, move_id=STANCE, win_start=m.frames, win_end=0x7FFF,
                                                       start_frame=m.frames)]),
            transition=STANCE, anim_len=0, voiceclip=None, begin_props=None, end_props=None, bitfield=0,
            extraprops=tagsystem.write(T, 'extra_move_properties', rows + [dict(frame=0, id=0, value=0)]),
            airborne_start=0, airborne_end=0, ground_fall=0, hitbox=bytes(4), first_active=0, last_active=0, m_a8=0,
            distance=0))
        c.stats['moves of the select screen'] += 1
