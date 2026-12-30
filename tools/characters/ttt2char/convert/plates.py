"""Stiff plates worn on the skin (a definition's PLATES: Gigas's armour).

Tekken 7 carries such a plate on a helper bone of its own, TTT2's skeleton has none, and the plate hangs from the bones
nearest to it while the skin under it follows its limb: Gigas's shoulders came through their plates in a punch, and a
raised thigh swallowed most of the plate at its side (8000 mm2 of it, in a step back already). Given the skin's weights
the plates bent like rubber. under() gives the skin the plate's: what lies under a plate moves with it and cannot come
through, and it stretches beside the plate, where skin may.

Written for this project (no third-party code).
"""
import numpy as np

UNDER = 25.0            # mm: skin this near a plate's vertices moves with the plate ..
BESIDE = 70.0           # .. and from here on as it did
NEAREST = 6             # of the plates' vertices: the skin's new weights are theirs, the nearer the more
SEAM = (1.0, 40.0)      # mm: skin this near a vertex of something else is sewn to it and stays (his trousers' waist is
                        # 0.6 from his top's and opened to a black slit in a crouch); from the second on it is free


def _sides(names):
    """-1 for the bones of the right limbs (.._R, .._R_jnt), 1 for the left's, 0 for the others."""
    ends = [n.split(':')[-1].removesuffix('_jnt')[-2:] for n in names]
    return np.array([{'_R': -1, '_L': 1}.get(e, 0) for e in ends])


def _table(prim, vertices, count):
    """The weights of a prim's vertices as a table (vertex, its part's bone)."""
    out = np.zeros((len(vertices), count))
    np.add.at(out, (np.arange(len(vertices))[:, None], prim['joints'][vertices]),
              prim['weights'][vertices].astype(np.float64))
    return out / np.maximum(out.sum(1, keepdims=True), 1e-9)


def _free(points, others):
    """How far each of points (n, 3) may leave its place: 0 at a seam with others (m, 3), 1 from SEAM[1] on."""
    gap = np.array([np.linalg.norm(others - p, axis=1).min(initial=np.inf) for p in points])
    seam = points[gap < SEAM[0]]
    away = np.array([np.linalg.norm(seam - p, axis=1).min(initial=np.inf) for p in points])
    return np.clip(away / SEAM[1], 0, 1)


def under(prims, plates, weight_maps, names, log=print):
    """The prims with the skin under stiff plates moving with them. plates: {the plates' material: the materials of the
    skin under them}, of one part each; weight_maps: {part: its bones in the skeleton of these names}. A limb's skin
    takes nothing of a bone of the other side: Gigas's calves touch at rest. Where it is sewn to something else it stays
    (SEAM)."""
    prims = list(prims)
    for plate, skins in plates.items():
        worn = [p for p in prims if p['material'] == plate]
        if not worn:
            continue
        bones = weight_maps[worn[0]['part']]
        side, moved = _sides([names[b] for b in bones]), 0
        used = [np.unique(p['tris']) for p in worn]
        at = np.concatenate([p['pos'][u] for p, u in zip(worn, used)]).astype(np.float64)
        held = np.concatenate([_table(p, u, len(bones)) for p, u in zip(worn, used)])
        mine = [p['material'] in skins and p['part'] == worn[0]['part'] for p in prims]
        others = np.concatenate([np.zeros((0, 3))] + [p['pos'][np.unique(p['tris'])] for p, m in zip(prims, mine)
                                                      if not m and p['material'] != plate]).astype(np.float64)
        for i, prim in enumerate(prims):
            if not mine[i]:
                continue
            skin = np.unique(prim['tris'])
            free = _free(prim['pos'][skin].astype(np.float64), others)
            joints, weights = prim['joints'].copy(), prim['weights'].copy()
            own = _table(prim, skin, len(bones))
            for row, v in enumerate(skin):
                gap = np.linalg.norm(at - prim['pos'][v], axis=1)
                share = np.clip((BESIDE - gap.min()) / (BESIDE - UNDER), 0, 1) * free[row]
                if share <= 0:
                    continue
                near = np.argsort(gap, kind='stable')[:NEAREST]
                new = (1 / (gap[near] + 2.0)) @ held[near]
                new[side * np.sign(own[row] @ side) < 0] = 0
                if new.sum() <= 0:
                    continue
                new = share * new / new.sum() + (1 - share) * own[row]
                most = np.argsort(-new, kind='stable')[:joints.shape[1]]
                joints[v], weights[v] = 0, 0
                joints[v, :len(most)], weights[v, :len(most)] = most, new[most] / new[most].sum()
                moved += 1
            prims[i] = dict(prim, joints=joints, weights=weights)
        log('  under the plates of %s: %d vertices move with them' % (plate, moved))
    return prims
