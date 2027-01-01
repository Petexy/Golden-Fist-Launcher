"""Tekken Tag Tournament 2's hats, masks, ears, hairstyles and hair accessories on an added fighter: wardrobe.py's part
for the head (slots 0 to 4 of the game's customization).

The title makes these for its own fighters' heads: a hat is one Instance of two Groups, the hat and the fighter's own
hair cut to go under it; ears and a siren are common models put on the hair by an Offset; a hairstyle is a common model
on the head's bones with springs of its own, which takes the place of the fighter's hair. An added fighter takes its
donor's (the women Jun's, the men Lars's), and the two heads differ in shape, hair and hairline. So here:

  HeadMap    carries a point of the donor's head to the same place on the fighter's (measured: most skulls within 1 to
             2 mm); a head that is not a person's in shape (MAP_ERROR) gets no items at all.
  hats       are carried so, and the fighter's OWN hair goes under them: pressed towards the skull inside the hat (Hat,
             under_hat), as it is below the rim, where it still swings. What of its own hangs on the head and would come
             through the hat is left out (things_left).
  on the hair (ears, sirens, tiaras): the hair stays, the item sits as high over it as it sat over the donor's (seated).
  hairstyles lie as far from this skin as from the donor's and nowhere under it (hug, over_skin), start in the fighter's
             own hair colour (shop_colour), and hide its hair by its mesh's name (hides: the title hides every mesh
             whose name holds a Hide's ObjectName, the body's too).
  the scalp  of a Tekken 7 or 8 head is painted in its hair's colour down to the brows: under the title's hairlines a
             skin is drawn over it (bare_scalp).

With nothing worn on the head nothing changes: the body's files stay as they were, all of this is new items and parts.
Everything is read from the player's own game by these rules; nothing of it is in the source."""
import copy
import hashlib
import re

import numpy as np

from ..ttt2 import bone as bonefile, bxml, nud as nudfile, nut as nutfile
from ..ttt2.archive import member_key
from . import itemdb, strips

DIRECTIONS = 6000                   # the directions a head is looked at from its middle (2.6 degrees apart)
HEAD_JOINT = 'ATAMA_Joint'
HEAD_BONES = ('ATAMA_jnt', 'ATAMA_jnt_assist')      # the head's own bones; the skin of a hat hangs on the second
BROW_JOINT, EYE_JOINT = 'R_Mayu3_Joint', 'R_Eye_Joint'


# ------------------------------------------------------------------------------------------------ directions
def sphere(n=DIRECTIONS):
    """n directions spread evenly (a spiral from pole to pole)."""
    k = np.arange(n) + 0.5
    y = 1 - 2 * k / n
    turn = np.pi * (1 + 5 ** 0.5) * k
    r = np.sqrt(1 - y * y)
    return np.stack([np.cos(turn) * r, y, np.sin(turn) * r], 1)


SPHERE = sphere()
SPACING = float(np.sqrt(4 * np.pi / DIRECTIONS))


def triangles(polys):
    """The corners (n, 3, 3) of the polygons' triangles."""
    out = []
    for p in polys:
        ix = np.asarray(p['indices']).astype(np.int64)
        v = p['verts']['pos'].astype(np.float64)
        t = strip_triangles(ix)
        if len(t):
            out.append(v[t])
    return np.concatenate(out) if out else np.zeros((0, 3, 3))


def strip_triangles(ix):
    """The triangles (n, 3) of a strip with restarts (0xFFFF), each with its strip's winding."""
    if len(ix) < 3:
        return np.zeros((0, 3), np.int64)
    ix = np.asarray(ix).astype(np.int64)
    t = np.stack([ix[:-2], ix[1:-1], ix[2:]], 1)
    cut = np.flatnonzero(ix == 0xFFFF)
    start = np.zeros(len(ix), np.int64)
    start[cut] = cut + 1
    start = np.maximum.accumulate(start)[:-2]
    odd = (np.arange(len(t)) - start) % 2 == 1
    t[odd] = t[odd][:, [1, 0, 2]]
    ok = (t != 0xFFFF).all(1) & (t[:, 0] != t[:, 1]) & (t[:, 1] != t[:, 2]) & (t[:, 0] != t[:, 2])
    return t[ok]


def rays(tris, centre, directions=SPHERE, far=True, beyond=None):
    """How far from `centre` the surface `tris` lies in each direction: its farthest (or nearest) point there, nan
    where there is none. beyond: only points farther than this (one number per direction) count."""
    out = np.full(len(directions), -np.inf if far else np.inf)
    if len(tris):
        t = tris - centre
        mid = t.mean(1)
        size = np.linalg.norm(mid, axis=1)
        reach = np.linalg.norm(t - mid[:, None], axis=2).max(1)
        # a triangle is met only by directions within its own angle of its middle
        cos = np.where(size > reach * 1.02, np.sqrt(np.clip(1 - (reach / np.maximum(size, 1e-9)) ** 2, 0, 1)), -1.0)
        for k in range(0, len(t), 2000):
            part = slice(k, k + 2000)
            near = (mid[part] / np.maximum(size[part], 1e-9)[:, None]).astype(np.float32) @ \
                directions.T.astype(np.float32)
            i, j = np.nonzero(near >= (cos[part] - 1e-3)[:, None])
            a, b, c = t[part][i, 0], t[part][i, 1], t[part][i, 2]
            d = directions[j]
            e1, e2 = b - a, c - a
            h = np.cross(d, e2)
            det = (e1 * h).sum(1)
            ok = np.abs(det) > 1e-9
            inv = np.where(ok, 1 / np.where(ok, det, 1), 0)
            u = -(a * h).sum(1) * inv
            q = np.cross(-a, e1)
            v = (d * q).sum(1) * inv
            r = (e2 * q).sum(1) * inv
            hit = ok & (u >= -1e-6) & (v >= -1e-6) & (u + v <= 1 + 1e-6) & (r > (0 if beyond is None else beyond[j]))
            (np.maximum if far else np.minimum).at(out, j[hit], r[hit])
    out[~np.isfinite(out)] = np.nan
    return out


CELLS = (180, 360)                  # the table of _near: heights and turns, about 1 degree each
_TABLE = []


def _near(way, count):
    """The numbers of the `count` directions of the SPHERE nearest to each of `way` (unit vectors), and their cosines:
    of the 16 nearest to the middle of the table's cell it lies in (2.6 degrees from one direction to the next)."""
    if not _TABLE:
        up = np.pi * (np.arange(CELLS[0]) + 0.5) / CELLS[0]
        turn = 2 * np.pi * (np.arange(CELLS[1]) + 0.5) / CELLS[1]
        up, turn = (a.reshape(-1) for a in np.meshgrid(up, turn, indexing='ij'))
        middle = np.stack([np.sin(up) * np.sin(turn), np.cos(up), np.sin(up) * np.cos(turn)], 1).astype(np.float32)
        _TABLE.append(np.concatenate([np.argpartition(-(middle[k:k + 4000] @ SPHERE.T.astype(np.float32)), 16,
                                                      axis=1)[:, :16] for k in range(0, len(middle), 4000)]))
    way = np.asarray(way, np.float64)
    row = np.clip((np.arccos(np.clip(way[:, 1], -1, 1)) / np.pi * CELLS[0]).astype(int), 0, CELLS[0] - 1)
    column = (np.arctan2(way[:, 0], way[:, 2]) / (2 * np.pi) * CELLS[1]).astype(int) % CELLS[1]
    column = np.where(np.arctan2(way[:, 0], way[:, 2]) < 0, (column - 1) % CELLS[1], column)
    found = _TABLE[0][row * CELLS[1] + column]
    cosine = np.einsum('nkj,nj->nk', SPHERE[found], way)            # (32 bits lose the smallest angles)
    order = np.argsort(-cosine, axis=1)[:, :count]
    return np.take_along_axis(found, order, 1), np.take_along_axis(cosine, order, 1)


def sample(values, directions, count=4):
    """`values` at the SPHERE's directions, at `directions` (nan where most of the nearest are)."""
    if not len(directions):
        return np.empty((0,) + values.shape[1:])
    i, near = _near(directions, count)
    w = 1 / (np.arccos(np.clip(near, -1, 1)) + 1e-3) ** 2
    got = values[i]
    there = np.isfinite(got)
    w = w * there
    mean = (np.where(there, got, 0) * w).sum(1) / np.maximum(w.sum(1), 1e-12)
    return np.where(there.sum(1) * 2 >= count, mean, np.nan)


def smooth(values, width, at=SPHERE):
    """`values` (nan: none) at the SPHERE's directions blended over `width` radians, at the directions `at`."""
    there = np.isfinite(values)
    out = np.empty(len(at))
    grid = SPHERE[there].T.astype(np.float32)
    v = values[there].astype(np.float32)
    for k in range(0, len(at), 2000):
        w = np.exp((at[k:k + 2000].astype(np.float32) @ grid - 1) / width ** 2)
        out[k:k + 2000] = (w @ v) / np.maximum(w.sum(1), 1e-30)
    return out


def nearest(way):
    """The number of the SPHERE's direction nearest to each."""
    return _near(way, 1)[0][:, 0] if len(way) else np.zeros(0, np.int64)


def polar(points, centre):
    """-> directions, distances of points from centre."""
    p = np.asarray(points, np.float64) - centre
    r = np.linalg.norm(p, axis=1)
    return p / np.maximum(r, 1e-9)[:, None], r


# ------------------------------------------------------------------------------------------------ a head
class NoSkull(ValueError):
    """The face mesh has no skin where a person's skull is (Azazel: a helm of horn from the brows on)."""


class Head:
    """A head's skull as hats and hair need it.

    face: its face mesh; joints: {bone name: place}. The skin is the face mesh's polygon with the most vertices (the
    others are the eyes, the lashes, the mouth). Measured from the head joint: the crown, the forehead, the back and
    the sides above the brows, the top of the ears; `centre` lies in the middle of the skull a finger over the ears,
    `skull` is how far its surface is from there in each direction of the SPHERE (at the sides the nearest surface:
    the head behind the ear)."""

    def __init__(self, face, joints):
        skin = max(face['polys'], key=lambda p: len(p['verts']))
        self.tris = triangles([skin])
        points = skin['verts']['pos'].astype(np.float64)
        joint = joints[HEAD_JOINT]
        self.joint = joint
        p = points - joint
        self.brow = joints[BROW_JOINT][1] - joint[1]
        above = p[p[:, 1] > self.brow + 15]
        side = p[(np.abs(p[:, 2]) < 45) & (p[:, 1] < self.brow + 20) & (p[:, 1] > self.brow - 75)]
        if not len(above) or not len(side):
            raise NoSkull('no skin %s the brows' % ('beside' if len(above) else 'over'))
        self.crown = p[:, 1].max()
        self.front, self.back = above[:, 2].max(), above[:, 2].min()
        self.half = np.abs(above[:, 0]).max()
        wide = np.abs(side[:, 0])
        ear = side[wide > wide.max() - 6]
        self.ear = np.array([wide.max(), ear[:, 1].max(), ear[:, 2].mean()])
        self.centre = joint + np.array([0.0, self.ear[1] + 20, (self.front + self.back) / 2])
        far, near = rays(self.tris, self.centre), rays(self.tris, self.centre, far=False)
        front = SPHERE[:, 2] > 0.45
        self.skull = np.where(front, far, near)
        self.outer = far

    def face_side(self, directions, distances=None):
        """Which directions look at the face below the brows, or at the neck's opening."""
        low = directions[:, 1] < (self.brow + self.joint[1] - self.centre[1] + 6) / 110.0
        return low & (directions[:, 2] > 0.35)


class Landing:
    """How far along each direction from the wearer's head's middle something has to go that was made for one surface
    and lies on another now: `mapped` the points of the first surface where a map puts them, `surface` the second's
    distance per direction of the SPHERE, `use(directions)` which of them say anything. Blended over `width` radians,
    and over `wide` where nothing was measured near."""

    def __init__(self, mapped, surface, centre, width, wide, use=None):
        self.centre = centre
        way, r = polar(mapped, centre)
        rest = sample(surface, way) - r
        ok = np.isfinite(rest) & (True if use is None else use(way))
        self.raw = np.full(DIRECTIONS, np.nan)
        self.raw[nearest(way[ok])] = rest[ok]
        near = smooth(self.raw, width)
        known = smooth(np.where(np.isfinite(self.raw), 1.0, 0.0), width)
        f = np.clip(known / max(known.max(), 1e-9) * 3, 0, 1)
        self.rest = near * f + smooth(self.raw, wide) * (1 - f)

    def __call__(self, points):
        way, _ = polar(points, self.centre)
        return points + way * sample(self.rest, way)[:, None]


class HeadMap:
    """Moves what was made for one head onto another: as the skull's height, width and depth differ, then along each
    direction from its middle by what is left (Landing), so a cap sits as high over the skull as it did. `hug` lays
    what lies on the skin exactly as far from it as it lay on the first head's."""
    BLEND, WIDE = 0.14, 0.45            # radians (Landing)
    CLOSE = 15.0                        # mm from the skin within which hug takes hold
    LEAST = 0.8                         # mm hair stays over the skin that lay over it

    def __init__(self, source, target):
        self.source, self.target = source, target
        up = (target.crown + target.joint[1] - target.centre[1]) / (source.crown + source.joint[1] - source.centre[1])
        self.scale = np.array([target.half / source.half, up,
                               (target.front - target.back) / (source.front - source.back)])
        there = np.isfinite(source.skull) & ~source.face_side(SPHERE) & (SPHERE[:, 1] > -0.75)
        self.landing = Landing(self._plain(source.centre + SPHERE[there] * source.skull[there][:, None]),
                               target.skull, target.centre, self.BLEND, self.WIDE, lambda way: ~target.face_side(way))

    def error(self):
        """mm by which the blended map misses the target's skull (95 % of it lies nearer)."""
        ok = np.isfinite(self.landing.raw)
        return float(np.percentile(np.abs(self.landing.raw - self.landing.rest)[ok], 95))

    def _plain(self, points):
        p = np.asarray(points, np.float64) - self.source.centre
        k = np.broadcast_to(self.scale, p.shape).copy()
        k[:, 1] = np.where(p[:, 1] > 0, k[:, 1], 1.0)
        return self.target.centre + p * k

    def __call__(self, points):
        return self.landing(self._plain(points))

    def hug(self, points, lift=0.0):
        """As called, and what lay within CLOSE of the first skull as far from the second, plus `lift` (mm)."""
        way, r = polar(points, self.source.centre)
        over = r - sample(self.source.skull, way)
        out = self(points)
        way, r = polar(out, self.target.centre)
        there = sample(self.target.skull, way)
        f = np.clip(1.5 - np.abs(over) / self.CLOSE * 1.5, 0, 1)
        f = np.where(np.isfinite(over) & np.isfinite(there), f, 0)
        to = there + np.where(over > -0.5, np.maximum(over, self.LEAST) + lift, over)
        return self.target.centre + way * np.where(f > 0, r + (to - r) * f, r)[:, None]


LIFT = 0.5                          # mm the title's hair is put further out over a scalp with skin drawn on it
                                    # (SCALP_OUT)
OVER = 0.25                         # mm its faces stay over the skin
REACH = 0.2                         # radians round a place where they do not within which its points go out: a face's
                                    # corners (16 mm; with 11 the corners of the flattest caps' faces stayed)
NAPE_DEEP = 8.0                     # mm hair may lie in the skin at the nape and is still brought out
PUSHED = 2.5                        # mm they go out at most (an upright face at a lock's root is never over it)


EDGE = 10.0                         # mm: an edge that lies along the skin is not longer than this
ALONG = (-1.0, 4.0)                 # mm over the skin its ends lie then


def between(v, w):
    """The vertices halfway between the vertices v and w (arrays of the same layout)."""
    out = v.copy()
    for name in v.dtype.names:
        if name in ('bones', 'w'):
            continue
        a, b = v[name].astype(np.float64), w[name].astype(np.float64)
        mean = (a + b) / 2
        if name in ('nrm', 'tan', 'bitan'):         # (as long as they were; the fourth number is a sign)
            size = np.linalg.norm(mean[:, :3], axis=1, keepdims=True)
            mean[:, :3] *= np.linalg.norm(a[:, :3], axis=1, keepdims=True) / np.maximum(size, 1e-9)
            mean[:, 3:] = a[:, 3:]
        out[name] = np.round(mean) if v[name].dtype.kind in 'ui' else mean
    if 'bones' in v.dtype.names:
        many = v['bones'].shape[1]
        for i in range(len(v)):
            share = {}
            for x in (v[i], w[i]):
                for bone, weight in zip(x['bones'].tolist(), x['w'].tolist()):
                    if weight > 0:
                        share[bone] = share.get(bone, 0.0) + weight
            best = sorted(share.items(), key=lambda kv: -kv[1])[:many]
            total = sum(weight for _, weight in best) or 1.0
            out['bones'][i] = [bone for bone, _ in best] + [0] * (many - len(best))
            out['w'][i] = [weight / total for _, weight in best] + [0.0] * (many - len(best))
    return out


def divided(poly, along):
    """The polygon with every edge longer than EDGE that lies along the skin halved until none is: the title's caps are
    cut from the donor's own head with faces of up to 34 mm, which lie on his skin all over and 6 mm inside another's
    although their corners are over it. along(points) -> which points lie on the donor's skin. Whether an edge is halved
    depends on where its ends lie alone: faces that share one stay joined."""
    t = strip_triangles(poly['indices'])
    verts = poly['verts']
    for _ in range(4):
        pos = verts['pos'].astype(np.float64)
        on = along(pos)
        edges = np.sort(np.stack([t, np.roll(t, -1, 1)], 2), 2)
        far = np.linalg.norm(pos[edges[..., 0]] - pos[edges[..., 1]], axis=2) > EDGE
        cut = far & on[edges[..., 0]] & on[edges[..., 1]]
        if not cut.any():
            break
        new, at = np.unique(edges[cut], axis=0, return_inverse=True)
        middle = np.full(t.shape, -1)
        middle[cut] = len(verts) + at.reshape(-1)
        verts = np.concatenate([verts, between(verts[new[:, 0]], verts[new[:, 1]])])
        out = [t[~cut.any(1)]]
        for turn in range(3):               # (each case once, turned so that its first edges are the halved ones)
            a, b, c = (t[:, (turn + k) % 3] for k in range(3))
            x, y, z = (middle[:, (turn + k) % 3] for k in range(3))
            one = (x >= 0) & (y < 0) & (z < 0)
            two = (x >= 0) & (y >= 0) & (z < 0)
            out += [np.stack(f, 1) for f in ((a[one], x[one], c[one]), (x[one], b[one], c[one]),
                                             (x[two], b[two], y[two]), (a[two], x[two], y[two]),
                                             (a[two], y[two], c[two]))]
        a, b, c = t.T
        x, y, z = middle.T
        whole = (x >= 0) & (y >= 0) & (z >= 0)
        out += [np.stack([p[whole] for p in f], 1) for f in ((a, x, z), (x, b, y), (z, y, c), (x, y, z))]
        t = np.concatenate(out)
    if len(verts) == len(poly['verts']):
        return poly
    return dict(poly, verts=verts, indices=np.asarray(strips.stripify(t), np.int64))


def over_skin(tris, skin, centre):
    """How far the points of a hairstyle (its triangles (n, 3, 3), fitted) have to go out from the head's middle for its
    faces to stay OVER the skin (`skin`: per direction of the SPHERE, nan where there is none): -> f(points) -> points.
    The title's flattest caps have faces of 20 mm: their corners were over a rounder skull, their middles under it. At
    the nape the skin goes on past the face mesh's edge, which flares out over the neck: hair hung up to NAPE_DEEP in
    it there. (Behind the ears the title's own hair lies under the skin.)"""
    near = SPHERE @ SPHERE.T > np.cos(REACH)
    nape = (SPHERE[:, 2] < -0.1) & (np.abs(SPHERE[:, 0]) < 0.8) & (SPHERE[:, 1] > -0.85) & (SPHERE[:, 1] < -0.45)
    there, open_ = np.isfinite(skin) & (SPHERE[:, 1] > -0.85), nape & ~np.isfinite(skin)
    if there.any() and open_.any():
        skin = skin.copy()
        skin[open_] = skin[there][(SPHERE[open_] @ SPHERE[there].T).argmax(1)]
    seen = (SPHERE[:, 1] > -0.2) | (SPHERE[:, 2] < -0.1) & (np.abs(SPHERE[:, 0]) < 0.8) & (SPHERE[:, 1] > -0.85)
    deep = np.where(nape, NAPE_DEEP, 3.0)
    out = np.zeros(len(SPHERE))

    def moved(points):
        way, r = polar(points, centre)
        at = sample(skin, way)
        close = np.isfinite(at) & (r < at + 8) & (r > at - 1 - deep[nearest(way)])
        return centre + way * (r + np.where(close, sample(out, way), 0))[:, None]
    for _ in range(4):
        now = rays(moved(tris.reshape(-1, 3)).reshape(-1, 3, 3), centre)
        lack = np.where(np.isfinite(now) & np.isfinite(skin) & (now > skin - deep) & seen,
                        np.maximum(skin + OVER - now, 0), 0)
        if lack.max() < 0.02:
            break
        out = np.minimum(out + np.array([lack[n].max() for n in near]), np.where(nape, NAPE_DEEP, PUSHED))
    return moved


# ------------------------------------------------------------------------------------------------ hair under a hat
NECK = 80.0                         # mm from the head's middle where the open neck counts as closed
INSIDE = 2.0                        # mm the pressed hair stays inside a hat
FREE = 0.55                         # the share of the room under a hat the hair fills as it is, before it is pressed
OPENING = 1.1                       # how fast the room grows below a hat's rim (mm out per mm from the rim)
OPENS = 0.55                        # .. and how far from the rim (radians) it is limited at all
HIDDEN = 0.16                       # radians inside the rim from where on what lies under a hat is never seen
HELD = 12.0                         # mm of pressing from which on hair hangs on the head bone alone
PULL = 60.0                         # mm hair just below a hat's rim is drawn in at most, ever less towards OPENS
SNUG = 45.0                         # mm over the skull within which a hat hides what is under it (a brim does not)
TAIL = 150.0                        # mm a lock would have to be pressed from which on it is moved below the rim, whole
TURNS = (0, 20, 40, 60)             # degrees it is turned down at its root, the first that clears the hat
STRAY = 12.0                        # mm out of the hat from which those of its points are pressed all the same (what
                                    # only crosses the hat's shell is the tail coming out of it)
CLEARS = 0.01                       # the share of such a lock that may still cross the hat then


class Hat:
    """The room under a hat (its triangles, in the wearer's pose) over a head: `room`, in each direction of the
    SPHERE, how far from the head's middle hair may reach, inf where nothing holds it; `deep`, whether a direction lies
    HIDDEN inside the rim. `share` of the directions above that it closes, and `low` of those round the head right over
    the ears (77 % and more by the title's hats, none by its crown, which sits on top)."""

    def __init__(self, tris, head):
        # (many hats are closed below by a plate that lies in the head: only what is outside the skull holds hair)
        inner = rays(tris, head.centre, far=False, beyond=np.where(np.isfinite(head.skull), head.skull, NECK) - 6)
        self.inner = inner
        covered = np.isfinite(inner)
        self.covered = covered
        self.share = float(covered[SPHERE[:, 1] > 0.6].mean())
        self.low = float(covered[(SPHERE[:, 1] > 0.1) & (SPHERE[:, 1] < 0.5) & (SPHERE[:, 2] < 0.35)].mean())
        room = np.full(DIRECTIONS, np.inf)
        self.angle = np.where(covered, 0.0, np.inf)     # (radians from the nearest direction the hat closes)
        ball = np.arange(DIRECTIONS)
        over = np.flatnonzero(covered)
        self.deep = np.zeros(DIRECTIONS, bool)
        if len(over):
            limit = np.maximum(inner[over] - INSIDE, 1.0)
            points = SPHERE.astype(np.float32)
            out = np.flatnonzero(~covered)
            for k in range(0, DIRECTIONS, 1000):
                part = ball[k:k + 1000]
                angle = np.arccos(np.clip(points[part] @ points[over].T, -1, 1))
                wide = np.where(angle < OPENS, limit[None] * (1 + OPENING * np.maximum(angle - SPACING, 0)), np.inf)
                room[part] = wide.min(1)
                self.angle[part] = np.where(covered[part], 0.0, angle.min(1))
                if len(out):
                    self.deep[part] = np.arccos(np.clip((points[part] @ points[out].T).max(1), -1, 1)) > HIDDEN
                else:
                    self.deep[part] = True
            self.deep &= covered & (inner < np.where(np.isfinite(head.skull), head.skull, NECK) + SNUG)
        self.room = room


def pressed(r, skull, room):
    """The distance r of a hair point, its skull's there and the room -> where it goes: unchanged in the FREE share
    of the room, then ever nearer to the hat."""
    room = np.maximum(room - skull, 0.6)
    x = np.maximum(r - skull, 0) / room
    y = np.where(x > FREE, FREE + (1 - FREE) * (1 - np.exp(-(x - FREE) / (1 - FREE))), x)
    held = np.isfinite(room)
    return np.where((r > skull) & held, skull + y * np.where(held, room, 0), r)


def under(points, hat, head):
    """Where hair goes under a hat (points -> points, and how far each went): inside it where the hat closes its
    direction; below the rim less and less, PULL at most: what hangs there far from the head is not in the hat."""
    way, r = polar(points, head.centre)
    skull = sample(head.skull, way)
    to = pressed(r, np.where(np.isfinite(skull), skull, 0), _least(hat.room, way))
    angle = hat.angle[nearest(way)]
    most = np.where(angle > 0, PULL * np.clip(1 - angle / OPENS, 0, 1) ** 2, np.inf)
    to = np.maximum(to, r - most)
    return head.centre + way * to[:, None], r - to


def chains(bon):
    """Per bone of the skeleton the bone its chain starts with (the first below the head's own), -1 for the others."""
    names = [_short(n) for n in bon['names']]
    out = np.full(len(names), -1)
    for i, parent in enumerate(bon['parent']):
        if parent < 0 or names[i] in HEAD_BONES or not names[i].startswith('OPT'):
            continue
        out[i] = out[parent] if out[parent] >= 0 else i
    return out


class Turn:
    """Where a tail goes as a whole: turned by `turn` (3x3) about its root `start`, which goes to `goal`."""

    def __init__(self, turn, start, goal):
        self.turn, self.start, self.goal = turn, start, goal

    def __call__(self, points):
        return (points - self.start) @ self.turn.T + self.goal


def turned_down(angle, out):
    """The rotation (3x3) by `angle` that takes the horizontal direction `out` down."""
    axis = np.cross(out, (0.0, -1.0, 0.0))
    k = np.array([[0, -axis[2], axis[1]], [axis[2], 0, -axis[0]], [-axis[1], axis[0], 0]])
    return np.eye(3) + np.sin(angle) * k + (1 - np.cos(angle)) * k @ k


def crossing(points, hat, head, by=-INSIDE):
    """Which points lie farther out than `by` (mm) over the hat's inner side."""
    way, r = polar(points, head.centre)
    inner = hat.inner[nearest(way)]
    return np.isfinite(inner) & (r > inner + by)


def tails(meshes, hat, head, bon):
    """The locks that stand far out of the head where the hat is (a tail tied high at the side): {root bone: its Turn,
    down along the head and, where that is not enough, turned down as well, until it hangs free below the rim; None
    where it never does}. Pressed into the hat they were flat sticks out of its rim."""
    root, world = chains(bon), bonefile.world_matrices(bon)
    points, of = [], []
    for v in (p['verts'] for m in meshes for p in m['polys']):
        if 'bones' in v.dtype.names and len(v):
            k = root[np.minimum(v['bones'].astype(np.int64), len(root) - 1)]
            w = v['w'].astype(np.float64)
            best = w.argmax(1)
            i = np.arange(len(v))
            points.append(v['pos'].astype(np.float64))
            of.append(np.where(w[i, best] > 0, k[i, best], -1))
    if not points:
        return {}
    points, of = np.concatenate(points), np.concatenate(of)

    def places(start):
        way, r = polar(start[None], head.centre)
        over = r[0] - sample(head.skull, way)[0]
        for down in np.arange(10.0, 170.0, 10.0):
            goal = start - (0, down, 0)
            way, r = polar(goal[None], head.centre)
            skull = sample(head.skull, way)[0]
            if not np.isfinite(skull):
                return
            yield head.centre + way[0] * (skull + (over if np.isfinite(over) else 5.0))
    out = {}
    for k in np.unique(of[of >= 0]):
        p = points[of == k]
        cross = crossing(p, hat, head)
        if not cross.any() or under(p[cross], hat, head)[1].max() < TAIL:
            continue
        start = world[k][:3, 3]
        level = (start - head.centre) * (1, 0, 1)
        level = level / max(np.linalg.norm(level), 1e-6)
        out[int(k)] = next((turn for angle in TURNS for turn in
                            (Turn(turned_down(np.radians(angle), level), start, goal) for goal in places(start))
                            if crossing(turn(p), hat, head).mean() <= CLEARS), None)
    return out


def under_hat(meshes, hat, head, bone, bon):
    """The fighter's own hair `meshes` (changed in place) under a hat: tails that stand out where the hat is go below
    its rim whole; every other point goes inside the hat or stays (under). What is moved into the hat hangs on the head
    bone (index `bone`) and no longer on its spring bones: they would swing it through the hat. Triangles HIDDEN inside
    the rim are left out, and a tail with no room below it. -> (meshes, {root bone: its chain's Turn})."""
    moved = tails(meshes, hat, head, bon)
    root = chains(bon)
    kept = []
    for mesh in meshes:
        polys = []
        for poly in mesh['polys']:
            v = poly['verts']
            p = v['pos'].astype(np.float64)
            tail, gone = np.zeros(len(v)), np.zeros(len(v), bool)
            if 'bones' in v.dtype.names and moved:
                w = v['w'].astype(np.float64)
                k = root[np.minimum(v['bones'].astype(np.int64), len(root) - 1)]
                was = p
                for bone_, turn in moved.items():
                    share = (w * (k == bone_)).sum(1)
                    tail = np.maximum(tail, share)
                    if turn is None:
                        gone |= share > 0.5
                        continue
                    p = p + share[:, None] * (turn(was) - was)
                    for name in ('nrm', 'tan', 'bitan'):
                        if name in v.dtype.names:
                            n = v[name][:, :3].astype(np.float64)
                            v[name][:, :3] = n + share[:, None] * (n @ turn.turn.T - n)
            to, far = under(p, hat, head)
            # (a tail's own points are not pressed as well, but for the single hairs that stick out of the hat)
            whole = np.where(crossing(p, hat, head, STRAY), 0.0, np.clip(tail * 2 - 0.5, 0, 1))
            v['pos'] = p * whole[:, None] + to * (1 - whole)[:, None]
            at = nearest(polar(p, head.centre)[0])
            f = np.maximum(np.clip(far / HELD, 0, 1), np.where(hat.covered[at], 1.0, 0.0)) * (1 - whole)
            _hold(v, f, bone)
            t = strip_triangles(poly['indices'])
            t = t[~(hat.deep[at] & (whole < 0.5))[t].all(1) & ~gone[t].any(1)]
            if len(t):
                polys.append(_cut(poly, t))
        if polys:
            kept.append(dict(mesh, polys=polys))
    return kept, {k: turn for k, turn in moved.items() if turn is not None}


def _least(values, way, count=4):
    """The least of `values` at the `count` directions of the SPHERE nearest to each."""
    return values[_near(way, count)[0]].min(1) if len(way) else np.empty(0)


def _hold(v, share, bone):
    """Gives `share` (0..1 per vertex) of each vertex's weight to `bone`."""
    if 'bones' not in v.dtype.names:
        return
    bones, w = v['bones'].astype(np.int64), v['w'].astype(np.float64)
    w = w / np.maximum(w.sum(1, keepdims=True), 1e-9)
    w = w * (1 - share)[:, None]
    slots = w.shape[1]
    has = np.where((bones == bone) & (w > 0), 1, 0)
    slot = np.where(has.any(1), has.argmax(1), w.argmin(1))
    i = np.arange(len(v))
    lost = np.where(has.any(1), 0, w[i, slot])
    w[i, slot] = np.where(has.any(1), w[i, slot], 0) + share + lost
    bones[i, slot] = bone
    bones[w <= 1e-6] = bone
    v['bones'], v['w'] = bones, w
    assert slots == v['w'].shape[1]


def _cut(poly, t):
    """The polygon with only the triangles t (n, 3) and their vertices, as one strip."""
    used, t = np.unique(t, return_inverse=True)
    t = t.reshape(-1, 3)
    return dict(poly, verts=poly['verts'][used].copy(), indices=np.asarray(strips.stripify(t), np.int64))


# ------------------------------------------------------------------------------------------------ the bare scalp
PAINTED = (0.14, 0.34)              # how far a texel's colour is from skin towards the painted hair's: none, all
UNDER_EYES = (6, 38, 44)             # mm: lower than the first under the eyes the face is spared up to these only
FACE_CORE = (48, 56, 6, 12)          # mm beside the middle and over the eyes: the face inside the first of each pair is
                                    # never touched, outside the second it may be (between: more and more)
SHADE = 8.0                         # mm round the paint its shade reaches (the outer half less and less)
SOURCE_NEAR = 22.0                  # (of 255) the skin the paint is filled from: this near to the plain skin (no
                                    # make-up)
BROW_CARDS = 0x23000000             # materials (the top byte) of the brows' and lashes' cards
SKIN_NEAR = 45.0                    # (of 255) a texel this near to the plain skin's colour is skin to fill others from
BALD = 25.0                         # .. and a crown this near to the cheeks' colour has no hair painted on it
                                    # (measured on 21
                                    # heads: painted 33 and more, one fair one 17; bare or tattooed ones 3 to 19)
SCALP_OUT = 0.45                    # mm the skin drawn over a painted scalp lies outside it


def _texels(poly, shape):
    """Where each texel of a picture (h, w) lies on the polygon: (h, w, 3), nan where nothing is drawn with it."""
    h, w = shape
    out = np.full((h, w, 3), np.nan)
    v = poly['verts']
    uv = v['uv'][:, 0].astype(np.float64)
    pos = v['pos'].astype(np.float64)
    for a, b, c in strip_triangles(poly['indices']):
        t = uv[[a, b, c]]
        t = (t - np.floor(t.mean(0))) * (w, h)
        x0, y0 = np.floor(t.min(0) - 0.5).astype(int)
        x1, y1 = np.ceil(t.max(0) + 0.5).astype(int)
        if x1 - x0 > w or y1 - y0 > h:
            continue
        d = (t[1, 1] - t[2, 1]) * (t[0, 0] - t[2, 0]) + (t[2, 0] - t[1, 0]) * (t[0, 1] - t[2, 1])
        if abs(d) < 1e-9:
            continue
        gx, gy = np.meshgrid(np.arange(x0, x1) + 0.5, np.arange(y0, y1) + 0.5)
        l0 = ((t[1, 1] - t[2, 1]) * (gx - t[2, 0]) + (t[2, 0] - t[1, 0]) * (gy - t[2, 1])) / d
        l1 = ((t[2, 1] - t[0, 1]) * (gx - t[2, 0]) + (t[0, 0] - t[2, 0]) * (gy - t[2, 1])) / d
        l2 = 1 - l0 - l1
        inside = (l0 > -0.02) & (l1 > -0.02) & (l2 > -0.02)
        if inside.any():
            where = l0[inside, None] * pos[a] + l1[inside, None] * pos[b] + l2[inside, None] * pos[c]
            out[(gy[inside] - 0.5).astype(int) % h, (gx[inside] - 0.5).astype(int) % w] = where
    return out


def _doubled(a):
    """A picture (h, w, 3) at twice the size, each texel between its four nearest."""
    for axis in (0, 1):
        before, after = np.roll(a, 1, axis), np.roll(a, -1, axis)
        a = np.stack([0.75 * a + 0.25 * before, 0.75 * a + 0.25 * after], axis + 1)
        a = a.reshape(a.shape[:axis] + (-1,) + a.shape[axis + 2:])
    return a


def _filled(image, weight):
    """`image` (h, w, 3) where weight is 1, elsewhere filled from it: each texel from the finest level of halved
    pictures that holds anything there, the levels blended into each other (in steps they were seen as bands)."""
    levels = [(image * weight[..., None], weight)]
    while min(levels[-1][1].shape) > 1:
        c, w = levels[-1]
        h2, w2 = w.shape[0] // 2, w.shape[1] // 2
        levels.append((c.reshape(h2, 2, w2, 2, 3).mean((1, 3)), w.reshape(h2, 2, w2, 2).mean((1, 3))))
    c, w = levels[-1]
    got = c / np.maximum(w, 1e-9)[..., None]
    for c, w in reversed(levels[:-1]):
        k = np.clip(w, 0, 1)[..., None]
        got = c / np.maximum(w, 1e-9)[..., None] * k + _doubled(got) * (1 - k)
    return got


def bare_scalp(face, textures, head, eyes, gidx):
    """The skin drawn over the hair painted on a head (Tekken 7 and 8 paint the scalp and a fringe in the hair's
    colour, down to the brows on some): -> (mesh, texture, the paint's colour) of the painted triangles, SCALP_OUT
    outside the head, with the paint taken out of the picture, or None for a head without any. A hairstyle of the
    title's has its hairline where its own fighters' heads are bare.
    textures: {id: texture}; eyes: the eyes' height; gidx: the new texture's id."""
    skin = max(face['polys'], key=lambda p: len(p['verts']))
    texture = textures.get(skin['materials'][0]['textures'][0]['id']) if skin['materials'][0]['textures'] else None
    if texture is None or texture['fmt'] not in nutfile.FMT_BLOCK:
        return None
    image = nutfile.decode(texture)[..., :3].astype(np.float64)
    place = _texels(skin, image.shape[:2])
    drawn = np.isfinite(place[..., 0])
    way = np.zeros_like(place)
    way[drawn], _ = polar(place[drawn], head.centre)
    height = np.where(drawn, place[..., 1], 0)
    beside = np.where(drawn, np.abs(place[..., 0]), 0)
    front = drawn & (way[..., 2] > 0.35)
    cheeks = image[front & (height < eyes - 25) & (height > eyes - 60) & (beside < 45) & (beside > 15)]
    crown = image[drawn & (way[..., 1] > 0.6)]
    if len(cheeks) < 20 or len(crown) < 20:
        return None
    plain, paint = np.median(cheeks, 0), np.median(crown, 0)
    if np.abs(paint - plain).max() < BALD:
        return None                                 # (a bald head, or hair of the skin's colour)
    near = np.abs(image - plain).max(-1) < SKIN_NEAR
    plain = np.median(image[near & front & (beside < 45) & (np.abs(height - eyes + 15) < 40)], 0)
    line = paint - plain
    share = ((image - plain) @ line) / (line @ line)
    off = np.linalg.norm(image - plain - np.clip(share, 0, 1.3)[..., None] * line, axis=-1)
    painted = np.clip((share - PAINTED[0]) / (PAINTED[1] - PAINTED[0]), 0, 1) * (off < SKIN_NEAR * 1.5)
    # (the face itself: 1 on the eyes and between them, less and less towards the temples and the forehead)
    core = np.clip((FACE_CORE[1] - beside) / (FACE_CORE[1] - FACE_CORE[0]), 0, 1) * \
        np.clip((eyes + FACE_CORE[3] - height) / (FACE_CORE[3] - FACE_CORE[2]), 0, 1) * front
    core *= np.where(height < eyes - UNDER_EYES[0],
                     np.clip((UNDER_EYES[2] - beside) / (UNDER_EYES[2] - UNDER_EYES[1]), 0, 1), 1)
    painted = painted * (1 - core)
    # (.. and the shade round it, less and less: by the distance on the head, a texel is not as high as it is wide)
    apart = np.where(painted > 0.5, 0.0, np.inf)
    steps = [(a, d, np.linalg.norm(place - np.roll(place, d, a), axis=-1)) for a in (0, 1) for d in (1, -1)]
    steps = [(a, d, np.where(np.isfinite(gap), gap, np.inf)) for a, d, gap in steps]
    while True:
        new = np.min([apart] + [np.roll(apart, d, a) + gap for a, d, gap in steps], axis=0)
        new = np.where(new > 2 * SHADE, np.inf, new)
        if (new == apart).all():
            break
        apart = new
    painted = np.maximum(painted, np.clip(2 - 2 * apart / SHADE, 0, 1)) * (1 - core)
    shaded = np.isfinite(apart)                     # (.. nor is it filled from the skin beside its shade)
    source = (drawn & (np.abs(image - plain).max(-1) < SOURCE_NEAR) & ~shaded).astype(np.float64)
    if source.sum() < 200:
        return None
    bare = image + (_filled(image, source) - image) * painted[..., None]
    h, w = image.shape[:2]
    v = skin['verts']
    uv = v['uv'][:, 0].astype(np.float64)
    t = strip_triangles(skin['indices'])
    corners = uv[t]
    spots = np.concatenate([corners, corners.mean(1, keepdims=True), (corners + np.roll(corners, 1, 1)) / 2], 1)
    x, y = (np.floor(spots[..., 0] * w).astype(int) % w, np.floor(spots[..., 1] * h).astype(int) % h)
    t = t[painted[y, x].max(1) > 0.02]
    if not len(t):
        return None
    poly = _cut(copy.deepcopy(skin), t)
    normal = poly['verts']['nrm'][:, :3].astype(np.float64)
    normal /= np.maximum(np.linalg.norm(normal, axis=1, keepdims=True), 1e-9)
    poly['verts']['pos'] = poly['verts']['pos'] + normal * SCALP_OUT
    old = texture['gidx']
    for m in poly['materials']:
        m['textures'] = [dict(x, id=gidx if x['id'] == old else x['id']) for x in m['textures']]
    rgba = np.concatenate([np.clip(bare + 0.5, 0, 255), np.full((h, w, 1), 255.0)], -1).astype(np.uint8)
    # (the brows lie closer to the skin than this: they come along, outside it)
    brows = [copy.deepcopy(p) for p in face['polys'] if p['materials'] and
             p['materials'][0]['flags'] & 0xFF000000 == BROW_CARDS and
             p['verts']['pos'][:, 1].max() > eyes + FACE_CORE[2]]
    for p in brows:
        out = p['verts']['pos'].astype(np.float64) - (head.centre[0], p['verts']['pos'][:, 1].mean(), head.centre[2])
        p['verts']['pos'] = p['verts']['pos'] + out / np.linalg.norm(out, axis=1, keepdims=True) * SCALP_OUT * 1.6
    return dict(face, polys=[poly] + brows), nutfile.make_texture(rgba, gidx, 0, mips=len(texture['mips'])), paint


# ----------------------------------------------------------------------------------------- the fighter's own things
NOT_WORN = ('_fac', '_fah', '_bdu', '_bdl', '_bdf')
CARRIED = '_wpn'                    # what a move may show or hide by itself: under a hat it is hidden, never copied
ON_HEAD = 0.8                       # the share of a mesh's weights on the head (and what hangs from it) that makes it
                                    # the head's
TOGETHER = 6.0                      # mm between two pieces of one thing (an earring's links, a pair of glasses)
LOW = 25.0                          # mm over the middle of the skull to which what hangs on the head may reach
AT_SKIN = 7.0                       # mm from the face within which a thing hangs on the head, not on the hair
CLEAR = 1.5                         # mm a point of a thing may lie outside a hat's inner side and still count as in it
CROSSES = 0.03                      # the share of a thing's points outside it from which on the hat and it cross


def head_bones(bon):
    """The bones of the head: HEAD_BONE and every bone that hangs from it (the hair's chains)."""
    names = [n.split(':')[-1] for n in bon['names']]
    out = np.zeros(len(names) + 1, bool)
    for i, name in enumerate(names):
        out[i] = name in HEAD_BONES or (bon['parent'][i] >= 0 and out[bon['parent'][i]])
    return out


def own_head(body, code, bon):
    """The meshes on the fighter's head: (hair, things, what it carries there: a horn that is its weapon). The face, the
    beard and what NOT_WORN names are none of them."""
    mine = head_bones(bon)
    hair, things, carried = [], [], []
    for mesh in body['meshes']:
        name = mesh['name'].split(':')[-1]
        if not name.startswith(code + '_') or name[len(code):len(code) + 4] in NOT_WORN:
            continue
        on = total = 0.0
        for p in mesh['polys']:
            v = p['verts']
            if 'bones' in v.dtype.names:
                w = v['w'].astype(np.float64)
                on += float((w * mine[np.minimum(v['bones'].astype(np.int64), len(mine) - 1)]).sum())
                total += float(w.sum())
        if total and on / total >= ON_HEAD:
            kind = name[len(code):]
            (hair if kind.startswith('_har') else carried if kind.startswith(CARRIED) else things).append(mesh)
    return hair, things, carried


def headdress(body, code, head, known):
    """The meshes other than the `known` ones that close the head from above although most of them hangs on the body (a
    scarf tied over it, down to the hips): nothing else can be worn on the head while they are there, and no part of
    one can stay."""
    above = SPHERE[:, 1] > ABOVE
    out = []
    for mesh in body['meshes']:
        name = _short(mesh['name'])
        if name.startswith(code + '_') and name not in known and name[len(code):len(code) + 4] not in NOT_WORN and \
                np.isfinite(rays(triangles(mesh['polys']), head.centre)[above]).mean() >= COVERS:
            out.append(mesh)
    return out


def islands(poly):
    """The polygon's separate pieces: [(n, 3) triangles], points in one place counted as one."""
    t = strip_triangles(poly['indices'])
    if not len(t):
        return []
    _, same = np.unique(np.round(poly['verts']['pos'].astype(np.float64), 1), axis=0, return_inverse=True)
    same = same.reshape(-1)
    group = np.arange(same.max() + 1)
    corners = same[t]
    while True:
        least = group[corners].min(1)
        new = group.copy()
        np.minimum.at(new, corners.reshape(-1), np.repeat(least, 3))
        new = new[new]
        if (new == group).all():
            break
        group = new
    of = group[corners[:, 0]]
    return [t[of == g] for g in np.unique(of)]


def clusters(pieces):
    """Which of the pieces (point arrays) make one thing: those that come within TOGETHER of each other. -> a number
    per piece."""
    low = np.array([p.min(0) for p in pieces]) - TOGETHER / 2
    high = np.array([p.max(0) for p in pieces]) + TOGETHER / 2
    group = np.arange(len(pieces))
    touch = ((low[:, None] <= high[None]) & (high[:, None] >= low[None])).all(2)
    some = [p[::max(1, len(p) // 300)].astype(np.float32) for p in pieces]
    for i, j in zip(*np.nonzero(np.triu(touch, 1))):
        touch[i, j] = touch[j, i] = ((some[i][:, None] - some[j][None]) ** 2).sum(2).min() < TOGETHER ** 2
    while True:
        new = np.where(touch, group[None], len(pieces)).min(1)
        if (new == group).all():
            return group
        group = new


def things_left(meshes, keeps):
    """Copies of the meshes with only the things (clusters of pieces, over all of them) for which keeps(points) is
    true; and whether any went."""
    found = [(i, j, t) for i, mesh in enumerate(meshes) for j, poly in enumerate(mesh['polys']) for t in islands(poly)]
    if not found:
        return [], False
    points = [meshes[i]['polys'][j]['verts']['pos'].astype(np.float64)[np.unique(t)] for i, j, t in found]
    group = clusters(points)
    stay = {g: keeps(np.concatenate([p for p, k in zip(points, group) if k == g])) for g in np.unique(group)}
    left = []
    for i, mesh in enumerate(meshes):
        polys = []
        for j, poly in enumerate(mesh['polys']):
            t = [f[2] for f, g in zip(found, group) if f[:2] == (i, j) and stay[g]]
            if t:
                polys.append(_cut(poly, np.concatenate(t)))
        if polys:
            left.append(dict(mesh, polys=polys))
    return left, not all(stay.values())


def on_the_skin(face, head):
    """keeps() for what is worn with a hairstyle of the title's: what touches the head's skin and lies below the middle
    of the skull (earrings, glasses, a headset round the neck), not what sits on the hair that goes."""
    skin = np.concatenate([p['verts']['pos'].astype(np.float64) for p in face['polys']])

    def keeps(points):
        if points[:, 1].max() > head.centre[1] + LOW:
            return False
        some = points[::max(1, len(points) // 200)]
        near = min(np.linalg.norm(skin[k:k + 500, None] - some[None], axis=2).min() for k in range(0, len(skin), 500))
        return near < AT_SKIN
    return keeps


def beside_hat(hat, head):
    """keeps() for what is worn with a hat: what does not cross it (glasses lie to 1.4 % outside a brim's inner side,
    headsets and masks 4 to 18 %)."""
    def keeps(points):
        way, r = polar(points, head.centre)
        inner = hat.inner[nearest(way)]
        return bool((np.isfinite(inner) & (r > inner + CLEAR)).mean() <= CROSSES)
    return keeps


def under_ears(head, hair, things):
    """keeps() for what is worn with something small on top of the head (ears, a tiara, a lamp): all but what stands on
    top of the head itself. That stays too when the hair was cut away under it (a mask's: 6 % of what it covers is bare
    skin; under own ears and bows there is none)."""
    above = SPHERE[:, 1] > ABOVE
    covers, haired = (np.isfinite(rays(triangles([p for m in meshes for p in m['polys']]), head.centre)[above])
                      for meshes in (things, hair))
    whole = not covers.any() or (covers & ~haired).sum() / covers.sum() <= BARE_UNDER
    return lambda points: not whole or points[:, 1].max() < head.crown + head.joint[1] + ON_TOP


# ------------------------------------------------------------------------------------------------ what sits on the hair
BARE_UNDER = 0.02                   # the share of what a thing covers that may be bare skin for it to give way
HAIR_BLEND = 0.10                   # radians a head of hair's surface is taken over (single strands stick out of it)
HIDDEN_SIZE = 0.01                  # the title hides a model by an Offset of scale 0.001
SEAT = 10                           # the percentile of an item's points by their height over the hair that is its seat
TAIL_OUT = 60.0                     # mm over the skull from which hair at the side is a tail (heads of hair: to 41)
ON_TOP = 30.0                       # mm over the crown from which an own thing stands on top of the head (own ears, a
                                    # bow, a mask's ears: 44 to 87; feathers at the side: 18)
COVERS = 0.6                        # the share of the directions over the head an item closes that makes it a hat
ABOVE = 0.3                         # directions over the head: this much up (of 1)


def surface(head, meshes):
    """How far a head with hair reaches in each direction of the SPHERE: its skull or, over it, the hair's outer
    surface, blended over HAIR_BLEND. (Not a tail that stands out at the side: a band goes round the head inside it.)"""
    out = np.where(np.isfinite(head.outer), head.outer, 0.0)
    hair = rays(triangles([p for m in meshes for p in m['polys']]), head.centre)
    hair[(SPHERE[:, 1] < 0.5) & (hair > out + TAIL_OUT)] = np.nan
    over = np.fmax(out, np.where(np.isfinite(hair), hair, 0.0))
    over[over <= 0] = np.nan
    return np.fmax(smooth(over, HAIR_BLEND), out)


def seated(points, first, first_surface, second, second_surface):
    """How far (x, y, z) a rigid thing has to go to sit on the second head's hair as it sat on the first's: with the
    head joint, then along the line from the head's middle through it until its seat (the SEAT percentile of its points'
    heights over the hair) is as high over the hair."""
    way, r = polar(points, first.centre)
    was = np.nanpercentile(r - sample(first_surface, way), SEAT)
    along = points.mean(0) - first.centre
    along /= np.linalg.norm(along)
    move = second.centre - first.centre
    for _ in range(12):
        way, r = polar(points + move, second.centre)
        now = np.nanpercentile(r - sample(second_surface, way), SEAT)
        move = move + along * (was - now)
    return move


# ------------------------------------------------------------------------------------------------ the hair's colour
MORE_COLOUR = 1.5                   # the shop's hair colours have this much more colour than the hair they are for (8
                                    # fighters)


def _lab(rgb):
    """CIE L*a*b* of (.., 3) sRGB values 0..255."""
    c = np.clip(np.asarray(rgb, np.float64) / 255, 0, 1)
    c = np.where(c > 0.04045, ((c + 0.055) / 1.055) ** 2.4, c / 12.92)
    to_xyz = np.array([[0.4124, 0.3576, 0.1805], [0.2126, 0.7152, 0.0722], [0.0193, 0.1192, 0.9505]])
    xyz = c @ to_xyz.T / (0.9505, 1, 1.089)
    f = np.where(xyz > 0.008856, np.cbrt(xyz), 7.787 * xyz + 16 / 116)
    return np.stack([116 * f[..., 1] - 16, 500 * (f[..., 0] - f[..., 1]), 200 * (f[..., 1] - f[..., 2])], -1)


def own_hair_colour(hair, textures, scalp):
    """The colour of the fighter's hair, 0..255: the paint on its scalp where there is some (hair meshes hold ribbons
    and cords too: red ones on a black-haired head), else the middle of what its hair is drawn with; None without."""
    if scalp is not None:
        return scalp
    seen = []
    for p in (p for m in hair for p in m['polys'] if p['materials'] and p['materials'][0]['textures']):
        t = textures.get(p['materials'][0]['textures'][0]['id'])
        if t is not None and t['fmt'] in nutfile.FMT_BLOCK:
            image = nutfile.decode(t)
            h, w = image.shape[:2]
            uv = p['verts']['uv'][:, 0].astype(np.float64)
            at = image[np.floor(uv[:, 1] * h).astype(int) % h, np.floor(uv[:, 0] * w).astype(int) % w]
            seen.append(at[at[:, 3] > 128, :3])
    seen = np.concatenate(seen) if seen else np.zeros((0, 3))
    return np.median(seen, 0) if len(seen) else None


SHOP_COLOURS, SHOP_GRID = 0x1E64A61B, 0x05ADD6D5       # the shop's list of colours (x, y, s) and the picture they are
                                                       # read from


def shop_colours(archives):
    """The shop's colours, (n, 3) 0..255, by their numbers (from 1): the grid's cell (x, y), its colour s tenths of the
    way from grey."""
    if not archives.has(SHOP_COLOURS) or not archives.has(SHOP_GRID):
        return np.zeros((0, 3))
    grid = np.frombuffer(archives.read(SHOP_GRID), '>f4').reshape(32, 64, 3, 3)[:, :, 0].astype(np.float64)
    out = []
    for line in re.findall(rb'<Color [^>]*>', archives.read(SHOP_COLOURS)):
        x, y, s = (int(v) for v in re.findall(rb'"(-?\d+)"', line)[:3])
        c = grid[y - 1, x - 1]
        out.append(c.max() + (c - c.max()) * (s + 1) / 10)
    return np.clip(np.array(out), 0, 1) * 255


def recoloured(shop, db, number):
    """The shop list (bytes) with the hairstyles in the fighter's hair colour from the start: the colour most of the
    donor's hair rows start with (colour group 1, entry 0) becomes `number`."""
    kinds = {_attrs(i).get('index'): _data(i).get('EquipType') for i in bxml.parse(db)[0]['children']}
    root = bxml.parse(shop)
    rows = [item for f in root for e in f['children'] for item in e['children']
            if any(kinds.get(part.split('_')[1]) == HAIR_KIND for part in _attrs(item).get('instances', '').split('|')
                   if part.count('_') >= 1)]
    first = [part.split('_')[3] for item in rows for part in _attrs(item).get('colorgara', '').split('|')
             if part.startswith('1_0_') and part.count('_') >= 3]
    if not first:
        return shop
    donors = max(set(first), key=first.count)
    for item in rows:
        item['attrs'] = [(k, '|'.join('_'.join(f[:3] + [str(number)] + f[4:]) if f[:2] == ['1', '0'] and len(f) > 3 and
                                      f[3] == donors else '_'.join(f) for f in (p.split('_') for p in v.split('|'))))
                         if k == 'colorgara' else (k, v) for k, v in item['attrs']]
    return bxml.write(root)


def shop_colour(colour, shop):
    """The number (from 1) of the shop's colour (`shop`: (n, 3), 0..255) nearest to hair of this colour."""
    top = np.max(colour)
    want = np.clip(top + (np.asarray(colour, np.float64) - top) * MORE_COLOUR, 0, 255)
    return int(np.linalg.norm(_lab(shop) - _lab(want), axis=1).argmin()) + 1


# ------------------------------------------------------------------------------------------------ the items
HAIR_KIND = 'ヘアカスタマイズ'            # EquipType of the title's hairstyles and what is worn with them
HEAD_PLACE = '頭'                     # EquipPos of hats and hairstyle bases
PLACES = (HEAD_PLACE, 'ヘアカス前髪', 'ヘアカスもみあげ', 'ヘアカスその他')     # .. front hair, sideburns, hair accessories
WHOLE_FACE = 'フルフェイス'              # the Hides rule of an item over the whole head: the face is not drawn
OWN_COPY = 'x_'                     # the copies' mesh names: `<code>x_har..` holds no name the item hides
COMMON_FIRST = 1000                 # own-pack member numbers: a common part fitted to this head = this + its number,
PRESSED_FIRST = 2000                # the fighter's own hair under hats from here,
PRESSED_STEP = 60                   # .. this many numbers for each of its bodies
SCALP_ID = 0x7F0                    # the bare scalp's texture's id in the fighter's range (after the wardrobe's skin)
OWN_HAIR_FLAGS = (0x21800011, 0x21C00001)       # the materials of the donors' own hair
MAP_ERROR = 4.0                     # mm (HeadMap.error) over which a head is not the shape of a person's
PRESS_FACE = 1.0                    # mm the face stays inside a mask


def _attrs(el):
    return dict(el['attrs'])


def _data(inst):
    return next((_attrs(c) for c in inst['children'] if c['tag'] == 'Data'), {})


def _short(name):
    return name.split(':')[-1]


def joints(bon):
    """{bone name: place in the bind pose}."""
    return {_short(n): m[:3, 3] for n, m in zip(bon['names'], bonefile.world_matrices(bon))}


def common_pack(archives, info):
    """The common model pack's key, None when it is not found: the one whose members are the meshes the donor's
    hairstyles name (hairstyles: a file of other common items need not hold a mesh of its own name)."""
    from . import wardrobe
    models = wardrobe._group_members(info, 'mci')
    hair = wardrobe._group_members(dict(info, children=[i for i in info['children']
                                                       if _data(i).get('EquipType') == HAIR_KIND]), 'mci')

    def is_model(index, data):
        name = models[index][1].rsplit('/', 1)[-1].replace('.nud', '')
        return data[:4] == b'NDP3' and any(_short(m['name']) == name for m in nudfile.read(data)['meshes'])
    return wardrobe.find_pack(archives, models, is_model, sorted(hair)[:wardrobe.TEXTURE_CHECKS]) if hair else None


def fitted_skeleton(part, target, move):
    """A hair part's skeleton on the fighter: the body's joints are the fighter's (wardrobe.part_skeleton), its own
    bones (the locks' chains, the place an accessory hangs from) go where `move` puts them, turned as they were."""
    from . import wardrobe
    out = wardrobe.part_skeleton(part, target)
    where = {_short(n) for n in target['names']}
    was, now = bonefile.world_matrices(part), None
    own = [i for i, n in enumerate(part['names']) if _short(n) not in where]
    if not own:
        return out
    goal = dict(zip(own, move(was[own, :3, 3])))
    now = [None] * len(part['names'])
    for i, parent in enumerate(part['parent']):
        if i in goal and parent >= 0:
            out['t'][i] = np.linalg.solve(now[parent][:3, :3], goal[i] - now[parent][:3, 3])
        local = bonefile.local_matrix(out, i)
        now[i] = local if parent < 0 else now[parent] @ local
    return out


def fitted(model, move):
    """`model` (changed in place) with every point where `move` puts it."""
    every = []
    for mesh in model['meshes']:
        points = []
        for p in mesh['polys']:
            p['verts']['pos'] = move(p['verts']['pos'].astype(np.float64))
            points.append(p['verts']['pos'].astype(np.float64))
        if points:
            mesh['sphere'] = nudfile.bounding_sphere(np.concatenate(points))
            mesh['center'] = mesh['sphere'][:3]
            every += points
    if every:
        model['sphere'] = nudfile.bounding_sphere(np.concatenate(every))
    return model


def _model(meshes):
    return fitted(dict(version=0x0201, meshes=meshes, sphere=(0.0, 0.0, 0.0, 1.0), bone_first=None, bone_last=None),
                  lambda p: p)


def hides(inst, names):
    """Lets the Instance hide the meshes of these names: the title takes a Hide's ObjectName that is none of its own
    rule names for a mesh's name and hides, in every model the fighter wears, its body's too, each mesh whose name
    holds it."""
    if not names:
        return
    box = next((c for c in inst['children'] if c['tag'] == 'Hides'), None)
    if box is None:
        box = dict(tag='Hides', attrs=[], children=[])
        at = max([i for i, c in enumerate(inst['children']) if c['tag'] in ('Data', 'Model', 'ModelBConditions')]) + 1
        inst['children'].insert(at, box)
    have = {_attrs(h).get('ObjectName') for h in box['children']}
    box['children'] += [dict(tag='Hide', attrs=[('ObjectName', n)], children=[]) for n in names if n not in have]


class _Parts:
    """The part files made for a body (names and bytes), and the Group attributes that name them. `taken`: those the
    fighter's bodies before it have: the same file is not made twice, and another one of a number that is taken gets a
    number of its own (ears stand on this body's hair, a preset outfit's hair is another)."""

    def __init__(self, own_first, taken=None):
        self.files, self.next, self.taken = {}, own_first, {} if taken is None else taken
        self.same = {(name.split('/')[1], data): name for name, data in self.taken.items()}

    def add(self, kind, data, number=None):
        folder, end = {'mi': ('model', 'nud'), 'ti': ('texture', 'nut'), 'bi': ('bone', 'bon'),
                       'pi': ('mop', 'mop')}[kind]
        name = self.same.get((folder, data))
        if name is None:
            name = 'parts/%s/%s.%s' % (folder, number, end)
            if number is None or self.taken.get(name, data) != data:
                while 'parts/%s/%d.%s' % (folder, self.next, end) in self.taken:
                    self.next += 1                  # (a body with many of them runs into the next one's numbers)
                name, self.next = 'parts/%s/%d.%s' % (folder, self.next, end), self.next + 1
            self.files[name] = self.taken[name] = data
            self.same[(folder, data)] = name
        return kind, name.rsplit('/', 1)[1].split('.')[0]


def renamed(meshes, code):
    return [dict(m, name=_short(m['name']).replace(code + '_', code + OWN_COPY, 1)) for m in meshes]


def build(archives, code, source_code, files, own_first=PRESSED_FIRST, scalp_id=None, log=print, earlier=None):
    """The donor's hats, masks, hairstyles and hair accessories for one body of a fighter.

    files: the body's {'.nud', '.nut', '.bon', '.xml'} and '.mop' (its pack's, the wardrobe made); own_first: the first
    member number for the parts made of the fighter's own hair; scalp_id: the bare scalp's texture's id (default: the
    body's range + SCALP_ID). -> {file name: bytes}: '.xml' and `parts/...`, and 'hair_colour': the number of the shop
    colour nearest to its own hair; {} when it cannot be done (said through log).
    earlier: a dictionary kept between the bodies of one fighter: a body with the same head as one before it (its
    preset outfits mostly) takes that one's items and parts, which are in the pack already."""
    from . import wardrobe
    source_db = bxml.parse(archives.read_name(source_code + '.xml'))
    source_bon = bonefile.read(archives.read_name(source_code + '.bon'))
    source = nudfile.read(archives.read_name(source_code + '.nud'))
    body, bon = nudfile.read(files['.nud']), bonefile.read(files['.bon'])
    source_face = next((m for m in source['meshes'] if m['name'] == wardrobe.FACE_MESH), None)
    face = next((m for m in body['meshes'] if _short(m['name']) == code + '_fac'), None)
    there = joints(bon)
    if face is None or source_face is None or HEAD_JOINT not in there or BROW_JOINT not in there:
        log('headwear: none: no face mesh or no head joints')
        return {}
    try:
        first, second = Head(source_face, joints(source_bon)), Head(face, there)
    except NoSkull as e:
        log('headwear: none: the head is not a person\'s in shape (%s)' % e)
        return {}
    move = HeadMap(first, second)
    if move.error() > MAP_ERROR:
        log('headwear: none: the head is not a person\'s in shape (%.1f mm off after the fit)' % move.error())
        return {}
    hair, things, carried = own_head(body, code, bon)
    nut = nutfile.read(files['.nut'])
    textures = {t['gidx']: t for t in nut['textures']}
    tied = headdress(body, code, second, {_short(m['name']) for m in [face] + hair + things + carried})
    this_head = _same_head([face] + hair + things + carried + tied, bon, textures)
    if earlier is not None and this_head in earlier:
        instances, offsets, bare, colour = earlier[this_head]
        return dict({'.xml': _with_items(files['.xml'], instances, offsets, bare, [_short(m['name']) for m in hair])},
                    **colour)
    model_pack, texture_pack, bone_pack, own_bone_pack, spring_pack = \
        wardrobe.source_packs(archives, source_db[0], source_bon)
    common_model = common_pack(archives, source_db[0])
    if None in (model_pack, texture_pack, bone_pack, own_bone_pack, spring_pack, common_model):
        log('headwear: none: the donor\'s parts were not found in the game')
        return {}
    if scalp_id is None:
        scalp_id = (min(t['gidx'] for t in nut['textures']) & ~0xFFF) + SCALP_ID
    head_bone = [_short(n) for n in bon['names']].index(HEAD_BONES[1])
    parts = _Parts(own_first, earlier.setdefault('parts', {}) if earlier is not None else None)

    def read_model(a):
        if 'mi' in a:
            return nudfile.read(archives.read(member_key(model_pack, int(a['mi']))))
        return nudfile.read(archives.read(member_key(common_model, int(a['mci']))))

    def read_bones(a):
        if 'bi' in a:
            return bonefile.read(archives.read(member_key(own_bone_pack, int(a['bi']))))
        return bonefile.read(archives.read(member_key(bone_pack, int(a['bci'])))) if 'bci' in a else None

    def donors_hair(a):                 # (the Group of an item that is the donor's own hair: jun/jun_hed_..)
        return 'mi' in a and a.get('Filename', '').rsplit('/', 1)[-1].startswith(source_code + '_')
    hair_textures = {m['textures'][0]['id'] for i in source_db[0]['children'] for g in itemdb.groups(i)
                     if donors_hair(_attrs(g)) and _data(i).get('EquipPos') == HEAD_PLACE
                     for mesh in read_model(_attrs(g))['meshes'] for p in mesh['polys'] for m in p['materials']
                     if m['textures'] and m['flags'] in OWN_HAIR_FLAGS}

    # what every item needs of the fighter's own once: its hair's bones and textures, its bare scalp
    shared = {}

    def own_group(meshes, key, moved=None):
        """The Group attributes of a part of the fighter's own meshes. The parts of one `key` share skeleton, springs
        and textures: those of all the fighter's own things on the head."""
        if key not in shared:
            every = copy.deepcopy(hair + things) if key == 'hair' else copy.deepcopy([face])
            links = wardrobe.spring_links(files['.mop']) if files.get('.mop') else None
            skeleton = wardrobe.piece_skeleton(bon, every, links)
            attrs = [parts.add('bi', bonefile.write(skeleton))]
            springs = wardrobe.piece_springs(files['.mop'], bon, skeleton) if files.get('.mop') else None
            if springs is not None:
                attrs.append(parts.add('pi', springs))
            drawn = wardrobe.texture_ids(dict(meshes=every))
            mine = [t for t in nut['textures'] if t['gidx'] in drawn] or nut['textures'][:1]
            attrs.append(parts.add('ti', nutfile.write(mine)))
            shared[key] = attrs, skeleton
        attrs, skeleton = shared[key]
        if moved:                       # (a tail below a hat: its chain hangs from there)
            skeleton = copy.deepcopy(skeleton)
            for k, turn in moved.items():
                assert _short(skeleton['names'][k]) == _short(bon['names'][k]), 'the part\'s skeleton numbers its own'
                world = bonefile.world_matrices(skeleton)
                parent = world[skeleton['parent'][k]]
                skeleton['t'][k] = np.linalg.solve(parent[:3, :3], turn(world[k][None, :3, 3])[0] - parent[:3, 3])
                skeleton['r'][k] = bonefile.euler_xyz_from_matrix(parent[:3, :3].T @ turn.turn @ world[k][:3, :3])
            attrs = [parts.add('bi', bonefile.write(skeleton)) if kv[0] == 'bi' else kv for kv in attrs]
        count = len(skeleton['names'])
        for mesh in meshes:
            for p in mesh['polys']:
                assert not len(p['verts']) or int(np.where(p['verts']['w'] > 0, p['verts']['bones'], 0).max()) < count
        order = {'mi': 0, 'ti': 1, 'bi': 2, 'pi': 3}
        named = [parts.add('mi', nudfile.write(_model(renamed(meshes, code))))] + attrs
        return dict(tag='Group', attrs=sorted(named, key=lambda kv: order[kv[0]]) + [
            ('Filename', '%s/%s.nud' % (code, renamed(meshes, code)[0]['name']))], children=[])
    left_with_hair, gone = things_left(things, on_the_skin(face, second))
    with_hair = [own_group(left_with_hair, 'hair')] if gone and left_with_hair else []
    scalp = bare_scalp(face, textures, second, there[EYE_JOINT][1], scalp_id)
    if scalp is not None:
        mesh, texture, _ = scalp
        skin_textures = [t for t in nut['textures'] if t['gidx'] in wardrobe.texture_ids(dict(meshes=[mesh]))]
        skeleton = wardrobe.piece_skeleton(bon, [mesh], None)
        with_hair.append(dict(tag='Group', attrs=[
            parts.add('mi', nudfile.write(_model([dict(mesh, name=code + OWN_COPY + 'scalp')]))),
            parts.add('ti', nutfile.write(skin_textures + [texture])), parts.add('bi', bonefile.write(skeleton)),
            ('Filename', '%s/%sscalp.nud' % (code, code + OWN_COPY))], children=[]))
    own_names = [_short(m['name']) for m in hair]
    all_things = [_short(m['name']) for m in things]
    tied_names = [_short(m['name']) for m in tied]
    second_surface = surface(second, hair + tied)
    small = under_ears(second, hair, things)
    surfaces = {}
    instances, offsets = [], {}
    source_offsets = {(_attrs(o).get('Name'), _attrs(o).get('Path')): o for o in source_db[1]['children']}

    made, posed = {}, {}

    def fit_group(g, how, take=None):
        """The Group with its model (and skeleton) fitted to this head by `how(model)`, which gives the function that
        moves points; take: which polygons of it. A part many items share is fitted once."""
        a = _attrs(g)
        number = int(a['mi']) if 'mi' in a else COMMON_FIRST + int(a['mci'])
        if number not in made:
            model = read_model(a)
            if take is not None:
                for mesh in model['meshes']:
                    mesh['polys'] = [p for p in mesh['polys'] if take(p)]
                model['meshes'] = [m for m in model['meshes'] if m['polys']]
            move_points = how(model)
            fitted(model, move_points)
            model['bone_first'] = model['bone_last'] = None
            made[number] = model, move_points, parts.add('mi', nudfile.write(model), number)
        model, move_points, named = made[number]
        bones = read_bones(a)
        attrs = [named] + [(k, v) for k, v in g['attrs'] if k == 'tci']
        if 'ti' in a:
            attrs.append(parts.add('ti', archives.read(member_key(texture_pack, int(a['ti']))), int(a['ti'])))
        if bones is not None:
            at = int(a['bi']) if 'bi' in a else COMMON_FIRST + int(a['bci'])
            if at not in posed:
                posed[at] = parts.add('bi', bonefile.write(fitted_skeleton(bones, bon, move_points)), at)
            attrs.append(posed[at])
        if 'pi' in a:
            attrs.append(parts.add('pi', archives.read(member_key(spring_pack, int(a['pi']))), int(a['pi'])))
        attrs += [(k, v) for k, v in g['attrs'] if k in ('pci', 'Filename')]
        return dict(g, attrs=attrs), model
    bare = rays(triangles(scalp[0]['polys'][:1]), second.centre) if scalp else np.full(len(SPHERE), np.nan)
    skin = np.where(np.isfinite(bare) | np.isfinite(second.skull), np.fmax(bare, second.skull), np.nan)

    def as_hair(model):
        """The fit of a hairstyle's part: as far from this skin as from the donor's, and nowhere under it."""
        def close(points):
            return move.hug(points, LIFT if scalp else 0.0)

        def along(points):
            way, r = polar(points, first.centre)
            over = r - sample(first.skull, way)
            return np.isfinite(over) & (over > ALONG[0]) & (over < ALONG[1])
        for mesh in model['meshes']:
            mesh['polys'] = [divided(p, along) for p in mesh['polys']]
        tris = triangles([p for m in model['meshes'] for p in m['polys']])
        if not len(tris):
            return close
        out = over_skin(close(tris.reshape(-1, 3)).reshape(-1, 3, 3), skin, second.centre)
        return lambda points: out(close(points))
    for inst in source_db[0]['children']:
        data = _data(inst)
        if data.get('EquipPos') not in PLACES or data.get('EquipType') == itemdb.DEFAULT_COSTUME:
            continue
        found = itemdb.groups(inst)
        if not found or any(k in ('gi', 'hi', 'ei', 'ni', 'ci') for g in found for k, _ in g['attrs']) or \
                not any(k in ('mi', 'mci') for g in found for k, _ in g['attrs']):
            continue
        inst = copy.deepcopy(inst)
        section = next(c for c in inst['children'] if c['tag'] == 'Model' and _attrs(c).get('section') == 'A')
        if data['EquipType'] == HAIR_KIND:
            if data['EquipPos'] != PLACES[-1]:          # (an accessory hangs from the hairstyle's own bone)
                section['children'] = [fit_group(g, as_hair)[0] if g['tag'] == 'Group' else g
                                       for g in section['children']]
            if data['EquipPos'] == HEAD_PLACE:
                section['children'] += copy.deepcopy(with_hair)
                hides(inst, own_names + tied_names + (all_things if gone else []))
            instances.append(inst)
            continue
        kept, mine, was_hair = [], [], []
        for g in section['children']:
            a = _attrs(g)
            if g['tag'] == 'Group' and donors_hair(a):
                was_hair.append(int(a['mi']))
            elif g['tag'] == 'Group' and 'mi' in a:
                mine.append(g)
            else:
                kept.append(g)
        whole = any(_attrs(h).get('ObjectName') == WHOLE_FACE for c in inst['children'] if c['tag'] == 'Hides'
                    for h in c['children'])
        tris, bare_mine = [], []
        for g in mine:
            model = read_model(_attrs(g))
            polys = [p for m in model['meshes'] for p in m['polys']]
            if any(is_item_of(p, hair_textures) for p in polys):
                if not was_hair:
                    was_hair.append(-int(_attrs(g)['mi']))
                g = dict(g, attrs=[kv for kv in g['attrs'] if kv[0] not in ('pi', 'pci')])
            bare_mine.append(g)
            t = triangles([p for p in polys if not is_item_of(p, hair_textures)])
            tris.append(move(t.reshape(-1, 3)).reshape(-1, 3, 3))
        room = Hat(np.concatenate(tris), second) if tris else None

        def fit_mine(how, drop=()):
            return [fit_group(dict(g, attrs=[kv for kv in g['attrs'] if kv[0] not in drop]), lambda _: how,
                              lambda p: not is_item_of(p, hair_textures))[0] for g in bare_mine]
        a_hat = room is not None and (whole or room.share >= COVERS)
        if a_hat and tied and room.low < COVERS:
            continue        # (a crown: too high to hide that the head is bald under its headdress, and sunk in it)
        if a_hat:
            fits = fit_mine(move)
            keeps = (lambda points: False) if whole else beside_hat(room, second)
            left, went = things_left(things, keeps)
            pressed_hair, moved = under_hat(copy.deepcopy(hair), room, second, head_bone, bon)
            shown = pressed_hair + (left if went else [])
            extra = [own_group(shown, 'hair', moved)] if shown else []
            hidden = own_names + tied_names + (all_things if went else []) + [
                _short(m['name']) for m in carried
                if not keeps(np.concatenate([p['verts']['pos'].astype(np.float64) for p in m['polys']]))]
            if whole:
                extra += [own_group(m, 'face') for m in [in_mask(face, room, second)] if m]
                hidden += [_short(m['name']) for m in body['meshes'] if _short(m['name'])[len(code):len(code) + 4]
                           in ('_fac', '_fah') and _short(m['name']).startswith(code)]
            section['children'] = fits + extra + kept
            hides(inst, hidden)
        else:
            donors = tuple(sorted(was_hair))
            if donors not in surfaces:
                worn = [mesh for n in donors
                        for mesh in nudfile.read(archives.read(member_key(model_pack, abs(n))))['meshes']]
                for mesh in worn:
                    mesh['polys'] = [p for p in mesh['polys'] if not is_item_of(p, hair_textures)]
                surfaces[donors] = surface(first, worn)
            first_surface, fits = surfaces[donors], []
            if mine:                    # (made for the donor's head and hair: goes out as far as this hair reaches)
                landing = Landing(move(first.centre + SPHERE * first_surface[:, None]), second_surface, second.centre,
                                  0.2, 0.5, lambda way: way[:, 1] > -0.3)
                fits = fit_mine(lambda p: landing(move(p)), ('pi', 'pci'))
            for g in kept:
                for o in g['children'] if g['tag'] == 'Group' else ():
                    name = (_attrs(o).get('Name'), _attrs(o).get('Path')) if o['tag'] == 'Offset' else None
                    if name in source_offsets and name not in offsets:
                        offsets[name] = placed_on_hair(source_offsets[name], read_model(_attrs(g)), source_bon, bon,
                                                       first, first_surface, second, second_surface)
            # (as the donor's own hairband: what the fighter has on top of the head gives way to it, the rest stays)
            left, went = things_left(things, small)
            section['children'] = fits + ([own_group(left, 'hair')] if went and left else []) + kept
            if went:
                hides(inst, all_things)
        instances.append(inst)
    out = dict(parts.files)
    painted = with_hair[-1] if scalp is not None else None
    out['.xml'] = _with_items(files['.xml'], instances, offsets, painted, own_names)
    colours, own = shop_colours(archives), own_hair_colour(hair, textures, scalp[2] if scalp else None)
    if len(colours) and own is not None:
        out['hair_colour'] = shop_colour(own, colours)
    if earlier is not None:
        earlier[this_head] = instances, offsets, painted, {k: v for k, v in out.items() if k == 'hair_colour'}
    log('headwear: %d items for the head (skull met within %.1f mm; %s; %d parts, %.1f MB)' % (
        len(instances), move.error(), 'its painted scalp made bare under the hairstyles' if scalp else 'a bare scalp',
        len(parts.files), sum(map(len, parts.files.values())) / 2 ** 20) +
        ('; hair in shop colour %d' % out['hair_colour'] if 'hair_colour' in out else ''))
    return out


def _same_head(meshes, bon, textures):
    """What two bodies of a fighter share when the same items fit both: the head's meshes (names, points, weights by
    their bones' names, pictures: a preset numbers the same ones anew) and where those bones are. (Not the skeleton: a
    skirt's bones renumber it.)"""
    digest, world = hashlib.sha256(), bonefile.world_matrices(bon)
    names = np.array([_short(n).encode() for n in bon['names']], 'S96')     # (as wide for every skeleton)
    used = set()
    for mesh in meshes:
        digest.update(mesh['name'].encode())
        for p in mesh['polys']:
            v = p['verts']
            digest.update(v['pos'].tobytes() + v['uv'].tobytes() + np.asarray(p['indices']).tobytes())
            for x in (x for m in p['materials'] for x in m['textures']):
                picture = textures.get(x['id'])
                digest.update(b''.join(picture['mips']) if picture is not None else b'none')
            if 'bones' in v.dtype.names:
                bones = np.where(v['w'] > 0, v['bones'], 0).astype(np.int64)
                digest.update(v['w'].tobytes() + names[bones].tobytes())
                used |= set(np.unique(bones).tolist())
    for i in sorted(used | {i for i, n in enumerate(names) if n.decode() in (HEAD_JOINT, BROW_JOINT, EYE_JOINT)},
                    key=lambda i: names[i]):
        digest.update(names[i] + np.round(world[i], 3).tobytes())
    return digest.hexdigest()


def _with_items(xml, instances, offsets, bare=None, hair=()):
    """The item database (bytes) with these Instances and Offsets {(name, path): element} added. bare: the Group of the
    scalp without its paint; an outfit that hides the fighter's own `hair` (mesh names) as it has a head of hair of its
    own gets it too: the paint showed between that hair and the brows."""
    db = bxml.parse(xml)[:2]
    for inst in db[0]['children'] if bare is not None else ():
        texts = [_attrs(h).get('ObjectName') for c in inst['children'] if c['tag'] == 'Hides' for h in c['children']]
        if any(text and text in name for text in texts for name in hair):
            section = next(c for c in inst['children'] if c['tag'] == 'Model' and _attrs(c).get('section') == 'A')
            section['children'].append(copy.deepcopy(bare))
    have = {_attrs(i).get('index') for i in db[0]['children']}
    db[0]['children'] += [i for i in instances if _attrs(i).get('index') not in have]
    db[1]['children'] = [o for o in db[1]['children']
                         if (_attrs(o).get('Name'), _attrs(o).get('Path')) not in offsets] + list(offsets.values())
    return bxml.write(db)


def is_item_of(poly, textures):
    """Whether a polygon is drawn with one of these textures."""
    return bool(poly['materials'] and poly['materials'][0]['textures'] and
                poly['materials'][0]['textures'][0]['id'] in textures)


def in_mask(face, room, head):
    """What of the fighter's face mesh shows under a mask over the whole head: its neck, drawn in where the mask is
    narrower; [] when nothing does."""
    polys = []
    for poly in copy.deepcopy(face['polys']):
        v = poly['verts']
        way, r = polar(v['pos'], head.centre)
        i = nearest(way)
        limit = _least(room.room, way) - PRESS_FACE
        v['pos'] = head.centre + way * np.minimum(r, np.maximum(limit, 5.0))[:, None]
        t = strip_triangles(poly['indices'])
        t = t[~room.deep[i][t].all(1)]
        if len(t):
            polys.append(_cut(poly, t))
    return [dict(face, polys=polys)] if polys else []


def placed_on_hair(offset, model, first_bon, second_bon, first, first_surface, second, second_surface):
    """The Offset of an item that sits on the hair, for the fighter's hair (seated). The title multiplies an Offset's
    way from the joint by its scale too: read so its own fighters' items touch their hair (one kind 2 mm over it in the
    middle of 25 fighters, 18 mm without). A side that hangs from another joint than the head's (the cake in the hand
    while it is thrown) and one that hides the model stay as they are."""
    offset = copy.deepcopy(offset)
    for side in offset['children']:
        a = _attrs(side)
        joint = a.get('Joint')
        i = next((k for k, n in enumerate(first_bon['names']) if joint and joint in n), None)
        j = next((k for k, n in enumerate(second_bon['names']) if joint and joint in n), None)
        size = np.array([float(a.get(k, 1)) for k in ('sx', 'sy', 'sz')])
        if i is None or j is None or joint not in HEAD_BONES + (HEAD_JOINT,) or size.min() < HIDDEN_SIZE:
            continue
        one, two = bonefile.world_matrices(first_bon)[i], bonefile.world_matrices(second_bon)[j]
        x, y, z, w = (float(a[k]) for k in ('rx', 'ry', 'rz', 'rw'))
        turn = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                         [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                         [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
        at = np.array([float(a[k]) for k in ('tx', 'ty', 'tz')]) * size
        points = np.concatenate([p['verts']['pos'].astype(np.float64) for m in model['meshes'] for p in m['polys']])
        world = ((points * size) @ turn.T + at) @ one[:3, :3].T + one[:3, 3]
        go = seated(world, first, first_surface, second, second_surface)
        now = two[:3, :3].T @ (one[:3, :3] @ at + one[:3, 3] + go - two[:3, 3]) / size
        side['attrs'] = [(k, '%.7g' % now['xyz'.index(k[1])] if k in ('tx', 'ty', 'tz') else v)
                         for k, v in side['attrs']]
    return offset
