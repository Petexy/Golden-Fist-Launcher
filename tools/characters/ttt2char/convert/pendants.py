"""What hangs on a Tekken 7 costume by bones of its own -> swinging extra bones of the added fighter.

Pendants, cords, belt ends, bows and tassels are no cloth to Tekken 7 and no hair: its physics lets the bones they
are skinned to fall and swing (tekken7/physics.py). No TTT2 bone answers to those, so their skin weights went to the
bone they hang on and the piece stood in every pose as it is modelled: Leroy's medallion 9 cm before his chest, for his
necklace is modelled straight out and Tekken 7 lets it fall; Josie's four cords stiff sticks round her hips.

So each chain of such bones outside the hair (chains.py) and the cloth (cloth.py) becomes a chain of `cha:OPT<n>_..`
bones, numbered on after the cloth's:
* its rest (the bind pose, the vertices with it): as it is modelled, unless Tekken 7's own joints let it fall from
  there by FALLS or more. Then each link is turned down as far as its joint goes, one hung on the chest (a necklace: its
  joints stopped Leroy's medallion 5 cm off him) all the way, and no further than to where the piece lies on the body;
* its springs: the game's own pendants' (SPRING), swinging as far as Tekken 7's joints let it from that rest and never
  into the body it lies on: what lies on the chest a little (LYING_OUT), as the game's own necklaces do. No further
  either than its skin allows (TORN), nor toward one hung from the same place (NEIGHBOUR).
What hangs beside the legs is kept out of them by their capsules.

They must not cost the fighter anything: placed() leaves those that gain least by it as they are modelled when the
skeleton has no room for all, or the fighter would lose its wardrobe or a garment of it (wardrobe.chain_order), and
says how all of its chains are numbered for that. (Geese's pendant numbered after his trousers' cloth made his upper
piece list that too, and he lost his 29 outfits: his skeleton and pieces listed 262 extra bones, and a fight loaded
with 216 then.)
"""
import re

import numpy as np

from ..tekken7 import physics
from ..ttt2 import bone
from . import chains as hanging, cloth, skeleton, wardrobe

FALLS = np.radians(19.0)            # a chain is laid down when a link of it would hang this much lower than modelled
HELD = 3.0                          # vertices' worth of skin weights a chain holds at least (less is not seen)
# What hangs is a piece of its own: its vertices' weights are on the chain by MOSTLY at least, on average (a hem that
# only leans on such a bone has 0.2 .. 0.4: Kazumi's trousers), and no more than SHARED of them hang on another too
# (the flaps of Chloe's skirt share 0.8 .. 0.97 of theirs: a sheet, which would open between them)
MOSTLY, SHARED = 0.5, 0.3
GAP = 2.0                           # mm it lies off the body
CARRIED = 0.25                      # what is tried against the body: vertices with this share of their weights on it
NEAR = 60.0                         # mm: a chain at rest no further off the body than this lies on it
STEP = np.radians(2.0)
HINGE = np.radians(8.0)             # a joint that swings less than this about one of its two axes is a hinge
DOWN = np.array([0.0, -1.0, 0.0])
CHEST = ('MUNE2_jnt', 'KUBI_jnt', 'KUBI_jnt_assist')    # where a necklace hangs

# A link's spring, a step (a 60th of a second) for a point 1000 mm along it: falls p0 / 2 mm (10), keeps p1 / (1 + p1)
# of its last way (0.91) and goes p2 / (8000 - 79 p2) of the way back to its rest (0.008). The fall and the way back are
# the game's own pendants'; what it keeps is less than theirs (20 .. 80: 0.95 .. 0.99), as Tekken 7's bodies are damped
# (10 .. 50 a second): with 50 Josie's cords still swung 40 degrees out long after a step.
SPRING = dict(flags=0x60, parameters=(20.0, 10.0, 40.0), last=0.0)
LYING_OUT = 0.2                     # rad a link lying on the chest swings off it ..
LYING_SIDE = 0.2                    # .. and to its sides
OUT, SIDE = 1.0, 0.5                # .. and any other at most
# A link swings no further than its skin stays whole: no edge of it drawn out by TORN mm that is TORN_EDGE of its length
# or TORN_PIECE of the piece of the mesh it is in. (The chain round Claudio's arm is a closed ring of single links, half
# of them on the arm: swinging free the two halves parted, and links of 30 mm were drawn out by 17.)
TORN, TORN_EDGE, TORN_PIECE = 3.0, 0.5, 0.12
NEIGHBOUR = 20.0                    # mm: chains whose joints are this near hang from one place (Kunimitsu's tassels)
LEGS = ('KOSHI', 'MOMO', 'HIZA')    # the bones whose capsules a chain hung on the hips touches


def _unit(v):
    return v / max(float(np.linalg.norm(v)), 1e-9)


def _rotation(m):
    return m[:3, :3] / np.linalg.norm(m[:3, :3], axis=0)


def joints(paks, k, worn):
    """The joints of the costume's bones that fall, outside the hair: {merged bone: physics.hanging's with 'parent' the
    merged bone it hangs on, 'frame' in that one's axes, and its 'part'}. k: model.load_tekken7_model's result, worn:
    its [(tag, skeletal mesh path)]."""
    world, parents, out = k['bones']['world'], k['bones']['parents'], {}
    for tag, path in worn:
        if tag.startswith('har'):
            continue
        part = k['parts'][tag]
        number = {n.lower(): int(part['remap'][i]) for i, n in enumerate(part['names'])}
        for name, joint in physics.hanging(paks, path).items():
            b, on = (number.get(skeleton.canonical(n).lower()) for n in (name, joint['parent']))
            if b is None or on is None or b in out or not _under(k, b, on):
                continue
            up = int(parents[b])                 # (a bone without a body between the two goes with the upper one)
            out[b] = dict(joint, parent=up, part=tag,
                          frame=_rotation(world[up]).T @ _rotation(world[on]) @ joint['frame'])
    return out


def find(k, falling, taken=()):
    """The chains of the bones that fall (falling: joints()) and are not `taken` by the hair, the cloth or a definition:
    [[merged bone]], each from the bone it begins with on, a chain that branches off another after it."""
    s = k['prims'][0]
    drawn = np.unique(np.concatenate([p['tris'].reshape(-1) for p in k['prims']]))
    held = np.bincount(s['joints'][drawn].reshape(-1), s['weights'][drawn].reshape(-1), len(k['bones']['names']))
    bones = {b for b in falling if b not in set(taken)}
    below = {}
    for b in sorted(bones):
        below.setdefault(falling[b]['parent'], []).append(b)

    def reach(b):
        return 1 + max((reach(c) for c in below.get(b, ())), default=0)
    out, starts = [], [b for b in sorted(bones) if falling[b]['parent'] not in bones]
    while starts:
        chain = [starts.pop(0)]
        while below.get(chain[-1]):
            first, *others = sorted(below[chain[-1]], key=lambda b: -reach(b))
            starts += others
            chain.append(first)
        while len(chain) > 1 and not held[chain[-1]]:    # (an end that holds nothing: Kazumi's front bow's)
            chain.pop()
        out.append(chain)
    share = np.stack([(np.isin(s['joints'][drawn], c) * s['weights'][drawn]).sum(1) for c in out] or [drawn * 0.0])
    on = share > 0.02
    kept = []
    for i, chain in reversed(list(enumerate(out))):
        if any(falling[c[0]]['parent'] in chain for c in kept):
            kept.insert(0, chain)                # (one of its branches hangs)
            continue
        others = [j for j, c in enumerate(out) if j != i and not _under(k, c[0], chain[0]) and not _under(
            k, chain[0], c[0])]
        if held[chain].sum() >= HELD and share[i][on[i]].mean() >= MOSTLY and (
                on[others].any(0) & on[i]).sum() <= SHARED * on[i].sum():
            kept.insert(0, chain)
    return kept


def _falls_to(frame, swing, link, want):
    """The direction nearest to `want` a link may take: `link` (its direction as its joint points it) turned by at most
    `swing` about the second and third axis of `frame` (the joint's axes in the model's)."""
    about = np.linspace(0, 2 * np.pi, 121)[:-1]
    a, b = np.cos(about), np.sin(about)
    most = 1.0 / np.sqrt((a / max(swing[0], 1e-3)) ** 2 + (b / max(swing[1], 1e-3)) ** 2)
    angle = np.linspace(0, 1, 61)[:, None, None] * np.minimum(most, np.pi)[:, None]
    axis = a[:, None] * frame[:, 1] + b[:, None] * frame[:, 2]
    d = np.cos(angle) * link + np.sin(angle) * np.cross(axis, link)
    d = (d + (1 - np.cos(angle)) * (axis @ link)[:, None] * axis).reshape(-1, 3)
    return d[int((d @ want).argmax())]


def _within(frame, swing, d):
    """Whether a joint (its axes in the model's, its swing) lets the bone's axis it holds point along d."""
    x, y, z = frame.T @ d
    angle = float(np.arccos(np.clip(x, -1, 1)))
    across = max(float(np.hypot(y, z)), 1e-9)
    about = angle * np.array([-z, y]) / across
    return float(((about / np.maximum(swing, 1e-3)) ** 2).sum()) <= 1.0 + 1e-6


class _Body:
    """The surface the chains lie on: the drawn triangles no chain holds."""

    def __init__(self, k, chains):
        s = k['prims'][0]
        self.pos, self.nrm = s['pos'], s['nrm']
        self.share = (np.isin(s['joints'], [b for c in chains for b in c]) * s['weights']).sum(1)
        tris = np.concatenate([p['tris'] for p in k['prims']])
        self.used = np.unique(tris)
        self.tris = tris[(self.share[tris] < 0.02).all(1)]
        self.middle = self.pos[self.tris].mean(1)

    def off(self, points, reach=NEAR):
        """How far each point is outside the surface (mm; negative: inside), and the surface's direction there."""
        low, high = points.min(0) - reach, points.max(0) + reach
        tris = self.tris[((self.middle > low) & (self.middle < high)).all(1)]
        if not len(tris):
            return np.full(len(points), np.inf), np.zeros_like(points)
        which, share, _ = cloth._on_mesh(points, self.pos[tris].astype(np.float64))
        corners = tris[which]
        normal = (self.nrm[corners] * share[:, :, None]).sum(1)
        normal /= np.maximum(np.linalg.norm(normal, axis=1, keepdims=True), 1e-9)
        return ((points - (self.pos[corners] * share[:, :, None]).sum(1)) * normal).sum(1), normal


def _links(k, chain):
    """Each link's direction and length: to the next bone, the last one's through the middle of what it holds."""
    world, s = k['bones']['world'], k['prims'][0]
    out = []
    for i, b in enumerate(chain):
        at = world[b][:3, 3]
        if i + 1 < len(chain):
            link = world[chain[i + 1]][:3, 3] - at
            out.append((_unit(link), float(np.linalg.norm(link))))
            continue
        weight = ((s['joints'] == b) * s['weights']).sum(1)
        on = weight >= max(min(0.5, 0.9 * float(weight.max())), 1e-6)
        x = _rotation(world[b])[:, 0]
        middle = weight[on] @ (s['pos'][on] - at) / float(weight[on].sum())
        x = _unit(middle) if np.linalg.norm(middle) > 5.0 else x
        out.append((x, max(float(((s['pos'][on] - at) @ x).max()), 20.0)))
    return out


def _pointed(world, joint, b, link):
    """Where its joint points a link of bone b (now along `link`), what it hangs on as it is, and the joint's axes."""
    frame = _rotation(world[joint['parent']]) @ joint['frame']
    return frame @ joint['child'].T @ _rotation(world[b]).T @ link, frame


def _falls(k, chain, falling):
    """How much lower (rad) than modelled a chain comes to hang where that is most, as Tekken 7's joints let it."""
    world, most = k['bones']['world'].copy(), 0.0
    for b, (link, _) in zip(chain, _links(k, chain)):
        joint, modelled = falling[b], link
        now = world[joint['parent']] @ np.linalg.inv(k['bones']['world'][joint['parent']])
        world[b] = now @ k['bones']['world'][b]
        link = now[:3, :3] @ link
        pointed, frame = _pointed(world, joint, b, link)
        want = _falls_to(frame, joint['swing'], pointed, DOWN)
        most = max(most, float(np.arcsin(np.clip(-want[1], -1, 1)) - np.arcsin(np.clip(-modelled[1], -1, 1))))
        world[b] = _about(world[b][:3, 3], hanging.turn(link, want)) @ world[b]
    return most


def lay(k, chains, falling, chest=()):
    """Poses the chains that are not modelled as they hang (the module's text), in k's bind matrices and vertex streams.
    chest: the chains (numbers) hung on the chest. -> what was turned: [(chain, link, rotation)]."""
    turns = []
    for number, chain in enumerate(chains):
        if cloth._limb(k, falling[chain[0]]['parent']) is not None:
            continue                             # (an arm or a leg is not in the bind pose as he stands)
        if _falls(k, chain, falling) < FALLS:
            continue
        body = _Body(k, chains)
        for i, b in enumerate(chain):
            # the link and all below it turned as one, as far down as they do not come into the body
            d, joint = _links(k, chain)[i][0], falling[b]
            pointed, frame = _pointed(k['bones']['world'], joint, b, d)
            want = DOWN if number in chest else _falls_to(frame, joint['swing'], pointed, DOWN)
            whole = float(np.arccos(np.clip(d @ want, -1, 1)))
            below = _all_below(k, chains, b)
            on = body.used[body.share[body.used] >= CARRIED]
            s = k['prims'][0]
            on = on[(np.isin(s['joints'][on], below) & (s['weights'][on] > 0)).any(1)]
            on = on[np.unique(np.round(s['pos'][on] / 6.0), axis=0, return_index=True)[1]]
            least = np.minimum(body.off(s['pos'][on].astype(np.float64))[0], GAP) - 0.1 if len(on) else None
            angle, before = 0.0, k['bones']['world'].copy()
            while angle < whole:
                more = min(angle + STEP, whole)
                places = _turned(k, before, b, below, _part_turn(d, want, more), on)
                if least is not None and (body.off(places)[0] < least).any():
                    break
                angle = more
            turns.append((number, i, _part_turn(d, want, angle)))
            again(k, chains, turns[-1:])
            body = _Body(k, chains)
    return turns


def again(k, chains, turns):
    """Turns the chains as lay() did (its result)."""
    for number, i, R in turns:
        b = chains[number][i]
        _turn(k, k['bones']['world'].copy(), b, _all_below(k, chains, b), R)


def _all_below(k, chains, top):
    """The chains' bones that hang on bone top, itself with them."""
    return [b for chain in chains for b in chain if _under(k, b, top)]


def _under(k, b, top):
    """Whether bone b hangs below bone top."""
    while b >= 0 and b != top:
        b = k['bones']['parents'][b]
    return b == top


def _part_turn(a, b, angle):
    """The rotation of direction a toward b by `angle`."""
    side = b - a * float(a @ b)
    if np.linalg.norm(side) < 1e-9 or angle <= 0:
        return np.eye(3)
    return hanging.turn(a, np.cos(angle) * a + np.sin(angle) * _unit(side))


def _about(at, R):
    m = np.eye(4)
    m[:3, :3], m[:3, 3] = R, at - R @ at
    return m


def _turned(k, before, b, below, R, v):
    """Where vertices v are with bones `below` turned by R about bone b's joint."""
    s, m = k['prims'][0], _about(before[b][:3, 3], R)
    share = (np.isin(s['joints'][v], below) * s['weights'][v]).sum(1)[:, None]
    p = s['pos'][v].astype(np.float64)
    return p * (1 - share) + (p @ m[:3, :3].T + m[:3, 3]) * share


def _turn(k, before, b, below, R):
    """Turns bones `below` by R about bone b's joint, their vertices with them."""
    m = _about(before[b][:3, 3], R)
    for c in below:
        k['bones']['world'][c] = m @ before[c]
    hanging.follow(k, before, sorted(below))


def _swings(frame, joint, up, own, most):
    """How far (rad) a link swings from its rest as its joint lets it: toward +y, -y, +z, -z of `frame` (its axes, x
    along it), each at most `most`'s. up: the rotation of what it hangs on; own: the bone's first axis at rest, which
    the joint holds (the link may lie a little beside it). A link resting past the edge of its joint's cone may swing
    back across it."""
    cone, out = up @ joint['frame'], []
    for side, limit in zip((frame[:, 1], -frame[:, 1], frame[:, 2], -frame[:, 2]), most):
        far = 0.0
        for angle in np.arange(STEP, limit + 1e-9, STEP):
            if _within(cone, joint['swing'], _part_turn(frame[:, 0], side, angle) @ own):
                far = float(angle)
        out.append(far)
    return out


def rig(k, chains, falling, chest=()):
    """The chains' frames for TTT2 (their bones' x axes along the links, y off the body) in k's bind matrices, and their
    springs: [[{'length', 'limits': (about y: toward -z, +z; about z: toward +y, -y)}] of each chain]."""
    world, body = k['bones']['world'], _Body(k, chains)
    frames, out = {}, []
    for number, chain in enumerate(chains):
        entries = []
        for b, (x, length) in zip(chain, _links(k, chain)):
            own, joint = _rotation(world[b]), falling[b]
            (off,), (normal,) = body.off((world[b][:3, 3] + x * length)[None])
            outward = normal if abs(float(normal @ x)) < 0.95 else own[:, 1]
            if min(joint['swing']) < HINGE < max(joint['swing']):    # (a hinge: y the way it goes)
                axis = (_rotation(world[joint['parent']]) @ joint['frame'])[:, 1 + int(np.argmax(joint['swing']))]
                way = np.cross(axis, x)
                outward = way if float(way @ outward) >= 0 else -way
            frame = cloth._frame(x, outward)
            if number in chest and off < NEAR:
                y, back, z, other = LYING_OUT, 0.0, LYING_SIDE, LYING_SIDE
            else:
                y, back, z, other = _swings(frame, joint, _rotation(world[joint['parent']]), own @ joint['child'][:, 0],
                                            (OUT, OUT, SIDE, SIDE))
                back = 0.0 if off < NEAR and float(normal @ frame[:, 1]) > 0.5 else back
            entries.append(dict(length=length, limits=(other, -z, y, -back)))
            frames[b] = frame
        out.append(entries)
    for b, frame in frames.items():              # (their scales stay: the vertices have them)
        world[b][:3, :3] = frame * np.linalg.norm(world[b][:3, :3], axis=0)
    _apart(k, chains, falling, out)
    _whole(k, chains, out)
    return out


def _way(limit):
    """The axis (1: y, 2: z) of a bone's frame its limit of this number turns it about, and the direction its link's end
    goes then, in the frame: (about y: toward -z, +z; about z: toward +y, -y)."""
    return ((1, (0, 0, -1)), (1, (0, 0, 1)), (2, (0, 1, 0)), (2, (0, -1, 0)))[limit]


def _apart(k, chains, falling, entries):
    """Chains hung from one place (NEIGHBOUR) do not swing toward each other: modelled apart (a V), they would hang in
    one another."""
    world = k['bones']['world']
    ends = [world[c[-1]][:3, 3] + _rotation(world[c[-1]])[:, 0] * e[-1]['length'] for c, e in zip(chains, entries)]
    for i, chain in enumerate(chains):
        for j, other in enumerate(chains):
            if i == j or falling[chain[0]]['parent'] != falling[other[0]]['parent'] or np.linalg.norm(
                    world[chain[0]][:3, 3] - world[other[0]][:3, 3]) > NEIGHBOUR:
                continue
            for b, e in zip(chain, entries[i]):
                toward = _rotation(world[b]).T @ _unit(ends[j] - ends[i])
                e['limits'] = tuple(0.0 if toward @ _way(n)[1] > 0.5 else x for n, x in enumerate(e['limits']))


def _whole(k, chains, entries):
    """Makes a chain's limits smaller until its skin stays whole at them (TORN), all its links at them at once."""
    s, world = k['prims'][0], k['bones']['world']
    tris = np.unique(np.concatenate([p['tris'] for p in k['prims']]), axis=0)
    bones = [b for c in chains for b in c]
    tris = tris[(np.isin(s['joints'][tris], bones) & (s['weights'][tris] > 0)).any((1, 2))]
    if not len(tris):
        return
    used, tris = np.unique(tris, return_inverse=True)
    pos, tris = s['pos'][used].astype(np.float64), tris.reshape(-1, 3)
    joints, weights = s['joints'][used], s['weights'][used]
    _, welded = np.unique(np.round(pos, 2), axis=0, return_inverse=True)
    piece = np.zeros(len(pos), np.int64)
    piece[tris] = cloth._pieces(welded.reshape(-1)[tris])[:, None]
    size = np.array([np.linalg.norm(np.ptp(pos[piece == n], axis=0)) for n in range(piece.max() + 1)])
    edges = np.unique(np.sort(np.concatenate([tris[:, [0, 1]], tris[:, [1, 2]], tris[:, [2, 0]]]), axis=1), axis=0)
    long = np.linalg.norm(pos[edges[:, 0]] - pos[edges[:, 1]], axis=1)
    most = np.maximum(TORN, np.minimum(TORN_EDGE * long, TORN_PIECE * size[piece[edges[:, 0]]]))

    def whole(chain, turns):
        moved, so_far = np.tile(np.eye(4), (len(world), 1, 1)), np.eye(4)
        for b, turn in zip(chain, turns):
            so_far = so_far @ _about(world[b][:3, 3], turn)
            moved[_all_below(k, chains, b)] = so_far
        m = (weights[:, :, None, None] * moved[joints]).sum(1)
        p = np.einsum('nij,nj->ni', m[:, :3, :3], pos) + m[:, :3, 3]
        return bool((np.linalg.norm(p[edges[:, 0]] - p[edges[:, 1]], axis=1) - long <= most).all())
    for chain, links in zip(chains, entries):
        for ways in ((0,), (1,), (2,), (3,), (0, 2), (0, 3), (1, 2), (1, 3)):       # (each way, then two at once)
            for share in np.arange(1.0, -0.05, -0.1).clip(0.0):
                turns = []
                for b, e in zip(chain, links):
                    turn = np.eye(3)
                    for n in ways:
                        turn = turn @ _round(_rotation(world[b])[:, _way(n)[0]], share * e['limits'][n])
                    turns.append(turn)
                if share == 0.0 or whole(chain, turns):
                    break
            for e in links:
                e['limits'] = tuple(float(share * x) if n in ways else x for n, x in enumerate(e['limits']))


def _round(axis, angle):
    """The rotation about an axis by an angle."""
    x, y, z = axis
    m = np.array([(0, -z, y), (z, 0, -x), (-y, x, 0)])
    return np.eye(3) + np.sin(angle) * m + (1 - np.cos(angle)) * m @ m


def number(skel, b):
    """An extra bone's number."""
    return int(re.search(r'OPT(\d+)', skel['names'][b]).group(1))


def springs(skel, made, entries, body):
    """The chains' part of the spring file in cloth.springs' form. made: their bones' indices in `skel`; entries:
    rig()'s; body: the fighter's vertices without them. A chain hung on the hips touches the capsules of the hips and
    legs it is not in at rest."""
    world, names = bone.world_matrices(skel), [n.split(':')[-1] for n in skel['names']]
    hips = [names[skel['parent'][bones[0]]].startswith('KOSHI') for bones in made]
    capsules = [c for c in cloth.capsules(skel, body) if names[c[0]].split('_')[0] in LEGS] if any(hips) else []
    out, pairs = [], []
    for bones, chain, on_hips in zip(made, entries, hips):
        for j, (b, e) in enumerate(zip(bones, chain)):
            own = number(skel, b)
            out.append((own, j, e['length'], dict(SPRING, limits=e['limits'])))
            if not on_hips:
                continue
            end = world[b][:3, 3] + _rotation(world[b])[:, 0] * e['length']
            for c, (joint, offset, size) in enumerate(capsules):
                m = world[joint]
                if np.linalg.norm(((end - m[:3, 3]) @ _rotation(m) - offset) / size) > 1.0:
                    pairs.append((own, c))
    used = sorted({c for _, c in pairs})
    return dict(entries=out, capsules=[capsules[c] for c in used], pairs=[(n, used.index(c)) for n, c in pairs],
                links=[])


def _families(chains, falling):
    """The chains' numbers by what they hang on together: [[number]], each chain with its branches."""
    out = []
    for i, chain in enumerate(chains):
        for family in out:
            if any(falling[chain[0]]['parent'] in chains[j] for j in family):
                family.append(i)
                break
        else:
            out.append([i])
    return out


def placed(k, falling, chains, cloths, before, others, room, source_code=None):
    """The chains (find()'s) the fighter gets, and how all of its chains are numbered (the module's text).
    cloths: the cloth's chains (cloth.rig); before, others: the extra bones it has besides, numbered before all these
    and after them; room: the bones there is room for; source_code: whose wardrobe it has (wardrobe.source_of).
    -> (chains, [numbers: the cloth's chains', then these], [the chains left out])."""
    s = k['prims'][0]

    def block(bones):
        on = (np.isin(s['joints'], bones) & (s['weights'] > 0)).any(1)
        return {p['part'] for p in k['prims'] if on[p['tris']].any()}, len(bones)

    parts = {p['part'] for p in k['prims']}
    of_cloth = [block(c['bones']) for c in cloths]
    alone = wardrobe.chain_order(of_cloth, before, others, source_code, parts)[1]
    families = _families(chains, falling)
    gain = [max(_falls(k, chains[i], falling) * sum(length for _, length in _links(k, chains[i])) for i in family)
            for family in families]
    kept = list(range(len(families)))
    while True:
        blocks = of_cloth + [block([b for i in families[f] for b in chains[i]]) for f in kept]
        numbers, listed = wardrobe.chain_order(blocks, before, others, source_code, parts)
        if sum(n for _, n in blocks[len(of_cloth):]) <= room and all(
                now <= wardrobe.WORN_EXTRA or was > wardrobe.WORN_EXTRA for now, was in zip(listed, alone)):
            break
        kept.remove(min(kept, key=lambda f: gain[f]))
    these = [i for f in kept for i in families[f]]
    out = []
    for n in numbers:
        out += [n] if n < len(cloths) else [len(cloths) + these.index(i) for i in families[kept[n - len(cloths)]]]
    return [chains[i] for i in these], out, [c for i, c in enumerate(chains) if i not in these]


def pose(k, skel, falling, chains, weight_maps, turns=None):
    """Lays the chains (placed()'s) down (lay; turns: as that was done to the same chains before) and rigs them, in k's
    bind matrices and vertex streams. skel: the fighter's skeleton as yet, weight_maps: {part: merged bone -> TTT2
    bone}. -> (rig()'s entries, what lay() turned, the body: its vertices without them)."""
    at = [weight_maps[falling[c[0]]['part']][falling[c[0]]['parent']] for c in chains]
    chest = {i for i, b in enumerate(at) if skel['names'][int(b)].split(':')[-1] in CHEST}
    if turns is None:
        turns = lay(k, chains, falling, chest)
    else:
        again(k, chains, turns)
    entries = rig(k, chains, falling, chest & {number for number, _, _ in turns})
    s = k['prims'][0]
    body = np.unique(np.concatenate([p['tris'].reshape(-1) for p in k['prims']]))
    body = body[~(np.isin(s['joints'][body], [b for c in chains for b in c]) & (s['weights'][body] > 0)).any(1)]
    return entries, turns, s['pos'][body]


def append(k, skel, falling, chains, weight_maps, cloths, parents, order, first):
    """The bones of the cloth's chains (cloth.rig; parents: the TTT2 bones they hang from) and of these after the
    skeleton's, numbered from `first` in placed()'s order; what these hold is given to them (weight_maps, in place).
    -> (skeleton, the cloth's bones' indices, these' indices)."""
    made = {}
    for n in order:
        if n < len(cloths):
            bones, parent = cloths[n]['bones'], parents[n]
        else:                                    # (a branch's comes after what it hangs on, by then in weight_maps)
            bones = chains[n - len(cloths)]
            parent = weight_maps[falling[bones[0]]['part']][falling[bones[0]]['parent']]
        skel, (made[n],) = hanging.append_bones(skel, k, [bones], [int(parent)], first)
        first += len(bones)
        if n >= len(cloths):
            for wm in weight_maps.values():
                wm[bones] = made[n]
    made = [made[n] for n in range(len(made))]
    return skel, made[:len(cloths)], made[len(cloths):]


def joined(springs, more):
    """Two spring lists (cloth.springs' form; the first may be None) as one, in the order of their bones' numbers: the
    second's capsules after the first's."""
    first = springs or dict(entries=[], capsules=[], pairs=[], links=[])
    n = len(first['capsules'])
    entries, pairs, links = (sorted(x, key=lambda e: e[0]) for x in (
        first['entries'] + more['entries'], first['pairs'] + [(b, c + n) for b, c in more['pairs']],
        first['links'] + more['links']))
    return dict(first, entries=entries, capsules=list(first['capsules']) + more['capsules'], pairs=pairs, links=links)
