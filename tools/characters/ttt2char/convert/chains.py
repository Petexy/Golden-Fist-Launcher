"""Hair and tails Tekken 7 simulates -> swinging extra bones of the added fighter.

Tekken 7 simulates some chains of a costume's bones (Lucky Chloe's twin tails and her tail) and models them straight
out from the body: in the bind pose her twin tails stand 1.3 m out sideways and her tail points up behind her, and
only its physics lets them fall. TTT2 swings a fighter's extra bones (chains of `cha:OPT<n>_..` bones along their local
X axes) by the entries of its spring file. So, for each chain a definition names (CHAINS), and for the other locks of its
hair, which hang as they are modelled (`locks`: Kunimitsu's pony tail, Katarina's and Lidia's hair, Kazumi's side
locks):
* a chain with directions is posed hanging: each link turned toward the definition's direction for it, the vertices with it
  (linear blend skinning), so the bind pose is the rest pose the springs swing around;
* its bones join the skeleton as `cha:OPT<n>_<name>` (n from OPT_FIRST; the first one's parent: the TTT2 bone its
  Tekken 7 parent's skin weights go to) and take the chain's skin weights;
* the spring file gets an entry per bone, the one of the bone as far along the longest hair TTT2 has, the twin tails of
  Nina's CUSTOMIZE hair (SPRING_TEMPLATE; `swinging`; a lock shorter than SHORT only the ones nearer the head: it moves
  less), and the fighter's own body as what the hair keeps out of.

An entry is: how much of its swing a bone loses (40 % at the root, 10 at the tip), how strongly it falls (20 .. 40), how
strongly it goes back to its rest (80 .. 30), its length, and how far it turns from there. Every hair, coat and ribbon
that moves in TTT2 has the limits (flag 0x60) or, at a long tail's end, none (flag 0) and a small third number. Packs made
before had the entry of Lili's body file (flag 0, 10 50 100): that one is on bones that do not move (Nina's and Christie's
have it too), it takes a bone back to its rest all the way in every frame, and the hair was held stiff on the head.

Written for this project from the files themselves (no third-party code).
"""
import re
import struct

import numpy as np

from ..ttt2 import bone

OPT_FIRST = 300                     # the first chain bone's number (cha:OPT300_..)
NAME_LENGTH = 31                    # a .bon name's longest
SPRING_TEMPLATE = (0xA4787314, 6)   # the spring file (pack, member) whose entries the chain bones copy ..
SPRING_FIRST, SPRING_LINKS = 100, 9 # .. its left tail's: OPT 100..108, from the head to the tip

SHORT = 500.0                       # a lock this long (mm) or longer takes the whole tail's entries
# locks: at least so long (mm), with so many vertices' worth of skin weights, at most so far off straight down (degrees:
# no ornaments standing up)
LOCK_LENGTH, LOCK_WEIGHT, LOCK_ANGLE = 90.0, 30.0, 75.0
# cords: at least so long (mm), with LOCK_WEIGHT of skin, modelled at least so far off straight down (degrees: the others
# hang as they are, Akuma's and Kunimitsu's belts' ends)
CORD_LENGTH, CORD_LEAN = 300.0, 20.0
CORD_NAME = 'cloth80_%d_%d'         # a cord's bones are named as the cloth's are (cloth.NAME), as one more cloth
ANYWHERE = 1e5                      # mm: how far a cord may leave how it was modelled: nothing pulls it back there

# The spring file (big-endian): f32 5.0 and 28 zero bytes, u32 count and 12 zero bytes, count x 0x60-byte entries
# (u32 OPT number first), then u32 count and 12 zero bytes, count x 0x50-byte colliders (u32 1, u32 bone index, ..)
MOP_COUNT, MOP_ENTRIES, MOP_ENTRY, MOP_COLLIDER = 0x20, 0x30, 0x60, 0x50


def find(k, part, root, renamed=False):
    """The merged bone indices of a chain: part `part`'s bone `root` and, link by link, its child named like it
    (Hair_L_OPT001 -> Hair_L_OPT002 .. Hair_L_OPT007end); renamed: or else its child that is an OPT bone (Kunimitsu's
    old tail: Hair_L_.._OPT001 -> Hai_.._OPT002 -> Hair_.._OPT003). k: model.load_tekken7_model's result."""
    sk = k['parts'][part]
    names, parents = list(sk['names']), list(sk['parents'])
    if root not in names:
        raise ValueError('the Tekken 7 part %s has no bone %s' % (part, root))
    prefix = re.sub(r'\d+$', '', root)
    chain = [names.index(root)]
    while True:
        kids = [j for j, p in enumerate(parents) if p == chain[-1] and names[j].startswith(prefix)]
        if not kids and renamed:
            kids = [j for j, p in enumerate(parents) if p == chain[-1] and re.search(r'OPT\d+', names[j])]
        if not kids:
            break
        chain.append(kids[0])
    return [int(sk['remap'][j]) for j in chain]


def locks(k, named=()):
    """The hair's own chains besides those a definition names (`named`: [merged bone indices]): of the parts har, har5
    .. every chain of OPT bones that begins at another bone, is a lock (LOCK_*) and holds vertices. -> [(part, merged
    bone indices)]."""
    world, s = k['bones']['world'], k['prims'][0]
    drawn = np.zeros(len(s['pos']), bool)
    drawn[np.concatenate([p['tris'].reshape(-1) for p in k['prims']])] = True
    joints, weights = s['joints'][drawn], s['weights'][drawn]
    taken, out = {b for bones in named for b in bones}, []
    for part, sk in k['parts'].items():
        if not part.startswith('har'):
            continue
        for name, parent in zip(sk['names'], sk['parents']):
            if not re.search(r'OPT\d+', name) or parent >= 0 and 'OPT' in sk['names'][parent]:
                continue
            bones = find(k, part, name, renamed=True)
            at = np.array([world[b][:3, 3] for b in bones])
            length = float(np.linalg.norm(np.diff(at, axis=0), axis=1).sum())
            if taken & set(bones) or length < LOCK_LENGTH or (
                    np.isin(joints, bones) * weights).sum() < LOCK_WEIGHT:
                continue
            if _unit(at[-1] - at[0]) @ [0, -1, 0] < np.cos(np.radians(LOCK_ANGLE)):
                continue
            taken |= set(bones)
            out.append((part, bones))
    return out


def cords(k, named=()):
    """Cords on OPT bones from the hips in the other parts that are modelled standing out (CORD_*), besides the chains a
    definition names (`named`: [merged bone indices]): Josie's four with their tassels, beside her spread legs, stood
    there like sticks. -> chains as cloth.rig's, which the port lets hang (coat.py): free to go wherever they fall
    ('loose'). Their bones get the cloth's names and lie along their links (k's bones, in place)."""
    world, s = k['bones']['world'], k['prims'][0]
    names = k['bones']['names'] = list(k['bones']['names'])
    taken, out = {b for bones in named for b in bones}, []
    for part, sk in k['parts'].items():
        if part.startswith('har'):
            continue
        for name, parent in zip(sk['names'], sk['parents']):
            if not re.match(r'Hip.*OPT\d+', name) or parent < 0 or 'OPT' in sk['names'][parent]:
                continue
            bones = find(k, part, name)
            at = np.array([world[b][:3, 3] for b in bones])
            along = np.concatenate([[0.0], np.linalg.norm(np.diff(at, axis=0), axis=1).cumsum()])
            held = (np.isin(s['joints'], bones) * s['weights']).sum(1)
            if len(bones) < 3 or taken & set(bones) or along[-1] < CORD_LENGTH or held.sum() < LOCK_WEIGHT:
                continue
            if _unit(at[-1] - at[0]) @ [0, -1, 0] > np.cos(np.radians(CORD_LEAN)):
                continue
            taken |= set(bones)
            align(k, [bones])
            out.append(dict(part=part, bones=bones, neighbours=set(), parent=int(sk['remap'][parent]), name=name,
                            cord=True, loose=[0.0] + [ANYWHERE] * (len(bones) - 1), vertices=np.nonzero(held > 0.5)[0]))
    for n, c in enumerate(out):
        for j, b in enumerate(c['bones']):
            names[b] = CORD_NAME % (n, j)
    return out


def _unit(v):
    v = np.asarray(v, np.float64)
    return v / np.linalg.norm(v)


def turn(a, b):
    """The rotation matrix turning unit vector a onto unit vector b by the shortest arc."""
    c = float(a @ b)
    if c < -1 + 1e-9:                                   # opposite: half a turn about any axis across a
        axis = np.cross(a, [1.0, 0.0, 0.0])
        if np.linalg.norm(axis) < 1e-6:
            axis = np.cross(a, [0.0, 1.0, 0.0])
        axis = _unit(axis)
        return 2 * np.outer(axis, axis) - np.eye(3)
    v = np.cross(a, b)
    x = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + x + x @ x / (1 + c)


def align(k, chains):
    """Lays the X axes of the chains' bones ([merged bone indices]) along their links where they are not (Kunimitsu's
    old pony tail has them the other way round): TTT2 swings a bone about its other two. The vertices stay."""
    world = k['bones']['world']
    for bones in chains:
        for i, b in enumerate(bones):
            a = min(i, len(bones) - 2)           # (the last bone: as the link that ends at it)
            if a < 0:
                continue
            x, link = _unit(world[b][:3, 0]), _unit(world[bones[a + 1]][:3, 3] - world[bones[a]][:3, 3])
            if x @ link < 0.9:
                world[b][:3, :3] = turn(x, link) @ world[b][:3, :3]


def drape(k, chains):
    """Poses chains hanging. chains: [(merged bone indices, link directions)]: link i (bone i -> bone i + 1) turns
    toward direction i (the last direction serves the links after it); the last bone keeps the last link's turn.
    directions None: the chain hangs as it is modelled.
    Changes k's bind matrices and its (shared) vertex streams in place."""
    world = k['bones']['world']
    before = world.copy()
    chains = [c for c in chains if c[1] is not None]
    for bones, directions in chains:
        at = before[bones[0]][:3, 3].copy()
        R = np.eye(3)
        for i, b in enumerate(bones):
            if i + 1 < len(bones):
                link = before[bones[i + 1]][:3, 3] - before[b][:3, 3]
                length = float(np.linalg.norm(link))
                want = _unit(directions[min(i, len(directions) - 1)])
                R = turn(link / length, want)
            world[b][:3, :3] = R @ before[b][:3, :3]
            world[b][:3, 3] = at
            if i + 1 < len(bones):
                at = at + length * want
    return follow(k, before, sorted({b for bones, _ in chains for b in bones}))


def follow(k, before, moved):
    """Moves the vertices skinned to bones `moved` with them, from their bind matrices `before` to k's (its shared
    vertex streams, in place). -> the number of vertices moved."""
    world = k['bones']['world']
    delta = np.tile(np.eye(4), (len(world), 1, 1))
    delta[moved] = world[moved] @ np.linalg.inv(before[moved])
    s = k['prims'][0]
    touched = np.isin(s['joints'], moved) & (s['weights'] > 0)
    v = np.nonzero(touched.any(1))[0]
    m = (s['weights'][v][:, :, None, None] * delta[s['joints'][v]]).sum(1)
    s['pos'][v] = np.einsum('nij,nj->ni', m[:, :3, :3], s['pos'][v]) + m[:, :3, 3]
    nrm = np.einsum('nij,nj->ni', m[:, :3, :3], s['nrm'][v])
    s['nrm'][v] = nrm / np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
    s['tan'][v, :3] = np.einsum('nij,nj->ni', m[:, :3, :3], s['tan'][v, :3])
    return len(v)


def append_bones(skel, k, chains, parents, first=OPT_FIRST):
    """The fighter's skeleton (a .bon dict) with the chains' bones after its own: [(merged bone indices)] after
    drape; parents: the TTT2 bone index of each chain's first bone's parent; first: the first bone's OPT number.
    -> (skeleton, [[new bone index]])."""
    hw = bone.world_matrices(skel)
    s = dict(skel)
    for key in ('names', 'parent', 'opt'):
        s[key] = list(skel[key])
    s['names_raw'] = None                       # bone.write makes them from the names
    ts, rs, ss = list(skel['t']), list(skel['r']), list(skel['s'])
    out, frames = [], {}
    number = first
    for bones, parent in zip(chains, parents):
        made = []
        for i, b in enumerate(bones):
            w = np.array(k['bones']['world'][b], np.float64)
            w[:3, :3] /= np.linalg.norm(w[:3, :3], axis=0)          # Tekken 7's bone scales: the vertices have them
            up = hw[parent] if i == 0 else frames[made[-1]]
            local = np.linalg.inv(up) @ w
            rot = local[:3, :3] / np.linalg.norm(local[:3, :3], axis=0)
            index = len(s['names'])
            frames[index] = w
            name = k['bones']['names'][b].split('@')[0]
            s['names'].append(('cha:OPT%d_%s' % (number, name))[:NAME_LENGTH])
            s['parent'].append(parent if i == 0 else made[-1])
            s['opt'].append(number)
            ts.append(local[:3, 3])
            rs.append(bone.euler_xyz_from_matrix(rot))
            ss.append(np.ones(3))
            made.append(index)
            number += 1
        out.append(made)
    s['t'], s['r'], s['s'] = np.array(ts, np.float32), np.array(rs, np.float32), np.array(ss, np.float32)
    return s, out


def empty_spring_file(template_mop):
    """A spring file with no entries and no colliders (for a donor without one), with the template's header."""
    return template_mop[:MOP_COUNT] + struct.pack('>I', 0) + bytes(12) + struct.pack('>I', 0) + bytes(12)


def of_skeleton(skel, first=OPT_FIRST, end=OPT_FIRST + 100):
    """The hanging chains of a skeleton: [[bone index]], each from its root on (bones numbered OPT first..end - 1)."""
    out = []
    for i, name in enumerate(skel['names']):
        m = re.match(r'(?:cha:)?OPT(\d+)', name)
        if not m or not first <= int(m.group(1)) < end:
            continue
        if out and out[-1][-1] == skel['parent'][i]:
            out[-1].append(i)
        else:
            out.append([i])
    return out


def swinging(skel, template_mop, capsules):
    """What makes the chains of `skel` swing, in convert/cloth.py's springs() form (its spring_file writes it):
    {'entries', 'capsules', 'pairs', 'links'}. Each bone takes the entry of the template's tail as far along it (in a
    chain shorter than SHORT: as far as its length reaches), with its own length. capsules: the body's
    (cloth.capsules); a bone touches those its chain can reach, except one it is in at rest (it would be pushed out of
    its rest at once)."""
    world = bone.world_matrices(skel)
    tail = {}
    for i in range(struct.unpack_from('>I', template_mop, MOP_COUNT)[0]):
        e = template_mop[MOP_ENTRIES + MOP_ENTRY * i:MOP_ENTRIES + MOP_ENTRY * (i + 1)]
        number, = struct.unpack_from('>I', e)
        tail[number - SPRING_FIRST] = dict(flags=struct.unpack_from('>I', e, 0x30)[0],
                                           parameters=struct.unpack_from('>3f', e, 4),
                                           limits=struct.unpack_from('>4f', e, 20),
                                           last=struct.unpack_from('>f', e, 44)[0])
    if not all(i in tail for i in range(SPRING_LINKS)):
        raise ValueError('the template spring file has no tail of %d bones' % SPRING_LINKS)
    entries, pairs = [], []
    for bones in of_skeleton(skel):
        at = [world[b][:3, 3] for b in bones]
        lengths = [float(np.linalg.norm(b - a)) for a, b in zip(at, at[1:])] or [0.0]
        lengths.append(lengths[-1])
        most = (SPRING_LINKS - 1) * min(1.0, sum(lengths[:-1]) / SHORT)
        for i, b in enumerate(bones):
            number = int(re.search(r'OPT(\d+)', skel['names'][b]).group(1))
            like = tail[int(round(i * most / max(len(bones) - 1, 1)))]
            entries.append((number, i, lengths[i], like))
            for c, (joint, offset, size) in enumerate(capsules if i else ()):
                m = world[joint]
                rot = m[:3, :3] / np.linalg.norm(m[:3, :3], axis=0)
                centre = m[:3, 3] + rot @ np.asarray(offset, np.float64)
                near = float(np.linalg.norm(centre - at[0])) - float(np.max(size)) < sum(lengths[:i])
                if near and np.linalg.norm(((at[i] - m[:3, 3]) @ rot - offset) / size) > 1.0:
                    pairs.append((number, c))
    return dict(entries=entries, capsules=list(capsules), pairs=pairs, links=[])


def spring_file(mop, template_mop, numbers, template, links=True):
    """A spring file with an entry per bone (OPT number in `numbers`), copied from the template's entry for number
    `template`, after `mop`'s entries, and (links) the template's colliders after `mop`'s."""
    def entries(m):
        n, = struct.unpack_from('>I', m, MOP_COUNT)
        return [m[MOP_ENTRIES + MOP_ENTRY * i:MOP_ENTRIES + MOP_ENTRY * (i + 1)] for i in range(n)]

    def colliders(m):
        at = MOP_ENTRIES + MOP_ENTRY * struct.unpack_from('>I', m, MOP_COUNT)[0]
        n, = struct.unpack_from('>I', m, at)
        return [m[at + 16 + MOP_COLLIDER * i:at + 16 + MOP_COLLIDER * (i + 1)] for i in range(n)]

    entry = next((e for e in entries(template_mop) if struct.unpack_from('>I', e)[0] == template), None)
    if entry is None:
        raise ValueError('the template spring file has no entry %d' % template)
    out = entries(mop)
    for number in numbers:
        e = bytearray(entry)
        struct.pack_into('>I', e, 0, number)
        out.append(bytes(e))
    links = colliders(mop) + (colliders(template_mop) if links else [])
    at = MOP_ENTRIES + MOP_ENTRY * struct.unpack_from('>I', mop, MOP_COUNT)[0]
    tail = mop[at + 16 + MOP_COLLIDER * struct.unpack_from('>I', mop, at)[0]:]  # mop's entries' pairs and links
    return (mop[:MOP_COUNT] + struct.pack('>I', len(out)) + bytes(12) + b''.join(out)
            + struct.pack('>I', len(links)) + bytes(12) + b''.join(links) + tail)


def fuller(k, material, start, joint, end, step=3.0, over=2.0):
    """A tail made of two tubes, the upper one ending over the narrower beginning of the lower one, without the step
    there: `material`'s pieces that go on past `end` (mm along x, on both sides) are widened about their own middle to
    the upper tube's girth at its end, `joint`, from none at `start` (inside the upper one) through all of it at
    `joint` to none where they are as wide themselves; there `over` mm wider, so they come out of it before its rim ends
    (level with it the rim was a light line across the tail). In model dict k's bind pose, in place.

    Lucky Chloe's: her tails' upper tubes end 590 mm out, 36 mm in radius, over lower ones of 20 mm which are that wide
    themselves from 740 mm on. Tekken 7 draws the same step and blends it away with a second pass over the hair; cut
    out it was a shelf across each tail."""
    s = k['prims'][0]
    pos = s['pos'].astype(np.float64)
    tris = np.concatenate([p['tris'] for p in k['prims'] if p['material'] == material])
    points = np.unique(np.round(pos / 0.05).astype(np.int64), axis=0, return_inverse=True)[1].reshape(-1)
    piece = np.arange(points.max() + 1)
    for _ in range(len(piece)):                      # (each point's piece: the least point number joined to it)
        least = piece[points[tris]].min(1)
        before = piece.copy()
        np.minimum.at(piece, points[tris].reshape(-1), np.repeat(least, 3))
        piece = piece[piece]
        if (piece == before).all():
            break
    used = np.unique(tris)
    out = pos.copy()
    for side in (1, -1):
        x = pos[used, 0] * side
        reach = np.zeros(len(piece))
        np.maximum.at(reach, piece[points[used]], x)
        goes_on = reach[piece[points[used]]] > end
        lower = used[goes_on & (x > start) & (x < end + step)]
        upper = used[~goes_on & (np.abs(x - joint) < step)]
        if not len(lower) or not len(upper):
            continue

        def ring(v):                                 # (its middle and radius, by its widest points)
            low, high = pos[v][:, 1:].min(0), pos[v][:, 1:].max(0)
            return (low + high) / 2, (high - low).mean() / 2
        full = ring(upper)[1] + over
        for v in lower:
            at = pos[v, 0] * side
            middle, radius = ring(lower[np.abs(pos[lower, 0] * side - at) < step])
            share = np.clip((at - start) / (joint - start), 0, 1)
            out[v, 1:] = middle + (pos[v, 1:] - middle) * (1 + share * max(full / max(radius, 1e-6) - 1, 0.0))
    s['pos'][:] = out
