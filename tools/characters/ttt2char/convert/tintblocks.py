"""How a tint (colours.py: a cloth's colour texture and the mask that says how the title mixes it) is compressed.

The title does more with a colourable cloth than mix it. Read from its own two programs, before the cloth is drawn:
    1 the colour and the mask are decoded from their 4 x 4 blocks (BC1: two ends of 5, 6 and 5 bits, four levels)
    2 they are mixed with the player's two palette colours (colours.mixed)
    3 the mixture is compressed again, on the GPU (title_blocks): a block's ends are the corners of the box its colours
      lie in, the diagonal chosen by the signs of their products about its middle, rounded to 5, 6 and 5 bits; each
      texel takes the level nearest to its place between the ends as they were before the rounding
Compressed each by itself, colour and mask did not fit each other, and both were rounded once more: a plain cloth came
out mottled in blocks of two hues (Azucena's trousers: a red of 5 bits, 80 of 255 bright, under a palette colour of 2,
was two steps of 16; Miary Zo's chest and thighs green and pink). So the two are made together, each block by what BOTH
players see of it in the end.

A block with ONE value of the mask is simple: its mixture lies on a line as its colours do, so what is drawn of it is
the two mixed ends, rounded, and the levels between them, as long as both ends are used (choose). Two ends a step of the
rounding apart hold a colour between them a third of a step fine, and each of the three channels may take the lower, the
upper or the same end, so nearly any colour can be hit: the ends, G and B are searched for the pair that does
(TRIES), the blocks' means counted most (MEAN: a texel off is not seen, a block is). A block that no single value holds
(two cloths meet in it: MISSED) has a mask of two ends. Over Azucena's trousers a block is off by 1.0 (median) and 2.0
(90 %) in CIE Lab as player 1, 2.0 and 3.5 before; plain BC1 without any mixing 1.2 and 2.6.
"""
import numpy as np

from .. import bc
from . import colours

PLAYER_1 = 4.0, 32.0            # how much player 1's error counts beside player 2's: the least where the palettes hold
                                # both players' colours, up to the most where they do not ..
HOLD = 15 * (3 / 255.0) ** 2    # .. the error of a texel (solve's at the least weight: both 3 of 255 off) it grows from
STEPS = np.array((31, 63, 31), np.float32)
MEAN = 4.0                      # how much a block's mean error counts, beside a texel's (of 16)
CANDIDATES = 2                  # the values of the mask a block's search starts from (the best before compression)
FINER = 4, 2, 1                 # .. and the steps (of 63 and 31) by which one more is made of the best
ROUNDS, TRIES = 2, 12           # its rounds, and the changes tried in each
STAY = 0.45                     # .. how likely each number stays as it is in one
MISSED = 16 * 3 * (6 / 255.0) ** 2      # a block off by more than this with one value of the mask is tried with two
EDGE_TRIES = 6                  # .. and the changes of its colours' ends tried
SAMPLE = 1000                   # the blocks two palette colours are tried on (cost)
CHUNK = 4096                    # blocks at a time (what a processor's cache holds)
PLACES = np.array((0, 1 / 3, 2 / 3, 1), np.float32)     # the four levels from one end to the other


def _decoded(ends):
    """565 numbers (.., 3) -> 0..1."""
    r, g, b = ends[..., 0], ends[..., 1], ends[..., 2]
    return (np.stack([(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)], -1) / 255).astype(np.float32)


OWN = _decoded(np.stack([np.zeros(64, np.int32), np.arange(64, dtype=np.int32), np.zeros(64, np.int32)], -1))[:, 1]
BLEND = _decoded(np.stack([np.zeros(32, np.int32), np.zeros(32, np.int32), np.arange(32, dtype=np.int32)], -1))[:, 2]


def _rounded(x):
    """Colours (.., 3) in 0..1 -> their 565 numbers."""
    return np.rint(np.clip(x, 0, 1) * STEPS).astype(np.int32)


def _levels(ends, place):
    """The colours (n, 16, 3) of blocks with the ends (two (n, 3) in 0..1) and the texels' levels (n, 16)."""
    return ends[0][:, None] + (ends[1] - ends[0])[:, None] * PLACES[place][..., None]


def _mixed(colour, own, shade):
    return np.clip(colour[..., :1] * shade + (colour - colour[..., :1] * shade) * own, 0, 1)


def _shade(palette, blend):
    """A player's palette colour (.., 3) at the blends (..)."""
    return palette[0] * (1 - blend)[..., None] + palette[1] * blend[..., None]


def title_blocks(px):
    """What the title draws of mixed blocks (n, 16, 3) in 0..1 (the module notes, 3)."""
    low, high = px.min(1), px.max(1)
    d = px - (low + high)[:, None] / 2
    rg, rb, gb = ((d[..., i] * d[..., j]).sum(1) <= 0 for i, j in ((0, 1), (0, 2), (1, 2)))
    turned = np.stack([rg & rb, rg & gb & ~rb, rb & gb & ~rg], 1)
    a, b = np.where(turned, low, high), np.where(turned, high, low)
    line = b - a
    place = ((px - a[:, None]) * line[:, None]).sum(-1) / np.maximum((line * line).sum(-1), 1e-12)[:, None]
    return _levels((_decoded(_rounded(a)), _decoded(_rounded(b))), np.clip(np.rint(3 * place), 0, 3).astype(np.int32))


class _Blocks:
    """Blocks to encode: x (n, 16, 6), player 1's and 2's colours in 0..1, and the two palette colours (6,)."""

    def __init__(self, x, a, b):
        self.x, self.a, self.b = x, np.asarray(a, np.float32), np.asarray(b, np.float32)
        self.palettes = [(self.a[p:p + 3], self.b[p:p + 3]) for p in (0, 3)]
        # (the masks whose one value serves each block's mean colour, its darkest and its lightest texel)
        n, light = np.arange(len(x)), x.sum(-1)
        few = np.stack([x.mean(1), x[n, light.argmin(1)], x[n, light.argmax(1)]], 1).reshape(-1, 6)
        masks = [(g, v) for g in colours.OWN for v in (colours.BLENDS if g < 1 else colours.BLENDS[:1])]
        errors = np.stack([self._off(few, np.float32(g), np.float32(v), PLAYER_1[0]) for g, v in masks], 1)
        self.player_1 = (PLAYER_1[0] * np.clip(errors.min(1) / HOLD, 1, PLAYER_1[1] / PLAYER_1[0])).astype(np.float32)
        self.masks = np.rint(np.array(masks) * (63, 31)).astype(np.int32)[np.argsort(errors, 1, kind='stable')]
        # (and the best of them made finer than those shares are apart: with eighths of the own colour alone a grey
        # cloth was in patches of two hues)
        finer = self.masks[:, 0].copy()
        least = np.full(len(x), np.inf)
        for move in [(0, 0)] + [m for step in FINER for m in ((step, 0), (-step, 0), (0, step), (0, -step))]:
            new = np.where(finer[:, :1] < 63, np.clip(finer + move, 0, (62, 31)), finer)
            off = self._off(few, np.repeat(OWN[new[:, 0]], 3), np.repeat(BLEND[new[:, 1]], 3),
                            np.repeat(self.player_1, 3))
            better = off < least
            finer[better], least[better] = new[better], off[better]
        self.masks = np.concatenate([finer[:, None], self.masks[:, :CANDIDATES]], 1)
        self.weights = np.sqrt(np.stack([self.player_1] * 3 + [np.ones_like(self.player_1)] * 3, -1))
        self.wanted = x * self.weights[:, None]

    def _off(self, few, own, blend, weight):
        """The error (n,) before any compression of blocks with one value of the mask, by three colours of each."""
        error = colours.solve(few, self.a, self.b, own, blend, weight)[1]
        return error.reshape(-1, 3) @ np.array((0.5, 0.25, 0.25), np.float32)

    def error(self, off):
        """The error (n,) of blocks off by `off` (n, 16, 6; weighed)."""
        return (off * off).sum((1, 2)) + MEAN * 16 * (off.mean(1) ** 2).sum(1)

    def seen(self, ends, own, blend):
        """What both players see (n, 6) of a colour end (n, 3; 565 numbers) under one value of the mask."""
        e, g, b = _decoded(ends), OWN[own][:, None], BLEND[blend]
        return np.concatenate([_decoded(_rounded(_mixed(e, g, _shade(p, b)))) for p in self.palettes], -1)

    def choose(self, ends, own, blend):
        """The texels' levels (n, 16) for these ends and this mask, and the error (n,). Both ends are used, by the
        texels nearest to them: the title's box would be smaller than they are, and rounded anew."""
        first, last = (self.seen(e, own, blend) * self.weights for e in ends)
        line = last - first
        length = (line * line).sum(-1)
        off = self.wanted - first[:, None]
        at = np.einsum('nki,ni->nk', off, line) / np.maximum(length, 1e-12)[:, None]
        place = np.clip(np.rint(3 * at), 0, 3).astype(np.int32)
        n = np.arange(len(place))
        for use, texel, unused in ((0, at.argmin(1), place.min(1) > 0), (3, at.argmax(1), place.max(1) < 3)):
            some = unused & (length > 1e-9)
            place[n[some], texel[some]] = use
        return place, self.error(off - PLACES[place][..., None] * line[:, None])


def _line(t):
    """The two ends (n, 3) of the blocks t (n, 16, 3): their principal axis, as far as they reach along it."""
    middle = t.mean(1)
    d = t - middle[:, None]
    spread = np.einsum('nki,nkj->nij', d, d)
    axis = np.ones((len(t), 3), np.float32) / np.float32(3 ** 0.5)
    for _ in range(6):
        axis = np.einsum('nij,nj->ni', spread, axis)
        axis /= np.maximum(np.linalg.norm(axis, axis=1, keepdims=True), 1e-12)
    s = np.einsum('nki,ni->nk', d, axis)
    return middle + axis * s.min(1)[:, None], middle + axis * s.max(1)[:, None]


def _wanted_texture(some, own, blend):
    """The colour texture (n, 16, 3) that serves the blocks best under the mask own, blend ((n, 16) in 0..1)."""
    t, _ = colours.solve(some.x.reshape(-1, 6), some.a, some.b, own.reshape(-1), blend.reshape(-1),
                         np.repeat(some.player_1, 16))
    return t.reshape(-1, 16, 3).astype(np.float32)


def _one_value(some, rng):
    """Blocks with one value of the mask each -> (ends, places, own, blend, error)."""
    n = len(some.x)
    same = (some.x[..., :3] == some.x[..., 3:]).all((1, 2))     # (what both players see alike is the texel's own)
    best = None
    for k in range(some.masks.shape[1]):
        own, blend = (np.where(same, v, some.masks[:, k, i]) for i, v in ((0, 63), (1, 0)))
        t = _wanted_texture(some, np.repeat(OWN[own], 16), np.repeat(BLEND[blend], 16))
        line = _line(t)
        near = tuple(_rounded(e) for e in line)
        wide = [way(np.clip(e, 0, 1) * STEPS).astype(np.int32) for way, e in zip((np.floor, np.ceil), np.sort(line, 0))]
        # (the ends next to the line's, or, of a channel whose ends would be one, those round it: a plain colour is
        # between them)
        for ends in near, tuple(np.where(near[0] == near[1], w, e) for w, e in zip(wide, near)):
            place, error = some.choose(ends, own, blend)
            best = _better(best, (*ends, place, own, blend, error))
    for _ in range(ROUNDS):
        base = [v.copy() for v in best]
        for _ in range(TRIES):
            move = np.where(rng.random((n, 8)) < STAY, 0, rng.integers(0, 2, (n, 8)) * 2 - 1)
            ends = tuple(np.clip(base[i] + move[:, 3 * i:3 * i + 3], 0, STEPS.astype(np.int32)) for i in (0, 1))
            own = np.where(base[3] < 63, np.clip(base[3] + move[:, 6], 0, 63), 63)
            blend = np.clip(base[4] + move[:, 7], 0, 31)
            place, error = some.choose(ends, own, blend)
            best = _better(best, (*ends, place, own, blend, error))
    return best


def _better(best, new):
    """Each block's better one of two results (their last part the error)."""
    if best is None:
        return list(new)
    where = new[-1] < best[-1]
    for old, own in zip(best, new):
        old[where] = own[where]
    return best


def _two_values(some, rng):
    """Blocks with a mask of two ends -> (colour ends, places, mask ends, places, error by what the title draws)."""
    n = len(some.x)
    own, blend, _ = colours.shares(some.x.reshape(-1, 6), some.a, some.b, np.repeat(some.player_1, 16))
    mask = np.stack([np.ones(16 * n), own, blend], -1).reshape(n, 16, 3).astype(np.float32)
    mask_ends = tuple(_rounded(e) for e in _line(mask))
    mask_ends[0][:, 0] = mask_ends[1][:, 0] = 31
    place_of = _nearest(mask, mask_ends)
    mask = _levels([_decoded(e) for e in mask_ends], place_of)
    wanted = _wanted_texture(some, mask[..., 1], mask[..., 2])
    best = None
    for k in range(1 + EDGE_TRIES):
        if k == 0:
            ends = tuple(_rounded(e) for e in _line(wanted))
        else:
            move = np.where(rng.random((n, 6)) < STAY, 0, rng.integers(0, 2, (n, 6)) * 2 - 1)
            ends = tuple(np.clip(best[i] + move[:, 3 * i:3 * i + 3], 0, STEPS.astype(np.int32)) for i in (0, 1))
        place = _nearest(wanted, ends)
        colour = _levels([_decoded(e) for e in ends], place)
        seen = [title_blocks(_mixed(colour, mask[..., 1:2], _shade(p, mask[..., 2]))) for p in some.palettes]
        best = _better(best, (*ends, place, some.error(some.wanted - np.concatenate(seen, -1) * some.weights[:, None])))
    return best[:3] + [*mask_ends, place_of, best[3]]


def _nearest(px, ends):
    """The levels (n, 16) nearest to the texels px (n, 16, 3) between two ends (565 numbers)."""
    first, last = (_decoded(e) for e in ends)
    line = last - first
    at = np.einsum('nki,ni->nk', px - first[:, None], line) / np.maximum((line * line).sum(-1), 1e-12)[:, None]
    return np.clip(np.rint(3 * at), 0, 3).astype(np.int32)


def _packed(first, last, place):
    """BC1 blocks (n, 8) uint8 of the ends (565 numbers (n, 3)) and levels (n, 16)."""
    return bc.pack_colour(*bc.placed(first, last, place))


def sample(c1, c2, y, x, share):
    """SAMPLE of the blocks (n, 16, 6) of two players' colours for cost, by how much (share) of their texels (y, x) is
    on the body."""
    share = np.bincount(y // 4 * (c1.shape[1] // 4) + x // 4, share, c1.shape[0] * c1.shape[1] // 16)
    some = np.random.default_rng(0).choice(len(share), SAMPLE, p=share / share.sum())
    return np.concatenate([bc.blockify(np.asarray(c, np.float32))[some] for c in (c1, c2)], -1)


def cost(x, a, b):
    """How far off the blocks x (sample) are with these palette colours, one value of the mask in each."""
    return float(_one_value(_Blocks(x, a, b), np.random.default_rng(0))[-1].sum())


def encode(c1, c2, a, b):
    """Player 1's and 2's colours (H, W, 3) in 0..1 -> the BC1 blocks (n, 8) of the colour texture and of the mask that
    show them best with the palette colours a and b ((6,): player 1's, then 2's)."""
    x = np.concatenate([bc.blockify(np.asarray(c, np.float32)) for c in (c1, c2)], -1)
    alike = np.abs(x[..., :3] - x[..., 3:]).max(-1, keepdims=True) <= colours.ALIKE         # (player 1's for both)
    x[..., 3:] = np.where(alike, x[..., :3], x[..., 3:])
    rows = np.round(x * 255).astype(np.uint8).reshape(len(x), -1)            # (a texture's empty parts: once)
    _, first, which = np.unique(rows.view(np.dtype((np.void, rows.shape[1]))).reshape(-1), return_index=True,
                                return_inverse=True)
    x, which = x[first], which.reshape(-1)
    colour, mask = np.empty((len(x), 8), np.uint8), np.empty((len(x), 8), np.uint8)
    rng = np.random.default_rng(0)
    for i in range(0, len(x), CHUNK):
        some = _Blocks(x[i:i + CHUNK], a, b)
        first, last, place, own, blend, error = _one_value(some, rng)
        value = np.stack([np.full_like(own, 31), own, blend], -1)
        colour[i:i + CHUNK] = _packed(first, last, place)
        mask[i:i + CHUNK] = _packed(value, value, np.zeros_like(place))
        more = np.nonzero(error > MISSED)[0]
        if len(more):
            *two, other = _two_values(_Blocks(some.x[more], a, b), rng)
            keep = other < error[more]
            colour[i + more[keep]] = _packed(*(v[keep] for v in two[:3]))
            mask[i + more[keep]] = _packed(*(v[keep] for v in two[3:]))
    return colour[which], mask[which]


def textures(first, second, a, b, fmt, gidx, mask_gidx, mips):
    """A tint's two textures (nut.make_texture's dicts): the colour's, in format fmt (its alpha `first`'s), and the
    mask's, of player 1's and 2's pictures (H, W, 4) uint8; each of their `mips` levels fitted by itself."""
    levels, masks = [], []
    pair = [np.asarray(p, np.float32) for p in (first, second)]
    size = pair[0].shape[:2]
    while True:
        colour, mask = encode(*(p[..., :3] / 255 for p in pair), a, b)
        if fmt == 2:
            colour = np.concatenate([bc.alpha_block(bc.blockify(np.clip(pair[0][..., 3:] + 0.5, 0, 255).astype(np.uint8)
                                                                .astype(np.float32))[..., 0]), colour], 1)
        levels.append(colour.tobytes())
        masks.append(mask.tobytes())
        if len(levels) >= mips:
            break
        h, w = pair[0].shape[:2]
        pair = [p.reshape(h // 2, 2, w // 2, 2, 4).mean((1, 3)) for p in pair]
    return (dict(fmt=fmt, w=size[1], h=size[0], mips=levels, gidx=gidx),
            dict(fmt=0, w=size[1], h=size[0], mips=masks, gidx=mask_gidx))
