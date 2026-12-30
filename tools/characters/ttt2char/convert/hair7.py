"""Tekken 7 hair -> TTT2 hair: its colour, its strands' contrast and its sheen.

Tekken 7's hair (M_CH_AnisoHair) is mostly highlight: a metal (Metallic 0.3-0.8) of the hair's colour with an
anisotropic sheen, four to five times as bright as its matt part. TTT2's hair shader has no metal: on the screen it
draws about 1.3 x the stored value less a fifth of white, and a sheen from its second texture. So Tekken 7's base
colour stored as it is came out far too dark and saturated (Lucky Chloe's light blond a brown gold).

Colour: TTT2 stores hair as black (53 49 46), brown or light (about 160 141 111), wherever in 0.1-0.44 (linear) Tekken
7's base colour of a light hair lies: a curve with a level for dark hair, one for light hair and a steep step between
(LEVELS, HALF, STEEP on the luma), then GREY of the way to grey (black hair more than light hair; red hair hardly,
see RED). Fitted on 18 fighters both games have in one hair colour and on 13 added ones (their own Tekken 7 picture's
hair, brought to TTT2's textures as the shared fighters' pictures lie to theirs); one left out 0.37 of a natural log
off (half of them under 0.18), a power law 0.46, the base colour itself 0.96. Roughness, Color01 and how much of a
metal it is explain nothing more.
Strands: TTT2's textures vary by 9 of 255 levels (std) from strand to strand in black hair and in blond hair alike,
Tekken 7's by 4 to 25: brought to SPREAD, and smoothed along the strands (GRAIN: from texel to texel TTT2's are 0.92
alike, Tekken 7's dreadlocks and combed back hair 0.2-0.7: grit). Across them they are smoothed over 0.45 mm: where a
card's texels are finer than that TTT2's strands are fainter too (Lili's 0.28 mm texels vary by 3 levels), Eliza's and
Reina's at 9 levels sampled to rows of dots at a pixel's 1.3 mm. The coarse shading (roots, tips, locks) varies by 7
levels at most (COARSE), and the hairs of one head are of one level in TTT2 (5 levels apart in 28 fighters, 15 in
three): Lidia's, 24 to 45 of them apart, were a wire of bright and dark strands. No width of strands varies by more than
it does in TTT2's hair (evened).
Alpha: Tekken 7 draws single hairs with an alpha test and their soft rims in a second pass, blended; TTT2 has the test
alone, and its own hair is drawn in clumps with clean points. Tekken 7's fine alpha broke into specks there (Eliza's
long locks, Lidia's pony tail): it is smoothed along the strands (clumps).
Sheen: TTT2's second hair texture has the sheen's strength in R, painted on that hair's strands (mean 95 whatever the
hair's colour, a quarter of it (std) from strand to strand), in G the light from root to tip, in B the sheen's bands,
the same in every hair.

Written for this project from the files themselves (no third-party code).
"""
import numpy as np
from PIL import Image

from .srgb import linear_to_srgb, srgb_to_linear

LEVELS, HALF, STEEP, GREY = (0.0373, 0.3158), 0.0737, 4.14, (0.46, 0.25)
# Black, brown and blond hair of both games is one row of colours, its largest channel less its smallest at most 1.3 x
# its luma (29 of 32 dyes; Josie's black 0.003 over that). Red hair lies 0.038 to 0.067 above that row: Katarina, Akuma
# and Hwoarang in his old outfit, whom TTT2 has too, and stores as saturated as Tekken 7 (0.93 and 0.84, there 0.92). By
# its low luma it was greyed like black hair, and came out dusty. RED: that slope, how far over it a hair is red
# altogether, a red's grey (Hwoarang's 0.84) and how many times its base colour it is at least (Akuma's picture 2.2,
# Katarina's 2.0)
RED = 1.3, 0.035, 0.1, 2.0
SPREAD, COARSE = 9.0 / 255.0, 7.0 / 255.0
# how much a hair varies across its strands by their width on the head: the bands between Gaussians of WIDTHS (mm), and
# the median spread (std) of 80 of TTT2's hair textures in each (EVEN; the first is what is finer than WIDTHS[0])
WIDTHS = (0.3, 0.6, 1.2, 2.4, 4.8, 9.6, 19.2)
EVEN = tuple(v / 255.0 for v in (4.7, 2.5, 2.1, 1.6, 1.5, 1.7, 1.3))
HUE, APART = 0.5, 0.25              # powers: a texel's hue against its hair's; a hair's colour against its dye's
GRAIN, TEXEL = (2.0, 0.45), 0.5     # strands: smoothed over how many texels (of 512) along them and mm across them;
                                    # a texel's width on the head (mm) where the mesh does not say (texel_width)
TIPS = 0.75                         # a hair that varies by more (std, ln) from root to tip is coloured so (tips), and
                                    # not greyed (stored): Noctis's is blue in his own picture (82 86 106)
LAYER = 0.42                        # a hair whose test draws less of what its alpha covers is a translucent layer
SMOOTH, SMOOTH_GAIN = (5.0, 1.2), 4.0   # clumps: over how many texels along and across the strands, how steep its rims
PIXEL, LOOSE, GATHERED = 1.3, 0.13, (8.0, 1.0)     # clumps: a pixel's width on the head in a fight (mm, 1080p), how
                                    # much finer than it is loose strands, and over how many mm those are smoothed
DYED, DYED_STRANDS = 3.4, 0.6       # a hair's other dyes (dyed): how much brighter than its base colour, and how much
                                    # of its strands' contrast (a power)
SHOWN, UNDER = 1.3, 0.2             # what TTT2's hair shader draws of a stored value: SHOWN x it - UNDER
SHEEN = 0.08                        # the sheen's strength from strand to strand (std / mean)
LUMA = np.array([0.2126, 0.7152, 0.0722])


def look(c):
    """TTT2's look of a Tekken 7 hair colour (linear)."""
    c = np.maximum(np.asarray(c, np.float64), 1e-5)
    luma = c @ LUMA
    step = luma ** STEEP / (luma ** STEEP + HALF ** STEEP)
    level = LEVELS[0] + step * (LEVELS[1] - LEVELS[0])
    red = np.clip((np.ptp(c, -1) - RED[0] * luma) / RED[1], 0, 1)
    level = level + red * np.maximum(RED[3] * luma - level, 0)
    grey = GREY[0] + step * (GREY[1] - GREY[0])
    grey = grey + red * (RED[2] - grey)
    out = c * (level / luma)[..., None]
    return out + grey[..., None] * (level[..., None] - out)


def drawn(alpha, cut):
    """The texels an alpha test at `cut` draws (all where it draws none)."""
    on = alpha >= cut
    return on if on.any() else np.ones(alpha.shape, bool)


def side(w, h, most):
    """The longest side a hair's texture of w x h texels may have in the pack, `most` for a square one: twice that for a
    strip four times as wide as high (Noctis's, Negan's), which has as many texels then. Its strands lie side by side:
    at 512 x 128 Noctis's had one or two texels each and grew together to blades."""
    return 2 * most if w >= 4 * h else most


def sized(rgb, alpha, size, cut=None):
    """A hair's baked colours and alpha (None: opaque) at the size (w, h) its texture gets, each averaged alone. cut:
    its alpha test's: as much of the texture passes it as at full size. Noctis's is at 0.1, which every texel a strand
    only touches passes: a third more hair than Tekken 7 draws (the others' are at 0.3 to 0.7, and within 8 %)."""
    alpha = np.ones(rgb.shape[:2], np.float32) if alpha is None else alpha
    if size == rgb.shape[1::-1]:
        return rgb, alpha

    def small(a):
        return np.asarray(Image.fromarray(a.astype(np.float32)).resize(size, Image.BOX), np.float32)
    fine = small(alpha)
    share = float((alpha >= cut).mean()) if cut else 0
    if 0 < share < 1:
        fine = np.clip(fine * cut / max(float(np.quantile(fine, 1 - share)), 1e-3), 0, 1)
    return np.stack([small(rgb[..., i]) for i in range(3)], -1), fine


def mean_colour(hairs):
    """The mean colour (linear) of the drawn texels of several hairs, [(rgb, alpha, cut)], or None for none."""
    parts = [(rgb[on].mean(0).astype(np.float64), on.mean()) for rgb, on in ((r, drawn(a, c)) for r, a, c in hairs)]
    return sum(m * n for m, n in parts) / sum(n for _, n in parts) if parts else None


def filled(rgb, alpha, cut):
    """A hair's colours with the drawn strands' carried on under what its alpha leaves out: black there, they made a
    dark line where a card ends and the next begins (Lucky Chloe's tails)."""
    from ..tekken8.bake import fill_under
    return fill_under(*_carried(rgb, drawn(alpha, cut)))


def _carried(values, on, steps=4):
    """values (H, W) or (H, W, n) with those `on` (H, W) carried on over the `steps` texels round them (each the mean of
    its neighbours; the texture repeats), and which texels have one now. (fill_under alone goes by blocks: the row past
    the end of a strip took the mean of the strips under it.)"""
    values = np.asarray(values, np.float32)
    flat = values.ndim == 2
    values, on = (values[..., None] if flat else values), np.asarray(on, bool)
    for _ in range(steps):
        total, count = np.zeros_like(values), np.zeros(on.shape, np.float32)
        for axis in (0, 1):
            for way in (1, -1):
                there = np.roll(on, way, axis)
                total += np.roll(values, way, axis) * there[..., None]
                count += there
        new = ~on & (count > 0)
        values = np.where(new[..., None], total / np.maximum(count, 1)[..., None], values)
        on = on | new
    return (values[..., 0] if flat else values), on


def _blur(a, sigma, axis):
    """a (H, W) smoothed over `sigma` texels (a Gaussian's) along an axis; the texture repeats."""
    reach = int(np.ceil(3 * sigma))
    weights = np.exp(-0.5 * (np.arange(-reach, reach + 1) / sigma) ** 2)
    out = np.zeros(a.shape, np.float32)
    for at, w in zip(range(-reach, reach + 1), weights / weights.sum()):
        out += np.float32(w) * np.roll(a, at, axis)
    return out


def layer(alpha, cut):
    """Is a hair a translucent layer, not cut strands? Fahkumram's cropped scalp stays under its own cut (at most 0.81
    of 0.85: drawn by the blended pass alone), of the shaved side of Master Raven's head, an even half opacity, the test
    draws 0.38 of what it covers (cut by it, crumbs); of all other hair at least 0.46, of most 0.8 and more."""
    return alpha is not None and float((alpha >= cut).mean()) < LAYER * float((alpha >= 0.1).mean())


def clumps(alpha, cut, texel=None):
    """A hair's alpha smoothed along its strands (v), as many texels passing the test at `cut` as before; what is solid
    from side to side stays (the end of a card on the next one's root: a gap across Lucky Chloe's tails). texel (mm):
    of a head of hair whose strands may be gathered. One finer than a pixel (PIXEL) shows as a row of dots, and the
    loose strands of Tekken 7 and 8 are single hairs: of what Lidia's draw at 2.6 mm a pixel 39 % was one pixel wide,
    of TTT2's own 1 to 7 %. Where they are LOOSE of a texture or more it is smoothed over GATHERED (mm along and
    across): Lidia's 22 %, in locks with a point. Noctis's (0.11) became plain leaves and stay as they were, so do
    Reina's (0.07)."""
    share = float((alpha >= cut).mean())
    if not 0 < share < 1:
        return alpha
    scale = min(1.0, max(alpha.shape) / 512.0)
    out = _smoothed(alpha, cut, share, SMOOTH[0] * scale, SMOOTH[1] * scale)
    if texel is not None and thin(out >= cut, texel) >= LOOSE:
        out = _smoothed(alpha, cut, share, *(max(g / texel, s * scale) for g, s in zip(GATHERED, SMOOTH)))
    solid = _blur(alpha.astype(np.float32), 2 * scale, 1) >= 0.9
    return np.clip(np.where(solid, np.maximum(out, alpha), out), 0, 1).astype(np.float32)


def _smoothed(alpha, cut, share, along, across):
    """alpha smoothed over (along, across) texels, `share` of it at `cut` or above."""
    past = int(np.ceil(3 * along))      # (the texture repeats, a card does not: no roots in its tips' rows)
    smooth = _blur(np.pad(alpha.astype(np.float32), ((past, past), (0, 0)), 'edge'), along, 0)[past:-past]
    smooth = _blur(smooth, across, 1)
    return cut + (smooth - np.quantile(smooth, 1 - share)) * SMOOTH_GAIN


def thin(on, texel):
    """How much of what a hair's test draws (on) is in strands narrower than a pixel (PIXEL mm across)."""
    edges = np.diff(np.pad(on, ((0, 0), (1, 1))).ravel().astype(np.int8))
    width = np.flatnonzero(edges == -1) - np.flatnonzero(edges == 1)
    return float(width[width * texel < PIXEL].sum() / max(width.sum(), 1))


def tested(alpha, cut):
    """(alpha, cut) with the test at a half at least, the same texels passing it. A card ends at the edge of its
    texture, which repeats: TTT2 mixes the tips' last row with the roots' first there, up to half and half, and at a cut
    of 0.1 that passed (black crumbs in the air under every lock of Noctis's)."""
    if not 0 < cut < 0.5:
        return alpha, cut
    return np.where(alpha < cut, alpha * 0.5 / cut, 0.5 + (alpha - cut) * 0.5 / (1 - cut)).astype(np.float32), 0.5


def _coarse(values, on):
    """values (H, W) smoothed over the drawn texels: the shading of whole locks without their strands (over about a
    twentieth of the texture)."""
    h, w = values.shape
    grid = tuple(max(int(round(64 * n / max(h, w, 64))), 1) for n in (h, w))   # (as wide as long: Lucky Chloe's fringe,
                                                                             # 128 of 512, kept its strands in it)

    def small(a):
        a = np.asarray(Image.fromarray(a.astype(np.float32)).resize(grid[::-1], Image.BOX), np.float32)
        for _ in range(4):
            for axis in (0, 1):
                a = 0.25 * np.roll(a, 1, axis) + 0.5 * a + 0.25 * np.roll(a, -1, axis)
        return a
    out = small(np.where(on, values, 0)) / np.maximum(small(on), 1e-4)
    return np.asarray(Image.fromarray(out).resize((w, h), Image.BILINEAR), np.float32)


def tips(coarse, on):
    """What a hair's coarse shading varies by from root to tip (H, 1), a colour of its own and kept whole, or 1 where it
    is only shading. Noctis has black roots and blue-grey tips (std 0.99 ln along the strands; next is Kunimitsu's tail
    with 0.56)."""
    count = on.sum(1)
    run = np.where(on, np.log(coarse), 0).sum(1) / np.maximum(count, 1)
    run = np.where(count > 0, run - (run * count).sum() / count.sum(), 0)
    if np.sqrt((run ** 2 * count).sum() / count.sum()) < TIPS:
        return np.ones((len(run), 1), np.float32)
    return np.exp(run)[:, None].astype(np.float32)


def texel_width(prims, size):
    """How wide (mm) a texel of a texture of `size` (w, h) is on a hair's cards, across them: the median over their area
    (prims: model.py's, all of one material)."""
    widths, areas = [], []
    for prim in prims:
        p, t = prim['pos'][prim['tris']].astype(np.float64), prim['uv'][prim['tris']] * np.array(size, np.float64)
        a, b, ta, tb = p[:, 1] - p[:, 0], p[:, 2] - p[:, 0], t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]
        det = ta[:, 0] * tb[:, 1] - ta[:, 1] * tb[:, 0]
        on = np.abs(det) > 1e-3
        widths.append(np.linalg.norm(a[on] * tb[on, 1:] - b[on] * ta[on, 1:], axis=1) / np.abs(det[on]))
        areas.append(np.linalg.norm(np.cross(a[on], b[on]), axis=1))
    widths, areas = np.concatenate(widths or [[]]), np.concatenate(areas or [[]])
    if not areas.sum() > 0:
        return TEXEL
    order = np.argsort(widths)
    total = np.cumsum(areas[order])
    return float(widths[order][np.searchsorted(total, total[-1] / 2)])


def strands(rgb, alpha, cut, texel=TEXEL):
    """A hair's luma split in two (H, W): its coarse shading, and what its strands vary it by (a factor round 1),
    smoothed along and across them (GRAIN; texel: texel_width)."""
    on = drawn(alpha, cut)
    luma = np.maximum(rgb @ LUMA.astype(np.float32), 1e-5)
    coarse = np.maximum(_coarse(luma, on), 1e-5)
    factor = _carried(np.where(on, luma / coarse, 1.0), on)[0]
    along, across = GRAIN[0] * max(on.shape) / 512.0, min(GRAIN[1] / max(texel, 1e-3), 3.0)
    return coarse, _blur(_blur(factor, along, 0), across, 1)


def evened(factor, on, level, texel=TEXEL):
    """What a hair varies by (a factor a texel) with no width across its strands stronger than in TTT2's hair (EVEN).
    TTT2 paints single hairs, 0.3 mm wide, that run together at a pixel's 1.3 mm and more; Tekken 7's highlight does
    that and its textures hold locks 2 to 5 mm wide with dark lines between them, 1.5 to 2.5 times as strong there. The
    hair shader takes a fifth of white off (UNDER): in black hair 9 levels are half of what is seen. Lucky Chloe's
    tails were ribbed like wood and Katarina's hair cords; Eliza's had grey and black ribs a finger wide (2.5 levels at
    10 to 19 mm, TTT2's black hair 1.1), the shading of whole locks."""
    left = np.log(np.maximum(factor, 1e-3)).astype(np.float32)
    out = np.zeros_like(left)
    for width, most in zip(WIDTHS, EVEN):
        if width / texel < 0.3:             # (a texel is wider than the whole band)
            continue
        smooth = _blur(left, min(width / texel, left.shape[1] / 6), 1)
        band = left - smooth
        out += band * min(most / max(_spread(np.exp(band), on, level), 1e-4), 1.0)
        left = smooth
    return np.exp(out + left)


def _spread(factor, on, level):
    """The spread (std, sRGB 0..1) of a hair at a linear luma `level` whose texels vary by `factor`."""
    return float(linear_to_srgb(np.clip(level * factor[on], 0, 1)).std())


def stored(rgb, alpha, cut, dye=None, texel=TEXEL, metal=True):
    """A hair's baked colours (linear) and alpha, alpha-tested at `cut` -> its colours in TTT2 (linear). dye: the mean
    colour of all the hair of this fighter dyed alike (the same Color01), whose look it takes: Lidia's under hair, half
    as bright as her blond, is not a brown of its own. metal: False for a dye with Metallic 0 throughout (Negan's and
    Leroy's beards and brows): no highlight evens out its dark and light parts, so each takes the look of its own level
    (Negan's, dark hair among grey, was one light grey under COARSE)."""
    on = drawn(alpha, cut)
    mean = np.maximum(rgb[on].mean(0).astype(np.float64), 1e-5)
    dye = mean if dye is None else np.maximum(dye, 1e-5)
    target = look(dye) * (mean / dye) ** APART
    coarse, strand = strands(rgb, alpha, cut, texel)
    level = float(target @ LUMA)
    power = min(SPREAD / max(_spread(strand, on, level), 1e-4), 1.5)
    if metal:
        run = tips(coarse, on)
        if np.ptp(run) > 0:             # a colour painted from root to tip is no plain black hair's: it keeps its hue
            target = mean / (mean @ LUMA) * level
        locks = coarse / run
        locks = locks / locks[on].mean()
        locks = run * locks ** min(COARSE / max(_spread(locks, on, level), 1e-4), 0.5)
    else:
        locks = look(coarse[..., None] * (mean / (mean @ LUMA))) @ LUMA
        target = target * (locks[on].mean() / (look(mean) @ LUMA))
        locks = locks / locks[on].mean()
    luma = np.maximum(rgb @ LUMA.astype(np.float32), 1e-5)
    hue = (np.maximum(rgb, 1e-5) / luma[..., None] / (mean / (mean @ LUMA))) ** HUE
    if metal:                           # (a beard's dark and light parts are its colours: they stay)
        shade = evened(locks * strand ** power, on, level, texel)
    else:
        shade = locks * evened(strand ** power, on, level, texel)
    v = hue * shade[..., None]
    return np.clip(v / v[on].mean(0) * target, 0, 1).astype(np.float32)


def dyed(rgb, base, alpha, cut, ratio, share):
    """A hair as stored() made it with its other dyes on it: Kunimitsu's violet and crimson ends. stored() knows one
    look for a hair, near black for hers, and black hair's grey; a strong colour is a highlight's in Tekken 7 (the hair
    is a metal of that colour): on the screen DYED x its base colour, at full strength (her crimson tail's 150-180 1 40
    in her in-engine picture, of 85 17 30). base: the hair's baked colours in Color01, ratio ((H, W, 3), or (3,)): the
    dyes over Color01, share (H, W): how much of a texel has them."""
    on = drawn(alpha, cut)
    shown = linear_to_srgb(np.clip(DYED * base[on].mean(0) * ratio, 0, 1))
    colour = srgb_to_linear(np.clip((shown + UNDER) / SHOWN, 0, 1))
    luma = rgb @ LUMA.astype(np.float32)
    strand = (luma / max(float(luma[on].mean()), 1e-5)) ** DYED_STRANDS
    return np.clip(rgb + share[..., None] * (colour * strand[..., None] - rgb), 0, 1).astype(np.float32)


def combed(rgb, alpha, cut, texel=TEXEL):
    """A hair's colours (linear, of TTT2's look already: Tekken 8's) with what its strands vary them by smoothed along
    them and no more than TTT2's (stored does the same to Tekken 7's); mean, hue and coarse shading stay."""
    on = drawn(alpha, cut)
    coarse, strand = strands(rgb, alpha, cut, texel)
    level = float((rgb[on] @ LUMA).mean())
    strand = strand ** min(SPREAD / max(_spread(strand, on, level), 1e-4), 1.0)
    own = np.maximum(rgb @ LUMA.astype(np.float32), 1e-5)
    out = rgb * (coarse * strand / own)[..., None]
    return np.clip(out * (level / float((out[on] @ LUMA).mean())), 0, 1).astype(np.float32)


def sheen(template, rgb, alpha, cut, texel=TEXEL):
    """TTT2's sheen texture for a hair of these colours: template ((H, W, 4) uint8, the donor hair's) with R from this
    hair's own strands, at the template's level. TTT2's vary by 0.26, but on Nina, whose own sheen could be read, they
    have little to do with the colour's strands (correlation -0.1 to 0.4); these lie on them (0.95) and add to them in
    full: at 0.26 a bright strand shone more too, and Katarina's hair had streaks twice as strong as Nina's in the
    highlight. At SHEEN the spread over the mean there, by EVEN's widths from 0.6 to 5 mm, is 10 9 8 % on Eliza (TTT2's
    black hair under the template's sheen 10 8 8), 2 3 2 on Lucky Chloe and 4 5 4 on Katarina (Nina 3 3 3 to 4 4 4)."""
    h, w = template.shape[:2]
    on = drawn(alpha, cut)
    strand = _carried(strands(rgb, alpha, cut, texel)[1], on)[0]
    strand = np.asarray(Image.fromarray(strand.astype(np.float32)).resize((w, h), Image.BOX))
    inside = np.asarray(Image.fromarray(on.astype(np.float32)).resize((w, h), Image.BOX)) > 0.5
    spread = float(strand[inside].std()) if inside.any() else 0.0
    out = template.copy()
    level = template[h // 8:, :, 0].mean()                                   # (its first rows: the roots' shade)
    out[..., 0] = np.clip(level * (1 + (strand - 1) * SHEEN / max(spread, 0.02)) + 0.5, 0, 255)
    # (the light from root to tip starts again on every card, and Tekken 7's long hair is made of several, one after
    # the other: steps of light across Lucky Chloe's tails)
    out[..., 1] = int(round(float(template[..., 1].mean())))
    return out
