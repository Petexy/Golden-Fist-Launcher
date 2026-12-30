"""The added fighter's face animations: moved with its face joints, its eyelids turned as far as its own eyes need.

TTT2's face animations (a moveset's embedded MOTA 4 and its motion pack's item 2: 70 channels, the 31 face joints'
(translation, rotation) pairs in skeleton.FACE's order, then 2 x 3 + 6 x 11 that are no joint's) set the face joints'
ABSOLUTE local translations and rotations, made for the donor's face. An added fighter's are its donor's, changed:
* Pivots. Its face joints sit at its own face's (skeleton.build), where its mesh is weighted around: a blink, a glance
  and the jaw turn about its own eyelids, eyes and jaw (the donor's eye centres are 12 mm from Lidia's, 42 mm from
  Noctis's). So every face animation moves each joint's translation by its offset (the joint's local translation less
  the donor's): the joints move by the donor's deltas from their own places.
* Eyelids. How far a lid turns to close the eye depends on the face, and on how its skin hangs on the lid joints:
  Jun's animations turn her upper lids 50 degrees to close them (63 squeezed), Lidia's eyes close at 25, Noctis's at
  29, Reina's at 40. Turned the donor's way a lid overshot the eye and hung down the cheek, its painted underside
  showing, or sank into the eyeball. So convert/lids.py hangs each fighter's upper lids so that one turn closes the
  whole eye and measures it (lids.measure), and its lids turn by the share of a closing turn the donor's have: half
  closed where the donor's are, closed where they are, a squeezed one lids.SQUEEZE of it at most. The turn is about the
  eye's own horizontal, the joint staying in place (TTT2's lids slide 3 mm down and 2 forward: theirs hang on the
  joint by half and would sink into the eye). The lower lids keep the donor's motion, by the share their skin hangs
  more on the joint (TTT2's by 0.71 at most, Tekken 8's by 1).
* The jaw. The lower lip's joints and the mouth's corners hang on the head and are moved along with the jaw, by what
  its turn about the donor's jaw joint makes at the donor's lips. A face whose jaw joint sits elsewhere to its lips
  (Chloe's 20 mm over them where Jun's is 37, and 12 farther back) got its lower lip 5 mm too high and too far back
  under a wide open mouth, and its lower teeth and gums, which turn with the jaw, stood out through its chin (Chloe,
  Claudio). They take their part (JAW_SHARES) of the turn about its own jaw joint instead.
  Tekken 8's lower lips also go forward in the widest screams (LIP_FORWARD).

A compressed (0x64) animation's translations are its frame-0 values plus deltas: moving them changes the frame-0
values (3 floats in place); a raw (0xC8) one has every frame's. Lids and lips re-encode the animation with its own
quantisation (animation.compression_params: the other channels decode as before, bit for bit) and rebuild its MOTA.
(The game's face animations are all compressed: a raw one keeps its lids' and lips'.)

Written for this project from the games' data (no third-party code).
"""
import struct

import numpy as np

from . import lids, skeleton
from ..ttt2 import animation, bone, motbin, motion, nud

CHANNELS = 70                   # a face animation's channels
MOTBIN_SLOT = 4                 # the moveset's embedded face MOTA
PACK_ITEM = 2                   # the motion pack's face MOTA
MIN_OFFSET = 1e-3               # mm: a joint closer to the donor's place keeps its channels
LIDS = ('L_UwaMabuta_Joint', 'R_UwaMabuta_Joint', 'L_SitaMabuta_Joint', 'R_SitaMabuta_Joint')
# mm a Tekken 8 lower lip goes forward as the jaw opens from the first to the second of WIDE_JAW (degrees): its lower
# teeth stand close behind it, and in the widest scream (Jun's 20 degrees) came out through it (Reina, Miary Zo)
LIP_FORWARD = {'tekken8': 4.0}
WIDE_JAW = (15.0, 20.0)
# the lip joints that go with the jaw (they hang on the head, not on it), by how much of its turn at their place they
# take in the donors' face animations (least squares over the frames whose jaw turns more than 4 degrees: Jun's 0.92,
# 0.91, 0.87 and 0.72, 0.52, Lars's 0.90, 0.97, 0.92 and 0.66, 0.55; every other face joint within 0.3 of none)
JAW_SHARES = {'M_LipD_Joint': 0.9, 'L_LipD_Joint': 0.9, 'R_LipD_Joint': 0.9, 'L_LipE_Joint': 0.6, 'R_LipE_Joint': 0.6}


def _names(s):
    return [n[4:] if n.startswith('cha:') else n for n in s['names']]


def offsets(skel, donor):
    """{channel: local offset (3,)} of the face joints of `skel` (the added fighter's skeleton, bone.read) away from the
    donor's (its translation channels' numbers: 2 k for skeleton.FACE[k])."""
    mine, theirs = _names(skel), _names(donor)
    out = {}
    for k, name in enumerate(skeleton.FACE):
        if name not in mine or name not in theirs:
            continue
        d = np.asarray(skel['t'][mine.index(name)], np.float64) - np.asarray(donor['t'][theirs.index(name)], np.float64)
        if float(np.abs(d).max()) > MIN_OFFSET:
            out[2 * k] = d
    return out


def _is_face(h):
    d = h['descriptors']
    return h['nch'] == CHANNELS and all(d[2 * k] == animation.TRANSLATION for k in range(len(skeleton.FACE)))


def _lid_channels():
    return {name: 2 * skeleton.FACE.index(name) + 1 for name in LIDS}


def _move(buf, h, moves, endian):
    """The face animation buf (a bytearray, changed in place; h: its header) with its translation channels {channel:
    offset} moved."""
    if h['type'] == animation.RAW:
        for f in range(h['frames']):
            for c, d in moves.items():
                at = h['data'] + 12 * (h['nch'] * f + c)
                v = np.array(struct.unpack_from(endian + '3f', buf, at), np.float64) + d
                struct.pack_into(endian + '3f', buf, at, *v)
        return
    at = 4 + 2 * h['nch'] + 6 + 4 * len(h['scales'])         # the frame-0 values
    for c, dsc in enumerate(h['descriptors']):
        if c in moves:
            v = np.array(struct.unpack_from(endian + '3f', buf, at), np.float64) + moves[c]
            struct.pack_into(endian + '3f', buf, at, *v)
        at += 6 if animation.is_rotation(dsc) else 12


def _own(buf, h, skel, donor, eyes, endian, lip=0.0):
    """The compressed face animation buf, moved for the fighter's face joints (_move), re-encoded with what its own
    face makes of the donor's jaw and lids (the module notes). eyes: (lid_poses, lids.measure's), None: the lids as
    they are; lip: LIP_FORWARD's."""
    params = animation.compression_params(buf, endian)
    v = animation.decode(buf, endian)['values'].astype(np.float64)
    first, scales = [list(x) for x in params['first']], list(params['scales'])
    channel = {name: 2 * k for k, name in enumerate(skeleton.FACE)}
    bind = [dict(zip(_names(s), np.asarray(s['t'], np.float64))) for s in (skel, donor)]
    changed = []
    c = channel['Jaw_Joint'] + 1
    jaw = animation.local_rotation(v[:, c]) - np.eye(3)
    wide = np.clip((np.degrees(np.abs(v[:, c, 2])) - WIDE_JAW[0]) / (WIDE_JAW[1] - WIDE_JAW[0]), 0, 1)
    for name, share in JAW_SHARES.items():
        mine, theirs = (at[name] - at['Jaw_Joint'] for at in bind)
        v[:, channel[name]] += share * (jaw @ (mine - theirs))
        v[:, channel[name], 2] += lip * wide
        changed.append(channel[name])
    for name in LIDS if eyes else ():
        poses, share = eyes
        c, eye = channel[name], '%s_Eye_Joint' % name[0]
        moved = v[:, channel[eye]] - bind[0][eye]                    # (some of Lars's move the whole face)
        if 'Uwa' in name:
            # (the game turns a joint by -z about rotation_axis: animation.local_rotation)
            turns = -np.degrees(v[:, c + 1, 2]) * (animation.rotation_axis(v[:, c + 1]) @ poses[name][0])
            v[:, c + 1] = lids.follow(turns, share)
            v[:, c] = bind[0][name] + moved
        else:
            v[:, c + 1, 2] *= share['lower']
            v[:, c] = bind[0][name] + moved + share['lower'] * (v[:, c] - bind[0][name] - moved)
        changed.append(c)
        first[c + 1] = [int(animation._wrap16(np.round(x / float(animation.ROTATION_UNIT)))) for x in v[0, c + 1]]
    at = [c for c, d in enumerate(h['descriptors']) if not animation.is_rotation(d)]
    for c in changed:
        # (its frame-0 values; its scale when its range grew past what the states hold)
        first[c] = [float(np.float32(x)) for x in v[0, c]]
        most = float(np.abs(v[:, c] - first[c]).max()) / animation.TRANSLATION_STEPS
        scales[at.index(c)] = float(np.float32(max(scales[at.index(c)] * 2 ** params['translation_shift'], most)
                                               / 2 ** params['translation_shift']))
    return animation.encode_compressed(h['descriptors'], v, endian, params=dict(params, first=first, scales=scales))


def _animations(buf, start, end):
    """(byte order, [each entry's animation number], [the animations' bytes]) of the MOTA at buf[start:end]: entries
    may share an animation (Jun's moveset's last 13 one)."""
    endian, offs = motion.mota_offsets(buf, start)
    at = sorted(set(offs))
    bounds = [start + o for o in at] + [end]
    return endian, [at.index(o) for o in offs], [bytes(buf[a:b]) for a, b in zip(bounds, bounds[1:])]


def _mota(header, entries, anims):
    """A big-endian MOTA: header (its first 0x14 bytes), each entry's animation number, the animations."""
    at, offs = 0x14 + 4 * len(entries), []
    body = b''.join(a + bytes(-len(a) % 4) for a in anims)
    for a in anims:
        offs.append(at)
        at += len(a) + (-len(a) % 4)
    hdr = bytearray(header[:0x14])
    struct.pack_into('>I', hdr, 0xC, len(entries))
    return bytes(hdr) + struct.pack('>%dI' % len(entries), *[offs[k] for k in entries]) + body


def lid_poses(anims, donor):
    """How the donor's eyes close, from its face animations [(byte order, bytes)] ({} without any): {upper eyelid joint:
    (the unit axis a positive turn about which closes the eye, how far (mm, (3,)) the joint slides with each degree of
    it)}, {lower one: (its rotation vector (degrees, (3,)), its slide), both by degree of the upper one's turn}; all in
    the joints' parent's frame. The axis is the largest turn's, the others medians over the frames whose upper lid turns
    more than half of that. donor: its skeleton."""
    got = []
    for endian, a in anims:
        h = animation.header(a, endian)
        if h['type'] == animation.COMPRESSED and _is_face(h):
            got.append(animation.decode(a, endian)['values'].astype(np.float64))
    if not got:
        return {}
    v, channels, out = np.concatenate(got), _lid_channels(), {}
    for upper, lower in zip(LIDS[:2], LIDS[2:]):
        # (the game turns a joint by -z about rotation_axis: animation.local_rotation)
        turns = {n: -np.degrees(v[:, channels[n], 2:]) * animation.rotation_axis(v[:, channels[n]])
                 for n in (upper, lower)}
        angle = np.linalg.norm(turns[upper], axis=1)
        k = int(np.argmax(angle))
        if angle[k] <= 0:
            return {}
        far = angle > 0.5 * angle[k]
        by = {n: np.median((v[far, channels[n] - 1] - np.asarray(donor['t'][_names(donor).index(n)], np.float64))
                           / angle[far, None], 0) for n in (upper, lower)}
        out[upper] = (turns[upper][k] / angle[k], by[upper])
        out[lower] = (np.median(turns[lower][far] / angle[far, None], 0), by[lower])
    return out


def _with_mota(moveset, slot, mota):
    """The moveset with its MOTA slot `slot` replaced (the MOTAs after it moved along)."""
    slots = list(struct.unpack_from('>13I', moveset, 0x1D8))
    start = slots[slot]
    end = min([o for o in slots if o > start], default=len(moveset) - motbin.BASE)
    mota = bytes(mota) + bytes(-len(mota) % 4)
    out = bytearray(moveset[:motbin.BASE + start]) + mota + moveset[motbin.BASE + end:]
    for k, o in enumerate(slots):
        if o > start:
            struct.pack_into('>I', out, 0x1D8 + 4 * k, o + len(mota) - (end - start))
    return bytes(out)


def _moveset_mota(moveset):
    """(start, end) of a moveset's own face MOTA in its bytes, or None without one."""
    slots = struct.unpack_from('>13I', moveset, 0x1D8)
    if not slots[MOTBIN_SLOT]:
        return None
    end = min([o for o in slots if o > slots[MOTBIN_SLOT]], default=len(moveset) - motbin.BASE)
    return motbin.BASE + slots[MOTBIN_SLOT], motbin.BASE + end


def library(moveset):
    """The values (frames, CHANNELS, 3) of a moveset's expression library, the first animation of its face MOTA (what
    talk.encode wants); None without one."""
    at = _moveset_mota(moveset)
    if at is None:
        return None
    endian, entries, anims = _animations(moveset, *at)
    return animation.decode(anims[entries[0]], endian)['values'].astype(np.float64)


def add_voice_faces(moveset, faces):
    """The moveset (motbin bytes) with face animations added at the end of its own face MOTA -> (moveset, [each one's
    k]): the face word 0x4000 | k of a voice list's entry has animation k + 1 of that MOTA play as the voice starts
    (sub_07752F08, sub_05C5852C), on the select screen too, whose moves run no face row. faces: their bytes
    (big-endian, talk.encode's)."""
    at = _moveset_mota(moveset)
    if at is None:
        raise ValueError('the moveset has no face animations of its own')
    endian, entries, anims = _animations(moveset, *at)
    if endian != '>':
        raise ValueError('the moveset\'s face animations are not big-endian')
    new = entries + [len(anims) + i for i in range(len(faces))]
    return _with_mota(moveset, MOTBIN_SLOT, _mota(moveset[at[0]:at[1]], new, anims + [bytes(f) for f in faces])), \
        [len(entries) + i - 1 for i in range(len(faces))]


def retarget(moveset, pack, skel, donor, models=None, lip=0.0):
    """The fighter's moveset (motbin bytes) and motion pack with their face animations moved for its face joints and
    their eyelids following the donor's as its own eyes need (skel: its skeleton, donor: the donor's, bone.read; models:
    (its model, the donor's), NUD bytes or nud.read's, to measure them on; None: the donor's turns kept; lip:
    LIP_FORWARD's) -> (moveset, pack, face animations changed, lids.measure's numbers or None)."""
    moves = offsets(skel, donor)
    at, size = motion.pack_items(pack)[PACK_ITEM]
    motas = {}                    # 'moveset' / 'pack': (MOTA start, its byte order, entries, animations: _animations)
    own = _moveset_mota(moveset)
    if own is not None:
        motas['moveset'] = (own[0],) + _animations(moveset, *own)
    motas['pack'] = (at,) + _animations(pack, at, at + size)
    face_anims = [(e, a) for _, e, _, anims in motas.values() for a in anims]
    share, poses = None, lid_poses(face_anims, donor) if models is not None else {}
    if poses:
        model, donor_model = (nud.read(m) if isinstance(m, (bytes, bytearray)) else m for m in models)
        share = lids.measure(model, skel, donor_model, donor, poses)
    if not moves and share is None:
        return moveset, pack, 0, None
    changed = 0
    for where, (start, endian, entries, anims) in motas.items():
        out = []
        for a in anims:
            h = animation.header(a, endian)
            if not _is_face(h):
                out.append(a)
                continue
            a = bytearray(a)
            _move(a, h, moves, endian)
            if h['type'] == animation.COMPRESSED:
                a = _own(bytes(a), h, skel, donor, share and (poses, share), endian, lip)
            out.append(bytes(a))
            changed += 1
        container = moveset if where == 'moveset' else pack
        mota = _mota(container[start:start + 0x14], entries, out)
        if where == 'moveset':
            moveset = _with_mota(moveset, MOTBIN_SLOT, mota)
        else:
            items = [pack[o:o + s] for o, s in motion.pack_items(pack)]
            items[PACK_ITEM] = mota
            pack = motion.build_pack(items)
    return moveset, pack, changed, share


def same_joints(bon, reference):
    """A preset outfit's skeleton (BONE bytes) with the face joints of the fighter's own (reference): the outfits
    share its face animations, moved for its face joints."""
    skel, ref = bone.read(bon), bone.read(reference)
    mine, theirs = _names(skel), _names(ref)
    t = skel['t'].copy()
    for name in skeleton.FACE:
        if name in mine and name in theirs:
            t[mine.index(name)] = ref['t'][theirs.index(name)]
    if np.array_equal(t, skel['t']):
        return bon
    skel['t'] = t
    return bone.write(skel)
