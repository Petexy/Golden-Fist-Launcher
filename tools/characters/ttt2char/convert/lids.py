"""An added fighter's upper eyelids: which skin turns with their joints, and how far they turn to close its eyes.

TTT2's face animations blink by turning the donor's two eyelid joints of an eye (face.py). What another face makes of
those turns depends on how its skin hangs on the joints, and three ways to hang it went wrong:
* TTT2's own and Tekken 7's older faces bind a lid's margin about half (0.51-0.55). Blending linearly, half a turn
  pulls the margin inwards (a 57 degree turn by an eighth of its radius, 2 mm): larger eyes than the donor's came
  through their lids (Lucky Chloe, Eliza, Josie and Kazumi never hid more than three quarters of the eye).
* Tekken 8 and Tekken 7's later faces (Lidia, Kunimitsu, Negan, Noctis) bind the margin fully, nearly up to the eye's
  corners: turned the donor's way a lid went twice as far and hung down the cheek, and turned less, its outer third,
  where the eye is less open, still hung below the lower lid while the corner stayed.
* Tekken 8's weight falls from 1 to 0 within 2-4 mm above the margin, where the eyeliner is painted: that strip alone
  stretched five times over the closing eye, a dark slab where TTT2's fighters show skin and a dark line under it
  (Jun's skin follows by 0.53 at the margin, 0.18 at 2.4 mm, 0.08 at 6 mm, 0.02 at 9 mm).

So hang binds the lid by the eye's own opening, seen from the front: with the joint turned by the one angle that closes
the eye where it is widest open, every point of the margin comes down onto the lower lid under it (a weight of 1 there,
less towards the corners); the skin above the margin follows with it for LINE mm (the painted line, 2 mm wide on
TTT2's fighters, 3 on Tekken 8's, stays a line), then less and less, to nothing at REACH: skin from over the line
covers the eye, where the band under Reina's fold alone (2 and 5.5 mm) made a dark slab. A lid with a shelf of its own
under a deep fold (Miary Zo's 4.5 mm, Lidia's 4.0) stretches that instead (SHELF), and its fold stays up. Lashes and
the eye's shadow, blended layers, follow the margin they stand on. The skin that comes down faced down in the open
eye's fold, and closed it stayed as dark: its normals turn ROUND of the way to the eyeball's own.

The joint stands at the eyeball's centre (skeleton.build: TTT2's own do), so a lid bound fully slides over the eye at
the distance it had open and does not sink into it (Reina's, 4 mm off, did). measure() then finds that angle on the
finished model by what shows: the share of the eyeball seen from the front as the lids turn; and the donor's the same
way, with the slide its animations give the joint (Jun's go 3 mm down with a closing turn). face.py turns the
fighter's lids by the donor's share of a closing turn (follow). Neither game's own animations tell it: Tekken 8 blinks
with a control joint posed at run time, the movesets the automatic Tekken 7 dump saves have no face animations, and
where there are some their largest turn is a squeezed eye's: Lidia's 44 degrees, where 25 close hers.

Written for this project from the files themselves (no third-party code).
"""
import numpy as np

from ..ttt2 import bone, nud

EYE_FLAGS = 0x21600059          # an eye's material (the templates')
SIDES = ('L', 'R')
PIXEL = 0.6                     # mm: the depth buffers'
STEP = 0.4                      # mm: between a triangle's points put into them (a lid's skin stretches as it closes)
BOX = (22.0, 18.0)              # mm: half the width and height looked at round an eye joint
BOUND = 0.4                     # a point is a lid's when it hangs on its joint by this share of the lid's most
FOLD = 6.0                      # mm: how far a brow's fold hangs over a lid's margin at most
OVERLAP = 0.8                   # mm: how far the closed upper lid goes past the lower one's edge
WIDEST = 0.9                    # of the eye's width: closed at the joint's full turn (its widest place, not a notch)
SMOOTH = 2.0                    # mm: along the lid, the margin's weights are averaged over this
CORNER = 5.0                    # mm: past the eye's corner the margin's weight runs out over this
LINE = 3.0                      # mm: how far above the margin the skin moves with it
REACH = 8.0                     # mm: from there on it stays
SHELF = (3.4, 2.0, 1.5)         # mm: a shelf wider than this moves with the margin for so far, to so far past its fold
FACING = -0.2                   # a shelf's skin faces up more than this (the skin over an eye, under the brow, -0.5)
ROUND = 0.4                     # of the way: a lid's normals to the eyeball's
SIDEWAYS = 2.0                  # a distance along the lid counts this many times
CARD = 8.0                      # mm: a lash card is narrower than this (it follows its root), a strip wider
ON_MARGIN = 3.0                 # mm: a blended layer nearer to the margin stands on it (a brow does not)
SHUT = {'donor': 0.05, 'own': 0.01}     # an eye showing no more than this of its eyeball (of what shows open) is closed
LEAST = 30                      # pixels of eyeball: an eye showing fewer (shut, a slit) is none to measure
MOST_TURN = 80                  # degrees: no lid turns further
SQUEEZE = 1.05                  # closing turns: nor a lid past this (a squeezed eye's go on under a donor's lower lid)


def turned(axis, degrees):
    """The rotation matrix of `degrees` about the unit `axis` (column vectors)."""
    a = np.radians(degrees)
    k = np.array([[0, -axis[2], axis[1]], [axis[2], 0, -axis[0]], [-axis[1], axis[0], 0]])
    return np.eye(3) + np.sin(a) * k + (1 - np.cos(a)) * k @ k


def _weights(verts):
    w = np.asarray(verts['w'], np.float64)               # (u8 in the game's own: 255ths)
    return w / np.maximum(w.sum(1, keepdims=True), 1e-9)


def _on(verts, joint):
    return (_weights(verts) * (np.asarray(verts['bones']) == joint)).sum(1)


def _polys(model):
    return [p for m in model['meshes'] for p in m['polys'] if 'bones' in (p['verts'].dtype.names or ())]


def _blended(poly):
    m = poly['materials'][0]
    return bool(m['src'] or m['dst'])


def _triangles(poly):
    return np.asarray(nud.strip_to_tris(np.asarray(poly['indices']).astype(np.int64))).reshape(-1, 3)


class Eye:
    """One eye of a model (nud.read's): points all over the opaque triangles round it, with their weights on the
    joints `lids` {name: joint}; from the front, what of its eyeball shows."""

    def __init__(self, model, centre, lids):
        self.centre, self.lids = np.asarray(centre, np.float64), dict(lids)
        points, weights, eye = [np.zeros((0, 3))], [np.zeros((0, len(self.lids)))], [np.zeros(0, bool)]
        for p in _polys(model):
            m, v = p['materials'][0], p['verts']
            w = np.stack([_on(v, j) for j in self.lids.values()], 1)
            if _blended(p) or m['alpha_test'] or not (m['flags'] == EYE_FLAGS or (w > 0).any()):
                continue                        # (lashes, shadows; a mask, glasses)
            pos, t = np.asarray(v['pos'], np.float64), _triangles(p)
            near = (np.abs(pos[:, :2] - self.centre[:2]) < np.array(BOX) + 6).all(1)
            t = t[near[t].any(1) & (pos[t, 2].max(1) > self.centre[2] - 4)] if len(t) else t
            for k, f in _grids(pos, w, t):
                points.append(np.einsum('gc,tcx->tgx', f, pos[t[k]]).reshape(-1, 3))
                weights.append(np.einsum('gc,tcx->tgx', f, w[t[k]]).reshape(-1, w.shape[1]))
                eye.append(np.full(len(points[-1]), m['flags'] == EYE_FLAGS))
        self.points, self.weights, self.eye = np.concatenate(points), np.concatenate(weights), np.concatenate(eye)
        self.size = tuple((2 * np.array(BOX) / PIXEL).astype(int))
        self.open = None

    def depth(self, x, use):
        """The nearest z (-inf: none) of the points x[use] in each pixel (columns, rows from below)."""
        at = np.floor((x[use, :2] - self.centre[:2] + BOX) / PIXEL).astype(int)
        inside = ((at >= 0) & (at < self.size)).all(1)
        out = np.full(self.size[0] * self.size[1], -np.inf)
        np.maximum.at(out, at[inside, 0] * self.size[1] + at[inside, 1], x[use][inside, 2])
        return out.reshape(self.size)

    def seen(self, turns=None):
        """The pixels showing the eyeball, its lids turned: turns {name: (pivot, unit axis, degrees, slide (mm))}."""
        x = self.points
        for k, name in enumerate(self.lids):
            if turns and name in turns:
                pivot, axis, degrees, slide = turns[name]
                x = x + self.weights[:, k:k + 1] * ((self.points - pivot) @ turned(axis, degrees).T + pivot + slide
                                                    - self.points)
        return self.depth(x, self.eye) > self.depth(x, ~self.eye)

    def share(self, turns):
        """How much of the eyeball the open eye shows is still seen (0..1)."""
        if self.open is None:
            self.open = int(self.seen().sum())
        return int(self.seen(turns).sum()) / max(self.open, 1)

    def edges(self):
        """The eye's opening by columns: (x, y and z of the upper lid's margin, y of the lower lid's) arrays (n,), only
        the columns where it is open. The upper margin is the lid's own, under a brow's fold hanging over it."""
        x, eyeball, skin = self.points, self.depth(self.points, self.eye), self.depth(self.points, ~self.eye)
        w = self.weights[:, list(self.lids).index('upper')]
        lid = self.depth(x, ~self.eye & (w > 0) & (w >= BOUND * w.max(initial=0)))
        out, middle, fold = [], self.size[1] // 2, int(FOLD / PIXEL)
        for c in range(self.size[0]):
            rows = np.nonzero(eyeball[c] > skin[c])[0]
            if not len(rows):
                continue
            top = bottom = int(rows[np.argmin(np.abs(rows - middle))])
            while top + 1 < self.size[1] and eyeball[c, top + 1] > skin[c, top + 1]:
                top += 1
            while bottom > 0 and eyeball[c, bottom - 1] > skin[c, bottom - 1]:
                bottom -= 1
            if top + 1 == self.size[1] or bottom == 0 or not np.isfinite(skin[c, top + 1]):
                continue                        # (the eyeball's own end: nothing covers it)
            z = skin[c, top + 1]
            behind = np.nonzero(lid[c, top + 1:top + 1 + fold] >= eyeball[c, top + 1:top + 1 + fold])[0]
            if len(behind) and np.isfinite(lid[c, top + 1 + behind[0]]):
                top += int(behind[0])
                z = lid[c, top + 1]
            out.append(((c + 0.5) * PIXEL - BOX[0] + self.centre[0], (top + 1) * PIXEL - BOX[1] + self.centre[1], z,
                        bottom * PIXEL - BOX[1] + self.centre[1]))
        return np.array(out, np.float64).reshape(-1, 4).T


def _grids(pos, w, t):
    """[(indices into the triangles t, barycentric points (n, 3))] covering each triangle at STEP mm apart (closer where
    a lid's weight changes over it), triangles of a like size together."""
    if not len(t):
        return
    side = np.linalg.norm(pos[t] - pos[np.roll(t, 1, 1)], axis=2).max(1)
    change = (w[t].max(1) - w[t].min(1)).max(1)         # (a lid closes over ~14 mm)
    n = 2 ** np.ceil(np.log2(np.ceil((side + 14 * change) / STEP).clip(1, 64))).astype(int)
    for k in np.unique(n):
        i, j = np.meshgrid(np.arange(k + 1), np.arange(k + 1), indexing='ij')
        keep = i + j <= k
        a, b = i[keep] / k, j[keep] / k
        yield np.nonzero(n == k)[0], np.stack([1 - a - b, a, b], 1)


class Margin:
    """An upper lid's margin over its eye's opening (Eye.edges) and how much each place of it turns with the joint at
    `pivot` so that one turn of the joint closes the whole eye: at x, .weight(x), .place(x) = (y, z)."""

    def __init__(self, edges, pivot):
        x, y, z, low = edges
        self.x, self.y, self.z = x, _smoothed(x, y), _smoothed(x, z)
        down = np.maximum(self.y - _smoothed(x, low), 0) + OVERLAP
        for degrees in range(5, MOST_TURN + 1):
            a = np.radians(degrees)
            falls = self.y - (pivot[1] + (self.y - pivot[1]) * np.cos(a) - (self.z - pivot[2]) * np.sin(a))
            need = down / np.maximum(falls, 1e-6)
            if (need <= 1).mean() >= WIDEST:
                break
        self.degrees, self.share = degrees, np.clip(_smoothed(x, np.clip(need, 0, 1)), 0, 1)

    def weight(self, x):
        past = np.maximum(np.maximum(self.x[0] - x, x - self.x[-1]), 0)
        return np.interp(x, self.x, self.share) * np.clip(1 - past / CORNER, 0, 1)

    def place(self, x):
        return np.interp(x, self.x, self.y), np.interp(x, self.x, self.z)

    def distance(self, pos):
        """How far (mm) points are from the margin at their x."""
        y, z = self.place(pos[:, 0])
        past = np.maximum(np.maximum(self.x[0] - pos[:, 0], pos[:, 0] - self.x[-1]), 0)
        return np.sqrt((pos[:, 1] - y) ** 2 + (pos[:, 2] - z) ** 2 + (SIDEWAYS * past) ** 2)


def _smoothed(x, v):
    """v (n,) along x smoothed: at each x the line fitted to the values within SMOOTH of it (a mean would lift the ends
    of the arch a margin is)."""
    out = np.array(v, np.float64)
    for k in range(len(x)):
        near = np.abs(x - x[k]) <= SMOOTH
        if near.sum() >= 3:
            slope, middle = np.polyfit(x[near] - x[k], v[near], 1)
            out[k] = middle
    return out


def _local_share(x, own):
    """Each vertex's weight over the largest within SMOOTH along the lid: 1 on the source's margin, corners too."""
    most = np.where(np.abs(x[:, None] - x[None]) <= SMOOTH, own[None], 0).max(1)
    return own / np.maximum(most, 1e-6)


def parts(pos, t):
    """Each vertex's part of a mesh (its triangles' connected pieces; vertices at the same place are one)."""
    _, part = np.unique(np.round(pos, 3), axis=0, return_inverse=True)
    part = part.reshape(-1)
    while len(t):
        least = part[t].min(1)
        new = part.copy()
        for k in range(3):
            np.minimum.at(new, t[:, k], least)
        same = np.full(part.max() + 1, len(pos))         # (vertices of one place stay one part)
        np.minimum.at(same, part, new)
        new = same[part]
        if (new == part).all():
            break
        part = new
    return part


def _set(verts, joint, want, head):
    """verts (changed in place) with `want` (n,) of their weights on `joint`, their other joints sharing the rest (none:
    the joint `head`: Tekken 8's margins hang on the lid alone)."""
    joints, weights = np.array(verts['bones']), _weights(verts)
    own = (weights * (joints == joint)).sum(1)
    for k in np.nonzero(np.abs(want - own) > 1e-3)[0]:
        lid = joints[k] == joint
        at = int(np.argmax(np.where(lid, weights[k], -1))) if lid.any() else int(np.argmin(weights[k]))
        rest = weights[k] * ~lid
        rest[at] = 0
        if rest.sum() <= 0:
            free = (at + 1) % len(rest)
            joints[k, free], rest[free] = head, 1.0
        weights[k] = rest * (1 - want[k]) / rest.sum()
        weights[k, at], joints[k, at] = want[k], joint
        joints[k][weights[k] <= 0] = joints[k][int(np.argmax(weights[k]))]
    verts['bones'], verts['w'] = joints, weights


def _shelf(model, margin, pivot):
    """How wide (mm) a lid's own shelf is, from its margin to the fold over it, in the middle half of the eye: the
    farthest vertex that faces forward or up (0: none does)."""
    low, high = np.quantile([margin.x[0], margin.x[-1]], (0.25, 0.75))
    far = [0.0]
    for p in _polys(model):
        if p['materials'][0]['flags'] == EYE_FLAGS or _blended(p) or 'nrm' not in p['verts'].dtype.names:
            continue
        pos, up = np.asarray(p['verts']['pos'], np.float64), np.asarray(p['verts']['nrm'], np.float64)[:, 1]
        y, z = margin.place(pos[:, 0])
        radius = np.hypot(pos[:, 1] - pivot[1], pos[:, 2] - pivot[2])
        on = ((pos[:, 0] > low) & (pos[:, 0] < high) & (pos[:, 1] > y) & (up > FACING)
              & (radius > np.hypot(y - pivot[1], z - pivot[2]) - 0.5))
        d = margin.distance(pos)
        far.append(float(d[on & (d < FOLD)].max(initial=0)))
    return max(far)


def _face_out(verts, pivot, share):
    """verts (changed in place) with their normals (and tangents) turned `share` (n,) of the way to those of a ball
    round `pivot`."""
    if 'nrm' not in verts.dtype.names:
        return
    n = np.asarray(verts['nrm'], np.float64)[:, :3]
    out = np.asarray(verts['pos'], np.float64) - pivot
    out /= np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-9)
    new = n + share[:, None] * (out - n)
    new /= np.maximum(np.linalg.norm(new, axis=1, keepdims=True), 1e-9)
    axis, cos = np.cross(n, new), (n * new).sum(1, keepdims=True)
    for name in ('nrm', 'tan', 'bitan'):
        if name in verts.dtype.names:
            v = np.array(verts[name], np.float64)
            a = v[:, :3]
            # (the turn that takes n to new: a cos + axis x a + axis (axis . a) / (1 + cos))
            v[:, :3] = a * cos + np.cross(axis, a) + axis * (axis * a).sum(1, keepdims=True) / np.maximum(1 + cos, 1e-6)
            verts[name] = v


def _names(skel):
    return [n[4:] if n.startswith('cha:') else n for n in skel['names']]


def hang(model, skel):
    """Binds the upper lids of a model (nud.read's or nud.write's dict, its vertices' weights changed in place) as the
    notes above say -> {side: Margin}, {} for a face without eyes or lids TTT2 can turn. skel: bone.read's."""
    names, world, out = _names(skel), bone.world_matrices(skel), {}
    for side in SIDES:
        joints = ['%s_%s_Joint' % (side, n) for n in ('Eye', 'UwaMabuta', 'SitaMabuta')]
        if not all(n in names for n in joints):
            continue
        centre, upper, lower = (names.index(n) for n in joints)
        edges = Eye(model, world[centre][:3, 3], {'upper': upper, 'lower': lower}).edges()
        if edges.shape[1] < 8:
            continue
        pivot = world[upper][:3, 3]
        margin = out[side] = Margin(edges, pivot)
        shelf = _shelf(model, margin, pivot)
        line, reach = (LINE, REACH) if shelf < SHELF[0] else (SHELF[1], shelf + SHELF[2])
        for p in _polys(model):
            v = p['verts']
            own, held = _on(v, upper), _on(v, lower)
            if p['materials'][0]['flags'] == EYE_FLAGS or not (own > 0.02).any():
                continue
            pos = np.asarray(v['pos'], np.float64)
            y, z = margin.place(pos[:, 0])
            along, far = margin.weight(pos[:, 0]), margin.distance(pos)
            f = np.clip((far - line) / (reach - line), 0, 1)
            above = along * (1 - f * f * (3 - 2 * f))
            local = _local_share(pos[:, 0], own)
            if _blended(p) or p['materials'][0]['alpha_test']:
                want = above.copy()
                part = parts(v['pos'], _triangles(p))
                for k in np.unique(part[own > 0.02]):
                    of = part == k
                    if far[of].min() > ON_MARGIN:
                        continue                # (a brow: as the skin under it)
                    if np.ptp(pos[of, 0]) < CARD:
                        want[of] = along[of][int(np.argmin(far[of]))]
                    else:
                        want[of] = along[of] * local[of]
            else:
                radius = np.hypot(pos[:, 1] - pivot[1], pos[:, 2] - pivot[2])
                outside = (pos[:, 1] > y - 0.3) & (radius > np.hypot(y - pivot[1], z - pivot[2]) - 1.0)
                want = np.where(outside, above, along * local)
                near = np.abs(pos[:, 0] - world[centre][0, 3]) < BOX[0] + 6
                _face_out(v, pivot, ROUND * near * outside * np.clip(3 * above, 0, 1))
            near = np.abs(pos[:, 0] - world[centre][0, 3]) < BOX[0] + 6
            _set(v, upper, np.where(near & ~(held > own), want, own), skel['parent'][upper])
    return out


def eyes(model, skel):
    """[(an Eye of the model, {lid ('upper', 'lower'): its joint's name}, {lid: its joint's place (world)})]"""
    names, world, out = _names(skel), bone.world_matrices(skel), []
    for side in SIDES:
        eye, upper, lower = ('%s_%s_Joint' % (side, n) for n in ('Eye', 'UwaMabuta', 'SitaMabuta'))
        if not {eye, upper, lower} <= set(names):
            continue
        at = {'upper': names.index(upper), 'lower': names.index(lower)}
        e = Eye(model, world[names.index(eye)][:3, 3], at)
        if e.share({}) and e.open >= LEAST:
            out.append((e, {'upper': upper, 'lower': lower}, {k: world[j][:3, 3] for k, j in at.items()}))
    return out


def turns_to(share, eye, places, axis, slide, lower):
    """The degrees the upper lid of an Eye turns about the unit `axis` (sliding by `slide` mm with each) until no more
    than `share` of the eyeball is seen, or None. places: eyes'; lower: its lower lid's (rotation vector (degrees),
    slide (mm)) at a turn of the upper one's."""
    before = 1.0
    for degrees in range(2, MOST_TURN + 1, 2):
        r, moved = lower(degrees)
        angle = float(np.linalg.norm(r))
        turns = {'upper': (places['upper'], axis, degrees, slide * degrees)}
        if angle > 0 or np.any(moved):
            turns['lower'] = (places['lower'], r / max(angle, 1e-9), angle, moved)
        now = eye.share(turns)
        if now <= share:
            return degrees - 2 * (share - now) / max(before - now, 1e-9)
        before = now
    return None


def _reach(model, joint):
    """The most a model's vertices hang on `joint` (0..1): TTT2's lower lids 0.71, Tekken 8's 1."""
    return max([float(_on(p['verts'], joint).max(initial=0)) for p in _polys(model)
                if p['materials'][0]['flags'] != EYE_FLAGS and not _blended(p)] or [0.0])


def measure(model, skel, donor_model, donor, poses):
    """How a fighter's lids follow the donor's face animations: {'donor': the degrees the donor's upper lids turn to
    close its eyes, 'own': the fighter's, 'lower': the share of the donor's lower lids' motions its own take}, or None
    when either face has no eyes to measure. The lower lids are where the donor's animations have them as its eyes close
    (Lars's rise by 7 degrees and meet the upper ones at 43, Jun's give way by 5). model, donor_model: nud.read's; skel,
    donor: bone.read's; poses: the donor's lid joints' (face.lid_poses)."""
    reach = [max([_reach(m, _names(s).index(n)) for n in poses if 'Sita' in n and n in _names(s)] or [0.0])
             for m, s in ((donor_model, donor), (model, skel))]
    lower = min(reach[0] / max(reach[1], 1e-6), 1.0)

    def closing(m, s, target, posed):
        world, names, out = bone.world_matrices(s), _names(s), []
        for eye, joints, places in eyes(m, s):
            turn = world[s['parent'][names.index(joints['upper'])]][:3, :3]
            k = turns_to(target, eye, places, *posed(joints, turn))
            if k is not None:
                out.append(k)
        return float(np.mean(out)) if out else None

    def donors(joints, turn):
        (axis, slide), (rate, moved) = poses[joints['upper']], poses[joints['lower']]
        return turn @ axis, turn @ slide, lambda degrees: (turn @ rate * degrees, turn @ moved * degrees)
    theirs = closing(donor_model, donor, SHUT['donor'], donors)
    if theirs is None:
        return None

    def own(joints, turn):
        rate, moved = poses[joints['lower']]
        closed = (turn @ rate * theirs * lower, turn @ moved * theirs * lower)
        return np.array([1.0, 0, 0]), np.zeros(3), lambda degrees: closed
    mine = closing(model, skel, SHUT['own'], own)
    return None if mine is None else dict(own=mine, donor=theirs, lower=lower)


def follow(turns, share):
    """The rotation values (n, 3) (animation.py's compressed ones) of an upper lid whose donor's turn by `turns`
    (degrees, (n,)), closing ones positive; share: measure's."""
    k = np.minimum(np.asarray(turns, np.float64) / share['donor'], SQUEEZE) * share['own']
    # (local_rotation turns by -z about (cos x sin y, -sin x, cos x cos y): here +x)
    return np.stack([np.zeros(len(k)), np.full(len(k), np.pi / 2), -np.radians(k)], 1)
