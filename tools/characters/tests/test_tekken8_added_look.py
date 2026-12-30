"""Unit tests of a definition's look keys for a Tekken 8 fighter on made-up data (no game files needed): the added 2P
colour layer's fit (convert/colours.py fit_add, bright palette cells), the masked skin (convert/skin.py masked,
tekken8/bake.py skin_parts), the id4 look (tekken8/bake.py bake_id4's look: its glow's hue, fill, crystal lines,
least metal; id4_glow_hue) and a texture larger than
MAX_TEX (convert/model.py TextureBank.image's cap), the crossed cards (convert/model.py cross_cards) and the added
layer's light and sides (convert/model.py ADD_NORMAL, layer_sides).

    python3 -m unittest tests.test_tekken8_added_look      (from tools/characters)
"""
import os
import sys
import unittest

import numpy as np

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
sys.path.insert(0, os.path.join(HERE, '..'))

from ttt2char.convert import colours, model, skin  # noqa: E402
from ttt2char.tekken8 import bake  # noqa: E402
from test_tekken8_id4 import H, W, Textures, colour, flat, id4  # noqa: E402


def palette():
    """A colour grid with no entries of the game's (every cell free)."""
    return colours.Palette(np.zeros((32, 64, 3, 3), '>f4').tobytes(), [])


class FitAddTest(unittest.TestCase):
    def test_player_1_adds_nothing_player_2_what_turns_his_colours(self):
        c1 = np.full((4, 4, 3), (0.9, 0.8, 0.4))
        c2 = np.full((4, 4, 3), (0.9, 0.95, 1.0))
        drawn = np.ones((4, 4), bool)
        drawn[0] = False
        f = colours.fit_add(c1, c2, drawn, palette(), gain=2.0)
        self.assertTrue(f['add'])
        self.assertEqual(len(f['groups']), 2)
        _, rgb1, _, rgb2 = f['groups'][0]
        np.testing.assert_allclose(rgb1, 0.0)
        np.testing.assert_allclose(rgb2, (0.0, 0.3, 1.2), atol=1e-9)     # (over 1: the layer is lit dimly)
        np.testing.assert_array_equal(f['alpha'], drawn.astype(float))
        np.testing.assert_allclose(f['b'], 0.0)

    def test_only_what_is_added(self):
        c1 = np.full((4, 4, 3), 0.5)
        c2 = c1.copy()
        c2[:2] = (0.2, 0.7, 0.5)                        # (red darker: nothing to add; green brighter)
        f = colours.fit_add(c1, c2, np.ones((4, 4), bool), palette())
        np.testing.assert_allclose(f['groups'][0][3], (0.0, 0.2, 0.0), atol=1e-9)
        np.testing.assert_allclose(f['shade'][:2], 1.0, atol=1e-6)                 # (texel by texel: all of it there)
        np.testing.assert_allclose(f['shade'][2:], 0.0, atol=1e-6)                 # (nothing where nothing changes)

    def test_gain_by_channel(self):
        c1 = np.full((4, 4, 3), (0.9, 0.8, 0.4))
        c2 = np.full((4, 4, 3), (0.9, 0.95, 1.0))
        drawn = np.ones((4, 4), bool)
        one = colours.fit_add(c1, c2, drawn, palette(), gain=1.0)['groups'][0][3]
        each = colours.fit_add(c1, c2, drawn, palette(), gain=(1.0, 0.5, 2.0))['groups'][0][3]
        np.testing.assert_allclose(each, one * (1.0, 0.5, 2.0), atol=1e-9)

    def test_shade_texel_by_texel(self):
        c1 = np.zeros((4, 4, 3))
        c1[:] = (0.8, 0.6, 0.2)
        c2 = c1.copy()
        c2[..., 2] += np.linspace(0.1, 0.6, 16).reshape(4, 4)    # (more blue the paler the feather)
        drawn = np.ones((4, 4), bool)
        drawn[3, 3] = False
        f = colours.fit_add(c1, c2, drawn, palette(), gain=0.5)
        rgb2 = f['groups'][0][3]
        np.testing.assert_allclose(rgb2[:2], 0.0, atol=1e-9)
        top = np.percentile(np.linspace(0.1, 0.6, 16)[:15], colours.ADD_TOP)
        self.assertAlmostEqual(float(rgb2[2]), 0.5 * top, places=6)
        added = f['shade'][..., None] * rgb2 / 0.5               # (what each texel takes, before the gain)
        np.testing.assert_allclose(added[drawn][:, 2], np.minimum((c2 - c1)[drawn][:, 2], top), atol=1e-5)
        self.assertGreater(f['shade'][3, 3], 0.5)                # (filled in under the alpha: no dark rim)

    def test_nothing_added(self):
        c = np.full((4, 4, 3), 0.5)
        self.assertIsNone(colours.fit_add(c, c, np.ones((4, 4), bool), palette()))
        self.assertIsNone(colours.fit_add(c, c + 0.3, np.zeros((4, 4), bool), palette()))

    def test_bright_cells(self):
        grid = palette()
        x, y, s = grid.place((2.0, 0.5, -1.0), bright=True)
        self.assertEqual(s, 9)
        np.testing.assert_allclose(grid.grid[y - 1, x - 1, 0], (2.0, 0.5, 0.0))
        x, y, _ = grid.place((9.0, 1.5, 0.2), bright=True)
        np.testing.assert_allclose(grid.grid[y - 1, x - 1, 2], (colours.ADD_MOST, 1.5, 0.2))
        x, y, _ = grid.place((2.0, 0.5, 0.2))           # (a palette colour as before: 0..1)
        np.testing.assert_allclose(grid.grid[y - 1, x - 1, 1], (1.0, 0.5, 0.2))


class MaskedSkinTest(unittest.TestCase):
    LEVEL = np.array((0.908, 0.842, 0.806))

    @staticmethod
    def two():
        """A texture of skin (its first row) and silver scales (the second), and the mask that says so."""
        rgb = np.zeros((2, 2, 3), np.float32)
        rgb[0] = (0.5, 0.3, 0.2)
        rgb[1] = (0.3, 0.3, 0.35)
        return rgb, np.array([[0, 0], [1, 1]], np.float32)

    def test_other_texels_keep_their_hue(self):
        rgb, other = self.two()
        out = skin.masked(rgb, other, None, self.LEVEL)
        np.testing.assert_allclose(out[0], skin.stored(rgb[:1], self.LEVEL)[0], atol=1e-6)     # (the skin as alone)
        shown = skin.SHADER_GAIN * skin.linear_to_srgb(out[1, 0]) ** skin.POWER
        k = shown / skin.linear_to_srgb(rgb[1, 0])                      # (what TTT2's shader draws of the scales)
        np.testing.assert_allclose(k, skin.brightness(self.LEVEL), rtol=1e-4)   # (as bright as the skin, their hue)

    def test_decal_painted_over(self):
        rgb = np.full((2, 2, 3), 0.4, np.float32)
        weight = np.array([[1.0, 0.5], [0.0, 0.0]], np.float32)
        decal = (np.full((2, 2, 3), (1.0, 0.9, 0.5), np.float32), weight)
        plain = skin.masked(rgb, np.zeros((2, 2)), None, self.LEVEL)
        out = skin.masked(rgb, np.zeros((2, 2)), decal, self.LEVEL)
        np.testing.assert_allclose(out[0, 0], (1.0, 0.9, 0.5), atol=1e-6)
        np.testing.assert_allclose(out[0, 1], (plain[0, 1] + (1.0, 0.9, 0.5)) / 2, atol=1e-6)
        np.testing.assert_allclose(out[1], plain[1], atol=1e-6)

    def test_other_gain(self):
        rgb, other = self.two()
        out = skin.masked(rgb, other, None, self.LEVEL)
        gained = skin.masked(rgb, other, None, self.LEVEL, (1.1, 1.0, 0.8))
        np.testing.assert_allclose(gained[0], out[0], atol=1e-6)                       # (the skin as it was)
        rgb[1] *= np.array((1.1, 1.0, 0.8), np.float32)                                # (the others x the gain)
        np.testing.assert_allclose(gained[1], skin.masked(rgb, other, None, self.LEVEL)[1], atol=1e-6)

    def test_skin_parts(self):
        mask = np.zeros((H, W, 4), np.uint8)
        mask[:H // 2, ..., 0] = 255                    # (the upper half no skin)
        decal = np.zeros((H, W, 4), np.uint8)
        decal[0, 0, 0] = 255
        eff = {'textures': {'tx03_MTM': 'mtm', 'tx13_Decal': 'dm'}, 'scalars': {'DecalBlend': 1.0},
               'vectors': {'DecalColor': colour(1.0, 0.5, 0.0)}}
        tex = Textures({'mtm': (mask, False), 'dm': (decal, False)})
        other, (paint, cover) = bake.skin_parts(eff, tex, (H, W), {'mask': ('tx03_MTM', 0), 'decal': (0.9, 0.8, 0.1)})
        np.testing.assert_allclose(other[:H // 2], 1.0)
        np.testing.assert_allclose(other[H // 2:], 0.0)
        np.testing.assert_allclose(paint[0, 0], (0.9, 0.8, 0.1), atol=1e-6)
        self.assertEqual(cover[0, 0], 1.0)
        self.assertEqual(float(cover.sum()), 1.0)
        other, decal = bake.skin_parts(eff, tex, (H, W), {'decal': False})
        np.testing.assert_allclose(other, 0.0)
        self.assertIsNone(decal)
        _, (paint, _) = bake.skin_parts(eff, tex, (H, W), {})         # (the material's own: its tone curve)
        np.testing.assert_allclose(paint[0, 0], bake.srgb_to_linear(bake.glow_encode(np.array([1.0, 0.5, 0.0],
                                                                                              np.float32))), atol=1e-6)


class Id4LookTest(unittest.TestCase):
    def test_no_look_as_before(self):
        eff, tex = id4(base=(90, 90, 90), metal=128, cm=(0, 255, 0), tse=(0, 0, 255),
                       scalars={'ID03_EmissiveIntensity': 4.0})
        k = bake.id4_terms(eff, tex)
        want = k['colour'] * (1.0 - k['metal'] * (1.0 - bake.ID4_METAL)) + bake.srgb_to_linear(
            bake.glow_encode(k['emission']))
        np.testing.assert_allclose(bake.bake_id4(eff, tex)[0], np.clip(want, 0, 1), atol=1e-6)
        np.testing.assert_allclose(bake.bake_id4(eff, tex, look={})[0], bake.bake_id4(eff, tex)[0])

    def test_glow_keeps_its_hue(self):
        E = np.array([[40.0, 20.0, 1.0], [30.0, 30.0, 30.0]], np.float32)
        shown = bake.glow_encode(E)
        np.testing.assert_allclose(bake.id4_glow_hue(E, 0.0), shown)
        own = bake.id4_glow_hue(E, 1.0)
        np.testing.assert_allclose(own.max(-1), shown.max(-1), atol=1e-6)        # (as bright)
        lin_own = bake.srgb_to_linear(own[0] / own[0].max())
        np.testing.assert_allclose(lin_own, E[0] / E[0].max(), atol=1e-5)         # (its own colour)
        np.testing.assert_allclose(own[1], shown[1], atol=1e-6)                   # (a grey glow: as before)
        half = bake.id4_glow_hue(E, 0.5)
        np.testing.assert_allclose(half, (shown + own) / 2, atol=1e-6)

    def test_tint_by_metal(self):
        look = {'tint': (1.0, 1.0, 2.0)}
        eff, tex = id4(base=(90, 90, 90), metal=0)
        np.testing.assert_allclose(bake.bake_id4(eff, tex, look=look)[0], bake.bake_id4(eff, tex)[0])
        eff, tex = id4(base=(90, 90, 90), metal=255)
        plain, tinted = bake.bake_id4(eff, tex)[0], bake.bake_id4(eff, tex, look=look)[0]
        np.testing.assert_allclose(tinted[..., :2], plain[..., :2], atol=1e-6)
        np.testing.assert_allclose(tinted[..., 2], 2 * plain[..., 2], atol=1e-6)
        lighter = bake.bake_id4(eff, tex, look={'metal': 0.4})[0]
        np.testing.assert_allclose(lighter, 2 * plain, atol=1e-6)                 # (ID4_METAL 0.2 -> 0.4)

    def test_glow_over_its_colour(self):
        eff, tex = id4(base=(200, 200, 200), cm=(0, 255, 0), tse=(0, 0, 255), scalars={'ID03_EmissiveIntensity': 4.0})
        k = bake.id4_terms(eff, tex)
        glow = bake.srgb_to_linear(bake.id4_glow_hue(k['emission'], 1.0))
        a = np.clip(glow.max(-1, keepdims=True), 0, 1)
        over = bake.bake_id4(eff, tex, look={'hue': 1.0, 'over': 1.0})[0]
        np.testing.assert_allclose(over, np.clip(k['colour'] * (1 - a) + glow, 0, 1), atol=1e-6)
        added = bake.bake_id4(eff, tex, look={'hue': 1.0})[0]
        self.assertTrue((over <= added + 1e-6).all())                             # (never paler than added)
        dark = id4(base=(200, 200, 200), cm=(0, 255, 0))
        np.testing.assert_allclose(bake.bake_id4(*dark, look={'over': 1.0})[0], bake.bake_id4(*dark)[0], atol=1e-6)

    def test_glow_gain(self):
        eff, tex = id4(base=(90, 90, 90), cm=(0, 255, 0), tse=(0, 0, 255), scalars={'ID03_EmissiveIntensity': 4.0})
        k = bake.id4_terms(eff, tex)
        want = k['colour'] + bake.srgb_to_linear(bake.glow_encode(0.5 * k['emission']))
        np.testing.assert_allclose(bake.bake_id4(eff, tex, look={'glow': 0.5})[0], np.clip(want, 0, 1), atol=1e-6)

    def test_fill_leaves_the_crystal(self):
        # ID03's own glow (TSE.B) and the crystal's (TSE.R) on the same texels: 'fill' 0 keeps the crystal's alone
        eff, tex = id4(base=(60, 60, 60), cm=(0, 255, 0), tse=(255, 0, 255), crystal=True,
                       scalars={'ID03_EmissiveIntensity': 4.0})
        k = bake.id4_terms(eff, tex)
        self.assertTrue((k['crystal'].sum(-1) > 0).all() and (k['emission'].sum(-1) > k['crystal'].sum(-1) + 0.1).all())
        want = k['colour'] * (1.0 - k['metal'] * (1.0 - bake.ID4_METAL)) + bake.srgb_to_linear(
            bake.glow_encode(k['crystal']))
        np.testing.assert_allclose(bake.bake_id4(eff, tex, look={'fill': 0.0})[0], np.clip(want, 0, 1), atol=1e-6)
        np.testing.assert_allclose(bake.bake_id4(eff, tex, look={'fill': 1.0})[0], bake.bake_id4(eff, tex)[0],
                                   atol=1e-6)
        eff, tex = id4(base=(60, 60, 60), cm=(0, 255, 0), tse=(0, 0, 255), scalars={'ID03_EmissiveIntensity': 4.0})
        k = bake.id4_terms(eff, tex)                    # (no crystal: none of it left)
        np.testing.assert_allclose(bake.bake_id4(eff, tex, look={'fill': 0.0})[0], k['colour'], atol=1e-6)

    def test_crystal_lines(self):
        # a faint crystal (TSE.R 64) glows less by its mask to the power, a full one (255) as it was
        looks = ({}, {'lines': 3.0})
        faint = [bake.bake_id4(*id4(base=(40, 40, 40), metal=255, tse=(64, 0, 0), crystal=True), look=lk)[0]
                 for lk in looks]
        full = [bake.bake_id4(*id4(base=(40, 40, 40), metal=255, tse=(255, 0, 0), crystal=True), look=lk)[0]
                for lk in looks]
        np.testing.assert_allclose(full[1], full[0], atol=1e-6)
        self.assertTrue((faint[1][..., 0] < faint[0][..., 0] - 0.05).all())
        eff, tex = id4(base=(40, 40, 40), metal=255, tse=(64, 0, 0), crystal=True)
        k = bake.id4_terms(eff, tex)
        m = 64 / 255.0
        np.testing.assert_allclose(k['crystal_mask'], m, atol=1e-6)
        rgb = k['colour'] * (1.0 - k['metal'] * (1.0 - bake.ID4_METAL)) + bake.srgb_to_linear(
            bake.glow_encode(k['crystal'] * m * m))
        np.testing.assert_allclose(faint[1], np.clip(rgb, 0, 1), atol=1e-6)

    def test_least_metal(self):
        # a half-metal patch (metal 0) drawn as the metal: darkened and tinted as it; a full metal unchanged
        look = {'least_metal': 1.0, 'tint': (1.0, 1.0, 1.5)}
        plain = bake.bake_id4(*id4(base=(150, 120, 140), metal=0), look={'tint': (1.0, 1.0, 1.5)})[0]
        least = bake.bake_id4(*id4(base=(150, 120, 140), metal=0), look=look)[0]
        metal = bake.bake_id4(*id4(base=(150, 120, 140), metal=255), look=look)[0]
        np.testing.assert_allclose(least, metal, atol=1e-6)
        np.testing.assert_allclose(least[..., :2], plain[..., :2] * bake.ID4_METAL, atol=1e-6)
        np.testing.assert_allclose(bake.bake_id4(*id4(base=(150, 120, 140), metal=255),
                                                 look={'tint': (1.0, 1.0, 1.5)})[0], metal, atol=1e-6)
        eff, tex = id4(metal=0)                         # (its shine as the metal's too)
        np.testing.assert_array_equal(bake.specular(eff, tex, least_metal=1.0), bake.specular(*id4(metal=255)))
        self.assertFalse(np.array_equal(bake.specular(eff, tex), bake.specular(*id4(metal=255))))


class BigTextureTest(unittest.TestCase):
    def test_cap(self):
        from PIL import Image
        bank = model.TextureBank()
        im = Image.fromarray(np.zeros((2048, 1024, 4), np.uint8), 'RGBA')
        i = bank.image('a', im, 0, False) - bank.first
        self.assertEqual((bank.textures[i]['w'], bank.textures[i]['h']), (model.MAX_TEX // 2, model.MAX_TEX))
        j = bank.image('b', im, 0, False, cap=1024) - bank.first
        self.assertEqual((bank.textures[j]['w'], bank.textures[j]['h']), (512, 1024))

    def test_apart(self):
        # colours filled in under the alpha (fill_under) keep theirs where it is 0, its alpha as an RGBA resize's
        from PIL import Image
        img = np.zeros((96, 96, 4), np.uint8)
        img[..., :3] = (200, 180, 100)
        img[30:60, 20:70, 3] = 255
        im = Image.fromarray(img, 'RGBA')
        bank = model.TextureBank()
        i = bank.image('a', im, 2, True, cap=64, apart=True) - bank.first
        out = bank.sources[i]
        np.testing.assert_array_equal(out[..., 3], np.asarray(im.resize((64, 64), Image.LANCZOS))[..., 3])
        self.assertLessEqual(int(np.abs(out[..., :3].astype(int) - (200, 180, 100)).max()), 1)

    def test_clear_texels_hold_the_colour_beside_them(self):
        # as TTT2's own alpha textures do: else the filter and the mips draw a dark rim round what is drawn
        from PIL import Image
        img = np.zeros((96, 96, 4), np.uint8)
        img[30:60, 20:70] = (200, 180, 100, 255)
        img[70:90, 20:70] = (40, 60, 80, 255)
        bank = model.TextureBank()
        out = bank.sources[bank.image('a', Image.fromarray(img, 'RGBA'), 2, True, cap=64) - bank.first].astype(int)
        self.assertEqual(int(out[2, 2, 3]), 0)
        self.assertLessEqual(int(np.abs(out[2:18, 10:50, :3] - (200, 180, 100)).max()), 8)     # (a resize overshoots)
        self.assertLessEqual(int(np.abs(out[62, 20:40, :3] - (40, 60, 80)).max()), 2)
        solid = bank.sources[bank.image('b', Image.fromarray(img, 'RGBA'), 0, False, cap=64) - bank.first]
        self.assertTrue((solid[..., 3] == 255).all() and (solid[2, 2, :3] == 0).all())       # (no alpha: as it is)


def card(length, width, normal, along, centre, rows=4):
    """A made-up flat card (a grid of 2 x rows points): its points, its normals (the card's), tangents and triangles."""
    normal, along = np.asarray(normal, float), np.asarray(along, float)
    across = np.cross(normal, along)
    pos, tris = [], []
    for r in range(rows):
        for c in range(2):
            pos.append(np.asarray(centre, float) + (r / (rows - 1) - 0.5) * length * along + (c - 0.5) * width * across)
    for r in range(rows - 1):
        a = 2 * r
        tris += [(a, a + 1, a + 2), (a + 1, a + 3, a + 2)]
    n = len(pos)
    return (np.array(pos, np.float32), np.tile(np.append(normal, 1.0), (n, 1)).astype(np.float32),
            np.tile(np.append(across, 1.0), (n, 1)).astype(np.float32), np.array(tris, np.int64))


def prim_of(*cards):
    pos, nrm, tan, tris = [], [], [], []
    for p, n, t, tr in cards:
        tris.append(tr + sum(len(q) for q in pos))
        pos.append(p)
        nrm.append(n)
        tan.append(t)
    return {'material': 'feathers', 'pos': np.concatenate(pos), 'nrm': np.concatenate(nrm), 'tan': np.concatenate(tan),
            'tris': np.concatenate(tris)}


class CrossCardsTest(unittest.TestCase):
    def test_long_card_crossed(self):
        a = np.radians(38.0)
        normal = np.array([np.cos(a), 0.0, -np.sin(a)])
        long = card(1000, 200, normal, (0.0, -1.0, 0.0), (-200, 1000, -400))
        short = card(300, 100, normal, (0.0, -1.0, 0.0), (-400, 1500, -400))
        prim = prim_of(long, short)
        prim['uv'] = np.arange(32, dtype=np.float64).reshape(16, 2)
        prim['joints'] = np.arange(16 * 8).reshape(16, 8)
        before = {k: prim[k].copy() for k in ('pos', 'nrm', 'tan', 'uv', 'joints', 'tris')}
        out = model.cross_cards(prim, 550)
        for k in before:                                # (the prim's own arrays untouched: other prims share them)
            np.testing.assert_array_equal(prim[k], before[k])
        self.assertEqual(len(out['pos']), 24)            # (the long card's 8 points once more)
        for k in ('pos', 'nrm', 'tan', 'uv', 'joints'):
            np.testing.assert_array_equal(out[k][:16], before[k])                  # (its own as they were)
        np.testing.assert_array_equal(out['uv'][16:], before['uv'][:8])            # (the copy's UVs and joints)
        np.testing.assert_array_equal(out['joints'][16:], before['joints'][:8])
        np.testing.assert_array_equal(out['tris'][:len(before['tris'])], before['tris'])
        self.assertEqual(len(out['tris']), len(before['tris']) + 6)
        np.testing.assert_array_equal(out['tris'][-6:], before['tris'][:6] + 16)   # (the long card's triangles)
        turned = out['nrm'][16, :3]
        self.assertAlmostEqual(float(turned @ normal), 0.0, places=5)              # (a right angle to the card)
        self.assertAlmostEqual(float(turned[1]), 0.0, places=5)                    # (about its long axis)
        p = out['pos'][16:].astype(np.float64)
        np.testing.assert_allclose(p.mean(0), before['pos'][:8].mean(0), atol=1e-3)   # (about its centre)
        np.testing.assert_allclose((p - p.mean(0)) @ turned, 0.0, atol=1e-3)        # (flat, facing it)
        np.testing.assert_allclose(np.ptp(p[:, 1]), 1000, atol=1e-3)               # (as long)
        np.testing.assert_allclose(out['tan'][16:, :3] @ turned, 0.0, atol=1e-5)   # (its tangents turned with it)

    def test_split_vertices_one_card(self):
        p, n, t, tr = card(1000, 200, (1.0, 0.0, 0.0), (0.0, -1.0, 0.0), (0, 0, 0))
        # (the card's lower half its own vertices at the same places, as Tekken's sections split them at UV seams)
        p2 = np.concatenate([p, p[4:6]])
        tris = tr.copy()
        last = tris[-2:]                                # (the last row's triangles take the copies)
        last[last == 4] = 8
        last[last == 5] = 9
        tris[-2:] = last
        prim = {'material': 'feathers', 'pos': p2, 'nrm': np.concatenate([n, n[4:6]]),
                'tan': np.concatenate([t, t[4:6]]), 'tris': tris}
        out = model.cross_cards(prim, 550)
        self.assertEqual(len(out['pos']), 20)            # (one card of 10 vertices)
        self.assertEqual(len(out['tris']), 12)
        np.testing.assert_allclose(out['nrm'][10:, :3], np.tile(out['nrm'][10, :3], (10, 1)), atol=1e-5)

    def test_left_alone_under_other_pieces(self):
        # a short feather lying over the long card's upper 300 mm (40 mm off its plane): the copy only below it, from
        # nothing at its edge to the card's width CROSS_TAPER on
        long = card(1000, 200, (1.0, 0.0, 0.0), (0.0, -1.0, 0.0), (0, 1000, 0), rows=11)
        short = card(300, 100, (1.0, 0.0, 0.0), (0.0, -1.0, 0.0), (40, 1350, 0))
        prim = prim_of(long, short)
        out = model.cross_cards(prim, 550)
        n = len(prim['pos'])
        copy = out['pos'][n:].astype(np.float64)
        self.assertEqual(len(copy), 16)                  # (its rows from y 1200 down: 8 of its 11)
        self.assertLessEqual(copy[:, 1].max(), 1200.0 + 1e-3)
        np.testing.assert_allclose(copy[:, 2], 0.0, atol=1e-3)                     # (turned: along its normal)
        for y, width in ((1200, 0.0), (1100, 200 * 100 / model.CROSS_TAPER), (1000, 200.0), (500, 200.0)):
            row = copy[np.abs(copy[:, 1] - y) < 1e-3]
            self.assertEqual(len(row), 2)
            self.assertAlmostEqual(float(np.ptp(row[:, 0])), width, places=3)
        self.assertEqual(len(out['tris']) - len(prim['tris']), 14)                 # (7 rows' triangles)
        free = prim_of(long, card(300, 100, (1.0, 0.0, 0.0), (0.0, -1.0, 0.0), (40 + model.CROSS_NEAR, 1350, 0)))
        self.assertEqual(len(model.cross_cards(free, 550)['pos']) - len(free['pos']), 22)   # (further off: whole)

    def test_short_or_thick_left(self):
        p, n, t, tr = card(1000, 200, (1.0, 0.0, 0.0), (0.0, -1.0, 0.0), (0, 0, 0))
        p[[0, 3, 4, 7], 0] += 150.0                     # (no card: twisted, nearly as deep as it is wide)
        prim = {'material': 'feathers', 'pos': p, 'nrm': n, 'tan': t, 'tris': tr}
        self.assertIs(model.cross_cards(prim, 550), prim)
        flat = prim_of(card(1000, 200, (1.0, 0.0, 0.0), (0.0, -1.0, 0.0), (0, 0, 0)))
        self.assertIs(model.cross_cards(flat, 1200), flat)


class AddedLayerLightTest(unittest.TestCase):
    def test_up(self):
        np.testing.assert_allclose(model.ADD_NORMAL, (0.0, 1.0, 0.0))

    def test_sides_face_their_way(self):
        # two triangles of a sheet facing +z, the second wound the other way (a curled sliver): each side's
        # triangles face the way that side lies off the sheet (the front +z, the back -z)
        pos = np.array([[0, 0, 0], [1, 0, 0], [0, 1, 0], [1, 1, 0]], np.float64)
        nrm = np.tile([0.0, 0.0, 1.0], (4, 1))
        tris = np.array([[0, 1, 2], [1, 2, 3]])
        front, back = model.layer_sides(pos, nrm, tris)
        for t, want in ((front, 1.0), (back, -1.0)):
            face = np.cross(pos[t[:, 1]] - pos[t[:, 0]], pos[t[:, 2]] - pos[t[:, 0]])
            np.testing.assert_array_equal(np.sign(face[:, 2]), want)
        np.testing.assert_array_equal(front[0], tris[0])                           # (as wound: left)
        np.testing.assert_array_equal(np.sort(front, 1), np.sort(tris, 1))       # (the same corners)


class FlatNormalsTest(unittest.TestCase):
    def verts(self, vtype):
        from ttt2char.ttt2 import nud
        v = np.zeros(5, nud.vertex_dtype(vtype, 0x10))
        v['nrm'][:, :3] = np.random.default_rng(1).normal(size=(5, 3))   # (a sheet's cards facing every way)
        return v

    def test_one_normal_and_frame(self):
        v = self.verts(0x13)
        model.flat_normals(v, (0.0, 2.0, 0.0))                             # (made a unit normal)
        np.testing.assert_allclose(v['nrm'], np.tile([0.0, 1.0, 0.0, 1.0], (5, 1)))
        tan, bit = v['tan'][:, :3].astype(np.float64), v['bitan'][:, :3].astype(np.float64)
        np.testing.assert_allclose(np.linalg.norm(tan, axis=1), 1.0, atol=1e-6)
        np.testing.assert_allclose(tan @ [0.0, 1.0, 0.0], 0.0, atol=1e-6)    # (the tangent across the normal)
        np.testing.assert_allclose(bit, np.cross([0.0, 1.0, 0.0], tan), atol=1e-6)
        np.testing.assert_array_equal(len(np.unique(v['tan'], axis=0)), 1)

    def test_normal_along_z(self):
        v = self.verts(0x13)
        model.flat_normals(v, (0.0, 0.0, -1.0))
        np.testing.assert_allclose(v['nrm'][:, :3], np.tile([0.0, 0.0, -1.0], (5, 1)))
        np.testing.assert_allclose(v['tan'][:, :3], np.tile([1.0, 0.0, 0.0], (5, 1)))

    def test_no_tangents(self):
        v = self.verts(0x11)                                               # (a vertex type with normals alone)
        model.flat_normals(v, (1.0, 0.0, 0.0))
        np.testing.assert_allclose(v['nrm'], np.tile([1.0, 0.0, 0.0, 1.0], (5, 1)))

    def test_added_layer_normal(self):
        # what the added 2P layers were given before (the layer code's own frame round ADD_NORMAL)
        v = self.verts(0x13)
        model.flat_normals(v, model.ADD_NORMAL)
        np.testing.assert_array_equal(v['nrm'][0], np.float32([0.0, 1.0, 0.0, 1.0]))
        np.testing.assert_array_equal(v['tan'][0], np.float32([-1.0, 0.0, 0.0, 1.0]))
        np.testing.assert_array_equal(v['bitan'][0], np.float32([0.0, 0.0, 1.0, 1.0]))


class LayerRowsTest(unittest.TestCase):
    def test_gain_by_row(self):
        g = model.layer_rows_gain(((0.45, 1.5), (0.55, 0.9)), 10)
        np.testing.assert_allclose(g[:5], 1.5)                              # (rows above the first given: its gain)
        np.testing.assert_allclose(g[5:], 0.9)                              # (from 0.55 on: the last one's)
        g = model.layer_rows_gain(((0.0, 2.0), (1.0, 1.0)), 4)
        np.testing.assert_allclose(g, [1.875, 1.625, 1.375, 1.125])        # (linear between, at the rows' middles)

    def test_shade_under_the_most(self):
        # the layer's palette at the rows' most, its shade by each row's share of it: the shade stays in 0..1 and
        # the rows at the most keep the fitted shade
        rows = ((0.25, 1.6), (0.75, 0.8))
        shade = np.full((8, 3), 0.9)
        most = max(g for _, g in rows)
        out = shade * model.layer_rows_gain(rows, 8)[:, None] / most
        self.assertLessEqual(out.max(), 1.0)
        np.testing.assert_allclose(out[0], 0.9)
        np.testing.assert_allclose(out[-1], 0.45)


if __name__ == '__main__':
    unittest.main()
