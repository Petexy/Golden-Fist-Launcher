"""The clothes of an Improved fighter's model swung as its plain model's are.

The chains a cloth swings on (cloth.py) are found on the vertices it has: on more vertices they come to lie elsewhere
(the top joint of one of Reina's jacket's 14: 77 mm away), while the game draws both models with one skeleton, the plain
one's. So the improved model's cloth takes its skin weights from the plain model's surface under each vertex, not from
chains of its own: it moves as that surface does, whatever its own chains would have been."""
import numpy as np

from .decimate import _closest

APART = 100.0                   # mm the improved cloth may lie from the plain one: farther, it is modelled hanging
                                # otherwise (Reina's jacket 21 at most, Miary Zo's hair 50: the plain one lacks strips)


def _drawn(k, vertices):
    """The triangles drawn of these vertices of k's streams."""
    inside = np.zeros(len(k['prims'][0]['pos']), bool)
    inside[vertices] = True
    tris = [p['tris'][inside[p['tris']].all(1)] for p in k['prims']]
    return np.concatenate(tris).astype(np.int64).reshape(-1, 3)


def surfaces(k, cloths, chains):
    """What give needs of the plain model's `cloths` (cloth.find's) once their `chains` (cloth.add's) are its bones."""
    s = k['prims'][0]
    out = []
    for c in cloths:
        used, tris = np.unique(_drawn(k, c['vertices']), return_inverse=True)
        out.append(dict(tris=tris.reshape(-1, 3), **{key: s[key][used].copy() for key in ('pos', 'joints', 'weights')}))
    return dict(cloths=out, chains=[list(c['bones']) for c in chains])


def nearest(points, corners, chunk=512):
    """Each point's nearest of the triangles `corners` (m, 3, 3) -> (their numbers, the points on them)."""
    points, corners = np.asarray(points, np.float64), np.asarray(corners, np.float64)
    middle = corners.mean(1)
    radius = np.linalg.norm(corners - middle[:, None], axis=2).max(1)
    which, on = np.zeros(len(points), int), np.zeros((len(points), 3))
    for i in range(0, len(points), chunk):
        far = np.linalg.norm(points[i:i + chunk, None] - middle[None], axis=2)
        p, t = np.nonzero(far - radius <= far.min(1, keepdims=True))     # (no other can be nearer than that middle)
        q = _closest(points[i + p], corners[t])
        order = np.lexsort((np.linalg.norm(points[i + p] - q, axis=1), p))
        first = order[np.unique(p[order], return_index=True)[1]]
        which[i + p[first]], on[i + p[first]] = t[first], q[first]
    return which, on


def _shares(on, corners):
    """The shares (n, 3) of its triangle's `corners` (n, 3, 3) in each point `on` it."""
    a, ab, ac = corners[:, 0], corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0]
    d00, d01, d11 = (np.einsum('ij,ij->i', x, y) for x, y in ((ab, ab), (ab, ac), (ac, ac)))
    d20, d21 = (np.einsum('ij,ij->i', on - a, x) for x in (ab, ac))
    den = d00 * d11 - d01 * d01
    flat = den <= 1e-12 * np.maximum(d00 * d11, 1e-12)
    den[flat] = 1.0
    v, w = (d11 * d20 - d01 * d21) / den, (d00 * d21 - d01 * d20) / den
    v[flat] = w[flat] = 0.0
    out = np.clip(np.stack([1.0 - v - w, v, w], 1), 0.0, 1.0)
    return out / out.sum(1, keepdims=True)


def give(k, cloths, chains, plain, log=lambda line: None):
    """The improved model k's `cloths` (its own `chains` their bones already) skinned as the plain model's surfaces
    (`plain`: surfaces()) -> why they cannot be, or None. Only what a chain moves in either model is changed: the rest
    hangs on the body's bones and meets what lies beside it."""
    from .cloth import _largest
    own = [list(c['bones']) for c in chains]
    if [len(b) for b in own] != [len(b) for b in plain['chains']] or len(cloths) != len(plain['cloths']):
        return 'its clothes swing on %d chains, the plain model\'s on %d, or on longer ones' % (
            len(own), len(plain['chains']))
    number = {b: a for bones, mine in zip(plain['chains'], own) for b, a in zip(bones, mine)}
    s = k['prims'][0]
    swinging = [b for bones in own for b in bones]
    count, most_far = 0, 0.0
    for c, p in zip(cloths, plain['cloths']):
        vertices = np.unique(_drawn(k, c['vertices']))
        if not len(vertices) or not len(p['tris']):
            continue
        corners = p['pos'][p['tris']].astype(np.float64)
        which, on = nearest(s['pos'][vertices], corners)
        share = _shares(on, corners[which])
        bones = np.unique(p['joints'][p['weights'] > 0])
        dense = np.zeros((len(p['pos']), len(bones)))
        rows = np.repeat(np.arange(len(p['pos'])), p['joints'].shape[1])
        held = p['weights'].reshape(-1) > 0
        np.add.at(dense, (rows[held], np.searchsorted(bones, p['joints'].reshape(-1)[held])),
                  p['weights'].reshape(-1)[held])
        weights = np.einsum('ij,ijk->ik', share, dense[p['tris'][which]])
        here = np.array([number.get(int(b), int(b)) for b in bones])
        moved = (np.isin(s['joints'][vertices], swinging) & (s['weights'][vertices] > 0)).any(1)
        moved |= weights[:, np.isin(here, swinging)].any(1)
        far = np.linalg.norm(s['pos'][vertices] - on, axis=1)[moved]
        count, most_far = count + int(moved.sum()), max(most_far, far.max(initial=0.0))
        if most_far > APART:
            return 'its %s lies up to %.0f mm from the plain model\'s' % (c.get('name', 'cloth'), most_far)
        for v, row in zip(vertices[moved], weights[moved]):
            most = _largest({int(b): w for b, w in zip(here, row) if w > 0})
            s['joints'][v], s['weights'][v] = 0, 0
            s['joints'][v, :len(most)] = [b for b, _ in most]
            s['weights'][v, :len(most)] = np.array([w for _, w in most]) / sum(w for _, w in most)
    if count:
        log('  cloth: %d vertices skinned as the plain model\'s surface under them (up to %.0f mm away)' % (
            count, most_far))
    return None
