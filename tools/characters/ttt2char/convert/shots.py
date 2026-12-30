"""The camera of an added fighter's intros: his face in the close-up (a step on the finished moveset and motion pack).

HOW TTT2 FILMS AN INTRO. The one who speaks for a team stands 0.4 m beside the middle and 0.8 m in front of it, looking
at the camera, 6.8 m before a wall of LEDs (WALL), and plays a pose of 360 frames (`ju_srm`, player 1's side, `ju_slm`,
player 2's). The pose starts a camera animation (CAMERA_PROP, 0x4000 | n: animation n of the motion pack's item 4) of the
same length: the eye's place, where it looks, the lens. It holds two shots: the team, then from frame 150 on a close-up
from 1.4 m, whose eye stands still but for a slow step nearer. The title's fighters stand still too, their heads within
5 cm of one place, and the close-up is made for that place.

WHAT WAS WRONG. An added fighter's moveset keeps its donor's intros with their cameras and plays the fighter's own intro
in them (moveset.pose_sequence), which Tekken 7 or 8 films with cameras of its own. The fighter kneels, dances off, comes
2 to 7 m nearer than the donor's camera stands, begins 5 m behind his place or turns his back to it: the close-up showed
the wall, or a back. And most of these poses end before the shot does (150 to 320 frames): the move after them, the
donor's stance, is one for all his intros and holds the last frame of whichever was converted last, so that the close-up
went over into the end of another intro.

WHAT IS DONE, for each intro a fighter speaks in (Pose), from his pose's own path, known from its first frame to its last:
* The pose lasts as long as the shot: its last frame is held.
* It is turned about the vertical as far as it takes for his face to be seen in the close-up (turns_of: the title's own
  look up to 36 degrees past the lens), as he turns himself, so that his first shot stays what it was.
* It is brought back to his place where it ends metres off it, as far as the first shot allows (ways_of: nobody comes
  nearer to the first camera than a step before his place, nor to his partner's place, nor begins behind the wall). One
  who stands on something his own game has there stands on the floor (footing).
* The close-up is a camera animation of his own (close_up): the donor's first shot as it is, then the donor's second one,
  with its lens, its distance and its slow step, led by his face as a man at a camera would (led: it rests while the face
  stays in the middle of the picture, and follows it smoothly else; one who moves a lot is seen from farther off).
  The wall fills the picture (within): the shot tilts and takes a longer lens from farther off as far as that needs.
* A definition's INTROS ({the pose's name after the donor's code: {'turn': degrees, + to his left, 'out': mm}}) turns a
  pose as a whole or puts it farther from the partner besides, for what a body's joints do not tell: Kazumi kneels, and
  the front of her skirt, held off her thighs as far as a kick needs, stands up before her face; Negan holds his bat out
  to the partner's side.

Not touched: the title's fighters, the poses an added fighter plays with the donor's own animation, and the fighters with
a camera height of their own (Azazel, Gon), whose shots title/fight_camera.cpp makes as they play. The win poses' shots
are fight_camera.cpp's too (title/win_shot.h).
"""
import re
import struct

import numpy as np

from ..movesets import TTT2
from ..ttt2 import animation, bone, motbin, motion
from . import retarget

CAMERA_PROP = 0x82E5                    # value 0x4000 | n: animation n of the motion pack's item CAMERAS
OF_PACK, NUMBER = 0x4000, 0x3FFF
BODIES, CAMERAS = 0, 4                  # the motion pack's items
HIPS = 1                                # HARA_ROT1 in a skeleton's joints
ANIM_AT = next(at for name, at, _, _ in TTT2['moves'][1] if name == 'anim')      # in a move's bytes
SPEAKER = re.compile(r'^(?!mk_|cb_)[a-z]{2}_s([lr])m(?:_|$)', re.I)      # (mk_, cb_: Mokujin's and Combot's, in every moveset)
SIDE = {'r': 400.0, 'l': -400.0}        # his place across the scene (`r`: player 1's side); alone he stands at 0
STANDS = 800.0                          # ... and towards the camera
WALL = ((-4000.0, 4000.0), (-100.0, 3900.0), -6000.0)      # the wall of LEDs: across, up, its place in depth
EDGE = 120.0                            # the picture stays this far inside its edges
ASPECT = 16.0 / 9.0
FACE = (0.0, 60.0, 80.0)                # the face's middle from the head's joint, as the head looks (mm)
HELD = 20                               # frames a pose is held past the shot's end
# the face past the lens: seen well up to SEEN degrees (TTT2's own Jun looks 36 past it); a turn below LEAST_TURN is left
SEEN, LEAST_TURN = 35.0, 15.0
WALKS = 12.0                            # mm a frame: one whose hips go faster is on his way somewhere
OFF = (450.0, 700.0)                    # across, nearer: his face this far off the donor's is the camera's to follow
AFAR = 1300.0                           # ... and this far behind it (the lamps of the ray traced light stand round his place)
FRONT = 900.0                           # nobody comes nearer to the first shot's camera than this before his place
BEHIND = 5300.0                         # ... nor begins farther behind it (the wall stands 6.8 m behind it)
INWARD, OUTWARD = 350.0, 500.0          # ... nor nearer to his partner, nor farther out of the first shot
RAISED = 300.0                          # feet this high all through the first shot stand on something that is not there
# the face in the close-up may be this far from where the donor's is (of the picture's half width, half height; in depth
# mm) before the camera follows
REST = (0.24, 0.15, 220.0)
INSIDE = 0.8                            # ... and is never farther from its middle than this
CALM = 9.0                              # mm a frame a frame: a camera led less evenly than this goes farther off
WIDER = (1.0, 1.2, 1.4, 1.6)            # ... by these
LONGER = (1.0, 1.25, 1.5, 1.8, 2.2)     # longer lenses, from as much farther off
TILT, ROUND = 14.0, 14.0                # degrees the shot may tilt / come round to keep the wall behind him
LOWEST = 120.0                          # the eye stays this far over the floor
LIFT = 0.75                             # ... and then his face may come down this much of the picture's half height


class Pose:
    """An intro of moveset m its fighter speaks in: move (its number), name, side ('r', 'l'), row (the property row with
    its camera), camera (its animation's number)."""

    def __init__(self, move, name, side, row, camera):
        self.move, self.name, self.side, self.row, self.camera = move, name, side, row, camera


def poses(m):
    """The Poses of a moveset (motbin.read) that start a camera animation of its motion pack."""
    out, table = [], m.tables['extra_move_properties']
    for i, mv in enumerate(m.tables['moves']):
        name = m.move_name(i)
        side = SPEAKER.match(name)
        at = mv['extraprops']
        if not side or not mv['anim'] & OF_PACK or mv['anim'] & 0x8000:
            continue
        while at is not None and at < len(table) and not (table[at]['id'] == 0 and table[at]['frame'] == 0):
            if table[at]['id'] == CAMERA_PROP and table[at]['value'] & ~NUMBER == OF_PACK:
                out.append(Pose(i, name, side.group(1).lower(), at, table[at]['value'] & NUMBER))
                break
            at += 1
    return out


def clip_of(pack, item, number):
    """(descriptors, values float64, type, channels) of animation `number` of a motion pack's MOTA `item`."""
    at = motion.pack_items(pack)[item][0]
    e, offs = motion.mota_offsets(pack, at)
    a = animation.decode(pack, e, at + offs[number])
    return a['descriptors'], a['values'].astype(np.float64), a['type']


class Body:
    """A pose on a skeleton (bone.read), his place the origin, looking along +z: face (F, 3), look (F, 3), up (F,) (1: his head
    upright), feet (F,) (how high the lower foot is over the floor), points (F, n, 3): the joints of his body."""
    JOINTS = 22                         # (the body's: the skeleton's first)

    def __init__(self, bon, values, kind):
        sk = retarget.ttt2_skeleton(bon)
        R, p = retarget.pose(sk, values[:, :23], kind)
        bind, stand = sk.bind_world()
        named = [n.split('_jnt')[0] for n in sk.names]
        head, feet = named.index('ATAMA'), [named.index('ASHI_R'), named.index('ASHI_L')]
        turn = R[:, head] @ bind[head].T
        self.face = p[:, head] + turn @ np.array(FACE)
        self.look = turn @ np.array([0.0, 0.0, 1.0])
        self.up = turn[:, 1, 1]
        self.feet = (p[:, feet, 1] - stand[feet, 1] + stand[[named.index('TSUMASAKI_R')], 1].clip(0, 30)).min(1)
        self.points = p[:, :self.JOINTS]


def yaw_of(look):
    return np.degrees(np.arctan2(look[..., 0], look[..., 2]))


def _wrapped(a):
    return (a + 180.0) % 360.0 - 180.0


# ------------------------------------------------------------------------------------------------ the pose
def held(values, frames):
    """Clip values as long as `frames`: the last frame held."""
    more = frames - len(values)
    return values if more <= 0 else np.concatenate([values, np.repeat(values[-1:], more, 0)])


def turns_of(look, up, hips, cut):
    """(F,) degrees about the vertical (+: to his left) a pose is turned by, frame by frame, for his face to be seen: the
    least and the most even turn that keeps it within SEEN of the camera's side wherever he stands and looks somewhere
    for a while. One who walks is not turned as he goes, nor one who spins; one who turns his back to the close-up as he
    turns himself then turns less far; a head that stands on its own (a handstand) has no side. up: (F,) how upright his
    head is, hips: (F, 3) his hips' way. Zeros when it is less than LEAST_TURN."""
    F = len(look)
    flat = look[:, [0, 2]]                                              # (one looking at the floor looks nowhere)
    way = _smooth(flat, 12.0)
    pace = np.linalg.norm(np.gradient(_smooth(hips[:, [0, 2]], 8.0), axis=0), axis=1)
    still = (np.hypot(*way.T) > 0.6) & (pace < WALKS) & (_smooth(up, 12.0) > 0.4)
    if not still[cut:].any():
        return np.zeros(F)
    yaw = np.degrees(np.arctan2(way[:, 0], way[:, 1]))
    yaw[still] = np.degrees(np.unwrap(np.radians(yaw[still])))
    seen = still.copy()
    seen[:cut] = False                                                  # (the turn is the close-up's, by whole turns)
    yaw[still] -= 360.0 * np.round(np.median(yaw[seen]) / 360.0)
    low, high = np.full(F, -np.inf), np.full(F, np.inf)
    low[still], high[still] = -SEEN - yaw[still], SEEN - yaw[still]
    out = np.zeros(F)
    for _ in range(120):
        out = np.clip(_smooth(out, 8.0), low, high)
    out = _smooth(out, 6.0)
    return out if np.abs(out[cut:]).max() >= LEAST_TURN else np.zeros(F)


def turned(values, kind, degrees):
    """Clip values with the body turned about its hips by degrees (F,): HARA_ROT1, which everything else hangs on (the
    turn channel is the game's to add to his facing)."""
    out = values.copy()
    T = animation.local_rotation(values[:, 2], kind)                    # (his facing's turn stands before the body's)
    H = np.swapaxes(T, -1, -2) @ _about_y(np.radians(degrees)) @ T @ animation.local_rotation(
        values[:, retarget.HARA_CH], kind)
    if kind == animation.COMPRESSED:
        out[:, retarget.HARA_CH] = animation.axis_angles(H[:, None], values[:1, retarget.HARA_CH])[:, 0]
    else:
        out[:, retarget.HARA_CH] = np.array([animation.euler_from_matrix(x) for x in H])
    return out


def ways_of(face, hips, wanted, shot, cut, side):
    """(F, 2) mm (x, z) that bring a pose back to his place: his face (F, 3) in the close-up to the donor's (wanted), when
    it is farther off than OFF or AFAR, as far as the first shot (the frames before `cut`) allows. One who would begin
    behind the wall (a run of 16 m past the camera, a leap from the wall) goes a shorter way instead: what is left is
    taken off as he goes. shot: the donor's camera (Shot): nobody comes forward out of its first picture."""
    middle = (face[cut:].min(0) + face[cut:].max(0)) / 2
    first = face[:cut]
    out = np.zeros((len(face), 2))
    inward, outward = (-1.0, 1.0) if side == 'r' else (1.0, -1.0)
    low, high = sorted((inward * INWARD, outward * OUTWARD))
    if abs(middle[0] - wanted[0]) > OFF[0] or first[:, 0].min() < low - 100 or first[:, 0].max() > high + 100:
        least, most = low - first[:, 0].min(), high - first[:, 0].max()
        out[:, 0] = np.clip(wanted[0] - middle[0], least, most) if least <= most else (least + most) / 2
    back = wanted[2] - middle[2]
    if back < -OFF[1]:
        whole = max(back, min(-BEHIND - first[:, 2].min(), 0.0))
        gone = np.maximum.accumulate(hips[:, 2])
        out[:, 1] = whole + (back - whole) * (gone - gone[0]) / max(gone[-1] - gone[0], 1.0)
    elif back > AFAR:
        near = min(back, max(FRONT - first[:, 2].max(), 0.0))
        seen = [shot.holds(face + [out[0, 0], 0, near * k / 4])[:cut].mean() for k in range(5)]
        out[:, 1] = near * max(k for k in range(5) if seen[k] >= seen[0]) / 4
    return out


def footing(feet, cut):
    """(F,) mm a pose goes down: one whose feet stand RAISED or higher all through the first shot (on a ledge his own game
    has there) goes down to the floor and stays on it as he steps down himself."""
    if len(feet) <= cut or feet[:cut].min() < RAISED or np.ptp(feet[:cut]) > RAISED:
        return np.zeros(len(feet))
    return np.minimum(np.clip(_smooth(feet, 2.0), 0, None), feet[:cut].max())


# ------------------------------------------------------------------------------------------------ the camera
def _smooth(x, sigma):
    """x (F, ...) through a Gaussian, its ends held."""
    n = int(np.ceil(3 * sigma))
    k = np.exp(-0.5 * (np.arange(-n, n + 1) / sigma) ** 2)
    k /= k.sum()
    y = np.asarray(x, np.float64)
    y = np.concatenate([np.repeat(y[:1], n, 0), y, np.repeat(y[-1:], n, 0)])
    if y.ndim == 1:
        return np.convolve(y, k, 'valid')
    return np.stack([np.convolve(y[:, c], k, 'valid') for c in range(y.shape[1])], 1)


def led(path, rest):
    """The point a camera is led by when it has `path` (F, 3) to keep in its picture: within `rest` (3 mm) of it, moving
    as little and as evenly as that allows (known in advance: it starts before he does)."""
    inner = np.asarray(rest) * 0.75                     # (what the last smoothing takes back)
    c = np.repeat(((path.min(0) + path.max(0)) / 2)[None], len(path), 0)
    for _ in range(80):
        c = np.clip(_smooth(c, 8.0), path - inner, path + inner)
    return _smooth(c, 5.0)


def spare(eye, R, lens, side):
    """(F, 4) how far (mm) the picture of eyes (F, 3), looks (F, 3, 3) and lenses (F,) stays inside the wall's edges:
    left, right, bottom, top; whether his team is with him (his place SIDE beside the wall's middle) or he is alone (at
    its middle)."""
    w = np.tan(lens / 2)
    d = np.stack([np.stack([x * w, y * w / ASPECT, -np.ones_like(w)], 1) for x in (-1, 1) for y in (-1, 1)], 1)
    d = np.einsum('fij,fcj->fci', R, d)
    k = (WALL[2] - STANDS - eye[:, None, 2]) / np.minimum(d[:, :, 2], -0.2)
    x, y = eye[:, None, 0] + d[:, :, 0] * k, eye[:, None, 1] + d[:, :, 1] * k
    (x0, x1), (y0, y1), _ = WALL
    beside = SIDE[side]
    return np.stack([x.min(1) - x0 + min(beside, 0.0), x1 - max(beside, 0.0) - x.max(1), y.min(1) - y0, y1 - y.max(1)],
                    1) - EDGE


class Shot:
    """A close-up: eye (F, 3), R (F, 3, 3), lens (F,) radians across; how: what was done to the donor's."""

    def __init__(self, eye, R, lens, how):
        self.eye, self.R, self.lens, self.how = eye, R, lens, how

    def seen(self, p):
        """(F, 3): points p (F, 3) in the picture: across and up (-1 .. 1), depth in mm."""
        d = np.einsum('fji,fj->fi', self.R, p - self.eye)
        z = np.maximum(-d[:, 2], 1.0)
        w = np.tan(self.lens / 2)
        return np.stack([d[:, 0] / (z * w), d[:, 1] / (z * w / ASPECT), -d[:, 2]], 1)

    def holds(self, p):
        """(F,) whether points p (F, 3) are in the picture, but for its very edge."""
        q = self.seen(p)
        return (np.abs(q[:, :2]) < 0.9).all(1) & (q[:, 2] > 300)


def within(point, offset, R, lens, side):
    """A shot (the eye `offset` from the `point` it is led by) moved until the wall fills it: (eye, R), smooth over the
    frames; None when TILT, ROUND and LIFT do not do. It goes down and looks up round that point, or up and looks down,
    or round to a side; an eye that has come down to LOWEST looks up from there, his face lower in the picture."""
    F, step = len(point), 0.1
    tilt, around, aim = np.zeros(F), np.zeros(F), np.zeros(F)
    for _ in range(int(max(TILT, ROUND) / step) + 60):
        e, Q = _moved(point, offset, R, tilt, around, aim)
        left, right, bottom, top = spare(e, Q, lens, side).T
        low = e[:, 1] < LOWEST
        more = np.where(low, -step, np.where((bottom < 0) & (top >= 0) & (e[:, 1] > LOWEST + 5), step,
                                             np.where((top < 0) & (bottom >= 0), -step, 0)))
        up = np.where((bottom < 0) & (top >= 0) & ~low & (more == 0), step, 0)
        side_step = np.where((left < 0) & (right >= 0), -step, np.where((right < 0) & (left >= 0), step, 0))
        if not (more.any() or up.any() or side_step.any()):
            break
        tilt, around, aim = tilt + more, around + side_step, aim + up
    if max(np.abs(tilt).max() / TILT, np.abs(around).max() / ROUND, aim.max() / np.degrees(np.arctan(
            LIFT * np.tan(lens.max() / 2) / ASPECT))) > 1:
        return None
    e, Q = _moved(point, offset, R, *_smooth(np.stack([tilt, around, aim], 1), 6.0).T)
    return (e, Q) if spare(e, Q, lens, side).min() > -EDGE * 0.75 else None


def _moved(point, offset, R, tilt, around, aim):
    """Eyes and looks moved round `point` (F, 3) by degrees (F,): tilt: down and looking up, around: to its left and
    looking right; aim: the look alone, up."""
    a, b, c = np.radians(tilt), np.radians(around), np.radians(aim)
    M = _about_y(-b) @ _about_x(a)
    return point + np.einsum('fij,fj->fi', M, offset), M @ R @ _about_x(c)


def _about_x(a):
    o, z = np.ones_like(a), np.zeros_like(a)
    return np.stack([o, z, z, z, np.cos(a), -np.sin(a), z, np.sin(a), np.cos(a)], 1).reshape(-1, 3, 3)


def _about_y(a):
    o, z = np.ones_like(a), np.zeros_like(a)
    return np.stack([np.cos(a), z, np.sin(a), z, o, z, -np.sin(a), z, np.cos(a)], 1).reshape(-1, 3, 3)


def close_up(eye, R, lens, donor, face, side):
    """The Shot of a face's path (F, 3) made of the donor's (eye, R, lens; frames of the close-up alone), whose own face
    stands at `donor` (3,)."""
    offset, w = eye - donor, np.tan(lens / 2)
    best, worst = None, 0.0
    for wide in WIDER:
        far = np.linalg.norm(offset, axis=1).mean() * wide
        half = far * w.mean()
        point = led(face, (REST[0] * half, REST[1] * half / ASPECT, REST[2]))
        jolt = np.abs(np.diff(point, 2, axis=0)).max() if len(point) > 2 else 0.0
        for longer in LONGER:
            lens2 = 2 * np.arctan(w / longer)
            off = offset * wide * longer
            moved = within(point, off, R, lens2, side)
            if moved is None:
                continue
            shot = Shot(*moved, lens2, dict(wide=wide, longer=longer, jolt=float(jolt)))
            out = np.abs(shot.seen(face)[:, :2]).max()
            fault = max(jolt / CALM, 1.0) + max(out - INSIDE, 0.0) * 4
            if best is None or fault < worst * 0.9:
                best, worst = shot, fault
            break
        if best is not None and worst <= 1.0:
            break
    return best


def cut_of(eye):
    """The frame a camera animation's second shot starts at (its eye's largest jump), None for a single shot."""
    jump = np.linalg.norm(np.diff(eye, axis=0), axis=1)
    k = int(jump.argmax())
    return k + 1 if jump[k] > 1000 else None


# ------------------------------------------------------------------------------------------------ the step
class Made:
    """What was done to a pose: name, turn (degrees), shift (x, z), down (mm), cut, body (Body), shot (Shot), first
    (Shot: the donor's camera), frames (of the fighter's own clip)."""


def of_pose(pose, clip, bon, camera, donor, turn=0.0, out=0.0):
    """(clip values, camera values, Made) of a Pose: clip (descriptors, values, type) and camera as clip_of gives them,
    donor: the donor's face in the close-up (3,), turn, out: the definition's for this pose (INTROS); None when the
    camera has no close-up."""
    descriptors, values, kind = clip
    place = np.array([SIDE[pose.side], 0.0, STANDS])                    # (the camera is in the scene, the pose at his place)
    eye, R, lens = camera[1][:, 0] - place, animation.local_rotation(camera[1][:, 1], camera[2]), camera[1][:, 2, 0]
    cut = cut_of(eye)
    if cut is None:
        return None
    made = Made()
    made.name, made.cut, made.frames, made.first = pose.name, cut, len(values), Shot(eye, R, lens, {})
    values = held(values, len(eye) + HELD) if len(values) < len(eye) + HELD else values.copy()
    F = len(eye)
    body = Body(bon, values, kind)
    turns = held(turns_of(body.look[:F], body.up[:F], body.points[:F, HIPS], cut), len(values)) + turn
    made.turn = float(turns[np.abs(turns).argmax()])
    if made.turn:
        values = turned(values, kind, turns)
        body = Body(bon, values, kind)
    down, scale = footing(body.feet, cut), float(bon['scale'])
    made.down = float(down.max())
    ways = ways_of(body.face[:F] - down[:F, None] * [0, 1, 0], body.points[:F, HIPS], donor, made.first, cut, pose.side)
    ways[:, 0] += np.sign(SIDE[pose.side]) * out
    made.shift = tuple(float(x) for x in ways[-1])
    ways = held(ways, len(values))
    values[:, 0, 0] += ways[:, 0] / scale
    values[:, 0, 2] += ways[:, 1] / scale
    values[:, 1, 1] -= down / scale
    made.body = body = Body(bon, values, kind)
    shot = close_up(eye[cut:], R[cut:], lens[cut:], donor, body.face[cut:F], pose.side)
    if shot is None:
        return None
    made.shot = shot
    film = camera[1].copy()
    film[cut:, 0] = shot.eye + place
    film[cut:, 1] = [animation.euler_from_matrix(x) for x in shot.R]
    film[cut:, 2, 0] = shot.lens
    return values, film, made


def donors_face(donor_moveset, donor_pack, donor_bon, camera):
    """Where the donor's face is in the close-up of its camera animation `camera` (3,), by the pose that starts it."""
    for pose in poses(donor_moveset):
        if pose.camera == camera:
            _, values, kind = clip_of(donor_pack, BODIES, donor_moveset.tables['moves'][pose.move]['anim'] & NUMBER)
            cut = cut_of(clip_of(donor_pack, CAMERAS, camera)[1][:, 0])
            if cut is not None and len(values) > cut:
                return Body(donor_bon, values, kind).face[cut:].mean(0)
    return None


def filmed(moveset, pack, bon, donor, log=None, intros=None):
    """The step: (moveset bytes, motion pack bytes, [Made]). bon: the fighter's skeleton (bytes), donor: (moveset, motion
    pack, skeleton) bytes of the donor's own, intros: the definition's INTROS. Everything but the poses' animation, their
    camera's row and the pack's added animations stays byte for byte."""
    m, own = motbin.read(moveset), motbin.read(donor[0])
    skeleton, donor_bon = bone.read(bon), bone.read(donor[2])
    count = [len(motion.mota_offsets(donor[1], motion.pack_items(donor[1])[BODIES][0])[1]),
             *(len(motion.mota_offsets(pack, motion.pack_items(pack)[k][0])[1]) for k in (BODIES, CAMERAS))]
    out, clips, cameras, done, faces = bytearray(moveset), [], [], [], {}
    moves, rows = (motbin.BASE + m.table_info[t][0] for t in ('moves', 'extra_move_properties'))
    move_size, row_size = TTT2['moves'][0], TTT2['extra_move_properties'][0]
    known = {}
    for pose in poses(m):
        number = m.tables['moves'][pose.move]['anim'] & NUMBER
        if number < count[0]:                           # (the donor's own animation: its camera is made for it)
            continue
        key = number, pose.camera, pose.side
        if key not in known:
            if pose.camera not in faces:
                faces[pose.camera] = donors_face(own, donor[1], donor_bon, pose.camera)
            clip, camera = clip_of(pack, BODIES, number), clip_of(pack, CAMERAS, pose.camera)
            got = None if faces[pose.camera] is None else of_pose(
                pose, clip, skeleton, camera, faces[pose.camera], **(intros or {}).get(pose.name[3:].lower(), {}))
            if got is None:
                if log:
                    log('WARNING: the camera of %s stays the donor\'s (no shot of the fighter found)' % pose.name)
                known[key] = None
                continue
            values, shots, made = got
            known[key] = OF_PACK | (count[1] + len(clips)), OF_PACK | (count[2] + len(cameras))
            clips.append(retarget.encode(values, clip[2]) if len(clip[0]) == 23 else
                         (animation.encode_compressed if clip[2] == animation.COMPRESSED else animation.encode_raw)(
                             clip[0], values))
            cameras.append(animation.encode_raw(camera[0], shots))
            done.append(made)
        if known[key] is None:
            continue
        struct.pack_into('>I', out, moves + move_size * pose.move + ANIM_AT, known[key][0])
        struct.pack_into('>I', out, rows + row_size * pose.row + 8, known[key][1])
    if clips:
        items = [pack[o:o + s] for o, s in motion.pack_items(pack)]
        items[BODIES] = motion.extend_mota(items[BODIES], clips)
        items[CAMERAS] = motion.extend_mota(items[CAMERAS], cameras)
        pack = motion.build_pack(items)
    if log and done:
        log('the camera of his intros: %d close-ups led by his face (%d poses turned to it, %d brought back to his place)' % (
            len(done), sum(1 for x in done if x.turn), sum(1 for x in done if any(x.shift))))
    return bytes(out), pack, done
