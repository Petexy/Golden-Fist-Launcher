"""A Tekken 8 fighter's own faces for the lines it says -> tracks (convert/talk.py) on its TTT2 face joints.

Tekken 8 has a face animated for every line. An intro's and a win pose's are face clips of the fighter's animation bank
(anmbin.FACE: PANM clips of the face's joints); the line of the select animation has its face in that animation's own
clip (convert/select8.py CLIPS). In both the mouth says the words, which no mouth made from the sound does.

* WHICH CLIP (pose_clips). A pose's move has a row LINE_FACE where it says its line, which does not name the clip. Key
  list 2 holds the fighter's face clips, those of the rows FACE (value: the clip's number there; other scenes) and
  LINE_FACE in the order of the moves: a run of LINE_FACE rows counts back from the clip of the next FACE row, and after
  the last FACE row goes on to the next clip as long as its pose's body. Every pose's clip is as long as its body's (all
  37 of the six fighters this was read on): one that is not is none of its.
* WHEN (fit). The voice starts with the pose or later: a scene (POSE_SCENE) shorter than its pose's clips shows the end
  of them, and nothing says how much is cut off. The mouth tells: the line starts where its loudness goes best with the
  mouth's opening (r 0.73 in the middle), and that is within what the scene leaves, SLACK frames more or less, for every
  clip that fits its line at all. One below FITS does not: its line's mouth is made from the sound then (another line's
  face reaches that by chance one time in three where the scene leaves room, one in ten where it does not).
* SILENCE. A face does more than say its line: it breathes in, smiles with its teeth, holds its mouth open after a
  shout. In TTT2, where the pose is another's, that is a mouth that moves for no reason: away from the voice it is shut
  (heard()).
* THE JOINTS (Rig). Tekken 8's face has 180 joints on the head, TTT2's 31. Each of these stands for the Tekken 8 joints
  whose skin it carries in the pack's model (names.target), and moves as the rigid motion nearest to what they do to that
  skin (nearest), away from the bind pose of the fighter's own face, mouth shut, which is the pack's too. So its own
  place does not matter: the lips' joints of a pack stand where the donor's lips are. The lips come out within half a
  millimetre of Tekken 8's (moves of up to 10; the plain mean of the joints' moves is 1 off).
* THE EYES. In a line they and their lids stay the donor's: they look where the donor's pose has them look, whose body
  turns the head. In the select animation, where the body is Tekken 8's own, they are its own, too. An upper lid turns
  by its share of a closing turn there (convert/lids.py), told by the clip's blink: Tekken 8 turns the lid's joint
  (Reina's 48 degrees) or moves the five along its edge (Clive's, Azucena's), and either way the skin on them goes round
  the eye (closing).

Written for this project from the files themselves (no third-party code).
"""
import struct

import numpy as np

from ..convert import lids, select8, skeleton, talk
from ..ttt2 import animation, bone
from . import anmbin, motbin, names, panm, ue5anim, uprops, zen
from .city32 import city32

LINE_FACE, FACE = 0x877b, 0x877a            # a pose's row: the face of the line it says; face clip n
# what a pose's move is called ('<code>_s00', of the line Play_<code>_sta_00) and the sequence of its scene, whose
# picture is the end of the pose's clips (the * a folder: the DLC fighters' are in polaris01/ and on)
POSES = {'sta': 's', 'win': 'w'}
POSE_SCENE = 'Polaris/Content/cinematics/demo/*/%s_master.uasset'
HEAD, NULL = 'Head', 'Head_scale_null'      # the head's joint, and the one the face's hang on (it scales a face)
CM = 10.0                                   # mm
# the head's frame: Tekken 8's x up, y ahead, z left; TTT2's x left, y up, z ahead
AXES = np.array([[0.0, 0, 1], [1, 0, 0], [0, 1, 0]])
# TTT2 joints that go with one Tekken 8 joint, whatever else hangs on them: the chin's skin (it has joints of its own
# there, on the head) must not pull the lower teeth off the jaw
ALONE = {'Jaw_Joint': 'C_LowJaw', 'Bero1_Joint': 'C_Tongue1'}
STILL = 4.0                                 # mm2: skin this near its middle does not tell how it turns
EYES = ('L_Eye_Joint', 'R_Eye_Joint') + tuple('%s_%s_Joint' % (s, n) for s in 'LR' for n in ('UwaMabuta', 'SitaMabuta'))
# How far a mouth is open: its jaw's turn (degrees) and the way between its lips (mm), each by about what a line opens
OPEN_JAW, OPEN_LIPS = 6.0, 15.0
VOICE_BAND = (500.0, 1600.0)                # Hz: the loudness that goes with an open mouth (vowels, no hiss, no hum)
RELEASE = 6.0                               # frames: it falls by no more than 1/e in so many, as a mouth shuts
QUIET = 25.0                                # dB
BEFORE, AFTER, EASE = 14, 22, 10            # frames: a mouth moves from so many before its voice to so many after it, the
                                            # first and last EASE of them less and less
FITS = 0.45                                 # a face goes with its line when the two correlate by this
SLACK = (4, 12)                             # frames a line starts before / after what its scene leaves
PAST = 24                                   # frames a line's track goes on past the sound, for the mouth to shut
BLINK = 10.0                                # degrees: a lid that never turns further does not blink in this clip
WIDE = -0.4                                 # closing turns: a lid opens no further than this


def _affine(t, q, s):
    """(n, 4, 4) of joints' translations (cm), rotations (x, y, z, w) and scales, each (n, 3 or 4)."""
    q = np.asarray(q, np.float64)
    out = np.zeros((len(q), 4, 4))
    out[:, :3, :3] = animation.quaternion_to_matrix(q / np.maximum(np.linalg.norm(q, axis=-1, keepdims=True), 1e-12)) \
        * np.asarray(s, np.float64)[:, None, :]
    out[:, :3, 3], out[:, 3, 3] = t, 1
    return out


def nearest(parts):
    """The rigid motions (R (frames, 3, 3), t (frames, 3)) nearest to what joints do to the skin on them: parts
    [(affine motions (frames, 3, 4), the skin's (weight, sum of its points (3,), sum of their products (3, 3)))]."""
    whole = sum(w for _, (w, _, _) in parts)
    middle = sum(s for _, (_, s, _) in parts) / whole
    to = sum(np.einsum('fij,j->fi', m[:, :, :3], s) + m[:, :, 3] * w for m, (w, s, _) in parts) / whole
    cross = sum(np.einsum('fij,jk->fik', m[:, :, :3], S) + np.einsum('fi,k->fik', m[:, :, 3], s)
                for m, (_, s, S) in parts) - whole * np.einsum('fi,k->fik', to, middle)
    u, _, v = np.linalg.svd(cross + STILL * whole * np.eye(3))
    flip = np.ones((len(u), 3))
    flip[:, 2] = np.sign(np.linalg.det(u) * np.linalg.det(v))
    turn = np.einsum('fij,fj,fjk->fik', u, flip, v)
    return turn, to - np.einsum('fij,j->fi', turn, middle)


class Rig:
    """The face of a fighter's own mesh (mesh.SkeletalMesh): its joints under the head and the skin on them, in the
    axes and millimetres of TTT2's head joint."""

    def __init__(self, mesh):
        joints, parents = list(mesh.skeleton['names']), list(mesh.skeleton['parents'])
        pose = np.asarray(mesh.skeleton['pose'], np.float64)            # (n, 10): turn, place, scale in Unreal's axes
        bind = _affine(pose[:, 4:7] * (1, -1, 1), pose[:, :4] * (1, -1, 1, -1), pose[:, 7:10])
        head, null = joints.index(HEAD), joints.index(NULL)
        world = np.zeros_like(bind)
        for i, p in enumerate(parents):                                 # (parents first)
            world[i] = world[p] @ bind[i] if p >= 0 else bind[i]
        axes = np.eye(4)
        axes[:3, :3] = CM * AXES
        self.null = axes @ np.linalg.inv(world[head]) @ world[null]     # the face's own frame -> the head's
        self.parent, self.bind = {}, {}
        for i, p in enumerate(parents):
            if p == null or joints[p] in self.parent:
                self.parent[joints[i]] = joints[p]
                self.bind[joints[i]] = bind[i]
        self.rest = {n: m[0] for n, m in self._posed({}, 1).items()}
        geometry = mesh.geometry(0)
        at = geometry['positions'].astype(np.float64) * (1, -1, 1)
        at = at @ (axes @ np.linalg.inv(world[head]))[:3, :3].T + (axes @ np.linalg.inv(world[head]))[:3, 3]
        self.skin = {}
        for name in self.parent:
            on = (geometry['weights'] * (geometry['joints'] == joints.index(name))).sum(1).astype(np.float64)
            used = on > 0
            if used.any():
                w, x = on[used], at[used]
                self.skin[name] = (w.sum(), w @ x, np.einsum('n,ni,nj->ij', w, x, x))

    def _posed(self, joints, frames):
        """{joint: (frames, 4, 4)} in the head's frame, by a clip's joints {name: panm.Joint}; one it does not move is
        in its bind pose."""
        out = {NULL: np.repeat(self.null[None], frames, 0)}
        for name, parent in self.parent.items():
            j = joints.get(name)
            local = self.bind[name][None] if j is None else _affine(j.translation, j.rotation, j.scale)
            out[name] = out[parent] @ local
        return out

    def motions(self, joints, frames):
        """{joint: (frames, 3, 4)}: where each joint takes the skin on it (from the bind pose)."""
        return {n: (m @ np.linalg.inv(self.rest[n]))[:, :3] for n, m in self._posed(joints, frames).items()
                if n != NULL}

    def moved(self, joints, frames):
        """{TTT2 face joint: (R (frames, 3, 3), t (frames, 3))}: the rigid motion each makes for the Tekken 8 joints it
        stands for (all of them on the head, from the bind pose)."""
        motions, groups, out = self.motions(joints, frames), {}, {}
        for name in self.skin:
            groups.setdefault(names.target(name), []).append(name)
        for name in skeleton.FACE:
            if name in ALONE and ALONE[name] in motions:
                m = motions[ALONE[name]]
                turn = m[:, :, :3] / np.maximum(np.linalg.norm(m[:, :, :3], axis=1, keepdims=True), 1e-9)
                out[name] = turn, m[:, :, 3]
            elif name in groups:
                out[name] = nearest([(motions[n], self.skin[n]) for n in groups[name]])
        return out

    def closing(self, joints, frames):
        """{TTT2 upper lid joint: (frames,) how far (degrees) the skin on it has gone round the eye, downwards}."""
        motions, out = self.motions(joints, frames), {}
        for side in lids.SIDES:
            lid, eye = '%s_UwaMabuta_Joint' % side, self.rest['%s_Eye' % side][1:3, 3]
            on = [n for n in self.skin if names.target(n) == lid]
            whole = sum(self.skin[n][0] for n in on)
            rest = sum(self.skin[n][1] for n in on)[1:3] / whole - eye
            now = sum(np.einsum('fij,j->fi', motions[n][:, 1:3, :3], self.skin[n][1])
                      + motions[n][:, 1:3, 3] * self.skin[n][0] for n in on) / whole - eye
            out[lid] = np.degrees(np.arctan2(rest[0], rest[1]) - np.arctan2(now[:, 0], now[:, 1]))
        return out

    def opening(self, moved):
        """(frames,) how far the mouth is open in moved()'s motions: 0 shut, about 1 wide open in a line."""
        def height(joint, at):
            turn, t = moved[joint]
            return turn[:, 1] @ self.rest[at][:3, 3] + t[:, 1] - self.rest[at][1, 3]
        turn = moved['Jaw_Joint'][0]
        return np.degrees(np.arctan2(turn[:, 2, 1], turn[:, 2, 2])) / OPEN_JAW + \
            (height('M_LipU_Joint', 'C_UpLip') - height('M_LipD_Joint', 'C_LowLip')) / OPEN_LIPS


# ------------------------------------------------------------------------------------------------ the lines
def _evened(x, sigma):
    r = int(3 * sigma + 1)
    k = np.exp(-0.5 * (np.arange(-r, r + 1) / sigma) ** 2)
    return np.convolve(np.pad(x, r, mode='edge'), k / k.sum(), 'valid')


def _amplitude(audio, rate, low, high):
    """(frames,) the amplitude (of 1) of int16 [channels, samples] between two frequencies (Hz), 60 values a second."""
    x = np.asarray(audio, np.float64).mean(0) / 32768
    f = np.fft.rfft(x)
    hz = np.fft.rfftfreq(len(x), 1 / rate)
    f[(hz < low) | (hz > high)] = 0
    total = np.concatenate([[0], np.cumsum(np.fft.irfft(f, len(x)) ** 2)])
    n = int(np.ceil(len(x) * talk.FPS / rate))
    at = np.minimum(np.round(np.arange(n + 1) * rate / talk.FPS).astype(int), len(x))
    return np.sqrt(np.maximum(np.diff(total[at]), 0) / np.maximum(np.diff(at), 1))


def loudness(audio, rate):
    """(frames,) how loud the voice is in int16 [channels, samples]: the square root of the amplitude in VOICE_BAND,
    falling as a mouth shuts (RELEASE)."""
    out = _amplitude(audio, rate, *VOICE_BAND) ** 0.5
    for k in range(1, len(out)):
        out[k] = max(out[k], out[k - 1] * np.exp(-1 / RELEASE))
    return _evened(out, 2.0)


def heard(audio, rate, frames):
    """(frames,) the share a mouth moves by while int16 [channels, samples] plays: 1 near its voice, 0 away from it. The
    voice is what is within QUIET dB of its loudest tenth; these clips hold nothing else."""
    level = _amplitude(audio, rate, 80.0, 8000.0)
    loud = np.sort(level)[-max(1, len(level) // 10):].mean()
    voice = np.flatnonzero(level > max(loud * 10 ** (-QUIET / 20), 1e-3))
    if not len(voice):
        return np.zeros(frames)
    at = np.arange(frames)
    k = np.searchsorted(voice, at)
    ahead = np.where(k < len(voice), voice[np.minimum(k, len(voice) - 1)] - at, frames)
    since = np.where(k > 0, at - voice[np.maximum(k - 1, 0)], frames)
    x = np.clip(np.maximum((BEFORE - ahead) / EASE, (AFTER - since) / EASE), 0, 1)
    return x * x * (3 - 2 * x)


def held(moved, share):
    """Rigid motions {joint: (R, t)} with the mouth's (talk.MOUTH) made only by `share` ((frames,), 0 to 1)."""
    out = dict(moved)
    for name in talk.MOUTH:
        if name in moved:
            turn, t = moved[name]
            angle = np.arccos(np.clip((np.trace(turn, axis1=1, axis2=2) - 1) / 2, -1, 1))
            axis = np.stack([turn[:, 2, 1] - turn[:, 1, 2], turn[:, 0, 2] - turn[:, 2, 0],
                             turn[:, 1, 0] - turn[:, 0, 1]], 1)
            axis /= np.maximum(np.linalg.norm(axis, axis=1, keepdims=True), 1e-12)
            out[name] = talk.turns((share * angle)[:, None] * axis), share[:, None] * t
    return out


def fit(opening, loud, first, last):
    """(r, frame): the frame of a face clip, from `first` to `last`, at which its line starts: where the mouth's opening
    correlates best with the voice's loudness (silence before and after it), and by how much."""
    opening, n = _evened(opening, 1.0), len(opening)
    best = (-1.0, first)
    for at in range(first, last + 1):
        said = np.zeros(n)
        a, b = max(0, at), min(n, at + len(loud))
        if b <= a:
            continue
        said[a:b] = loud[a - at:b - at]
        if said.std() > 0 and opening.std() > 0:
            best = max(best, (float(np.corrcoef(opening, said)[0, 1]), at))
    return best


def _rows(moveset, move, ids):
    return [r for _, r in moveset.iter_list('extra_move_properties', move['extraprops'],
                                            lambda r: r['id'] == 0 and r['frame'] == 0) if r['id'] in ids]


def pose_clips(moveset, banks):
    """{key of a pose's move (name_key): its face clip's key} of a fighter's own Tekken 8 moveset (motbin.read) and its
    banks (anmbin.Banks): the module notes' WHICH CLIP."""
    clips = banks.own.key_lists[anmbin.FACE]
    rows = [(move, r) for move in moveset.tables['moves'] for r in _rows(moveset, move, (FACE, LINE_FACE))]

    def frames(category, key):
        return panm.Animation(banks.blob(category, key)).frames if banks.where(category, key) else None

    out, number = {}, None
    for i, (move, row) in enumerate(rows):
        if row['id'] == FACE:
            number = row['value']
            continue
        body = frames(anmbin.BODY, banks.anim_key(move['anim'] & 0x3fff))
        ahead = next((k for k in range(i + 1, len(rows)) if rows[k][1]['id'] == FACE), None)
        if ahead is not None:
            mine = rows[ahead][1]['value'] - (ahead - i)
        else:
            mine = next((n for n in range(0 if number is None else number + 1, len(clips))
                         if frames(anmbin.FACE, clips[n]) == body), None)
            number = number if mine is None else mine
        if mine is not None and 0 <= mine < len(clips) and body and frames(anmbin.FACE, clips[mine]) == body:
            out[move['name_key']] = clips[mine]
    return out


def saved_poses(code, files):
    """The Faces' `poses` of Tekken 8 fighter `code` from its saved files (autodump.saved_files), None without them."""
    if not files or 'anmbin' not in files:
        return None
    with open(files['motbin'], 'rb') as moveset, open(files['fields'], 'rb') as fields:
        k = motbin.read(moveset.read(), fields.read(), code)
    return k, anmbin.Banks(anmbin.Bank(files['anmbin']), anmbin.Bank(files['common']), k.character_id)


def scene_frames(store, line):
    """How many frames the scene of a line's pose ('zbr_sta_00') is long in Tekken 8, or None when it cannot be read."""
    try:
        pkg = store.package(next(iter(store.find(POSE_SCENE % line)), POSE_SCENE % line))
        scene = uprops.read(pkg, next(e for e in pkg.exports if e.class_name == 'MovieScene'))[0]
        first, last = (scene['PlaybackRange'][b]['Value']['Value'] for b in ('LowerBound', 'UpperBound'))
        rate = scene['TickResolution']
        return (last - first) * rate.get('Denominator', 1) * talk.FPS / rate['Numerator']
    except (KeyError, TypeError, ValueError, StopIteration, NotImplementedError, OSError, struct.error,
            zen.ParseError):
        return None


class Faces:
    """The Tekken 8 faces of a fighter's lines on its pack's skeleton, for talk.talking().

    store: store.Store; code: its Tekken 8 code; mesh: the mesh.SkeletalMesh with its face; skel: its pack's skeleton
    (bone.read); clips: its voice (tekken8/voice.Clips); poses: (moveset (motbin.read), banks (anmbin.Banks)) of the
    fighter whose poses say its lines (saved_poses), None: not saved, its lines' mouths are made; closes: how far
    (degrees) its upper lids turn to close its eyes in the pack (lids.measure's 'own'), None: not measured."""

    def __init__(self, store, code, mesh, skel, clips, poses=None, closes=None):
        self.store, self.code, self.clips, self.closes = store, code, clips, closes
        self.rig = Rig(mesh)
        self.banks = poses[1] if poses else None
        self.of_pose = pose_clips(*poses) if poses else {}
        self.left_out = {}                              # {line: why its own face is not taken}
        joints = [n[4:] if n.startswith('cha:') else n for n in skel['names']]
        world = bone.world_matrices(skel)
        head = np.linalg.inv(world[joints.index('ATAMA_Joint')])
        # {joint: (the one it hangs from, its place in the head joint's frame)}
        self.places = {name: (joints[skel['parent'][joints.index(name)]], head @ world[joints.index(name)])
                       for name in skeleton.FACE if name in joints}

    def _track(self, moved, frames, left=()):
        """The Track of the pack's joints doing `moved` (Rig.moved's motions), without the joints `left`."""
        posed = {}
        for name, (up, rest) in self.places.items():
            m = np.repeat(np.eye(4)[None], frames, 0)
            if name in moved:
                m[:, :3, :3], m[:, :3, 3] = moved[name]
            posed[name] = m @ rest
        joints = {}
        for name, (up, _) in self.places.items():
            if name in left or name not in moved:
                continue
            local = np.linalg.inv(posed[up]) @ posed[name] if up in posed else posed[name]
            joints[name] = local[:, :3, 3], local[:, :3, :3]
        return talk.Track(frames, joints)

    def line_track(self, name, audio, rate):
        """The Track of an intro's or a win pose's line (its clip's name, 'Play_zbr_sta_00', and sound as the bank has
        it: Clips' trimmed one), or None when it has no face of its own that goes with it."""
        line = name.split('_', 1)[-1].lower()                   # ('zbr_sta_00')
        try:
            code, kind, number = line.split('_')
            key = self.of_pose.get(city32(('%s_%s%s' % (code, POSES[kind], number)).encode()))
        except (ValueError, KeyError):
            return None
        if key is None:
            return None
        clip = panm.Animation(self.banks.blob(anmbin.FACE, key))
        moved = self.rig.moved(clip.joints(), clip.frames)
        cut = int(round(self.clips.cut.get(name, 0.0) * talk.FPS))
        scene = scene_frames(self.store, line)
        room = max(0, int(round(clip.frames - scene))) if scene else clip.frames
        r, start = fit(self.rig.opening(moved), loudness(audio, rate), cut - SLACK[0], cut + room + SLACK[1])
        if r < FITS:
            self.left_out[line] = 'its face goes with its sound by %.2f' % r
            return None
        frames = min(int(np.ceil(audio.shape[1] * talk.FPS / rate)) + PAST, clip.frames - start, talk.LONGEST)
        at = np.clip(start + np.arange(frames), 0, clip.frames - 1)
        moved = {n: (turn[at], t[at]) for n, (turn, t) in moved.items()}
        return self._track(held(moved, heard(audio, rate, frames)), frames, EYES)

    def select_tracks(self):
        """{'l' | 'r': the Track of the select animation's face from the frame its line starts on to its end} of the
        fighter's two sides (select8.SIDES); {} when it has none, or says no line there."""
        if self.clips.select is None:
            return {}
        paths = [self.store.find(select8.CLIPS % (self.code, ending)) for _, ending in select8.SIDES]
        if not all(paths):
            return {}
        out, bones = {}, ue5anim.read_skeleton(self.store, select8.SKELETON)
        (name, rate, audio), first = self.clips.select
        for side, path in zip('lr', paths):
            clip = select8.Clip(ue5anim.read_clip(self.store, path[0]), bones)
            joints = clip.joints()
            moved = self.rig.moved(joints, clip.frames)
            start = first - 1                           # (the first frame is 1)
            r, _ = fit(self.rig.opening(moved), loudness(audio, rate), start, start)
            if r < FITS or start >= clip.frames:
                self.left_out[name] = 'the select animation\'s face goes with its sound by %.2f' % r
                return {}
            for lid, angle in self.rig.closing(joints, clip.frames).items():
                shut = float(angle.max())
                own = self.closes or shut               # (no measure of the pack's: as far as Tekken 8's go)
                share = np.maximum(angle / (shut if shut > BLINK else own), WIDE)
                turn = animation.local_rotation(lids.follow(share, dict(donor=1.0, own=own)))
                place = self.places[lid][1][:3, 3]
                moved[lid] = turn, place - turn @ place
            frames = min(clip.frames - start, talk.LONGEST)
            moved = {n: (turn[start:start + frames], t[start:start + frames]) for n, (turn, t) in moved.items()}
            out[side] = self._track(held(moved, heard(audio, rate, frames)), frames)
        return out
