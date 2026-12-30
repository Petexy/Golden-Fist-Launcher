"""Creases that turn inside out: Tekken 7's sleeves at a bent elbow.

A wide sleeve's cloth lies 6 to 8 cm from the bone. Where its weights go from the upper arm to the forearm within a
centimetre, the rows of its triangles inside the elbow pass each other when it bends, and the strip between them turns
inside out: it still faces the eye, but its normals point away from it and no light reaches it. Leroy's white coat had
two dark slits of 5 by 2 cm at each elbow like that, in his stance already (58 cm2 at 90 degrees, 77 at 110). The change
has to take about as much length as the cloth's distance from the bone times the bend.

even() bends each elbow by STANCE, and where more than LEAST of cloth turns over there, evens how much of each vertex
hangs from below the elbow over a radius, the smallest of RADII that leaves nothing turned over at BEND, or the
largest. (Leroy keeps 15 and 9 cm2 with that: in the tightest bend of his taunt a slit of up to 6 by 2 cm. With radii
to 200 mm for a bend of 130 degrees the left one was half as big, the right one bigger. Nine others of the 17 turn 20
to 60 cm2 over at BEND, close sleeves most of them: those keep their elbows' shape.) All that lies round the elbow is
evened alike, so that a sleeve's lining and the arm stay inside it (with the sleeve alone, Josie's skin came through
at hers); which bones above and below hold a vertex, and by what shares of the two sides, stays. Not the knees:
trousers fold there as well (Leroy's, Noctis's, Lidia's: 30 to 80 cm2), behind, and even the widest radius left half
of it.

Written for this project (no third-party code).
"""
import numpy as np

JOINT = 'UDE_%s_jnt'             # TTT2's elbow ..
HELPERS = ('UDE_', 'slide_ude_')    # .. the helpers that turn with it but hang from the bone above ..
ABOVE = 'KATA_100_%s'           # .. a bone above it ..
AHEAD = (0.0, 0.0, 1.0)         # .. and where the forearm goes when it bends (y up, z forward)
STANCE = np.radians(90.0)       # an elbow in a stance: a sleeve that turns over there by more than ..
LEAST = 3000.0                  # .. so many mm2 shows it, and both arms' are evened ..
BEND = np.radians(110.0)        # .. for this bend (Leroy's taunt; evened for 90, a third of his slits stayed)
RADII = (40.0, 60.0, 80.0, 100.0, 120.0, 140.0)     # mm
AROUND = 260.0                  # mm from the elbow: the cloth looked at and evened


def _below(names, parents, joint, side):
    """Which bones turn with an elbow: it, its helpers of that side, and all that hangs from them."""
    out = np.array([x.startswith(HELPERS) and x.replace('_jnt', '')[-1].upper() == side for x in names])
    for i, p in enumerate(parents):              # (a parent comes before its children)
        out[i] |= i == joint or p >= 0 and out[p]
    return out


def _turning(axis, angle):
    x, y, z = axis / np.linalg.norm(axis)
    k = np.array([[0, -z, y], [z, 0, -x], [-y, x, 0]])
    return np.eye(3) + np.sin(angle) * k + (1 - np.cos(angle)) * k @ k


def _turned(pos, nrm, tris, share, place, turn):
    """How many mm2 of the triangles turn inside out when what is below the elbow (share of each vertex) turns."""
    s = share[:, None]
    p = pos * (1 - s) + ((pos - place) @ turn.T + place) * s
    n = nrm * (1 - s) + nrm @ turn.T * s

    def faces(x):
        return np.cross(x[tris[:, 1]] - x[tris[:, 0]], x[tris[:, 2]] - x[tris[:, 0]])
    side = (faces(pos) * nrm[tris].sum(1)).sum(1)
    f = faces(p)
    over = (f * n[tris].sum(1)).sum(1) * side < 0
    return float(np.linalg.norm(f[over], axis=1).sum() / 2)


def _evened(pos, share, radius, chunk=1024):
    """Each vertex's share averaged with those within a radius, the nearer the more; copies in one place count once."""
    _, first, which = np.unique(np.round(pos, 1), axis=0, return_index=True, return_inverse=True)
    p, s = pos[first], share[first]
    out = np.empty(len(p))
    for i in range(0, len(p), chunk):
        near = np.maximum(1 - ((p[i:i + chunk, None] - p[None]) ** 2).sum(2) / radius ** 2, 0) ** 2
        out[i:i + chunk] = near @ s / near.sum(1)
    return out[which.reshape(-1)]


def _round(prims, drawn, cloth, weight_maps, place, below):
    """What of the prims `drawn` lies round an elbow, all together -> (positions, normals, each vertex's share below the
    elbow, the triangles of those that are cloth, [(prim's number, its vertices, where they are in these)]); None if no
    cloth does."""
    pos, nrm, share, tris, spans, n = [], [], [], [], [], 0
    for i in drawn:
        p = prims[i]
        near = np.linalg.norm(p['pos'] - place, axis=1) < AROUND
        t = p['tris'][near[p['tris']].all(1)]
        if not len(t):
            continue
        used, corner = np.unique(t, return_inverse=True)
        w = p['weights'][used]
        pos.append(p['pos'][used].astype(np.float64))
        nrm.append(p['nrm'][used, :3].astype(np.float64))
        share.append((w * below[weight_maps[p['part']][p['joints'][used]]]).sum(1) / np.maximum(w.sum(1), 1e-9))
        if i in cloth:
            tris.append(corner.reshape(-1, 3) + n)
        spans.append((i, used, slice(n, n + len(used))))
        n += len(used)
    return (*map(np.concatenate, (pos, nrm, share, tris)), spans) if tris else None


def even(prims, drawn, cloth, weight_maps, names, parents, world, log=print):
    """The prims with the weights of those drawn (their numbers) evened round both elbows if the cloth among them would
    turn inside out at one. weight_maps: {part: its bones in the skeleton (names, parents, world matrices at rest)}."""
    names = [x.split(':')[-1] for x in names]
    arms, worst = [], 0.0
    for side in 'RL':
        if JOINT % side not in names:
            continue
        at = names.index(JOINT % side)
        place, limb = world[at][:3, 3], world[at][:3, 0]
        below = _below(names, parents, at, side)
        found = _round(prims, drawn, cloth, weight_maps, place, below)
        if found:
            pos, nrm, share, tris, _ = found
            axis = np.cross(limb, AHEAD)
            worst = max(worst, _turned(pos, nrm, tris, share, place, _turning(axis, STANCE)))
            arms.append((side, place, below, _turning(axis, BEND), found))
    if worst < LEAST:
        return list(prims)
    prims, said = list(prims), []
    for side, place, below, turn, (pos, nrm, share, tris, spans) in arms:
        for radius in RADII:
            new = _evened(pos, share, radius)
            left = _turned(pos, nrm, tris, new, place, turn)
            if left <= 0:
                break
        said.append('%s %.0f cm2, evened over %.0f mm: %.0f' % (
            side, _turned(pos, nrm, tris, share, place, turn) / 100, radius, left / 100))
        for i, used, span in spans:
            bones = weight_maps[prims[i]['part']]
            spare = [np.flatnonzero(bones == names.index(x)) if x in names else ()
                     for x in (ABOVE % side, JOINT % side)]
            prims[i] = _reweighted(prims[i], used, share[span], new[span], below[bones], spare)
    log('  cloth turned inside out at a bent elbow (%.0f cm2 in a stance): %s' % (worst / 100, '; '.join(said)))
    return prims


def _reweighted(prim, used, was, new, below, spare):
    """A prim whose vertices `used` hang from below the elbow by the share new, not was: each side's bones by what they
    had of it. A vertex with none on a side takes the first of that side's `spare` bones (above, below) for its
    lightest."""
    joints, weights = prim['joints'].copy(), prim['weights'].astype(np.float64)
    low = below[joints[used]]
    w = weights[used] / np.maximum(weights[used].sum(1, keepdims=True), 1e-9)
    w = np.where(low, w * (new / np.maximum(was, 1e-9))[:, None], w * ((1 - new) / np.maximum(1 - was, 1e-9))[:, None])
    j = joints[used]
    for bones, bare, part in ((spare[0], was > 1 - 1e-6, 1 - new), (spare[1], was < 1e-6, new)):
        take = np.flatnonzero(bare & (part > 1e-3))
        if len(bones) and len(take):
            slot = w[take].argmin(1)
            j[take, slot], w[take, slot] = bones[0], part[take]
    joints[used], weights[used] = j, w / np.maximum(w.sum(1, keepdims=True), 1e-9)
    return dict(prim, joints=joints, weights=weights.astype(prim['weights'].dtype))
