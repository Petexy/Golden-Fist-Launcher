"""Tekken 8's UE5 animation assets besides the fighters' own clips (those are PANM: panm.py): a USkeleton's bones
and reference pose, and an AnimSequence compressed with the per-track codec (AnimCompress_PerTrackCompression_2), as
Miary Zo's snakes' 16 clips are (convert/snakes8.py), or with the linear key remover (AnimCompress_RemoveLinearKeys_0),
as most of Azucena's clips of the character select screen are (convert/select8.py).

USkeleton (its export's class data after the properties): u32 GUID flag (a 16-byte GUID follows when 1), TArray of
{FName, i32 parent} (the bones, parents first), TArray of 10 f64 a bone (the reference pose: rotation x, y, z, w,
translation x, y, z (cm), scale x, y, z), local to the parent.

AnimSequence (after the properties): u32 GUID flag (+16 bytes when 1), the skeleton's 16-byte GUID, u16 strip flags,
bool32 compressed (1), i32 raw size, TArray<i32> track -> skeleton bone, TArray of curve names (none here), i32
stream bytes, u32 0, the stream, FString codec (an AnimCompress_PerTrackCompression_<n> object's name), FString
curve codec path, i32
curve bytes and them, then i32 frames (the sampled frames: length x 60 + 1), 4 x u8 (2 = per-track keys, then 3
bytes; 1 = keys with a frame table, then the formats of the translations, rotations and scales), i32 data bytes, i32
count of the translation / rotation offsets (2 a track; 4 with the linear key remover), i32 count of the scale offsets,
i32 scale strip (1: scale offsets present; 2: a key count beside each), i32 1.
The stream: i32 offsets into the data (translation, rotation of each track), i32 scale offsets (one a track), then
the data; an offset -1: no data (a translation of 0, the identity rotation, or the reference pose's scale).
A track's data: u32 header (keys = low 24 bits; bits 24..27 flags: 0..2 which of x, y, z are stored (the others
0), 3 a frame table follows; top 4 bits the format: 1 Float96NoW = f32 a stored component, 2 Fixed48NoW = u16 a
stored component, 3 IntervalFixed32NoW = f32 (min, range) a stored component, then a u32 a key: x its top 11 bits, y
the next 11, z the low 10, a field of n bits q reading (q - c) / c, c = 2^(n-1) - 1, and the value min + range times
that), its keys, padding (0x55) to 4 bytes, then a timed track's frame table (a u8 a key when the clip has fewer
than 256 frames, else u16) and padding to 4 again. Fixed48: a rotation component (q - 32767) / 32767 (w >= 0 made from x, y, z), a vector's
q - 255 (scale 256 = 1; checked against the same bones' Float96 tracks in other clips). Keys between frames are
interpolated linearly (rotations normalised, over the shorter way).
Checked on the 16 clips: every one of their 2228 tracks ends exactly where the next one starts; frame tables start
at 0, end at the last frame and increase; untimed multi-key tracks have one key a frame.

The linear key remover's stream (it leaves out the keys the interpolation gives by itself): i32 (offset, keys) of the
translation and of the rotation of each track, i32 (offset, keys) of each track's scale, then the data. A track has no
header: 3 f32 a key (format 0 = a vector, 1 = Float96NoW a rotation; no other format occurs), then, with more than one
key, its frame table and padding as above.
Checked on Azucena's six clips (4806 parts of tracks): each ends exactly where the next one starts, the last one at the
data's end; frame tables start at 0, end at the last frame and increase; the poses go on into the next clip's.

Written for this project from the files themselves (no third-party code).
"""
import struct

import numpy as np

from .mesh import Reader

FLOAT96, FIXED48, INTERVAL32 = 1, 2, 3
CODEC = 'AnimCompress_PerTrackCompression'   # (its objects' names: _1, _2)
LINEAR_KEYS = 'AnimCompress_RemoveLinearKeys'
LINEAR_FORMATS = (1, 0, 1, 0)       # ... and the four bytes behind its clips' frames: each key with its frame, and
                                    # translations, rotations and scales of 3 f32 a key
FIXED48_ROTATION = 32767.0
FIXED48_VECTOR = 255.0
CURVE_NAME = 8                      # bytes of a curve's name in an AnimSequence's list (an FName)
# a vector's x, y, z widths in an IntervalFixed32 key (x the top bits), each field centred (_interval). Read from Clive's
# clips: Torgal's root scale in his throws, keys whose fields stand at their middle and one below full, comes out 0.001
# (parked) and 0.95 (shown) on all three axes, and his phoenix's feather scales start and end at exactly 1; split as
# 10, 11, 11 of the full range, Torgal came out (0.95, 0.475, 0.475), squashed into shards
INTERVAL_BITS = (11, 11, 10)


class Clip:
    """A decoded clip: frames, tracks {skeleton bone: (translation (F, 3) or None, rotation (F, 4) x y z w or None,
    scale (F, 3) or None)}."""

    def __init__(self, frames, tracks):
        self.frames, self.tracks = frames, tracks


def _fstring(b, p):
    n, = struct.unpack_from('<i', b, p)
    if n >= 0:
        return b[p + 4:p + 4 + n].rstrip(b'\0').decode('latin-1'), p + 4 + n
    return b[p + 4:p + 4 - 2 * n].decode('utf-16-le').rstrip('\0'), p + 4 - 2 * n


def layout(b, end):
    """Where an AnimSequence export's parts are (b: the export's bytes, end: where its properties end)."""
    p = end
    flag, = struct.unpack_from('<I', b, p)
    p += 4 + (16 if flag else 0) + 16 + 2
    compressed, = struct.unpack_from('<I', b, p)
    if compressed != 1:
        raise ValueError('an animation without compressed data')
    p += 4
    _, n = struct.unpack_from('<ii', b, p)
    p += 8
    track_map = list(struct.unpack_from('<%di' % n, b, p))
    p += 4 * n
    curves, = struct.unpack_from('<i', b, p)
    # (a clip with float curves, Clive's prefabs' material curves, names them here: an FName each; the curve data after
    # the codec's names is skipped)
    p += CURVE_NAME * curves
    stream_bytes, _ = struct.unpack_from('<iI', b, p + 4)
    stream = p + 12
    p = stream + stream_bytes
    codec, p = _fstring(b, p)
    if not codec.startswith((CODEC, LINEAR_KEYS)):
        raise ValueError('codec %s (only %s and %s are read)' % (codec, CODEC, LINEAR_KEYS))
    linear = codec.startswith(LINEAR_KEYS)
    _, p = _fstring(b, p)
    curve_bytes, = struct.unpack_from('<i', b, p)
    p += 4 + curve_bytes
    frames, = struct.unpack_from('<i', b, p)
    formats = tuple(b[p + 4:p + 8])
    data_bytes, ntrack, nscale, strip, _ = struct.unpack_from('<5i', b, p + 8)
    if 4 * ntrack + 4 * nscale + data_bytes != stream_bytes or ntrack != (4 if linear else 2) * len(track_map):
        raise ValueError('an animation stream of an unknown layout')
    if linear and (formats != LINEAR_FORMATS or nscale and (strip != 2 or nscale != 2 * len(track_map))):
        raise ValueError('linear keys in an unknown format (%s)' % (formats,))
    return dict(track_map=track_map, stream=stream, frames=frames, data_bytes=data_bytes, ntrack=ntrack,
                nscale=nscale, strip=strip, linear=linear)


def _interval(raw):
    """u32 keys -> (n, 3) fractions (INTERVAL_BITS): a field of n bits q reads (q - c) / c, c = 2^(n-1) - 1 (0 at its
    middle, 1 one below full)."""
    bx, by, bz = INTERVAL_BITS
    out = []
    for q, n in ((raw >> (by + bz), bx), (raw >> bz, by), (raw, bz)):
        c = (1 << (n - 1)) - 1
        out.append(((q & ((1 << n) - 1)) - c) / c)
    return np.stack(out, 1)


def read_track(d, off, frames, rotation):
    """One track at data offset off -> ((frames, 3 or 4) values, the offset after it)."""
    h, = struct.unpack_from('<I', d, off)
    keys, flags, fmt = h & 0xFFFFFF, (h >> 24) & 15, h >> 28
    comps = [c for c in range(3) if flags >> c & 1]
    p = off + 4
    vals = np.zeros((keys, 3))
    if fmt == FLOAT96:
        raw = np.frombuffer(d, '<f4', keys * len(comps), p).reshape(keys, len(comps)).astype(np.float64)
        p += 4 * raw.size
        vals[:, comps] = raw
    elif fmt == FIXED48:
        raw = np.frombuffer(d, '<u2', keys * len(comps), p).reshape(keys, len(comps)).astype(np.float64)
        p += 2 * raw.size
        vals[:, comps] = (raw - FIXED48_ROTATION) / FIXED48_ROTATION if rotation else raw - FIXED48_VECTOR
    elif fmt == INTERVAL32:
        mr = struct.unpack_from('<%df' % (2 * len(comps)), d, p)
        p += 8 * len(comps)
        q = _interval(np.frombuffer(d, '<u4', keys, p).astype(np.int64))
        p += 4 * keys
        for i, c in enumerate(comps):
            vals[:, c] = mr[2 * i] + mr[2 * i + 1] * q[:, c]
    else:
        raise ValueError('track format %d at %d' % (fmt, off))
    p = (p + 3) & ~3
    at = None
    if flags & 8:
        at, p = _frame_table(d, p, keys, frames)
    return _between(vals, at, frames, rotation), p


def _frame_table(d, p, keys, frames):
    """The frames of a track's keys, from p on -> (them, the offset after the padding)."""
    kind = np.dtype(np.uint8 if frames < 256 else '<u2')
    at = np.frombuffer(d, kind, keys, p).astype(np.float64)
    return at, (p + keys * kind.itemsize + 3) & ~3


def _between(vals, at, frames, rotation):
    """A track's values on every frame: its keys' (vals (keys, 3); a rotation's w >= 0 made from them) at the frames
    `at` (None: one a frame, or evenly over the clip)."""
    keys = len(vals)
    if rotation:
        w = np.sqrt(np.clip(1.0 - (vals ** 2).sum(1), 0.0, 1.0))
        vals = np.concatenate([vals, w[:, None]], 1)
        # (w >= 0 puts a turn near 180 degrees now on one side, now on the other: between two such keys the shorter way)
        flips = np.where((vals[1:] * vals[:-1]).sum(1) < 0, -1.0, 1.0)
        vals[1:] *= np.cumprod(flips)[:, None]
    if keys == 1:
        out = np.repeat(vals, frames, 0)
    elif at is None and keys == frames:
        out = vals
    else:
        t = np.linspace(0, frames - 1, keys) if at is None else at
        out = np.stack([np.interp(np.arange(frames), t, vals[:, c]) for c in range(vals.shape[1])], 1)
    if rotation:
        out = out / np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-12)
    return out


def read_keys(d, off, keys, frames, rotation):
    """One part of a track the linear key remover wrote (`keys` keys at data offset off) -> ((frames, 3 or 4) values,
    the offset after it)."""
    vals = np.frombuffer(d, '<f4', 3 * keys, off).reshape(keys, 3).astype(np.float64)
    p, at = off + 12 * keys, None
    if keys > 1:
        at, p = _frame_table(d, p, keys, frames)
    return _between(vals, at, frames, rotation), p


def decode(b, end):
    """An AnimSequence export's bytes (b) whose properties end at `end` -> Clip."""
    L = layout(b, end)
    s = L['stream']
    offs = struct.unpack_from('<%di' % L['ntrack'], b, s)
    soffs = struct.unpack_from('<%di' % L['nscale'], b, s + 4 * L['ntrack']) if L['nscale'] else ()
    first = s + 4 * L['ntrack'] + 4 * L['nscale']
    d = bytes(b[first:first + L['data_bytes']])
    frames = L['frames']
    tracks = {}
    if L['linear']:
        for t, bone in enumerate(L['track_map']):
            (to, tn), (ro, rn) = offs[4 * t:4 * t + 2], offs[4 * t + 2:4 * t + 4]
            so, sn = soffs[2 * t:2 * t + 2] if soffs else (-1, 0)
            tracks[bone] = (read_keys(d, to, tn, frames, False)[0] if to >= 0 else None,
                            read_keys(d, ro, rn, frames, True)[0] if ro >= 0 else None,
                            read_keys(d, so, sn, frames, False)[0] if so >= 0 else None)
        return Clip(frames, tracks)
    for t, bone in enumerate(L['track_map']):
        to, ro = offs[2 * t], offs[2 * t + 1]
        so = soffs[t] if L['strip'] == 1 and t < len(soffs) else -1
        tracks[bone] = (read_track(d, to, frames, False)[0] if to >= 0 else None,
                        read_track(d, ro, frames, True)[0] if ro >= 0 else None,
                        read_track(d, so, frames, False)[0] if so >= 0 else None)
    return Clip(frames, tracks)


def read_clip(store, path):
    """The AnimSequence at path (tekken8.store.Store) -> Clip."""
    from . import uprops
    pkg = store.package(path)
    ex = next((e for e in pkg.exports if e.class_name == 'AnimSequence'), None)
    if ex is None:
        raise ValueError('%s has no AnimSequence' % path)
    _, end = uprops.read(pkg, ex)
    return decode(bytes(pkg.data[ex.offset:ex.offset + ex.size]), end)


def read_skeleton(store, path):
    """The USkeleton at path -> {'names', 'parents', 'pose' (n, 10) float64}."""
    from . import uprops
    pkg = store.package(path)
    ex = next((e for e in pkg.exports if e.class_name == 'Skeleton'), None)
    if ex is None:
        raise ValueError('%s has no Skeleton' % path)
    _, end = uprops.read(pkg, ex)
    r = Reader(pkg, ex.offset + end, ex.offset + ex.size)
    if r.u32():
        r.take('16s')
    bones = [(r.fname(), r.i32()) for _ in range(r.count(65535))]
    n = r.count(65535)
    if n != len(bones):
        raise ValueError('%s: %d bones, %d poses' % (path, len(bones), n))
    pose = np.array(r.take('%dd' % (10 * n)), np.float64).reshape(n, 10)
    return {'names': [b[0] for b in bones], 'parents': [b[1] for b in bones], 'pose': pose}


def local_poses(clip, skeleton):
    """(frames, bones, 10) local poses of a clip on its skeleton: a bone without a track keeps the reference pose; a
    track without translation / rotation data has 0 / the identity there, without scale the reference pose's."""
    P = np.repeat(np.asarray(skeleton['pose'], np.float64)[None], clip.frames, 0)
    for bone, (tr, rot, sc) in clip.tracks.items():
        P[:, bone, 4:7] = 0.0 if tr is None else tr
        P[:, bone, 0:4] = (0.0, 0.0, 0.0, 1.0) if rot is None else rot
        if sc is not None:
            P[:, bone, 7:10] = sc
    return P
