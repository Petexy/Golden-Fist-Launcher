"""How large an added fighter's textures are kept (convert/sizes.py) and which give way first (convert/model.py's
TextureBank), and that what was made faster still finds the same (convert/colours.py, convert/decimate.py)."""
import unittest
from unittest import mock

import numpy as np
from PIL import Image

from ttt2char import bc
from ttt2char.convert import colours, decimate, model, sizes
from ttt2char.ttt2 import nut


def sheet(material, width, height, widths, part='bdu'):
    """A flat piece of width x height mm in 2 x 2 cells, whose texture is 1 / widths mm wide."""
    x, y = np.meshgrid(np.linspace(0, width, 3), np.linspace(0, height, 3))
    pos = np.stack([x.reshape(-1), y.reshape(-1), np.zeros(9)], 1)
    tris = [t for r in range(2) for c in range(2)
            for t in ((r * 3 + c, r * 3 + c + 1, r * 3 + c + 3), (r * 3 + c + 1, r * 3 + c + 4, r * 3 + c + 3))]
    return dict(material=material, part=part, pos=pos, uv=pos[:, :2] * widths, tris=np.array(tris))


class WindowTest(unittest.TestCase):
    def shown(self, low, high, name='scarf'):
        """A square that shows its picture from `low` to `high` (each u, v)."""
        p = sheet(name, 1, 1, 1)
        return dict(p, uv=np.array(low) + p['uv'] * (np.array(high) - low))

    def test_the_part_a_piece_shows(self):
        found = sizes.windows([self.shown((0.01, 0.01), (0.99, 0.18)), self.shown((0, 0.3), (1, 0.75), 'wrap'),
                               self.shown((0, 0), (1, 1), 'robe'), self.shown((0, 0), (3, 0.2), 'belt')],
                              ['scarf', 'wrap', 'robe', 'belt'])
        self.assertEqual(found['scarf'], (0, 0, 64, 16))            # (the top fifth: a quarter of the rows)
        self.assertEqual(found['wrap'], (0, 18, 64, 32))
        self.assertNotIn('robe', found)
        self.assertEqual(found['belt'], (0, 0, 64, 16))             # (laid three times across: all its columns)

    def test_only_the_materials_asked_for(self):
        self.assertEqual(sizes.windows([self.shown((0, 0), (1, 0.2))], []), {})

    def test_the_same_texels_are_shown(self):
        picture = np.arange(128 * 256 * 4).reshape(128, 256, 4)
        one = self.shown((1.02, -0.98), (1.2, -0.8))                # (whole tiles away)
        found = sizes.windows([one], ['scarf'])
        self.assertEqual(found['scarf'], (0, 0, 16, 16))
        two, = sizes.windowed([one], found)
        cut = sizes.part(picture, found['scarf'])
        self.assertEqual(cut.shape, (32, 64, 4))

        def texel(image, uv):
            h, w = image.shape[:2]
            at = np.floor(uv % 1.0 * (w, h) + 1e-6).astype(int)
            return image[at[:, 1], at[:, 0]]
        np.testing.assert_array_equal(texel(picture, one['uv']), texel(cut, two['uv']))
        self.assertGreater(two['uv'].min(), 0.0)
        self.assertLess(two['uv'].max(), 1.0)

    def test_a_small_picture(self):
        self.assertEqual(sizes.part(np.zeros((4, 4, 4)), (0, 16, 64, 16)).shape, (16, 64, 4))


class SurfaceTest(unittest.TestCase):
    def test_widths_and_surface(self):
        got = sizes.surfaces([sheet('robe', 1000, 500, 1 / 2000), sheet('robe', 100, 100, 1 / 100),
                              sheet('cuff', 50, 50, 1 / 50)])
        self.assertAlmostEqual(got['robe'][0], 1 / 2000)            # (the median over the surface: the large piece's)
        self.assertAlmostEqual(got['robe'][1], 1000 * 500 + 100 * 100)
        self.assertAlmostEqual(got['cuff'][0], 1 / 50)

    def test_nothing_to_measure(self):
        flat = sheet('flat', 100, 100, 0.0)                         # (no uvs)
        gone = sheet('gone', 0, 0, 1.0)                             # (no surface)
        self.assertEqual(sizes.surfaces([flat, gone]), {})


class LongestTest(unittest.TestCase):
    def test_as_large_as_the_surface_asks(self):
        # 1 / 1000 texture widths a mm: 2048 texels are 2 a mm, 1024 one, 512 half of one
        self.assertEqual(sizes.longest(2048, 2048, 1 / 1000), 1024)
        self.assertEqual(sizes.longest(2048, 2048, 1 / 500), 512)
        self.assertEqual(sizes.longest(2048, 2048, 1 / 3000), sizes.MOST)       # (a robe: all there is, to the cap)

    def test_never_more_than_its_game(self):
        self.assertEqual(sizes.longest(256, 256, 1 / 3000), 256)

    def test_a_small_piece(self):
        self.assertEqual(sizes.longest(2048, 2048, 1 / 20), sizes.LEAST)
        self.assertEqual(sizes.longest(64, 64, 1 / 20), 64)

    def test_a_fine_piece(self):
        """A moustache of 512 texels at 9 a mm keeps 256 (4.5), one at 5 all of it."""
        self.assertEqual(sizes.longest(512, 512, 9 / 512, sizes.FINE), 256)
        self.assertEqual(sizes.longest(512, 512, 5 / 512, sizes.FINE), 512)

    def test_not_square(self):
        # 2048 x 1024 on 1 / 1000: 1448 / 1000 = 1.4 texels a mm, halved once 0.72
        self.assertEqual(sizes.longest(2048, 1024, 1 / 1000), 1024)
        self.assertEqual(sizes.longest(1024, 512, 1 / 1000), 1024)


class BankTest(unittest.TestCase):
    @staticmethod
    def noise(size, seed):
        return np.random.default_rng(seed).integers(0, 256, (size, size, 4), dtype=np.uint8)

    def test_what_has_most_for_its_surface_goes_first(self):
        bank = model.TextureBank()
        robe = bank.add(('img', 'robe'), self.noise(512, 1), 0) - bank.first
        belt = bank.add(('img', 'belt'), self.noise(256, 2), 0) - bank.first
        face = bank.add(('img', 'face'), self.noise(256, 3), 0) - bank.first
        bank.drawn_on([robe + bank.first], 2000000.0)
        bank.drawn_on([belt + bank.first, face + bank.first], 10000.0)
        bank.kept.add(face)
        self.assertEqual(bank.fit(bank.total() - 1), 1)
        self.assertEqual([bank.sources[i].shape[0] for i in (robe, belt, face)], [512, 128, 256])
        bank.fit(0)
        self.assertEqual([a.shape[0] for a in bank.sources], [64, 64, 64])

    def test_the_most_it_is_drawn_on(self):
        bank = model.TextureBank()
        i = bank.add(('img', 'a'), self.noise(64, 1), 0)
        bank.drawn_on([i], 5.0)
        bank.drawn_on([i], 3.0)
        self.assertEqual(bank.surface, {0: 5.0})

    def test_a_colour_and_its_mask_together(self):
        bank = model.TextureBank()
        shade, mask, other = (bank.add(('img', i), self.noise(256, i), 0) for i in range(3))
        bank.drawn_on([shade, mask], 100.0)
        bank.drawn_on([other], 60.0)
        bank.together([shade, mask])
        self.assertEqual(bank.fit(bank.total() - 1), 2)             # (two images on 100 mm2: more than one on 60)
        self.assertEqual([a.shape[0] for a in bank.sources], [128, 128, 256])

    def test_a_relief_before_a_colour(self):
        bank = model.TextureBank()
        colour, relief = bank.add(('img', 'a'), self.noise(256, 1), 2), bank.add(('nrm', 'a'), self.noise(256, 2), 2)
        bank.drawn_on([colour, relief], 100.0)
        bank.fit(bank.total() - 1)
        self.assertEqual([a.shape[0] for a in bank.sources], [256, 128])

    def test_a_picture_made_anew(self):
        """A model's next try paints its brows and lashes again, from other cards: the picture it asks for under the
        same name is the new one, the others stay."""
        bank = model.TextureBank()
        old, other = (Image.fromarray(self.noise(64, i)) for i in (1, 2))
        brow, shirt = bank.image(('brow', False), old, 0, False), bank.image(('shirt', False), other, 0, False)
        self.assertEqual(bank.image(('brow', False), other.rotate(90), 0, False), brow)
        bank.forget(('brow', False))
        self.assertNotIn(bank.image(('brow', False), other.rotate(90), 0, False), (brow, shirt))
        self.assertEqual(bank.image(('shirt', False), other, 0, False), shirt)

    def test_a_tint(self):
        """A tint's colour and mask (convert/tintblocks.py): its own two textures, halved and encoded together."""
        bank = model.TextureBank()
        one, two = np.full((256, 256, 4), 255, np.uint8), np.full((256, 256, 3), 40, np.uint8)
        one[..., :3], one[:, 128:, :3], two[:, 128:] = (200, 30, 30), (20, 60, 90), (90, 90, 90)
        plain = bank.add(('img', 'robe'), one, 0)
        ends = np.array((200, 30, 30, 40, 40, 40)) / 128, np.array((20, 60, 90, 90, 90, 90)) / 128
        colour, mask = bank.tint('robe', plain, two, ends)
        self.assertEqual(bank.tint('belt', plain, two, ends), (colour, mask))
        self.assertEqual(len({plain, colour, mask}), 3)
        bank.drawn_on([plain], 1e6)
        bank.together([colour, mask])
        self.assertEqual(bank.fit(bank.total() - 1), 2)
        new = bank.keep([colour, mask])
        first, second = bank.textures
        self.assertEqual([t['gidx'] for t in (first, second)], [new[colour], new[mask]])
        self.assertEqual([(t['w'], t['h'], len(t['mips'])) for t in (first, second)], [(128, 128, model.MIPS)] * 2)
        rgb, how = (nut.decode(t)[..., :3] / 255 for t in (first, second))
        for p, want in enumerate((one[::2, ::2, :3], two[::2, ::2])):
            got = colours.mixed(rgb, how[..., 1], how[..., 2], *(e[3 * p:3 * p + 3] for e in ends))
            self.assertLess(np.abs((bc.blockify(got * 255) - bc.blockify(want.astype(float))).mean(1)).max(), 8)

    def test_what_a_fight_loads(self):
        """A texture both halves of a costume draw is in both halves' files: it counts twice, and goes first."""
        bank = model.TextureBank()
        both, one = (bank.add(('img', i), self.noise(256, i), 0) for i in range(2))
        bank.drawn_on([both, one], 100.0)
        size = bank.size(0)
        self.assertEqual(bank.total(), 2 * size)
        bank.load_copies([set(), {both, one}, {both}])
        self.assertEqual(bank.total(), 3 * size)
        bank.fit(2 * size)
        self.assertEqual([a.shape[0] for a in bank.sources], [128, 256])

    def test_files_of_a_costume(self):
        """The files a body's textures end in: its own, and those of the halves its costume is parted in."""
        def mesh(name, *ids):
            return dict(name=name, polys=[dict(materials=[dict(textures=[dict(id=i) for i in ids])])])
        meshes = [mesh('kzm_fac', 1), mesh('kzm_bdu', 2, 3), mesh('kzm_bdl', 3, 4)]
        d = type('D', (), dict(CODE='kzm', SEX='F', TEKKEN7={}))
        with mock.patch('ttt2char.convert.wardrobe.source_of', return_value='jun'), \
                mock.patch('ttt2char.convert.wardrobe.splits', return_value=False):
            halves = model.outfit_halves(meshes, d, None)
            self.assertEqual(sorted(map(sorted, model.texture_files(meshes, d, None, halves))), [[1], [2, 3], [3, 4]])
        with mock.patch('ttt2char.convert.wardrobe.source_of', return_value=None):
            self.assertEqual(model.outfit_halves(meshes, d, None), {})
        self.assertEqual(model.texture_files(meshes, d, None, {}), [{1, 2, 3, 4}])

    def test_same_texels_share_one(self):
        bank = model.TextureBank()
        a = bank.add(('img', 'a'), self.noise(64, 1), 0)
        self.assertEqual(bank.add(('img', 'b'), self.noise(64, 1), 0), a)
        self.assertNotEqual(bank.add(('img', 'c'), self.noise(64, 1), 2), a)        # (another format)
        self.assertNotEqual(bank.add(('nrm', 'd'), self.noise(64, 1), 0), a)        # (a normal map is halved sooner)
        self.assertNotEqual(bank.add(('img', 'e'), self.noise(64, 1), 0, solid=85), a)

    def test_encoded_as_they_end(self):
        bank = model.TextureBank()
        for i in range(3):
            bank.add(('img', i), self.noise(128, i), 0 if i else 2)
        expect = [nut.make_texture(bank.halved(i, 1 if i == 0 else 0), bank.first + i, 2 if i == 0 else 0,
                                   mips=model.MIPS, fine=True)
                  for i in range(3)]
        self.assertEqual(bank.fit(bank.total() - 1), 1)             # (the BC3 one: twice the bytes)
        self.assertEqual(bank.textures, expect)
        self.assertEqual(bank.total(), sum(len(m) for t in bank.textures for m in t['mips']))
        new = bank.keep([bank.first + 2])
        self.assertEqual(bank.textures, [dict(expect[2], gidx=bank.first)])
        self.assertEqual(new, {bank.first + 2: bank.first})

    def test_sizes_of_small_ones(self):
        bank = model.TextureBank()
        for i, (h, w) in enumerate(((4, 4), (4, 64), (32, 16), (8, 8))):
            bank.add(('img', i), np.random.default_rng(i).integers(0, 256, (h, w, 4), dtype=np.uint8), 2 * (i % 2))
        self.assertEqual([bank.size(i) for i in range(4)], [sum(len(m) for m in t['mips']) for t in bank.textures])


class FasterTest(unittest.TestCase):
    def test_two_groups(self):
        """The line between two centres parts the texels as the distances to both do."""
        rng = np.random.default_rng(5)
        x = np.clip(np.concatenate([rng.normal(0.2, 0.1, (300, 6)), rng.normal(0.6, 0.15, (500, 6))]), 0, 1)
        weight = rng.integers(1, 9, len(x)).astype(np.float64)
        lab = colours._kmeans2(x, weight)
        c = np.stack([np.average(x[lab == g], axis=0, weights=weight[lab == g]) for g in (0, 1)])
        far = ((x[:, None] - c[None]) ** 2).sum(2)
        self.assertTrue((lab == far.argmin(1)).all())
        self.assertGreater(int((lab[300:] == 1).sum()), 490)
        self.assertFalse(colours._kmeans2(np.full((40, 6), 0.5), np.ones(40)).any())             # (one colour: one group)

    def test_surface_gap(self):
        """Every pair looked at gives the same as the search that leaves out those that cannot count."""
        rng = np.random.default_rng(2)
        corners = rng.uniform(0, 60, (60, 1, 3)) + rng.uniform(-8, 8, (60, 3, 3))
        normals = np.cross(corners[:, 1] - corners[:, 0], corners[:, 2] - corners[:, 0])
        normals /= np.linalg.norm(normals, axis=1, keepdims=True)
        points, near = rng.uniform(-5, 65, (400, 3)), 6.0
        gap, which = decimate.surface_gap(points, corners, normals, near, under=2.0, which=True)
        best = np.full(len(points), np.inf)
        for t in range(len(corners)):
            way = points - decimate._closest(points, np.repeat(corners[t:t + 1], len(points), 0))
            dist, side = np.linalg.norm(way, axis=1), way @ normals[t]
            on = (np.abs(side) >= decimate.LIE_COS * dist) & (side >= -2.0) & (dist <= near)
            best = np.where(on & (dist < best), dist, best)
        self.assertGreater(int(np.isfinite(best).sum()), 20)
        np.testing.assert_allclose(np.abs(gap[np.isfinite(best)]), best[np.isfinite(best)])
        self.assertTrue(np.isnan(gap[np.isinf(best)]).all() and (which[np.isinf(best)] == -1).all())


if __name__ == '__main__':
    unittest.main()
