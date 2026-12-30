"""Player 2's costume colours: TTT2's way of colouring a costume, fitted to a Tekken fighter's 1P and 2P colours.

TTT2 gives player 2 the same model as player 1; its "colourable" cloth materials are coloured per player before they
are drawn: a pixel program of the title's (read from its own code) mixes the texture the cloth is then drawn with from
the material's slot 0 (T), its mask in slot 3 (M) and two palette colours, for each channel c:
    shade_A = saturate(T.R + NU_vReg_05.c) x A.c,  A = NU_vReg_04
    shade_B = saturate(T.R + NU_vReg_08.c) x B.c,  B = NU_vReg_07
    out.c = lerp(lerp(shade_A, shade_B, M.B), T.c, M.G)          (x M.R, which is 1)
So where M.G is 1 a texel keeps its own colour (the fingertips in Lili's gloves), where it is 0 it is a shade of A or
B. A and B are palette numbers: NU_vReg_04 = (r, g, b, 500 + NN_A), NU_vReg_07 = (r, g, b, 500 + NN_B). Palettes: XML
entries `<Color id="SELECT_ID" palette="NN" x="X" y="Y" s="S" />`, player 1's in data003[14] (key 9cdcd24f), player
2's in data003[13] (key a6e0a5e2), (x, y) a cell of the colour grid data003[10] (32 rows x 64 columns x 3 colours x
RGB f32), s a saturation step (9: the cell's colour). NU_vReg_05 and 08 come with the palette's colour as well: its
offset, the third colour of the title's own cells (0.56 of Jun's white, 0 of dark colours) and the second of ours (the
port reads it there: roster.cpp sub_06321C7C). It turns every shade over 1 - offset into the plain colour, so a
tint's is 0. The fighter's colours go into free cells of a copy of the grid (shared/'s; the port keeps the title's
grid in place, whose every cell CUSTOMIZE mode's colour picker uses, and reads the added fighters' palette entries
from the copy: roster.cpp kColourGrid).

A Tekken 7 or 8 costume changes some texels between player 1 and player 2 and keeps the others (red trims stay red).
tint() finds the material's two palette colours that miss least over all of them, and tintblocks.py the texture and the
mask (the own colour, M.G and M.B) that show both players' colours through what the title does to them: over the 24
fighters' 104 materials a block of 4 x 4 texels is off by 1.0 in CIE Lab as player 1 (median; 1.9 at 90 %), as plain
BC1's, and by 2.0 (6.7) as player 2, where two palette colours are at times too few. Before the program was read, a
second polygon lay a hair over each cloth with the changing texels in it, its offset the colour itself: nearly every
shade was the palette's plain colour (Kazumi's woven flowers and Chloe's patterns were gone in player 1's colours too),
with holes where two colours were not enough (Reina's neck piece) and an edge where the cloth under it shone in another
way.
"""
import re

import numpy as np

KEY_1P, KEY_2P, KEY_GRID = 0x9CDCD24F, 0xA6E0A5E2, 0x05ADD6D5
CHANGED = 20 / 255.0               # a material changes when some texels' channels differ by more than this (1P, 2P)
ALIKE = 6 / 255.0                  # tint: .. and its texels that differ by less keep player 1's colours for player 2
FIRST_PALETTE = 51                 # the palette numbers the added fighter's colourable materials use, from here on
ID_BASE = 500                      # NU_vReg_04.w / 07.w = ID_BASE + palette number (as the game's own costumes)
PLAYER_1 = 8.0                     # tint: how much player 1's error counts beside player 2's: of a colour two palettes
                                   # cannot hold, a ninth of what is missing shows in player 1's, the rest in player 2's
PALETTE_MOST = 2.0                 # tint: the most a channel of a palette colour may be
OWN = np.linspace(0.0, 1.0, 9)     # tint: the shares of a texel's own colour (M.G) and the blends of the two palette
BLENDS = np.linspace(0.0, 1.0, 5)  # colours (M.B) tried
PLAIN = 2e-4                       # tint: what a share or a blend half way costs (a mask of whole texels stays sharp)
ROUNDS, SAMPLE = 10, 6000          # tint: the palette colours' rounds, over so many of the colours
FITS, SCALES = 4, (1.0, 0.75, 0.56)     # .. how many of its pairs are tried in blocks, and at which brightnesses (a
                                   # brighter one is a darker texture under it, whose steps it makes as much greater)
LUMA = np.array((0.2126, 0.7152, 0.0722))
ADD_MOST = 4.0                     # fit_add: the most a channel of an added layer's palette colour may be
ADD_TOP = 99.0                     # fit_add: the percentile of the texels' amounts its palette colour stands for


class Palette:
    """The colour grid with the added fighter's colours placed in cells no palette entry of the game uses: each in a
    cell of its own, used with s = 9 (the cell's colour itself). Cells the game's own entries use are never changed."""

    def __init__(self, grid_bytes, palette_texts):
        self.grid = np.frombuffer(grid_bytes, '>f4').reshape(32, 64, 3, 3).copy()
        used = set()
        for text in palette_texts:
            used |= {(int(x), int(y)) for x, y in re.findall(r'x="(\d+)" y="(\d+)"', text)}
        self.free = [(x, y) for y in range(32, 0, -1) for x in range(64, 0, -1) if (x, y) not in used]

    def place(self, rgb, bright=False, offset=None):
        """A palette entry (x, y, s) giving exactly rgb; bright: rgb may be over 1; offset: what the game adds to a
        shade before it multiplies the two (None: the colour itself, an added layer's: fit_add)."""
        if not self.free:
            raise ValueError('no free cell left in the colour grid')
        x, y = self.free.pop(0)
        self.grid[y - 1, x - 1, :, :] = np.clip(np.asarray(rgb, np.float64), 0, ADD_MOST if bright else 1)
        if offset is not None:
            self.grid[y - 1, x - 1, 1:, :] = offset
        return (x, y, 9)

    def grid_bytes(self):
        return self.grid.astype('>f4').tobytes()


def _kmeans2(x, weight, iters=20):
    """Two groups of rows of x (n, 6) -> labels."""
    order = np.argsort(x @ np.concatenate([LUMA, LUMA]))
    n, total = weight.sum(), weight @ x
    lab = np.zeros(len(x), np.int64)
    lab[order[np.clip(np.searchsorted(np.cumsum(weight[order]), 0.5 * n), 1, len(x) - 1):]] = 1
    heavy = x * weight[:, None]
    for _ in range(iters):
        # (a group's mean from the sums of the other, and which centre a row is nearer to from one product with the line
        # between them: a tenth of the time of the distances to both, for a cloth's million texels)
        ones, second = lab @ weight, lab @ heavy
        c = np.stack([(total - second) / (n - ones) if ones < n else total / n, second / ones if ones else total / n])
        before, lab = lab, (x @ (c[1] - c[0]) > (c[1] @ c[1] - c[0] @ c[0]) / 2).astype(np.int64)
        if (lab == before).all():
            break
    return lab


def solve(x, a, b, own, blend, weight=None):
    """The texel colours T (n, 3) with which rows x (n, 6: player 1's and 2's colours) come out best at the palette
    colours a, b (6,), the shares `own` of their own colour and the blends `blend` (numbers or (n,)) -> T and the error
    (n,). weight: how much player 1's error counts beside player 2's, for all or each ((n,); None: PLAYER_1)."""
    one = PLAYER_1 if weight is None else weight
    # (a column at a time: three times as fast as the rows)
    c, k, total = [x[:, i] for i in range(6)], 1 - own, one + 1
    p = [a[i] * (1 - blend) + b[i] * blend for i in range(6)]
    # (T.R shades the own red and the palette's three channels; T.G and T.B are free where the texel is its own at all)
    free, f1, f2 = own > 0, own + k * p[0], own + k * p[3]
    num, den = one * f1 * c[0] + f2 * c[3], one * f1 * f1 + f2 * f2
    for g in (1, 2):
        part = one / total * k * (p[g] - p[g + 3])
        num = num + np.where(free, part, k * one * p[g]) * c[g] + np.where(free, -part, k * p[g + 3]) * c[g + 3]
        den = den + np.where(free, part * k * (p[g] - p[g + 3]), k * k * (one * p[g] * p[g] + p[g + 3] * p[g + 3]))
    red = np.clip(num / np.maximum(den, 1e-9), 0, 1)
    t, e1, e2 = [red], f1 * red - c[0], f2 * red - c[3]
    error, share = one * e1 * e1 + e2 * e2, total * np.maximum(own, 1e-9)
    for g in (1, 2):
        rest = c[g] - k * p[g] * red, c[g + 3] - k * p[g + 3] * red
        t.append(np.where(free, np.clip((one * rest[0] + rest[1]) / share, 0, 1), red))
        e1, e2 = own * t[g] - rest[0], own * t[g] - rest[1]
        error = error + one * e1 * e1 + e2 * e2
    return np.stack(t, -1), error


def shares(x, a, b, weight=None):
    """The (own, blend) of OWN x BLENDS each row of x comes out best at -> own (n,), blend (n,), the error (n,)."""
    best, own, blend = np.full(len(x), np.inf), np.ones(len(x)), np.zeros(len(x))
    for g in OWN:
        for v in BLENDS if g < 1 else BLENDS[:1]:
            e = solve(x, a, b, g, v, weight)[1] + PLAIN * (g * (1 - g) + v * (1 - v))
            better = e < best
            best[better], own[better], blend[better] = e[better], g, v
    return own, blend, best


def _refit(x, weight, a, b, own, blend):
    """The palette colours (6,) x 2 that suit the rows' shares best (least squares, held to a and b)."""
    t, _ = solve(x, a, b, own, blend)
    s = (1.0 - own) * t[:, 0]
    u, v = s * (1.0 - blend), s * blend
    y = x - own[:, None] * np.concatenate([t, t], 1)
    hold = 1e-3 * weight.sum()
    m = np.array([[(weight * u * u).sum() + hold, (weight * u * v).sum()],
                  [(weight * u * v).sum(), (weight * v * v).sum() + hold]])
    r = np.stack([((weight * u)[:, None] * y).sum(0) + hold * a, ((weight * v)[:, None] * y).sum(0) + hold * b])
    out = np.clip(np.linalg.solve(m, r), 0, PALETTE_MOST)
    return out[0], out[1]


def _palette_colour(rows, weight):
    """A group's palette colour (6,): its mean, over a shade as light as player 1's colours (so that a texel between a
    coloured one and one of its own is neither lighter nor darker than both), or lighter where player 2's need it."""
    q = np.average(rows, axis=0, weights=weight)
    return np.clip(q / max(float(q[:3] @ LUMA), float(q.max()) / PALETTE_MOST, 1e-3), 0, PALETTE_MOST)


def tint(c1, c2, palette, places=None):
    """Player 1's and player 2's colours (H, W, 3) in 0..1 (as stored) -> None when nothing changes, else
    dict(groups [((x, y, s) 1P, rgb 1P, (x, y, s) 2P, rgb 2P)] x 2, ends (a, b): the two palette colours (6,), player
    1's and 2's) for tintblocks.py, which makes the colour texture and the mask. Of several pairs, each at
    several brightnesses, the one with which a sample of the texture's blocks comes out best once compressed. places:
    the texels that are drawn and how much of the body each stands for (sizes.places; None: all alike)."""
    from . import tintblocks
    c1, c2 = np.asarray(c1, np.float64), np.asarray(c2, np.float64)
    differ = np.abs(c1 - c2).max(-1)
    if (differ > CHANGED).mean() < 0.002:
        return None
    changed = differ > ALIKE
    y, x, share = places if places is not None else (*np.indices(changed.shape).reshape(2, -1), np.ones(changed.size))
    y, x, share = (v[changed[y, x]] for v in (y, x, share))
    if not share.sum() > 0:
        return None
    # (the colours, each once: steps of 4 of 255, 7 bits for each channel)
    steps = np.round(np.concatenate([c1[y, x], c2[y, x]], 1) * 63.75).astype(np.int64)
    colours, which = np.unique(steps @ (1 << 7 * np.arange(6)), return_inverse=True)
    weight = np.bincount(which.reshape(-1), share)
    colours = colours[:, None] >> 7 * np.arange(6) & 127
    some = np.random.default_rng(0).permutation(len(colours))[:SAMPLE]
    few, much = colours[some] / 63.75, weight[some].astype(np.float64)
    fits = []
    turn = few[:, 3:] - few[:, :3]
    # (the first groups: by colour, by hue, by what changes and by which way)
    for rows in (few, few / np.maximum(np.linalg.norm(few, axis=1, keepdims=True), 1e-3), turn,
                 turn / np.maximum(np.linalg.norm(turn, axis=1, keepdims=True), 1e-3)):
        lab = _kmeans2(np.concatenate([rows, rows], 1) if rows.shape[1] == 3 else rows, much)
        a, b = (_palette_colour(few[lab == k], much[lab == k]) if (lab == k).any() else _palette_colour(few, much)
                for k in range(2))
        for _ in range(ROUNDS):
            own, blend, _ = shares(few, a, b)
            a, b = _refit(few, much, a, b, own, blend)
        fits.append((float((much * shares(few, a, b)[2]).sum()), a, b))
    fits.sort(key=lambda f: f[0])
    sample = tintblocks.sample(c1, c2, y, x, share)
    pairs = [(a * k, b * k) for _, a, b in fits[:FITS] for k in SCALES]
    a, b = min(pairs, key=lambda p: tintblocks.cost(sample, *p))
    groups = [(palette.place(q[:3], bright=True), q[:3], palette.place(q[3:], bright=True), q[3:]) for q in (a, b)]
    return dict(groups=groups, ends=(a, b))


def mixed(texture, own, blend, a, b):
    """What the title mixes of a colour texture (H, W, 3) and its mask (own, blend (H, W)) in the palette colours a, b
    (one player's) -> (H, W, 3)."""
    shade = texture[..., :1] * (np.asarray(a) * (1.0 - blend[..., None]) + np.asarray(b) * blend[..., None])
    return np.clip(shade + (texture - shade) * own[..., None], 0, 1)


def fit_add(c1, c2, drawn, palette, gain=1.0):
    """A 2P colour layer ADDED to what is under it (model.py: a definition's TEKKEN8['layer_add']), for a material
    whose own colour no palette reaches (drawn unlit: Angel Jin's wings): 1P and 2P colours (H, W, 3) in 0..1 (the
    texture's own encoding) and the texels its alpha draws (H, W) bool -> None when player 2 needs nothing added, else
    dict(alpha (H, W) 0/1, shade (H, W), b (H, W), groups as tint's). Player 1's palette colour is black (the layer adds
    nothing); player 2's the colour of what turns his
    colours into player 2's (c2 - c1 where above 0: its mean's hue) at its most (ADD_TOP) x gain (a number, or one for
    each of R, G, B: the stage's light takes the layer's channels to the screen unlike the unlit colour under it), which
    may be over 1 (the game lights the layer as a cloth and adds that); each texel's shade how much of it that texel
    takes (the feathers' own shading kept: at one shade for all a flat colour lay over them), filled in under the alpha
    (no dark rim where the layer's edge texels mix with those round them)."""
    drawn = np.asarray(drawn, bool)
    add = np.clip(np.asarray(c2, np.float64) - np.asarray(c1, np.float64), 0, None)
    if drawn.mean() < 0.002 or float(add[drawn].max(initial=0.0)) <= CHANGED:
        return None
    hue = add[drawn].mean(0)
    hue = hue / np.linalg.norm(hue)
    amount = np.clip(add @ hue, 0, None)
    top = float(np.percentile(amount[drawn], ADD_TOP))
    if top <= CHANGED:
        return None
    rgb2 = hue * top * np.asarray(gain, np.float64)
    from ..tekken8 import bake as bake8
    shade = np.clip(amount / top, 0, 1)
    shade = bake8.fill_under(np.repeat(shade[..., None], 3, -1).astype(np.float32), drawn)[..., 0].astype(np.float64)
    group = (palette.place((0.0, 0.0, 0.0)), np.zeros(3), palette.place(rgb2, bright=True), rgb2)
    return dict(alpha=drawn.astype(np.float64), shade=shade, b=np.zeros(drawn.shape), groups=[group, group], add=True)


def drawn_triangles(uv, tris, alpha, ref, margin=0, budget=1 << 22):
    """Which triangles (tris (t, 3) into uv (n, 2)) a layer alpha-tested at `ref` draws anything of: those with a
    texel of `alpha` ((H, W), the layer texture's top level, repeated as the game repeats it; texel (x, y) at
    u = x / W, v = y / H) at or above ref in their UV footprint or within `margin` texels of it -> bool (t,).
    The layer's other triangles never pass its alpha test: a layer over a costume whose colours change only in its
    trims (Miary Zo's: most of her cloth) leaves them out (model.py). Each triangle's footprint is
    sampled at most a texel apart (the texels grown by one more cover the gaps), `budget` samples at a time."""
    tris = np.asarray(tris, np.int64)
    out = np.zeros(len(tris), bool)
    if not len(tris):
        return out
    height, width = alpha.shape
    grown = np.asarray(alpha) >= ref
    for axis in (1, 0):                              # (a square margin + 1 round each texel, wrapping)
        hit = grown.copy()
        for step in range(1, int(margin) + 2):
            grown |= np.roll(hit, step, axis) | np.roll(hit, -step, axis)
    if not grown.any():
        return out
    if grown.all():
        return ~out
    corners = np.asarray(uv, np.float64)[tris] * (width, height)          # (t, 3, 2) in texels
    edges = np.linalg.norm(corners - corners[:, [1, 2, 0]], axis=2).max(1)
    n = 2 ** np.ceil(np.log2(np.maximum(edges, 1.0))).astype(np.int64)    # (samples along an edge, as powers of 2)
    for size in np.unique(n):
        i, j = np.meshgrid(np.arange(size + 1), np.arange(size + 1), indexing='ij')
        keep = i + j <= size
        bary = np.stack([i[keep], j[keep], size - i[keep] - j[keep]], 1) / float(size)     # (k, 3)
        which = np.nonzero(n == size)[0]
        chunk = max(1, budget // len(bary))
        for a in range(0, len(which), chunk):
            sel = which[a:a + chunk]
            points = np.einsum('kc,tcd->tkd', bary, corners[sel])
            x = np.floor(points[..., 0]).astype(np.int64) % width
            y = np.floor(points[..., 1]).astype(np.int64) % height
            out[sel] = grown[y, x].any(1)
    return out


def palette_xml(text, select_id, entries):
    """A palette XML with entries {palette number: (x, y, s)} for select_id (replacing any it has)."""
    nl = '\r\n' if '\r\n' in text else '\n'
    lines = [l for l in text.split(nl)
             if not re.search(r'<Color id="%d" palette="(%s)"' % (select_id, '|'.join(map(str, entries))), l)]
    end = max(i for i, l in enumerate(lines) if '</Colors>' in l)
    new = ['\t<Color id="%d" palette="%d" x="%d" y="%d" s="%d" />' % ((select_id, nn) + tuple(v))
           for nn, v in sorted(entries.items())]
    return nl.join(lines[:end] + new + lines[end:])
