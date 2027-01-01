"""Coats, jackets and skirts that hang by their weight: what the port's own cloth needs to know of a fighter.

TTT2 swings cloth on chains of bones, each link by itself (cloth.py). Tekken 7 and 8 simulate the sheet, and their coats
are made for that: no numbers in the title's spring file let one of them both hang and stay outside the legs. So the
port moves these chains itself, as one sheet (runtime/src/title/coat.h: what it does and why), and reads here how: this
block follows the title's own data in the fighter's spring file (cloth.spring_file), where the title does not look. The
entries before it stay as they were made; a game built before that swings the coat on them.

    "COAT", u32 1, u32 the block's bytes | f32 how far the cloth is kept from the body (mm), f32 x 3 the hips |
    u32 count, the body's pieces: u32 x 2 bones (it goes half way between them), f32 from, to (mm along its X axis),
        12 x (f32 y, z: the slice's middle), 12 x 16 f32: how far it reaches from there, from +Y towards +Z round; its frame as modelled, and in either
        bone's axes (its own, but for a foot: along that, not along the shin) |
    u32 count, the chains: u32 the bone it hangs from, its frame, u32 count, its links: u32 OPT number, f32 how far it
        may leave its place (mm), its frame |
    u32 count, chains side by side: u32 x 2 |
    u32 count, points of the cloth as drawn: f32 x 3 the place as modelled, 4 x (u32 which joint of the chains', counted
        through all of them, or 0xFFFFFFFF, f32 its share of the point's skin; the rest is the hips')
all big-endian; a frame: the axes X, Y, Z and the place (f32 x 3 each, mm), the fighter as modelled.
"""
import re
import struct

import numpy as np

from ..ttt2 import bone
from . import cloth

MAGIC, VERSION = b'COAT', 1
SLICES, ANGLES = 12, 16
FRAME = 48                      # bytes of a frame
PIECE = 16 + 8 * SLICES + 4 * SLICES * ANGLES + 3 * FRAME
THICK = 9.0                     # mm: the cloth is kept this far from the body (coat.h: or as near as it was modelled)
SHARE = 0.5                     # a vertex belongs to the piece that holds this share of its skin
APART = 34.0                    # mm: between the points of the drawn cloth that are kept out of the body
HELD = 0.3                      # one with less of its skin on the chains than this is as good as sewn on
LEAST = 20                      # vertices: a piece of fewer is none
WIDER = 45.0                    # mm: at most this much further out for what else may be worn under the cloth (over)
# the body's pieces: a bone, the bones whose skin is theirs, how far along the bone they may reach (mm; the end counted
# from the next joint where one is named), for a foot the bone it points to instead of its own X axis. (The belly's
# begins above the waist: there the skin turns with the hips and the belly by halves, and a belly twisted against the
# hips, as in most stances, threw a jacket hung from the hips up at its first joints. Thigh and shin both reach past the
# knee, with the skin of either: bent, it is as far out as that.)
PIECES = [('MUNE1_jnt', r'MUNE[12]_jnt$', 110, 250, None, None), ('KOSHI_jnt', r'KOSHI_jnt$', -70, 300, None, None)]
LEG = r'(MOMO_(%s_jnt|0_%s|50_%s|F0_%s)|HIP_%s|HIZA_%s(_jnt)?|SUNE_%s|ASHI_%s_jnt|slide_fukura_%s)$'
LAP, LAP_LONG = 0.25, 150.0     # skin with this share or more on either leg, so far down (mm): a skirt's, between them
for _s in 'RL':
    _leg = LEG % ((_s,) * 8 + (_s.lower(),))
    PIECES += [('MOMO_%s_jnt' % _s, _leg, -60, 50, 'HIZA_%s_jnt' % _s, None),
               ('HIZA_%s_jnt' % _s, _leg, -50, 20, 'ASHI_%s_jnt' % _s, None),
               ('ASHI_%s_jnt' % _s, r'ASHI_%s_jnt$' % _s, -120, 200, None, 'TSUMASAKI_%s_jnt' % _s),
               ('TSUMASAKI_%s_jnt' % _s, r'TSUMASAKI_%s_jnt$' % _s, -60, 200, None, None)]


def _frame(m):
    """A frame's twelve floats: the axes (a bone's matrix: its columns), then the place."""
    return struct.pack('>12f', *np.asarray(m, np.float64)[:3, :4].T.reshape(-1))


def _filled(v, around=False):
    """v with its gaps (nan) filled between its neighbours, round a circle too."""
    at = np.nonzero(~np.isnan(v))[0]
    if not len(at):
        return v
    n = len(v)
    where = np.concatenate([at - n, at, at + n]) if around else at
    return np.interp(np.arange(n), where, np.tile(v[at], 3) if around else v[at])


def _measured(p, m, least, most):
    """How far skin (p (n, 3), as modelled) reaches round the X axis of a piece of the body (m: its frame), from least
    to most along it (mm). None where there is too little."""
    local = (p - m[:3, 3]) @ m[:3, :3]
    local = local[(local[:, 0] >= least) & (local[:, 0] <= most)]
    if len(local) < LEAST or np.ptp(local[:, 0]) < 1.0:
        return None
    lo, hi = local[:, 0].min(), local[:, 0].max()
    at = (local[:, 0] - lo) / (hi - lo) * (SLICES - 1)
    middle = np.full((SLICES, 2), np.nan)
    for i in range(SLICES):
        near = local[np.abs(at - i) < 1.0, 1:]
        if len(near):
            middle[i] = (near.min(0) + near.max(0)) / 2
    middle = np.stack([_filled(middle[:, k]) for k in (0, 1)], 1)
    off = local[:, 1:] - np.stack([np.interp(at, np.arange(SLICES), middle[:, k]) for k in (0, 1)], 1)
    far = np.hypot(off[:, 0], off[:, 1])
    turn = np.arctan2(off[:, 1], off[:, 0]) / (2 * np.pi) * ANGLES
    reach = np.full((SLICES, ANGLES), np.nan)
    for i in range(SLICES):
        here = np.abs(at - i) <= 0.75
        for j in range(ANGLES):
            near = here & (np.abs((turn - j + ANGLES / 2) % ANGLES - ANGLES / 2) <= 0.75)
            if near.any():
                reach[i, j] = far[near].max()
    reach = np.stack([_filled(r, True) for r in reach])
    reach = np.stack([_filled(reach[:, j]) for j in range(ANGLES)], 1)
    return {'from': float(lo), 'to': float(hi), 'middle': middle, 'reach': reach, 'bind': m}


def pieces(skel, pos, bones, weights):
    """The body's PIECES by the skin that lies on them: pos (n, 3) as modelled (mm), bones (n, k) its bones in skel,
    weights (n, k). -> [{'bones': two (the same: goes with one), 'in_bones': its frame in them, 'from', 'to', 'middle'
    (SLICES, 2), 'reach' (SLICES, ANGLES), 'bind': its frame as modelled}]."""
    world = bone.world_matrices(skel)
    names = [n.split(':')[-1] for n in skel['names']]
    total = np.maximum(weights.sum(1), 1e-9)

    def share(theirs):
        """How much of each vertex's skin is the bones' that match."""
        return (weights * np.array([bool(re.match(theirs, n)) for n in names])[bones]).sum(1) / total

    def add(own, m, skin, least, most):
        piece = _measured(pos[skin], m, least, most) if skin.sum() >= LEAST else None
        if piece:
            out.append(dict(piece, bones=own, in_bones=[np.linalg.inv(world[b]) @ m for b in own]))
    out = []
    for name, theirs, least, most, end, toward in PIECES:
        if any(n and n not in names for n in (name, end, toward)):
            continue
        b = names.index(name)
        m = world[b]
        if toward:                               # (level, from the ankle to the toes; its Y axis up)
            x = (world[names.index(toward)][:3, 3] - m[:3, 3]) * [1, 0, 1]
            m = np.eye(4)
            m[:3, 0], m[:3, 1], m[:3, 3] = x / np.linalg.norm(x), (0, 1, 0), world[b][:3, 3]
            m[:3, 2] = np.cross(m[:3, 0], m[:3, 1])
        if end:
            most += (world[names.index(end)][:3, 3] - m[:3, 3]) @ m[:3, 0]
        add([b, b], m, share(theirs) >= SHARE, least, most)
    thighs = ['MOMO_%s_jnt' % s for s in 'RL']
    if all(n in names for n in thighs):          # (a skirt that is skin: drawn half way between the legs there)
        own = [names.index(n) for n in thighs]
        m = np.eye(4)
        m[:3, 0], m[:3, 2] = (0, -1, 0), (0, 0, 1)
        m[:3, 1], m[:3, 3] = np.cross(m[:3, 2], m[:3, 0]), (world[own[0]][:3, 3] + world[own[1]][:3, 3]) / 2
        lap = np.minimum(share(LEG % (('R',) * 8 + ('r',))), share(LEG % (('L',) * 8 + ('l',)))) >= LAP
        if lap.sum() >= LEAST and np.ptp(pos[lap, 1]) >= LAP_LONG:
            add(own, m, lap, -60, 600)
    return out


def points(made, pos, bones, weights, apart=APART):
    """Points of the drawn cloth (pos (n, 3) as modelled, bones and weights (n, k) its skin) `apart` from each other or
    more, all over what hangs on the chains (made: their bones). -> (pos (m, 3), joints (m, 4), shares (m, 4)): the
    joints counted through all chains, -1 where there are fewer."""
    number = {b: i for i, b in enumerate(b for chain in made for b in chain)}
    joint = np.vectorize(lambda b: number.get(b, -1), otypes=[np.int64])(bones)
    share = np.where(joint >= 0, weights, 0.0) / np.maximum(weights.sum(1, keepdims=True), 1e-9)
    order = np.argsort(-share, 1)[:, :4]
    joint, share = np.take_along_axis(joint, order, 1), np.take_along_axis(share, order, 1)
    joint[share <= 0] = -1
    if joint.shape[1] < 4:
        joint = np.pad(joint, ((0, 0), (0, 4 - joint.shape[1])), constant_values=-1)
        share = np.pad(share, ((0, 0), (0, 4 - share.shape[1])))
    left = np.nonzero(share.sum(1) >= HELD)[0]
    kept = []
    while len(left):                             # (the next is the nearest left to the last: rows, not scattered)
        kept.append(left[0])
        far = ((pos[left] - pos[left[0]]) ** 2).sum(1)
        left = left[np.argsort(far, kind='stable')]
        left = left[np.sort(far, kind='stable') >= apart ** 2]
    return pos[kept], joint[kept], share[kept]


def held_back(piece, drawn):
    """Cuts the piece (in place) to where the cloth on it was modelled (points of it): a belt, a sheath or a pocket's
    flap over it is no body, and would push the cloth it lies on out from under it."""
    local = (drawn - piece['bind'][:3, 3]) @ piece['bind'][:3, :3]
    at = (local[:, 0] - piece['from']) / (piece['to'] - piece['from']) * (SLICES - 1)
    on = (at >= 0) & (at <= SLICES - 1)
    at, local = at[on], local[on]
    if not len(at):
        return
    slice_ = np.minimum(at.astype(int), SLICES - 2)
    t = at - slice_
    middle = piece['middle'][slice_] * (1 - t[:, None]) + piece['middle'][slice_ + 1] * t[:, None]
    off = local[:, 1:] - middle
    far = np.hypot(off[:, 0], off[:, 1])
    turn = (np.arctan2(off[:, 1], off[:, 0]) / (2 * np.pi) + 1) * ANGLES
    a = turn.astype(int) % ANGLES
    b, f = (a + 1) % ANGLES, turn - turn.astype(int)
    reach = piece['reach']
    for i in np.argsort(far):
        s, room = slice_[i], far[i]
        now = ((reach[s, a[i]] * (1 - f[i]) + reach[s, b[i]] * f[i]) * (1 - t[i])
               + (reach[s + 1, a[i]] * (1 - f[i]) + reach[s + 1, b[i]] * f[i]) * t[i])
        if now > room:
            for x in {(s, a[i]), (s, b[i]), (s + 1, a[i]), (s + 1, b[i])}:
                reach[x] *= room / now


def hangs(chain, parent):
    """Whether the port could move this chain (one of cloth.rig's; parent: the name of the bone it hangs from): a
    coat's, a jacket's, a skirt's, from the hips, where the body's pieces are. Not hair, not a scarf or a cape from the
    head, the shoulders or an arm, not a chain with springs of its own."""
    return (len(chain['bones']) > 1 and 'loose' in chain
            and not (chain.get('hair') or chain.get('limb') or chain.get('leg') or chain.get('spring'))
            and bool(re.match(r'cha:(KOSHI|HARA)', parent)))


def choose(chains, parents):
    """Sets 'hangs' of each of cloth.rig's chains (parents: the names of the bones they hang from): whether the port
    moves it. A sheet is moved whole: where a chain beside one can not be, neither is that one. And with wide trousers
    (chains hung from the thighs, Geese's) none is: what else hangs from the hips lies on them, and they are the
    title's."""
    able = [hangs(c, p) for c, p in zip(chains, parents)]
    if any(re.match(r'cha:(MOMO|HIP)', p) for p in parents):
        able = [False] * len(chains)
    while True:
        now = [a and all(able[j] for j in c['neighbours']) for a, c in zip(able, chains)]
        if now == able:
            break
        able = now
    for c, a in zip(chains, able):
        c['hangs'] = a


def skin(k, weight_maps, body):
    """The vertices `body` (a mask) of the model k as pieces() takes them: (pos, bones in the skeleton, weights)."""
    s0 = k['prims'][0]
    bones = np.zeros(s0['joints'].shape, np.int64)
    seen = np.zeros(len(body), bool)
    for p in k['prims']:
        own = np.zeros(len(body), bool)
        own[p['tris'].reshape(-1)] = True
        own &= ~seen
        bones[own] = weight_maps[p['part']][s0['joints'][own]]
        seen |= own
    return s0['pos'][body], bones[body], s0['weights'][body].astype(np.float64)


def block(skel, made, chains, body, drawn, thick=THICK):
    """The block for a fighter's chains (cloth.rig's `chains`, `made`: their bones in skel). body, drawn: the skin under
    the cloth and the cloth's own (pos, bones, weights), as skin() gives them. -> bytes, b'' without a chain it
    moves."""
    own = [i for i, (b, c) in enumerate(zip(made, chains)) if c.get('hangs')]
    if not own:
        return b''
    world = bone.world_matrices(skel)
    number = {i: n for n, i in enumerate(own)}
    beside = sorted({(number[i], number[j]) if i < j else (number[j], number[i])
                     for i in own for j in chains[i]['neighbours'] if j in number})
    body = pieces(skel, *body)
    at, joints, shares = points([made[i] for i in own], *drawn)
    for p in body:
        held_back(p, at)
    hips = world[skel['names'].index('cha:KOSHI_jnt')][:3, 3]
    out = [struct.pack('>4f', thick, *hips), struct.pack('>I', len(body))]
    for p in body:
        out.append(struct.pack('>2I2f', *p['bones'], p['from'], p['to']) + p['middle'].astype('>f4').tobytes()
                   + p['reach'].astype('>f4').tobytes() + _frame(p['bind']) + b''.join(map(_frame, p['in_bones'])))
    out.append(struct.pack('>I', len(own)))
    for i in own:
        parent = skel['parent'][made[i][0]]
        out.append(struct.pack('>I', parent) + _frame(world[parent]) + struct.pack('>I', len(made[i])))
        for b, loose in zip(made[i], chains[i]['loose']):
            m = re.match(r'cha:OPT(\d+)_', skel['names'][b])
            out.append(struct.pack('>If', int(m.group(1)), loose) + _frame(world[b]))
    out.append(struct.pack('>I', len(beside)) + b''.join(struct.pack('>II', *x) for x in beside))
    out.append(struct.pack('>I', len(at)))
    for p, j, w in zip(at, joints, shares):
        out.append(struct.pack('>3f', *p) + b''.join(struct.pack('>If', int(a) & 0xffffffff, b) for a, b in zip(j, w)))
    data = b''.join(out)
    return MAGIC + struct.pack('>II', VERSION, 12 + len(data)) + data


def of(mop):
    """The block in a spring file, b'' without one."""
    rest = cloth.parse(mop)[4]
    return rest[:struct.unpack_from('>I', rest, 8)[0]] if rest[:4] == MAGIC else b''


def over(data, names, garments):
    """The block (data) with the body as thick as the widest of the garments that may be worn under its cloth: a coat
    that is one piece of an outfit is worn with the shop's trousers too, and lay on the legs of the fighter's own.
    names: the bones of the block's skeleton; garments: (pos (n, 3) as modelled on the fighter, the names of each
    vertex's bones (n, k), weights (n, k)). Never further out than the cloth was modelled (held_back)."""
    if not data or not garments:
        return data
    short = [n.split(':')[-1] for n in names]
    theirs = {name: skin_ for name, skin_, *_ in PIECES}
    count, = struct.unpack_from('>I', data, 28)
    end = 32 + count * PIECE                    # the chains, the pairs, then the points of the cloth
    at = end + 4
    for _ in range(struct.unpack_from('>I', data, end)[0]):
        at += 4 + FRAME + 4 + struct.unpack_from('>I', data, at + 4 + FRAME)[0] * (8 + FRAME)
    at += 4 + 8 * struct.unpack_from('>I', data, at)[0]
    points_ = struct.unpack_from('>I', data, at)[0]
    drawn = np.array([struct.unpack_from('>3f', data, at + 4 + 44 * i) for i in range(points_)], np.float64)
    out = bytearray(data)
    for k in range(count):
        at = 32 + k * PIECE
        own = struct.unpack_from('>2I', data, at)
        if own[0] != own[1] or short[own[0]] not in theirs:
            continue
        lo, hi = struct.unpack_from('>2f', data, at + 8)
        floats = np.frombuffer(data, '>f4', 2 * SLICES + SLICES * ANGLES + 12, at + 16).astype(np.float64)
        middle, reach = floats[:2 * SLICES].reshape(SLICES, 2), floats[2 * SLICES:-12].reshape(SLICES, ANGLES)
        bind = np.eye(4)
        bind[:3, :4] = floats[-12:].reshape(4, 3).T
        most = reach.copy()
        for pos, bones, weights in garments:
            on = np.vectorize(lambda n: bool(re.match(theirs[short[own[0]]], n)), otypes=[bool])(bones)
            mine = (weights * on).sum(1) >= SHARE * np.maximum(weights.sum(1), 1e-9)
            local = (pos[mine] - bind[:3, 3]) @ bind[:3, :3]
            local = local[(local[:, 0] >= lo) & (local[:, 0] <= hi)]
            if not len(local):
                continue
            where = (local[:, 0] - lo) / (hi - lo) * (SLICES - 1)
            off = local[:, 1:] - np.stack([np.interp(where, np.arange(SLICES), middle[:, x]) for x in (0, 1)], 1)
            far = np.hypot(off[:, 0], off[:, 1])
            turn = np.arctan2(off[:, 1], off[:, 0]) / (2 * np.pi) * ANGLES
            for i in range(SLICES):
                here = np.abs(where - i) <= 0.75
                for j in range(ANGLES):
                    near = here & (np.abs((turn - j + ANGLES / 2) % ANGLES - ANGLES / 2) <= 0.75)
                    if near.any():
                        most[i, j] = max(most[i, j], min(far[near].max(), reach[i, j] + WIDER))
        piece = {'from': lo, 'to': hi, 'middle': middle, 'reach': most, 'bind': bind}
        held_back(piece, drawn)
        out[at + 16 + 8 * SLICES:at + 16 + 8 * SLICES + 4 * SLICES * ANGLES] = \
            np.maximum(piece['reach'], reach).astype('>f4').tobytes()
    return bytes(out)


def renumbered(data, names, piece_names):
    """The block (data) of a body's spring file for one of its outfit pieces, whose skeleton lists the bones in
    another order: names, piece_names: the bones of the two. b'' when the piece lacks a bone the coat hangs from; a
    piece of the body it lacks is left out."""
    if not data:
        return b''
    where = {n.split(':')[-1]: i for i, n in enumerate(piece_names)}
    moved = lambda at: where.get(names[struct.unpack_from('>I', data, at)[0]].split(':')[-1])
    at = 28
    count, = struct.unpack_from('>I', data, at)
    at += 4
    body = []
    for _ in range(count):
        own = moved(at), moved(at + 4)
        if None not in own:
            body.append(struct.pack('>2I', *own) + data[at + 8:at + PIECE])
        at += PIECE
    out = [data[12:28], struct.pack('>I', len(body))] + body + [data[at:at + 4]]
    count, = struct.unpack_from('>I', data, at)
    at += 4
    for _ in range(count):
        b = moved(at)
        if b is None:
            return b''
        end = at + 4 + FRAME + 4 + struct.unpack_from('>I', data, at + 4 + FRAME)[0] * (8 + FRAME)
        out.append(struct.pack('>I', b) + data[at + 4:end])
        at = end
    new = b''.join(out + [data[at:]])
    return MAGIC + struct.pack('>II', VERSION, 12 + len(new)) + new
