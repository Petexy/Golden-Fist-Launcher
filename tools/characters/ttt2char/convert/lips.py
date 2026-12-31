"""An added fighter's open mouth: where the lips go as the jaw turns, fitted to its own face.

A mouth that is made from the sound (talk.py) is one number a frame, how far the jaw is open. What the lips do then
makes it a mouth or a hole. They were moved by the shares face.py uses to correct a scream for another jaw's place
(the whole lower lip 0.9 of the jaw's turn, the corners 0.6), and every added fighter's mouth opened as a square: a
straight, wide lower lip, and corners drawn down to its height (Leroy, whose lips are the widest, looked worst). It was
not their faces: the same shares squared the mouths of TTT2's own fighters too.

BY_JAW is what TTT2's fighters do in their 86 talking faces, the middle of 34 fighters by the jaw's turn: the middle of
the lower lip goes with the jaw and a little more, its sides less, but they ROLL about the way forward, by nearly as
much as the jaw turns: that bends the lip into a U; the corners stay up until the jaw is at 5 degrees and then follow
by a third; they come in and back a little. Tekken 7's own faces for its fighters' lines (127 of 17 fighters) do the same
within a millimetre.

What that makes of a face depends on where its corners rest and how its lips hang on the joints. TTT2's faces rest
with the corners a little low and Tekken 7's women's with them high: with BY_JAW alone those opened as a wedge, the
corners at the upper lip's height. Both games' animators move the corners by the face: from Leroy's, Geese's and
Negan's low ones they go up with the jaw (2.7 to 7.6 mm at 7 degrees), from Josie's and Claudio's high ones down (6.7
and 5.0). So measure() looks at the opening between the lips of the finished model from the front (Opening) and finds
the three corrections (Fit) with which it has the shape TTT2's have: WANTED, the middle of 255 pictures of 33 of its
fighters while they talk. TTT2's own Jin, Nina, Bryan and Lars need next to none.

Written for this project from the games' data (no third-party code).
"""
import collections

import numpy as np

from ..ttt2 import animation, bone, nud

MOUTH_FLAGS = 0x20A10099        # the material of teeth, tongue and throat (the templates')
LIP_REACH = 83.3                # mm from the jaw's joint to the lower lip in TTT2's fighters: BY_JAW is of a face this
                                # large, another's lips go by their own reach's share of it
# {joint: where it goes (mm; x: away from the middle, y: up, z: forward) with the jaw open 5 and 10 degrees, and its turn
# (degrees, a rotation vector) there}: the left side's, the right side mirrors it
BY_JAW = {
    'M_LipU_Joint': ((0.0, 1.6, 0.3), (0.0, 2.4, 0.3), (0.0, 0.0, 0.0), (0.0, 0.0, 0.0)),
    'L_LipU_Joint': ((0.2, 0.3, -0.5), (0.7, 0.3, -1.6), (0.0, 0.0, 0.0), (0.0, 0.0, 0.0)),
    'M_LipD_Joint': ((0.0, -7.4, -2.8), (0.0, -14.0, -6.0), (5.3, 0.0, 0.0), (10.5, 0.0, 0.0)),
    'L_LipD_Joint': ((0.0, -4.5, -3.2), (0.2, -10.5, -6.7), (5.3, 0.0, 5.1), (10.5, 0.0, 7.9)),
    'L_LipE_Joint': ((-1.1, -0.1, -1.3), (-1.0, -3.2, -5.0), (0.0, 0.0, 0.0), (0.0, 0.0, 0.0)),
}
JAW, SIDE, CORNER = 'Jaw_Joint', 'L_LipD_Joint', 'L_LipE_Joint'
# a face's own corrections of BY_JAW: mm the corners and the lower lip's sides go further down with each degree of the
# jaw, and the share of the sides' roll they have
Fit = collections.namedtuple('Fit', 'corner side roll')
AS_THEIRS = Fit(0.0, 0.0, 1.0)
LOOSE = Fit(0.35, 0.2, 0.6)     # how far from those a correction goes as easily as the shape is off by one of SPREADS
MOST = Fit((-0.4, 0.7), (-0.2, 0.4), (0.4, 2.0))
# the shape of an opening, seen from the front, by its own height and half its width: how far down its corners lie, how
# far up its lower edge is half and four fifths of the way out, how much of its rectangle it fills (an ellipse: 0.79)
Shape = collections.namedtuple('Shape', 'corner half out filled')
WANTED = Shape(0.46, 0.105, 0.29, 0.78)
SPREADS = Shape(0.22, 0.075, 0.15, 0.06)        # TTT2's own middle half's width
AT = (5.0, 9.0)                 # degrees: the jaw's turns it is measured at
COLUMNS = np.arange(-45, 45.01, 0.5)            # mm: the opening is looked at in these
NEAR = 60.0                     # mm: skin farther from the upper lip is not looked at
ON_LIPS = 0.3                   # a layer with vertices that hang on the lips by this share is the face's skin ...
FEWEST = 12                     # ... when it has so many
STEPS = 6                       # of the search


def _mirrored(name):
    return 'R' + name[1:]


def moves(degrees, fit=AS_THEIRS):
    """{lip joint: (where it goes (n, 3), mm in a face of LIP_REACH; its turn (n, 3), a rotation vector in degrees)} with
    the jaw open `degrees` (n,)."""
    d = np.atleast_1d(np.asarray(degrees, np.float64))[:, None]
    out = {}
    for name, (t5, t10, r5, r10) in BY_JAW.items():
        # (the curve through nothing at 0 and the two)
        t, r = (d * (4 * np.array(a) - b) / 10 + d * d * (np.array(b) - 2 * np.array(a)) / 50
                for a, b in ((t5, t10), (r5, r10)))
        if name == CORNER:
            t[:, 1:2] -= fit.corner * d
        elif name == SIDE:
            t[:, 1:2] -= fit.side * d
            r[:, 2] *= fit.roll
        out[name] = t, r
        if name[0] == 'L':
            out[_mirrored(name)] = t * (-1, 1, 1), r * (1, -1, -1)
    return out


def size(rest):
    """How large a face is against LIP_REACH; rest: {face joint: its place (3,)}."""
    return float(np.linalg.norm(rest['M_LipD_Joint'] - rest[JAW])) / LIP_REACH


def _names(skel):
    return [n[4:] if n.startswith('cha:') else n for n in skel['names']]


class Opening:
    """The opening between a face's lips as seen from the front. model: nud.read's; skel: bone.read's; rest: {face joint:
    its place at rest (3,)}."""

    def __init__(self, model, skel, rest):
        self.names, self.rest = _names(skel), {n: np.asarray(p, np.float64) for n, p in rest.items()}
        world = bone.world_matrices(skel)
        lips = [n for n in list(BY_JAW) + [_mirrored(n) for n in BY_JAW if n[0] == 'L'] if n in self.names]
        head = skel['parent'][self.names.index('M_LipU_Joint')]
        self.head, self.inverse, self.count = world[head], np.linalg.inv(world), len(self.names)
        self.lip = world[self.names.index('M_LipU_Joint')][:3, 3]
        self.layers, on = [], [self.names.index(n) for n in lips]
        for mesh in model['meshes']:
            for p in mesh['polys']:
                m, v = p['materials'][0], p['verts']
                if 'bones' not in (v.dtype.names or ()) or m['flags'] == MOUTH_FLAGS or m['src'] or m['dst'] or \
                        m['alpha_test']:
                    continue                            # (teeth and tongue; a beard, a mask's holes)
                w, bones = np.asarray(v['w'], np.float64), np.asarray(v['bones']).astype(int)
                w = w / np.maximum(w.sum(1, keepdims=True), 1e-9)
                if ((w * np.isin(bones, on)).sum(1) > ON_LIPS).sum() < FEWEST:
                    continue
                pos = np.asarray(v['pos'], np.float64)
                t = np.asarray(nud.strip_to_tris(np.asarray(p['indices']).astype(np.int64))).reshape(-1, 3)
                t = t[(np.linalg.norm(pos - self.lip, axis=1) < NEAR)[t].any(1)] if len(t) else t
                used, t = np.unique(t, return_inverse=True)
                self.layers.append((pos[used], w[used], bones[used], t.reshape(-1, 3)))

    def _posed(self, joints):
        """The skin's triangles (n, 3, 2) from the front, its joints moved: {name: (place (3,), turn (3, 3))}."""
        m = np.repeat(np.eye(4)[None], self.count, 0)
        for name, (t, R) in joints.items():
            k = self.names.index(name)
            local = np.eye(4)
            local[:3, :3], local[:3, 3] = R, t
            m[k] = self.head @ local @ self.inverse[k]
        out = [np.zeros((0, 3, 2))]
        for pos, w, bones, t in self.layers:
            a = m[bones][:, :, :2]
            x = ((np.einsum('vkij,vj->vki', a[..., :3], pos) + a[..., 3]) * w[..., None]).sum(1)
            out.append(x[t])
        return np.concatenate(out)

    def edges(self, joints):
        """(x (n,), the upper edge's height there (n,), the lower one's) of the opening with the joints moved, or None: the
        gap in the skin between the lips in the middle, and to both sides as far as it goes on."""
        a = self._posed(joints)
        b = np.roll(a, -1, axis=1)
        x0, x1, y0, y1 = a[..., :1], b[..., :1], a[..., 1:], b[..., 1:]
        hit = (np.minimum(x0, x1) <= COLUMNS) & (np.maximum(x0, x1) >= COLUMNS) & (np.abs(x1 - x0) > 1e-9)
        y = y0 + (COLUMNS - x0) / np.where(np.abs(x1 - x0) > 1e-9, x1 - x0, 1) * (y1 - y0)
        low, high = np.where(hit, y, np.inf).min(1), np.where(hit, y, -np.inf).max(1)
        between = float((self.head @ np.append((joints['M_LipU_Joint'][0] + joints['M_LipD_Joint'][0]) / 2, 1))[1])

        def gaps(c):
            on = np.isfinite(low[:, c])
            order = np.argsort(low[on, c])
            bottom, top = low[on, c][order], np.maximum.accumulate(high[on, c][order]) if on.any() else np.zeros(0)
            k = np.flatnonzero(bottom[1:] > top[:-1] + 0.05)
            return [(top[i], bottom[i + 1]) for i in k]
        middle = len(COLUMNS) // 2
        first = min(gaps(middle), key=lambda g: max(g[0] - between, between - g[1]), default=None)
        if first is None or not first[0] - 5 < between < first[1] + 5:
            return None
        found = {middle: first}
        for way in (1, -1):
            gap, c = first, middle + way
            while 0 <= c < len(COLUMNS):
                gap = max((g for g in gaps(c) if min(g[1], gap[1]) > max(g[0], gap[0])),
                          key=lambda g: min(g[1], gap[1]) - max(g[0], gap[0]), default=None)
                if gap is None:
                    break
                found[c], c = gap, c + way
        at = sorted(found)
        lower, upper = np.array([found[c] for c in at]).T
        return COLUMNS[at], upper, lower

    def shape(self, degrees, fit=AS_THEIRS):
        """The Shape of the mouth with the jaw open so far, or None when it is none to measure."""
        turned, scale = moves(degrees, fit), size(self.rest)
        joints = {}
        for name, (t, r) in turned.items():
            if name in self.names:
                joints[name] = self.rest[name] + scale * t[0], animation.turns(np.radians(r))[0]
        joints[JAW] = self.rest[JAW], animation.turns(np.radians([[float(degrees), 0, 0]]))[0]
        return shape(self.edges(joints))


def shape(edges):
    """The Shape of an opening's edges (Opening.edges'), None for one too small to have any."""
    if edges is None or len(edges[0]) < 20:
        return None
    x, upper, lower = edges
    middle, width = (x[0] + x[-1]) / 2, x[-1] - x[0]

    def at(y, out):
        """A height so far out (both sides' middle)."""
        return (np.interp(middle - out * width / 2, x, y) + np.interp(middle + out * width / 2, x, y)) / 2
    top, bottom = at(upper, 0.06), at(lower, 0.06)
    height = top - bottom
    if height < 1.0:
        return None
    area = float(((upper - lower)[1:] + (upper - lower)[:-1]) @ np.diff(x)) / 2
    return Shape((top - (at(upper, 1) + at(lower, 1)) / 2) / height, (at(lower, 0.5) - bottom) / height,
                 (at(lower, 0.8) - bottom) / height, area / (width * height))


def measure(model, skel, rest):
    """The Fit with which the mouth of a finished model (nud.read's, or NUD bytes) opens as TTT2's do; AS_THEIRS where
    its lips cannot be found. skel: bone.read's; rest: {face joint: its place at rest (3,)}."""
    if isinstance(model, (bytes, bytearray)):
        model = nud.read(model)
    names = _names(skel)
    if any(n not in names or n not in rest for n in (JAW, 'M_LipU_Joint', 'M_LipD_Joint', SIDE, CORNER)):
        return AS_THEIRS
    opening = Opening(model, skel, rest)

    def off(fit):
        """What is wrong with the mouth, each in its own spread: its shape at AT, and the corrections themselves."""
        shapes = [opening.shape(d, Fit(*fit)) for d in AT]
        if None in shapes:
            return None
        return np.concatenate([(np.array(s) - WANTED) / SPREADS for s in shapes] +
                              [(np.array(fit) - AS_THEIRS) / LOOSE])
    low, high = np.array(MOST).T
    fit, wrong, damped = np.array(AS_THEIRS), off(AS_THEIRS), 0.1
    for _ in range(STEPS if wrong is not None else 0):
        slopes = []
        for k, h in enumerate((0.05, 0.05, 0.15)):
            there = off(fit + h * np.eye(3)[k])
            slopes.append(np.zeros(len(wrong)) if there is None else (there - wrong) / h)
        J = np.stack(slopes, 1)
        new = np.clip(fit - np.linalg.solve(J.T @ J + damped * np.eye(3), J.T @ wrong), low, high)
        there = off(new)
        if there is not None and there @ there < wrong @ wrong:
            fit, wrong, damped = new, there, damped / 3
        else:
            damped *= 5
    return Fit(*(float(round(v, 3)) for v in fit))
