"""Tekken 8's eyebrows and lashes as TTT2's: blended layers over the face.

Tekken 8 draws them as masked cards, a strand solid wherever its opacity passes the material's clip value (0.3), each
card a few cells of an atlas that is mostly empty (512-1024 texels a side; Clive's lashes use 70 x 40 of 1024). TTT2's
overlay shader blends by the alpha instead (its own brows and lashes are one card of dense strands, alpha near 1): the
strands, half transparent (Reina's fainter rows are 0.4) and a texel wide, came out as dots. So
* the texture is cut to the part of the atlas the cards use (boxes),
* its alpha is what Tekken 8 draws: 1 where the strand passes the clip, soft over SOFT round it, its colour filled in
  under the rest (no black mixed in at a strand's edges, nor in the smaller mips),
* a lash is as wide as TTT2's: Tekken 8's are 0.15-0.2 mm, half a pixel on the select screen and less in a fight, and
  what the smaller mips kept of them was dots again; TTT2's are 0.4-0.5 mm, darkest in the middle. Theirs are blurred
  by WIDE and made STRONG times as dark (0.8 in the middle), a texel TEXEL of a millimetre; those under the eye BELOW
  of that (a lash of TTT2's lower row is 0.57 at its darkest, of its upper one 0.9),
* its colour is LEVEL of Tekken 8's: over the fighters both games have, TTT2's brows (17) and lashes (22) are 0.60 and
  0.62 of the encoded colour Tekken 8 lights as hair.

The eyebrows are then drawn once more as TTT2's own are: a sheet of the face's skin, SHEET_OFFSET over it (Jun's lies
0.5 mm over hers everywhere), with the brow painted on it. Tekken 8's are a hundred strips of strands lying over one
another (Reina's 1,208 vertices, where Jun's sheet has 38): drawn as blended layers each hid the strands under its
clear parts, and at the select screen's size, where a strand is under a pixel, what was left were black dots. sheet()
draws the strips from the front of each brow (its own plane, SHEET_OVER samples a texel), so a texel is as dark as
the strands cover it. Tekken 7's Negan has such strips too, over a painted brow: both on one sheet.

Written for this project from the files themselves (no third-party code).
"""
import numpy as np
from PIL import Image

from .lids import parts
from .srgb import linear_to_srgb, srgb_to_linear

SIDE = 256                      # texels: the longest side of a lash's texture
TEXEL = 0.12                    # mm: .. of its texels
WIDE = 0.12                     # mm: a lash's blur (its Gaussian's sigma)
STRONG = 1.6
BELOW = 0.6                     # the lashes under the eye against those over it
LOWER = 0.57                    # .. how dark TTT2's are at their darkest (the median over its texture's columns)
LEAST_BLUE = 0.37               # of its red: a brow's blue as stored (TTT2's own: Paul's .37, Lili's .64)
SOFT = 0.2                      # of opacity: a strand's edge runs from clear to solid over this, about the clip value
LEVEL = 0.6
EDGE = 0.004                    # of the atlas: kept round the cards' UVs
WHOLE = 0.8                     # cards using more of the atlas than this keep all of it
SHEET = (256, 64)               # texels: one eyebrow's part of the sheet's texture (TTT2's brows' own size)
SHEET_OVER = 4                  # samples a side of each of them
SHEET_OFFSET = 0.5              # mm
SHEET_ROOM = 1.5                # mm: the sheet's rim round the strands (its edge's texels stay clear)
SHEET_NEAR = 9.0                # mm: the skin this close to the strips is the brow's


def boxes(prims, names):
    """{material: (u0, v0, u1, v1), the part of its atlas its cards use} for the materials `names` whose UVs all lie in
    the atlas (0..1, EDGE over: Miary Zo's by a hundredth)."""
    out = {}
    for name in names:
        uv = [p['uv'][np.unique(p['tris'])] for p in prims if p['material'] == name and len(p['tris'])]
        if not uv:
            continue
        uv = np.concatenate(uv)
        lo, hi = uv.min(0) - EDGE, uv.max(0) + EDGE
        if (lo < -0.05).any() or (hi > 1.05).any() or (hi - lo).prod() > WHOLE:
            continue
        lo, hi = np.maximum(lo, 0.0), np.minimum(hi, 1.0)
        out[name] = (float(lo[0]), float(lo[1]), float(hi[0]), float(hi[1]))
    return out


def lower_share(prim, joints, names):
    """Each vertex's (n,) weight on the lower eyelids' joints less that on the upper ones': > 0: a lash under the eye's.
    joints: TTT2's joint of each of the primitive's own (model.build's weight map), names: TTT2's joints' names."""
    lid = np.array([('Sita' in n) * 1.0 - ('Uwa' in n) if 'Mabuta' in n else 0.0 for n in names])
    return (lid[joints[prim['joints']]] * prim['weights']).sum(1)


def below(prim, share):
    """Which vertices (n,) of a primitive of lashes are lashes under an eye, card by card (share: lower_share's)."""
    part = parts(prim['pos'], prim['tris'])
    return (np.bincount(part, share) > 0)[part]


def lighter_below(alpha, cards, shares):
    """A Tekken 7 lash texture's opacity (H, W) with the lashes under the eye no darker than TTT2's own (LOWER; most of
    Tekken 7's are TTT2's texture, Shaheen's are solid black: a scribble round his eyes). cards: the material's
    primitives, shares: their lower_share (both rows can be one ring: then vertex by vertex); as it is when both rows
    share a part of the texture."""
    whole = [below(p, k) for p, k in zip(cards, shares)]
    if any(k[p['tris']].any() for p, k in zip(cards, whole)):
        shares = [np.where(k, 1.0, -1.0) for k in whole]
    under, over = (np.concatenate([p['uv'][np.intersect1d(p['tris'], np.nonzero(want * k > 0)[0])]
                                   for p, k in zip(cards, shares)]) for want in (1, -1))
    if not len(under) or not len(over):
        return alpha
    v0, v1 = under[:, 1].min(), under[:, 1].max()
    if min(v1, over[:, 1].max()) - max(v0, over[:, 1].min()) > 0.1 * (v1 - v0):
        return alpha
    h = alpha.shape[0]
    rows = np.unique(np.arange(int(np.floor(v0 * h)), int(np.ceil(v1 * h))) % h)
    out = alpha.copy()
    out[rows] *= min(1.0, LOWER / max(float(np.median(alpha[rows].max(0))), 1e-3))
    return out


def warm(rgb):
    """A Tekken 7 brow's or lash's colours (linear rgb) with TTT2's least blue: that game's tints can take all of it
    (Lidia's brows, stored 74 48 2, were olive on her face; brown in Tekken 7's pictures, whose light adds a colourless
    shine to them)."""
    encoded = linear_to_srgb(np.clip(rgb, 0, 1))
    encoded[..., 2] = np.maximum(encoded[..., 2], LEAST_BLUE * encoded[..., 0])
    return srgb_to_linear(encoded).astype(np.float32)


def lit_as_hair(rgb):
    """The colours (linear) of a brow or beard of strands in Tekken 7's hair shader (Negan's) as TTT2's overlay draws
    them: LEVEL of the encoded ones, as Tekken 8's. Taken as they are they were as light as his skin (113 92 84 on
    118 83 75), dark brown in his pictures."""
    return srgb_to_linear(linear_to_srgb(np.clip(rgb, 0, 1)) * LEVEL).astype(np.float32)


def moved(uv, box, low):
    """The UVs (n, 2) of lashes in the texture strands makes, cut to `box`: those of the vertices `low` (n,) in its
    lower half."""
    lo, hi = np.array((box or (0.0, 0.0))[:2]), np.array((box or (1.0, 1.0))[-2:])
    at = np.clip((uv - lo) / (hi - lo), 0, 1)
    return at * (1.0, 0.5) + np.where(low, 0.5, 0.0)[:, None] * (0.0, 1.0)


def spans(prims, name):
    """How many mm the cards of material `name` run over in a unit of u and of v (the medians over their triangles)."""
    pos = np.concatenate([p['pos'][p['tris']] for p in prims if p['material'] == name]).astype(np.float64)
    uv = np.concatenate([p['uv'][p['tris']] for p in prims if p['material'] == name]).astype(np.float64)
    e1, e2, d1, d2 = pos[:, 1] - pos[:, 0], pos[:, 2] - pos[:, 0], uv[:, 1] - uv[:, 0], uv[:, 2] - uv[:, 0]
    det = d1[:, 0] * d2[:, 1] - d2[:, 0] * d1[:, 1]
    ok = np.abs(det) > 1e-12
    along = [(e1 * d2[:, 1:] - e2 * d1[:, 1:])[ok] / det[ok, None],
             (e2 * d1[:, :1] - e1 * d2[:, :1])[ok] / det[ok, None]]
    return tuple(float(np.median(np.linalg.norm(a, axis=1))) if ok.any() else 1.0 for a in along)


def _blurred(a, sigma, axis):
    """a (H, W) blurred along `axis` by a Gaussian of `sigma` texels, clear round it."""
    reach = int(np.ceil(3 * sigma))
    at = np.arange(-reach, reach + 1)
    weights = np.exp(-0.5 * (at / max(sigma, 1e-3)) ** 2)
    weights /= weights.sum()
    wide = np.pad(a, [(reach, reach) if k == axis else (0, 0) for k in (0, 1)])
    n = a.shape[axis]
    return sum(w * np.take(wide, np.arange(n) + k, axis) for k, w in enumerate(weights))


def strands(rgb, alpha, clip, box=None, span=None, strong=STRONG):
    """A lash's texture (linear rgb (H, W, 3), its opacity (H, W)) as TTT2's overlay draws it -> (rgb, alpha), cut to
    `box`, and under it again for the lashes under the eye; span: spans', the mm its cards run over in a unit of u and
    v; strong: what its cover is multiplied by."""
    from ..tekken8.bake import fill_under
    encoded = linear_to_srgb(fill_under(rgb, alpha >= clip)) * LEVEL
    solid = np.clip((alpha - clip) / SOFT + 0.5, 0, 1)
    h, w = alpha.shape
    u0, v0, u1, v1 = box or (0.0, 0.0, 1.0, 1.0)
    long = [(u1 - u0) * span[0], (v1 - v0) * span[1]] if span else [(u1 - u0) * w * TEXEL, (v1 - v0) * h * TEXEL]
    size = tuple(int(np.clip(2 ** np.ceil(np.log2(max(n, 1e-3) / TEXEL)), 16, SIDE)) for n in long)
    planes = []
    for a in (*np.moveaxis(encoded, -1, 0), solid):
        bigger = [n >= m for n, m in zip(size, ((u1 - u0) * w, (v1 - v0) * h))]
        planes.append(np.asarray(Image.fromarray(a.astype(np.float32)).resize(
            size, Image.BICUBIC if all(bigger) else Image.BOX, box=(u0 * w, v0 * h, u1 * w, v1 * h))))
    cover = np.clip(planes[3], 0, 1)
    for axis, n in ((1, 0), (0, 1)):
        cover = _blurred(cover, WIDE * size[n] / long[n], axis)
    colour = srgb_to_linear(np.clip(np.stack(planes[:3], -1), 0, 1)).astype(np.float32)
    cover = np.clip(strong * cover, 0, 1).astype(np.float32)
    return np.concatenate([colour, colour]), np.concatenate([cover, BELOW * cover])


def _frame(points, normals):
    """An eyebrow's own plane, from its strips' points and the skin's normals under them (n, 3): (origin, the unit axes
    along it (+x of the face), up and out)."""
    out = normals.mean(0) / np.linalg.norm(normals.mean(0))
    flat = points - points.mean(0)
    flat = flat - (flat @ out)[:, None] * out
    along = np.linalg.svd(flat, full_matrices=False)[2][0]
    along = along * (1.0 if along[0] >= 0 else -1.0)
    return points.mean(0), along, np.cross(out, along), out


def _drawn(at, uv, tris, rgb, alpha, size):
    """Triangles (their corners' texel places `at` (n, 2) in a picture of `size` (w, h), uv (n, 2) into the texture)
    drawn over one another -> (rgb (h, w, 3), how much they cover (h, w))."""
    w, h = size
    clear, colour, weight = np.ones((h, w)), np.zeros((h, w, 3)), np.zeros((h, w))
    th, tw = alpha.shape
    for t in tris:
        p, q = at[t], uv[t]
        d = np.linalg.det(np.array([p[1] - p[0], p[2] - p[0]]))
        x0, y0 = np.maximum(np.floor(p.min(0)).astype(int), 0)
        x1, y1 = np.minimum(np.ceil(p.max(0)).astype(int), (w, h))
        if abs(d) < 1e-9 or x1 <= x0 or y1 <= y0:
            continue
        x, y = np.meshgrid(np.arange(x0, x1) + 0.5 - p[0, 0], np.arange(y0, y1) + 0.5 - p[0, 1])
        b = (x * (p[2, 1] - p[0, 1]) - y * (p[2, 0] - p[0, 0])) / d
        c = (y * (p[1, 0] - p[0, 0]) - x * (p[1, 1] - p[0, 1])) / d
        inside = (b >= 0) & (c >= 0) & (b + c <= 1)
        if not inside.any():
            continue
        at_uv = q[0] + b[inside][:, None] * (q[1] - q[0]) + c[inside][:, None] * (q[2] - q[0])
        tx = (np.mod(at_uv[:, 0], 1) * tw).astype(int) % tw
        ty = (np.mod(at_uv[:, 1], 1) * th).astype(int) % th
        yy, xx = np.nonzero(inside)
        yy, xx, a = yy + y0, xx + x0, alpha[ty, tx]
        clear[yy, xx] *= 1 - a
        colour[yy, xx] += a[:, None] * rgb[ty, tx]
        weight[yy, xx] += a
    return colour / np.maximum(weight, 1e-6)[..., None], np.where(weight > 0, 1 - clear, 0)


def sheet(layers, skins, level=LEVEL):
    """Eyebrows painted on the skin under them (`skins`: the face's skin primitives). layers: from the lowest to the
    top one (its strips, primitives as model.load_tekken7_model's: 'pos', 'uv', 'tris' ..; their texture's linear rgb
    and opacity; its clip value, None: a painted brow, blended as it is) -> (one primitive, rgb, alpha) or None without
    skin under them."""
    from ..tekken8.bake import fill_under
    strips = []
    for brows, rgb, alpha, clip in layers:
        pos = np.concatenate([p['pos'][p['tris']] for p in brows]).astype(np.float64)          # (triangles, 3, 3)
        uv = np.concatenate([p['uv'][p['tris']] for p in brows]).astype(np.float64)
        if clip is not None:
            rgb, alpha = fill_under(rgb, alpha >= clip), np.clip((alpha - clip) / SOFT + 0.5, 0, 1)
        strips.append((pos, uv, linear_to_srgb(rgb) * level, alpha))
    left = [pos[:, :, 0].mean(1) >= 0 for pos, *_ in strips]
    sides = [k for k in (left, [~k for k in left]) if any(x.any() for x in k)]
    pieces, pictures = [], []
    for n, side in enumerate(sides):
        flat = np.concatenate([pos[k].reshape(-1, 3) for k, (pos, *_) in zip(side, strips)])
        some = flat[np.linspace(0, len(flat) - 1, min(len(flat), 400)).astype(int)]
        under = []
        for skin in skins:
            middle = skin['pos'][skin['tris']].mean(1)
            near = (np.abs(middle - flat.mean(0)) < np.ptp(flat, axis=0) / 2 + SHEET_NEAR).all(1)
            under.append((skin, np.nonzero(near)[0]))
        normals = [s['nrm'][s['tris'][k]].reshape(-1, 3) for s, k in under if len(k)]
        if not normals:
            return None
        origin, along, up, out = _frame(flat, np.concatenate(normals))
        plane = np.stack([along, -up], 1)
        low, high = ((flat - origin) @ plane).min(0) - SHEET_ROOM, ((flat - origin) @ plane).max(0) + SHEET_ROOM
        size = np.array(SHEET) * SHEET_OVER
        colour, cover = np.zeros((size[1], size[0], 3)), np.zeros((size[1], size[0]))
        for k, (pos, uv, encoded, solid) in zip(side, strips):
            own, over = _drawn(((pos[k].reshape(-1, 3) - origin) @ plane - low) / (high - low) * size,
                               uv[k].reshape(-1, 2), np.arange(3 * int(k.sum())).reshape(-1, 3), encoded, solid, size)
            colour = colour * (1 - over[..., None]) + own * over[..., None]
            cover = cover + over - cover * over
        box = (SHEET[1], SHEET_OVER, SHEET[0], SHEET_OVER)
        cover = cover.reshape(box).mean((1, 3))
        colour = colour.reshape(box + (3,)).mean((1, 3)) / np.maximum(cover, 1e-6)[..., None]
        pictures.append((colour, cover))
        for skin, near in under:
            tris = skin['tris'][near]
            if not len(tris):
                continue
            at = ((skin['pos'] - origin) @ plane - low) / (high - low)
            lying = np.array([np.abs(some - p).sum(1).min() for p in skin['pos'][tris].mean(1)]) < 2 * SHEET_NEAR
            touches = ((at[tris].max(1) > 0) & (at[tris].min(1) < 1)).all(1)
            tris = tris[lying & touches & (skin['nrm'][tris].sum(1) @ out > 0)]
            if len(tris):
                pieces.append((skin, tris, at * (1.0, 1.0 / len(sides)) + (0.0, n / len(sides))))
    if not pieces:
        return None
    made, start = {}, 0
    for key in ('pos', 'nrm', 'tan', 'joints', 'weights', 'uv', 'tris'):
        made[key] = []
    for skin, tris, at in pieces:
        used, tris = np.unique(tris, return_inverse=True)
        for key in ('nrm', 'tan', 'joints', 'weights'):
            made[key].append(skin[key][used])
        made['pos'].append(skin['pos'][used] + SHEET_OFFSET * skin['nrm'][used])
        made['uv'].append(at[used])
        made['tris'].append(tris.reshape(-1, 3) + start)
        start += len(used)
    prim = dict(layers[-1][0][0], part=pieces[0][0]['part'], **{key: np.concatenate(v) for key, v in made.items()})
    picture = fill_under(np.concatenate([c for c, _ in pictures]).astype(np.float32),
                         np.concatenate([a for _, a in pictures]) > 0.02)
    return prim, srgb_to_linear(np.clip(picture, 0, 1)).astype(np.float32), \
        np.concatenate([a for _, a in pictures]).astype(np.float32)
