"""The backs of cloth Tekken 7 draws from both sides (its materials' TwoSided: Eliza's skirt, sleeve frills and roses,
Katarina's coat, Josie's skirt, Geese's hakama, Akuma's trousers).

TTT2 draws no body polygon from both sides (of twelve of its own fighters only the lashes and hair cards), and with
the back left out such a sheet is a hole where its inside is looked at: of the far side of Eliza's skirt only the
folds that happen to turn round were drawn, a row of black shreds hanging under her hem. Drawn with no culling the
back would be lit as the front, bright inside a coat. So the triangles whose back shows are there twice, the second
time turned round, their normals too, on vertices of their own.

find() takes those that show: by covered.py's depth test, in patches of PATCH at least (a shoe's and a glove's seams
have a few square millimetres each), and what lies within GROW of them, for the poses that open the cloth farther.

The inside of a fold sees little but the floor, and the title's shadows are its main lamp's alone: its two coloured
lamps behind a fighter lit the backs in the folds of Geese's hakama pure red, slivers 10 to 30 pixels wide at 2560 x
1440, and made dark red specks of the black frills under Eliza's skirt. So a back's normals lean down (lean()), out of
the lamps' way, and its material is the front's less the shine (matt()): no lamp glints in there. The same lamps lit
the strips between two pleats, 2 to 5 mm wide until a pose opens them, whose corners have the pleats' normals and not
their own: folds() gives them that. (In a strip that narrow already from 60 degrees off, FOLD_NARROW,
and leaned down as a back: the edge of the pleat under his long belt end, 64 to 78 off, was a bright red sliver yet, and
a black hook in ray traced light; with its own normal the red lamp still lit it.)

The back of such an edge is lit as the pleat's beside it (pleats()): 1.7 mm high and 30 to 45 long as he stands, it
hangs with one side on his knee and with the other on the cloth's own joints, and in his taunt it was torn 30 mm open
and turned over, two bright red triangles low on his right leg. It joins an outer sheet to an inner one, and what is
seen round its back then is the inner one's back, dark: it has that one's normals at every corner. (Its own normals or
the two sheets' mixed: red yet, or half of it. Without a back: a slit to see through between his legs in a kick.)

Not every fold is one for good. The model is made with its legs together, and the strip under Akuma's crotch is tucked
up between them, turned over: its triangles look up, its normals down, where the cloth looks once his legs open. With
normals of its own that strip was a ragged hole, black or red by the lamps, in the squat of his taunt (71 of its 72
corners fit there as they were made, by 0.9 of 1; their triangles' normals by -0.4). So opened() spreads both legs, and
a triangle that comes to look where its corners do keeps their normals: all 74 corners on his trousers and none of 415
on his jacket, the strip under Geese's hakama as well (41 of 2365), 2 of 4577 of Eliza's, none of Josie's, Katarina's
and Kunimitsu's. (Cloth that swings hangs down whatever a leg does: turned with it, 24 corners of the hakama's pleats
came through as well, and one went from brown to black in his taunt.)

A strip that hangs free (strips(): Kunimitsu's scarf ends, Geese's belt ends) has no inside: its back is lit as its
front is. Leaned down, the back Kunimitsu's ends turn to the camera most of the time took the floor's colour alone,
brown or blue without their flowers, as if one saw through them.

Written for this project (no third-party code).
"""
import copy

import numpy as np

from . import covered
from .remesh8 import islands

SHOWS = 0.25            # a triangle's back shows if this share of it does, from a direction it faces
PATCH = 1000.0          # mm2: the least that shows in one piece
GROW = 50.0             # mm: how far round it the back is drawn as well
LEAN = 3.0              # how far a back's normal leans down, of its own length (1: the specks stayed, half as bright)
STRIP = (300.0, 200.0)  # mm: a strip is longer than the first and narrower than the second (hers 1395 x 154, his 397 x
                        # 65; the next, half of Eliza's skirt, 511 x 349)
FOLD_COS = 0.2          # a corner whose normal is further than acos(this) (78 degrees) from its triangle's is a fold's
FOLD_NARROW = (8.0, 0.5)    # .. in a triangle lower than the first (mm; his pleats' edges 2 to 6), than acos(second)
PLEAT = 0.1             # .. and such a triangle lower than this part of its length is a pleat's edge (his: 202 of 219;
                        # of the fine mesh of Eliza's frills and skirt, whose inside is seen, 8 of 1399)
OPEN = np.radians(60.0) # how far each leg goes out to the side to open what is folded between them ..
OPEN_FITS = 0.5         # .. and how well a triangle's corners' normals fit it then (their mean cosine) to be kept
LEG = 'MOMO_%s_jnt'     # TTT2's hip joint ..
LEG_HELPERS = ('MOMO_0_%s', 'MOMO_50_%s')   # .. the helpers that turn with it but hang from the hips ..
SWINGS = '_cloth'       # .. and the bones of swinging cloth, which hangs down whatever the leg does: its folds stay


def _near(points, others, reach):
    """Which points (n, 3) lie within about `reach` of one of others (m, 3): in the same or a neighbouring cell."""
    cells = np.floor(np.concatenate([points, others]) / reach).astype(np.int64)
    cells -= cells.min(0) - 1
    size = cells.max(0) + 2
    full = np.zeros(size, bool)
    full[tuple(cells[len(points):].T)] = True
    grown = full.copy()
    for axis in range(3):
        grown |= np.roll(grown, 1, axis) | np.roll(grown, -1, axis)
    return grown[tuple(cells[:len(points)].T)]


def find(prims, both, log=print):
    """{number of a prim: bool for each of its triangles, whether its back is drawn too}, for the prims whose material
    both(name) says is drawn from both sides. All prims given hide one another."""
    two = [i for i, p in enumerate(prims) if len(p['tris']) and both(p['material'])]
    if not two:
        return {}
    corners = [p['pos'][p['tris']].astype(np.float64) for p in prims]
    sides = [np.where((covered._faces(c) * p['nrm'][p['tris']].sum(1)).sum(1) < 0, -1, 1)
             for c, p in zip(corners, prims)]
    share = covered.faced_share(np.concatenate(corners + [corners[i] for i in two]),
                                np.concatenate(sides + [-sides[i] for i in two]))[sum(len(c) for c in corners):]
    out, at, drawn = {}, 0, []
    for i in two:
        c = corners[i]
        shows = share[at:at + len(c)] >= SHOWS
        at += len(c)
        if not shows.any():
            continue
        points = np.unique(np.round(c.reshape(-1, 3), 2), axis=0, return_inverse=True)[1].reshape(-1, 3)
        piece = islands(points.max() + 1, points[shows])[points[:, 0]]
        area = np.linalg.norm(covered._faces(c), axis=1) / 2
        shows &= np.bincount(piece[shows], area[shows], piece.max() + 1)[piece] >= PATCH
        if not shows.any():
            continue
        out[i] = _near(c.mean(1), c[shows].mean(1), GROW)
        drawn.append('%s %d of %d' % (prims[i]['material'], out[i].sum(), len(c)))
    if drawn:
        log('  cloth drawn from both sides: the backs of %s triangles' % ', '.join(drawn))
    return out


def strips(pos, tris):
    """Which triangles (t, 3) are of a strip of cloth hanging free: a piece joined by its corners' places (a seam in its
    texture joins it) that is as long and as narrow as STRIP says."""
    out = np.zeros(len(tris), bool)
    if not len(tris):
        return out
    at = np.unique(np.round(pos[tris].reshape(-1, 3), 2), axis=0, return_inverse=True)[1].reshape(-1, 3)
    piece = islands(at.max() + 1, at)[at[:, 0]]
    for i in np.unique(piece):
        mine = piece == i
        p = pos[np.unique(tris[mine])].astype(np.float64)
        p -= p.mean(0)
        size = np.ptp(p @ np.linalg.svd(p, full_matrices=False)[2].T, axis=0)
        out[mine] = len(size) > 1 and size[0] > STRIP[0] and size[1] < STRIP[1]
    return out


def turned(tris, count):
    """The triangles `tris` (k, 3) turned round on vertices of their own, numbered from count on -> (those triangles,
    the vertices the new ones are copies of)."""
    of, new = np.unique(tris, return_inverse=True)
    return new.reshape(-1, 3)[:, [0, 2, 1]] + count, of


def opened(pos, joints, weights, names, parents, world):
    """The vertices (n, 3) with both legs out to the side by OPEN -> (their positions, how each is turned (n, 3, 3)).
    joints, weights (n, 4): the bones each hangs from, of a skeleton with these names, parents and world matrices at
    rest."""
    names = [x.split(':')[-1] for x in names]
    turn, shift = np.tile(np.eye(3), (len(names), 1, 1)), np.zeros((len(names), 3))
    for side in 'RL':
        if LEG % side not in names:
            continue
        hip = names.index(LEG % side)
        leg = np.array([x in [h % side for h in LEG_HELPERS] for x in names])
        for i, p in enumerate(parents):          # (a parent comes before its children)
            leg[i] |= (i == hip or p >= 0 and leg[p]) and SWINGS not in names[i]
        place = np.asarray(world[hip])[:3, 3]
        angle = OPEN * np.sign(place[0])
        out = np.array([[np.cos(angle), -np.sin(angle), 0], [np.sin(angle), np.cos(angle), 0], [0, 0, 1]])
        turn[leg], shift[leg] = out, place - out @ place
    w = weights / np.maximum(weights.sum(1, keepdims=True), 1e-9)
    turned = np.einsum('vk,vkij->vij', w, turn[joints])
    return np.einsum('vij,vj->vi', turned, pos) + np.einsum('vk,vki->vi', w, shift[joints]), turned


def _faces(pos, tris):
    face = np.cross(pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]]).astype(np.float64)
    return face, np.linalg.norm(face, axis=1)


def _unfolds(tris, nrm, face, way, away, pose):
    """Which triangles, with the legs open (pose: opened()'s), look where those of their corners' normals do that are
    `away` at rest, and more so than where their own normals at rest come to look (face, wound the way: 1 or -1)."""
    pos, turned = pose
    now, size = _faces(pos, tris)
    now *= way / np.maximum(size, 1e-9)[:, None]

    def fits(normals):
        normals = np.einsum('tkij,tkj->tki', turned[tris], normals)
        normals /= np.maximum(np.linalg.norm(normals, axis=2, keepdims=True), 1e-9)
        return (np.einsum('ti,tki->tk', now, normals) * away).sum(1) / np.maximum(away.sum(1), 1)
    made = fits(nrm[tris].astype(np.float64))
    return (made > OPEN_FITS) & (made > fits(np.repeat(face[:, None], 3, axis=1)))


def folds(pos, nrm, tris, pose=None):
    """The corners of triangles (t, 3) whose normal points away from their own triangle (FOLD_COS; all three of a narrow
    one, FOLD_NARROW), on vertices of their own -> (the triangles, the vertices the new ones are copies of, the new
    ones' normals: their triangles', which of them are a narrow triangle's alone). The triangles face the side most of
    their corners' normals do. pose: the vertices with the legs open (opened()): what is no fold there is none."""
    face, size = _faces(pos, tris)
    way = -1.0 if (face * nrm[tris].sum(1)).sum() < 0 else 1.0
    face *= way
    along = np.einsum('ij,ikj->ik', face / np.maximum(size, 1e-9)[:, None], nrm[tris].astype(np.float64))
    longest = np.linalg.norm(pos[tris[:, [1, 2, 0]]].astype(np.float64) - pos[tris], axis=2).max(1)
    narrow = size < FOLD_NARROW[0] * longest
    away = (along < np.where(narrow, FOLD_NARROW[1], FOLD_COS)[:, None]) & (size > 0)[:, None]
    away |= (narrow & away.any(1))[:, None]      # (a narrow one whole: half of it dark, half lit is a sliver yet)
    if pose is not None:
        away &= ~_unfolds(tris, nrm, face, way, away, pose)[:, None]
    of, new = np.unique(tris[away], return_inverse=True)
    own = np.zeros((len(of), 3))
    np.add.at(own, new.reshape(-1), np.repeat(face, away.sum(1), axis=0))
    good = np.linalg.norm(own, axis=1) > 1e-9
    own[~good] = nrm[of[~good]]                  # (two sides of one fold cancel out)
    edge = np.ones(len(of), bool)
    edge[new.reshape(-1)[~np.repeat(narrow, away.sum(1))]] = False
    out = tris.copy()
    out[away] = new.reshape(-1) + len(pos)
    return out, of, own / np.maximum(np.linalg.norm(own, axis=1, keepdims=True), 1e-9), edge


def pleats(pos, nrm, tris, edge):
    """What the backs of pleats' edges are lit by, triangles (t, 3) as long and narrow as PLEAT whose corners are all a
    narrow triangle's alone (edge, of folds(): the last of the vertices): -> (their vertices, a normal for each): the
    corners' own one (nrm: as modelled) whose back looks away from the body's axis the most, the inner sheet's."""
    alone = np.concatenate([np.zeros(len(pos) - len(edge), bool), edge])
    longest = np.linalg.norm(pos[tris[:, [1, 2, 0]]].astype(np.float64) - pos[tris], axis=2).max(1)
    tris = tris[alone[tris].all(1) & (_faces(pos, tris)[1] < PLEAT * longest ** 2)]
    out = pos[tris].mean(1) * (1.0, 0.0, 1.0)
    back = -np.einsum('ikj,ij->ik', nrm[tris], out / np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-9))
    best = {}
    for corners, along in zip(tris, back):       # (a vertex of two such triangles: the better one's)
        c = int(along.argmax())
        for v in corners:
            best[int(v)] = max(best.get(int(v), (-2.0, 0)), (float(along[c]), int(corners[c])))
    return np.array(list(best), np.int64), nrm[[v for _, v in best.values()]].reshape(-1, 3)


def lean(normals):
    """A back's normals (n, 3) leaned down by LEAN, less the more they look up (one straight up stays), of length 1."""
    out = np.array(normals, np.float64)
    out[:, 1] -= LEAN * (1.0 - np.maximum(out[:, 1], 0.0))
    return out / np.maximum(np.linalg.norm(out, axis=1, keepdims=True), 1e-9)


def matt(mat):
    """The material `mat` (a NUD's) without highlight and mirror."""
    out = copy.deepcopy(mat)
    out['props'] = [(n, [0.0] * 3 + list(v[3:]) if n == 'NU_vReg_00' else list(v[:3]) + [0.0] if n == 'NU_vReg_03'
                     else v) for n, v in out['props']]
    return out
