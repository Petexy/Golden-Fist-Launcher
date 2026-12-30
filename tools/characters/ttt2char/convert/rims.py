"""The head's skin and the body's, joined where one ends and the other begins.

A Tekken 8 costume's head and body are meshes of their own, each with an open rim at the neck. The two rims are one
curve cut apart: vertex for vertex the same skin weights and normals, but on two fighters not the same place, the
body's mesh being of another girth: Azucena's lie 0.7 mm apart at the collarbones and 4.4 at the nape, Miary Zo's 3 to
4.3 mm at the nape and 9 to 14 in front, where the head's skin ended as a flap over the chest. (The other fighters
wear something there: no skin meets.) It is a broken line across the collarbones, and as the two rims were reduced each
by itself (decimate.py) slits opened between them. Joined before that, they are one seam, which it keeps closed.
"""
import re

import numpy as np

SKIN = re.compile('skin', re.I)
NEAR = 16.0                     # mm: a vertex of one rim and its other half, the nearest one ..
SAME_WEIGHTS = 0.02             # .. whose skin weights differ by no more than this in all
SAME_NORMAL = 0.9               # .. and normals by no more than acos(this)
LEAST = 8                       # fewer pairs than this between two parts are no rim
FADE = 60.0                     # mm: the skin beside the rim follows it, less and less up to here


def _open(points, tris):
    """The vertices of triangles `tris` on an edge only one triangle has (points: each vertex's point)."""
    edges = np.concatenate([tris[:, [0, 1]], tris[:, [1, 2]], tris[:, [2, 0]]])
    at = np.sort(points[edges], axis=1)
    _, inverse, count = np.unique(at, axis=0, return_inverse=True, return_counts=True)
    return np.unique(edges[(count[inverse.reshape(-1)] == 1) & (at[:, 0] != at[:, 1])])


def close(k, log=print):
    """The rims of model dict k's skins of different parts (load_tekken7_model's shape, all prims one set of vertex
    streams) brought together where they are one curve: the upper one's (the head's: nothing lies on it there) onto the
    lower one's -> k, or a copy with moved positions."""
    skins = {}
    for p in k['prims']:
        if SKIN.search(p['material']):
            skins.setdefault(p['part'], []).append(p['tris'].reshape(-1, 3))
    if len(skins) < 2:
        return k
    s = k['prims'][0]
    pos, normal, joints, weights = s['pos'].astype(np.float64), s['nrm'], s['joints'], s['weights']
    points = np.unique(np.round(pos / 0.01).astype(np.int64), axis=0, return_inverse=True)[1].reshape(-1)
    skins = {part: np.concatenate(t) for part, t in skins.items()}
    rims = {part: _open(points, t) for part, t in skins.items()}
    order = sorted((part for part in rims if len(rims[part])), key=lambda part: pos[rims[part], 1].mean())

    def dense(v):
        out = np.zeros((len(v), int(joints.max()) + 1))
        np.add.at(out, (np.arange(len(v))[:, None], joints[v]), weights[v])
        return out
    moved = pos.copy()
    for i, below in enumerate(order):
        for above in order[i + 1:]:
            a, b = rims[above], rims[below]
            far = np.linalg.norm(pos[a][:, None] - pos[b][None], axis=2)
            far[np.abs(dense(a)[:, None] - dense(b)[None]).sum(2) > SAME_WEIGHTS] = np.inf
            far[normal[a] @ normal[b].T < SAME_NORMAL] = np.inf
            to = far.argmin(1)
            pair = far[np.arange(len(a)), to] <= NEAR
            a, b = a[pair], b[to[pair]]
            gap = np.linalg.norm(pos[a] - pos[b], axis=1)
            if len(a) < LEAST or gap.max() < 0.01:
                continue
            v = np.unique(skins[above])
            d = np.linalg.norm(pos[v][:, None] - pos[a][None], axis=2)
            nearest = d.argmin(1)
            t = np.clip(1 - d[np.arange(len(v)), nearest] / FADE, 0, 1)
            moved[v] += (pos[b] - pos[a])[nearest] * (t * t * (3 - 2 * t))[:, None]
            log('  the skin of %s joined to that of %s: %d vertices of its rim were %.1f mm off (%.1f at most)' % (
                above, below, len(a), np.median(gap), gap.max()))
    if (moved == pos).all():
        return k
    moved = moved.astype(s['pos'].dtype)
    return dict(k, prims=[dict(p, pos=moved) for p in k['prims']])
