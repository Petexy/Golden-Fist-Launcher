"""An added fighter's teeth and mouth, as bright as TTT2's own.

TTT2's fighters share one mouth texture and one of teeth, and its shader draws them as skin (2.4 x light x stored ^
2.6). The other games' are painted for shaders of their own:
* Tekken 7's men's teeth are TTT2's texture, but its women's have the mouth's shade painted in: the front teeth as
  bright (the brightest texels 140-166 of 255, TTT2's 157), the side teeth and gums near black (over the mesh a quarter
  of Lucky Chloe's is under 21 where TTT2's is under 86, half under 71 against 119). After the power an open mouth was
  grey to black. Raising every channel to one power (0.4-0.5) below the brightest texels takes it out: the quarters
  come out within 12 of TTT2's, the gums as pale (stored).
* Tekken 7's tongue and throat are TTT2's at 0.77 of its brightness.
* Noctis and Tekken 8's fighters have both in one texture: Noctis's teeth are brighter (182), Clive's darker (117,
  brown), the others' 141. With the teeth levelled alone the inside of the cheeks was stored at 133-146, 66-77, 67-79
  where TTT2's is 71-76, 39-44, 34-38 (over the mesh): five times as bright after the power. So its parts are levelled
  one by one, as much of each as the mesh shows (surface()): teeth, tongue, gums, and the cheeks and throat.
* TTT2's gums are not as dark as its cheeks: stored at 94, 90, 83, 74, 63, 53 (luma) in the first six mm from a tooth,
  where the cheek that lies against that tooth has 36-40. At the cheeks' level Noctis's and Tekken 8's gums (52-77 round
  bared teeth, TTT2's 94-99) were black triangles between the teeth. Colour does not tell the two apart, nor does the
  mesh's connection (Noctis's teeth, gums, cheeks and tongue are one piece, each of Clive's teeth is its own): a gum is
  the flesh near a tooth that looks the way the tooth looks, a cheek faces it (_gums()).
* The lips' inner side belongs to the face's skin. TTT2 paints it dark (INNER_LIP; Leroy's is 93, 30, 21), Noctis's and
  Tekken 8's have the skin's own colour there (159-186, 90-158, 90-153), three to five times as bright after the power.
  inner_lips() finds it, and it is drawn no brighter than TTT2's.
Both stood in the far corner of an open mouth as a wedge of plain red, blue or white when a lamp was behind the head,
which the game's light does not stop at the skin (Reina and Miary Zo on the select screen, Angel Jin's intro). A strong
lamp still shows there for some frames: TTT2's own mouths face it the same way and have the same colours now.

Written for this project from the files themselves (no third-party code).
"""
import re

import numpy as np

from . import occlusion
from .srgb import linear_to_srgb, srgb_to_linear

LUMA = np.array([0.299, 0.587, 0.114], np.float32)
TEETH, MOUTH = 81 / 255, 55 / 255       # the mean lumas of TTT2's two textures
TOP = 150 / 255                         # the teeth's front (between the brightest texels and what most of it has)
FRONT = 99.5                            # percent: a texture's tooth surface is as bright as its brightest texels
DARK = 4 / 255                          # added under the power: the compression's noise in black stays dark
LEAST = 0.2                             # the power
TONGUE, FLESH = 77 / 255, 41 / 255      # the mean lumas over TTT2's own meshes: the tongue; cheeks and throat
GUM = 82 / 255                          # .. and the gums, each part of them counted by its share (_gums)
WIDE = 70.0                             # mm: a mouth of TTT2's from cheek to cheek; the next two are for one that wide
GUM_ENDS = 7.0                          # mm from the teeth: there the gum is as dark as the cheeks
FINE = 2.0                              # mm: the mesh is cut to triangles of this size to tell
SAME = 0.5                              # the cosine between its normal and the nearest tooth's from which all is gum
INNER_LIP = np.array([112, 59, 51], np.float32) / 255           # TTT2's lips where they look into the mouth
LOOKS_IN, LOOKS_OUT = -0.2, 0.1         # how far a vertex's normal looks forward: that deep a colour below, none above
ON_LIPS = 0.3                           # the least share of a vertex on the lips' joints that makes it a lip's
DEEPEST = 45.0                          # mm from a lip: farther in it is not looked for
TOOTH = 0.68, 0.80                      # green over red: flesh below (TTT2's 0.55-0.61), a tooth above (0.93)


def kind(name, names):
    """'teeth', 'mouth' or 'both': what the texture of the mouth material `name` holds, by its name and whether the
    fighter's materials `names` have teeth of their own."""
    if 'teeth' in name.lower():
        return 'teeth'
    return 'mouth' if any('teeth' in n.lower() for n in names) else 'both'


def surface(prims, joints, names):
    """Where a mouth's texture lies on the mesh: {'tris', 'uv', 'pos', 'nrm' (length 1), 'flesh' (each vertex's share
    that is not the tongue)}. prims: the material's primitives, joints: TTT2's joint of each of their own, one map a
    primitive (model.build's), names: TTT2's joints' names."""
    tongue = np.array(['Bero' in n for n in names], np.float64)
    out, first = {k: [] for k in ('tris', 'uv', 'pos', 'nrm', 'flesh')}, 0
    for prim, own in zip(prims, joints):
        t, pos = np.asarray(prim['tris']), np.asarray(prim['pos'], np.float64)
        at, normal = np.asarray(prim['uv'], np.float64), np.asarray(prim['nrm'], np.float64)
        out['tris'].append(t + first)
        out['uv'].append(at if at.ndim == 2 else at[:, 0])
        out['pos'].append(pos)
        out['nrm'].append(normal / np.maximum(np.linalg.norm(normal, axis=1, keepdims=True), 1e-9))
        out['flesh'].append(1 - _share(prim, own, tongue))
        first += len(pos)
    return {k: np.concatenate(v) for k, v in out.items()}


def _share(prim, own, wanted):
    """The share (n,) of each of a primitive's vertices on the TTT2 joints `wanted` (a bool for each)."""
    return (wanted[own[prim['joints']]] * prim['weights']).sum(1)


def inner_lips(prims, joints, names):
    """Where a face's skin is the lips' inner side: an entry of occlusion.hide's ('scale': 0 there, 1 on the rest), None
    for a skin without any. Arguments: surface()'s, prims of one material."""
    lips = np.array([re.fullmatch(r'(?:cha:)?[LMR]_Lip[UDE]_Joint', n) is not None for n in names], np.float64)
    tris, uv, pos, ahead, lip, first = [], [], [], [], [], 0
    for prim, own in zip(prims, joints):
        at, normal = np.asarray(prim['uv'], np.float64), np.asarray(prim['nrm'], np.float64)
        tris.append(np.asarray(prim['tris']) + first)
        uv.append(at if at.ndim == 2 else at[:, 0])
        pos.append(np.asarray(prim['pos'], np.float64))
        ahead.append(normal[:, 2] / np.maximum(np.linalg.norm(normal, axis=1), 1e-9))
        lip.append(_share(prim, own, lips) > ON_LIPS)
        first += len(pos[-1])
    tris, uv, pos, ahead, lip = (np.concatenate(x) for x in (tris, uv, pos, ahead, lip))
    used = np.zeros(len(pos), bool)
    used[tris] = True
    lip &= used
    if not (lip & (ahead < LOOKS_IN)).any():
        return None
    # (the skin goes on inwards on the head's and the cheeks' joints: from the lips over all that looks back)
    point = np.unique(np.round(pos / 0.01).astype(np.int64), axis=0, return_inverse=True)[1].reshape(-1)
    count = point.max() + 1
    back, inside = np.zeros(count, bool), np.zeros(count, bool)
    middle = pos[lip].mean(0)
    back[point[used & (ahead < 0) & (np.linalg.norm(pos - middle, axis=1) < DEEPEST)]] = True
    inside[point[lip]] = True
    corners = point[tris]
    while True:
        reached = (inside & back)[corners].any(1)[:, None] & back[corners] & ~inside[corners]
        if not reached.any():
            break
        inside[corners[reached]] = True
    t = np.clip((ahead - LOOKS_IN) / (LOOKS_OUT - LOOKS_IN), 0, 1)
    return {'tris': tris, 'uv': uv, 'scale': np.where(inside[point], t * t * (3 - 2 * t), 1).astype(np.float32)}


def _texels(uv, shape):
    """The texels (rows, columns) of a texture of (h, w) at the places uv (n, 2)."""
    h, w = shape
    return np.floor(uv[:, 1] * h).astype(int) % h, np.floor(uv[:, 0] * w).astype(int) % w


def _finer(corners, step):
    """Triangles (t, 3, n; the first three values: mm) cut into smaller ones with no edge longer than `step` ->
    (m, 3, n)."""
    edges = np.linalg.norm((corners[:, [1, 2, 0]] - corners)[:, :, :3], axis=2).max(1)
    cuts, out = np.maximum(np.ceil(edges / step), 1).astype(int), []
    for n in np.unique(cuts):
        rows = [(i, j) for i in range(n) for j in range(n - i)]
        at = [((i, j), (i + 1, j), (i, j + 1)) for i, j in rows]
        at += [((i + 1, j), (i + 1, j + 1), (i, j + 1)) for i, j in rows if i + j < n - 1]
        at = np.array(at) / n
        weights = np.concatenate([1 - at.sum(2, keepdims=True), at], 2)
        out.append(np.einsum('tcx,smc->tsmx', corners[cuts == n], weights).reshape(-1, 3, corners.shape[2]))
    return np.concatenate(out)


def _gums(where, tooth):
    """How much of each texel is gum (h, w): 1 at a tooth, 0 from GUM_ENDS on and where the skin faces that tooth (a
    cheek, a lip) instead of looking its way. where: surface()'s, tooth: the share of tooth of each texel."""
    corners = np.concatenate([where['pos'], where['nrm'], where['uv']], 1)[where['tris']]
    teeth = occlusion._points(corners, 1.0)
    teeth = teeth[tooth[_texels(teeth[:, 6:], tooth.shape)] > 0.99]
    teeth = teeth[np.unique(np.floor(teeth[:, :3]).astype(np.int64), axis=0, return_index=True)[1]]
    if not len(teeth):
        return np.zeros(tooth.shape)

    def nearest(points):                             # (how far, which)
        out = []
        for p in np.array_split(points[:, :3], len(points) // 4096 + 1):
            apart = (p ** 2).sum(1)[:, None] + (teeth[:, :3] ** 2).sum(1) - 2 * p @ teeth[:, :3].T
            out.append((apart.min(1), apart.argmin(1)))
        apart, which = (np.concatenate(x) for x in zip(*out))
        return np.sqrt(np.maximum(apart, 0)), which
    middle = corners.mean(1)
    size = np.linalg.norm(corners[:, :, :3] - middle[:, None, :3], axis=2).max(1)
    close = nearest(middle)[0] - size < GUM_ENDS
    points = _finer(corners[close], FINE).reshape(-1, corners.shape[2])
    apart, which = nearest(points)
    t = np.clip(1 - apart / GUM_ENDS, 0, 1)
    same = (points[:, 3:6] * teeth[which, 3:6]).sum(1)
    gum = t * t * (3 - 2 * t) * np.clip(same / SAME, 0, 1)
    uv = np.concatenate([points[:, 6:], corners[~close][:, :, 6:].reshape(-1, 2)])
    other = np.append(1 - gum, np.ones(len(uv) - len(gum)))
    entry = {'tris': np.arange(len(uv)).reshape(-1, 3), 'uv': uv, 'other': other}
    return 1 - np.clip(occlusion.scale_map(entry, tooth.shape, 'other'), 0, 1)


def _parts(encoded, teeth, where):
    """A texture of teeth and mouth (as stored, (H, W, 3)) with the tongue, the gums and the rest of the flesh each as
    bright over the mesh (where: surface()'s) as TTT2's own, and its teeth from `teeth` (the same texture, levelled for
    them)."""
    h, w = encoded.shape[:2]
    pos = where['pos'] * WIDE / max(float(np.ptp(where['pos'][where['tris'], 0])), 1.0)
    where = dict(where, pos=pos)
    tongue = 1 - np.clip(occlusion.scale_map(where, (h, w), 'flesh'), 0, 1)
    ratio = encoded[..., 1] / np.maximum(encoded[..., 0], 1e-3)
    tooth = np.clip((ratio - TOOTH[0]) / (TOOTH[1] - TOOTH[0]), 0, 1) * (1 - tongue)
    gum = _gums(where, tooth)
    cheek, gums = (1 - tongue) * (1 - tooth) * (1 - gum), (1 - tongue) * (1 - tooth) * gum
    pieces = _finer(np.concatenate([where['pos'], where['uv']], 1)[where['tris']], FINE)
    area = np.linalg.norm(np.cross(pieces[:, 1, :3] - pieces[:, 0, :3], pieces[:, 2, :3] - pieces[:, 0, :3]), axis=1)
    if not area.sum():
        return teeth
    y, x = _texels(pieces[:, :, 3:].mean(1), (h, w))
    luma = area * (encoded @ LUMA)[y, x]

    def level(share, want, own=np.ones((h, w)), rest=0.0):
        """The factor that brings a share to the mean luma `want`; own: how much of each texel takes it, the rest takes
        the factor `rest`."""
        share, own = share[y, x], own[y, x]
        return (want * (area * share).sum() - rest * (luma * share * (1 - own)).sum()) / max(
            float((luma * share * own).sum()), 1e-6)
    cheeks = level(cheek, FLESH)
    # (a gum fades into the cheeks' level, which counts in its mean as in that of TTT2's own; and against its teeth it
    # is no brighter than its own game paints it: Clive's, dark and red with darker sockets, stood out in red spots)
    most = (teeth * tooth[..., None]).sum() / max(float((encoded * tooth[..., None]).sum()), 1e-6)
    gain = tongue * level(tongue, TONGUE) + cheek * cheeks + gums * min(level(gums, GUM, gum, cheeks), most)
    return teeth * tooth[..., None] + encoded * gain[..., None]


def stored(rgb, what, where=None):
    """The texture (linear rgb (H, W, 3)) of `what` (kind's) as TTT2's shader takes it; where: surface()'s, for one with
    'both' (without it only the teeth are levelled)."""
    encoded = linear_to_srgb(rgb)
    luma = encoded @ LUMA
    if what == 'mouth':
        out = encoded * MOUTH / max(float(luma.mean()), 1e-3)
    else:
        top = max(float(np.percentile(luma, FRONT)), 1e-3)

        def lifted(power):
            return TOP * ((encoded + DARK) / (top + DARK)) ** power
        low, high = LEAST, 1.0
        if what == 'teeth' and float((lifted(1.0) @ LUMA).mean()) < TEETH:
            while high - low > 0.01:
                middle = (low + high) / 2
                low, high = (low, middle) if float((lifted(middle) @ LUMA).mean()) < TEETH else (middle, high)
        out = lifted(high)
        if what == 'both' and where is not None:
            out = _parts(encoded, out, where)
    return srgb_to_linear(np.clip(out, 0, 1)).astype(np.float32)
