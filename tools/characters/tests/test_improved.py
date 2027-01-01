"""An added fighter's improved models (ttt2char/improved.py): what a pack gets of them, and how the importer makes them
beside the plain files from one reading of the fighter's game. Made-up packs, meshes and pictures."""
import copy
import types
import unittest
from unittest import mock

import numpy as np

from ttt2char import improved, pack
from ttt2char.convert import cloth_like, decimate, model, outfits, wardrobe
from ttt2char.ttt2 import nud, nut
from test_wardrobe import mesh, skeleton


class Files(unittest.TestCase):
    PLAIN = {'.nud': b'model', '.nut': b'textures', '.bon': b'bones', '.moveset': b'm', 'parts/model/900.nud': b'upper',
             'parts/texture/900.nut': b'upper t', 'parts/model/901.nud': b'lower', 'parts/texture/901.nut': b'lower t',
             'parts/bone/900.bon': b'b', 'parts/model/12.nud': b'garment', 'art/costumes.nut': b'art'}

    def test_a_file_that_is_the_plain_one_is_empty(self):
        better = {'improved/kzm.nud': b'model', 'improved/kzm.nut': b'finer', 'improved/parts/model/900.nud': b'upper',
                  'improved/parts/texture/900.nut': b'finer u', 'improved/parts/model/901.nud': b'more vertices',
                  'improved/parts/texture/901.nut': b'lower t'}
        out = improved.finished(dict(self.PLAIN, **better), 'kzm')
        self.assertEqual({n: d for n, d in out.items() if not n.startswith('improved/')}, self.PLAIN)
        self.assertEqual({n[9:]: d for n, d in out.items() if n.startswith('improved/')}, {
            'kzm.nud': b'', 'kzm.nut': b'finer', 'parts/model/900.nud': b'', 'parts/texture/900.nut': b'finer u',
            'parts/model/901.nud': b'more vertices', 'parts/texture/901.nut': b''})

    def test_nothing_better_no_folder(self):
        same = {'improved/kzm.nud': b'model', 'improved/kzm.nut': b'textures', 'improved/parts/model/900.nud': b'upper',
                'improved/parts/texture/900.nut': b'upper t', 'improved/parts/model/901.nud': b'lower',
                'improved/parts/texture/901.nut': b'lower t'}
        self.assertEqual(improved.finished(dict(self.PLAIN, **same), 'kzm'), self.PLAIN)
        self.assertEqual(improved.finished(dict(self.PLAIN), 'kzm'), self.PLAIN)

    def test_each_outfit_for_itself(self):
        outfit = {'kza.nud': b'a', 'kza.nut': b'a t', 'kzb.nud': b'b', 'kzb.nut': b'b t', 'parts/model/908.nud': b'b u',
                  'parts/texture/908.nut': b'b u t'}
        better = {'improved/kzb.nud': b'b', 'improved/kzb.nut': b'finer', 'improved/parts/model/908.nud': b'b u',
                  'improved/parts/texture/908.nut': b'finer u'}
        out = improved.finished(dict(self.PLAIN, **outfit, **better), 'kzm', ['kza', 'kzb'])
        self.assertEqual({n: d for n, d in out.items() if n.startswith('improved/')},
                         dict(better, **{'improved/kzb.nud': b'', 'improved/parts/model/908.nud': b''}))

    def test_some_of_a_bodys_files_is_a_fault(self):
        with self.assertRaisesRegex(ValueError, 'kzm: parts/model/900.nud, .* has no improved file'):
            improved.finished(dict(self.PLAIN, **{'improved/kzm.nud': b'better', 'improved/kzm.nut': b'better'}), 'kzm')

    def test_whose_file_it_is(self):
        """As the port tells it (tests/improved_models_test.cpp has the same names)."""
        bodies = ['kzm', 'kzx', 'kzy']
        for name, body in (('kzm.nud', 'kzm'), ('parts/texture/901.nut', 'kzm'), ('kzx.havok.xml', 'kzx'),
                           ('parts/model/904.nud', 'kzx'), ('parts/mop/909.mop', 'kzy')):
            self.assertEqual(improved.body_of(name, bodies), body, name)
        for name in ('kzz.nud', 'kzmm.nud', 'parts/model/90.nud', 'parts/model/902.nud', 'parts/model/912.nud',
                     'parts/model/900a.nud', 'alo/model/900.nud', '900.nud', 'art/kzm.nut'):
            self.assertIsNone(improved.body_of(name, bodies), name)

    def test_packs_made_before_are_updated_for_them(self):
        """(the fighters' look, revision 11, came first)"""
        self.assertGreaterEqual(pack.REVISION, 12)


class Pictures(unittest.TestCase):
    """model.TextureBank: a cloth's picture made once more, larger, the plain ones left as they are."""
    @staticmethod
    def noise(w, h, seed):
        return np.random.default_rng(seed).integers(0, 256, (h, w, 4), dtype=np.uint8)

    def bank(self):
        bank = model.TextureBank()
        self.asked = []

        def maker(name, seed):
            def make(size):
                self.asked.append((name, size))
                return self.noise(*size, seed)
            return make
        self.shirt = bank.add(('img', 'shirt'), self.noise(256, 128, 1), 0)
        self.face = bank.add(('img', 'face'), self.noise(128, 128, 2), 0)
        self.fold = bank.add(('nrm', 'shirt'), self.noise(128, 128, 3), 2)
        bank.drawn_on([self.shirt, self.fold], 1e6)
        bank.drawn_on([self.face], 1e6)
        bank.finer_at(self.shirt, (512, 256), maker('shirt', 11))
        bank.finer_at(self.fold, (512, 512), maker('fold', 13))
        return bank

    def sizes(self, bank):
        return [(t['w'], t['h']) for t in bank.textures]

    def test_larger_clothes_and_the_same_face(self):
        bank = self.bank()
        plain = bank.textures
        better = bank.improved(64 << 20)
        self.assertEqual(self.sizes(better), [(512, 256), (128, 128), (512, 512)])
        self.assertEqual(self.asked, [('shirt', (512, 256)), ('fold', (512, 512))])
        self.assertEqual(better.textures[1], plain[1])
        self.assertEqual([t['gidx'] for t in better.textures], [t['gidx'] for t in plain])
        self.assertEqual(bank.textures, plain)                  # (the plain ones are not touched)
        self.assertEqual(self.sizes(bank), [(256, 128), (128, 128), (128, 128)])

    def test_the_budget(self):
        """Halved to it before anything is made: made at the size it ends with only."""
        bank = self.bank()
        whole = bank.finest().total()
        better = bank.improved(whole - 1)
        self.assertLess(better.total(), whole)
        self.assertEqual(self.sizes(better), [(512, 256), (128, 128), (256, 256)])      # (a fold before a colour)
        self.assertEqual(self.asked, [('shirt', (512, 256)), ('fold', (256, 256))])

    def test_what_the_last_halving_left_over_is_given_back(self):
        """The largest goes to make room for a little: then a smaller one, halved before it, has room again."""
        bank = model.TextureBank()
        ids = [bank.add(('img', i), self.noise(w, w, i), 0) for i, w in enumerate((64, 64, 64))]
        for i, w, mm2 in zip(ids, (256, 512, 1024), (1e3, 1e6, 4e6)):
            bank.finer_at(i, (w, w), lambda size: self.noise(*size, 1))
            bank.drawn_on([i], mm2)
        best = bank.finest()
        budget = best.total() - best.size(0) - 1
        times = best.fit(budget, dry=True)
        self.assertEqual((times.get(0), times.get(1, 0) + times.get(2, 0)), (2, 1))
        back = best.given_back(times, budget)
        self.assertEqual((back.get(0), back.get(1, 0) + back.get(2, 0)), (0, 1))
        better = bank.improved(budget)
        self.assertLessEqual(better.total(), budget)
        self.assertEqual(self.sizes(better)[0], (256, 256))

    def test_a_picture_no_larger_is_not_made(self):
        bank = self.bank()
        bank.finer_at(self.face, (128, 64), self.fail)
        bank.finer_at(self.face, (128, 128), self.fail)
        self.assertNotIn(self.face - bank.first, bank.finer)
        better = bank.improved(bank.total() - 1)                # (less than the plain ones take: halved as they are)
        self.assertLess(better.total(), bank.total())
        self.assertNotIn(('shirt', (256, 128)), self.asked)

    def test_the_larger_of_two(self):
        bank = self.bank()
        bank.finer_at(self.shirt, (1024, 512), 'larger')
        bank.finer_at(self.shirt, (512, 256), 'smaller')
        self.assertEqual(bank.finer[self.shirt - bank.first], ((1024, 512), 'larger'))

    def test_the_plain_bank_kept_from_a_fit(self):
        """What the importer does: the bank as it was read, kept beside the one its fit() halves."""
        bank = self.bank()
        before = copy.copy(bank)
        bank.fit(20000)
        self.assertLess(max(self.sizes(bank)[0]), 256)
        self.assertEqual(self.sizes(before), [(256, 128), (128, 128), (128, 128)])
        self.assertEqual(self.sizes(before.improved(64 << 20))[0], (512, 256))

    def test_a_tint_with_the_plain_ones_palette_colours(self):
        """Player 1's colours and what makes them player 2's, both larger, mixed from the same two palette colours."""
        def pictures(size):
            one, two = (np.full((size[1], size[0], 4), 255, np.uint8) for _ in range(2))
            half = size[0] // 2
            one[..., :3], one[:, half:, :3], two[..., :3], two[:, half:, :3] = (200, 30, 30), (20, 60, 90), 40, 90
            return one, two
        bank = model.TextureBank()
        one, two = pictures((64, 64))
        ends = np.array((200, 30, 30, 40, 40, 40)) / 128, np.array((20, 60, 90, 90, 90, 90)) / 128
        colour, mask = bank.tint('robe', bank.add(('img', 'robe'), one, 0), two[..., :3], ends)
        bank.finer_at(colour, (256, 256), pictures)
        better = bank.improved(64 << 20)
        i = colour - bank.first
        self.assertEqual(self.sizes(better)[i:], [(256, 256)] * 2)
        self.assertEqual(self.sizes(bank)[i:], [(64, 64)] * 2)
        self.assertIs(better.tints[i][1], bank.tints[i][1])
        for k in (i, i + 1):
            small, large = (nut.decode(b.textures[k]).astype(int) for b in (bank, better))
            for x in (0.25, 0.75):                              # (each half the colour and the mask it was)
                a, b = (im[im.shape[0] // 2, int(x * im.shape[1])] for im in (small, large))
                self.assertLessEqual(np.abs(a - b).max(), 4)


class Model(unittest.TestCase):
    """model.convert's improved: the same call, one more file pair."""
    def convert(self, game, answers, **d):
        calls = []

        def made(source, archives, d, slot, log, standing, weapons, cache, fill=None, stance8=None, texture_bytes=0,
                 improved=False):
            calls.append((improved, texture_bytes))
            cache.setdefault('bank', bank)
            log('  model: %s' % improved)
            return answers[len(calls) - 1]
        bank = Pictures().bank()
        out = {}
        with mock.patch.object(model, '_convert', side_effect=made), \
                mock.patch.object(model.sources, 'of', side_effect=lambda s: s):
            plain = model.convert(mock.Mock(game=game), None, types.SimpleNamespace(**d), log=lambda s: None,
                                  improved=out)
        self.assertEqual(plain, answers[0])
        self.bank = bank
        return calls, out

    def test_a_model_with_all_its_vertices_is_the_plain_one(self):
        calls, out = self.convert('tekken7', [(b'nud', b'nut', b'bon', None, None)])
        self.assertEqual(calls, [(False, model.TEXTURE_BUDGET)])
        self.assertEqual(out['.nud'], b'nud')
        self.assertEqual([(t['w'], t['h']) for t in nut.read(out['.nut'])['textures']],
                         [(512, 256), (128, 128), (512, 512)])

    def test_one_that_gave_vertices_up_is_made_again(self):
        calls, out = self.convert('tekken8', [(b'nud', b'nut', b'bon', None, None), (b'more', b'finer')])
        self.assertEqual(calls, [(False, model.TEXTURE_BUDGET), (True, model.IMPROVED_TEXTURES)])
        self.assertEqual(out, {'.nud': b'more', '.nut': b'finer'})
        calls, out = self.convert('tekken7', [(b'nud', b'nut', b'bon', None, None), (b'more', b'finer')],
                                  DECIMATE={'body': 34000})
        self.assertEqual(out, {'.nud': b'more', '.nut': b'finer'})

    def test_other_bones_than_the_plain_ones(self):
        """Its clothes' chains found otherwise on more vertices: the plain model, with finer textures."""
        calls, out = self.convert('tekken8', [(b'nud', b'nut', b'bon', None, None), None])
        self.assertEqual(len(calls), 2)
        self.assertEqual(out['.nud'], b'nud')
        self.assertEqual(len(nut.read(out['.nut'])['textures']), 3)

    def test_when_the_plain_skeleton_draws_it(self):
        def body(chain, parent=0, last='OPT401_cloth1_1_1'):
            return dict(skeleton([('HARA', -1, (0, 1000, 0)), ('KATA', 0, (0, 1400, 0)), ('OPT400_cloth1_1_0', parent,
                                                                                       (50, 900, 0)),
                                  (last, 2, chain)]), opt=[400, 401])
        plain = body((50, 700, 0))
        self.assertIsNone(model.other_bones(plain, body((50, 700, 0))))
        self.assertIsNone(model.other_bones(plain, body((50, 660, 20), parent=1)))     # (hung from another bone)
        self.assertIsNone(model.other_bones(plain, body((150, 700, 0))))               # (skinned to the plain one's)
        plain, own = body((50, 700, 0), last='OPT300_hair'), body((150, 700, 0), last='OPT300_hair')
        self.assertIn('OPT300_hair is 100 mm', model.other_bones(plain, own))
        plain = body((50, 700, 0))
        self.assertIn('others', model.other_bones(plain, body((50, 700, 0), last='OPT401_cloth1_2_0')))

    def test_a_model_within_its_vertices_is_changed_in_a_copy(self):
        """A Tekken 8 model loaded once and made twice: what the first makes of its parts is not in the second."""
        k = dict(prims=[dict(part='bdf', tris=np.zeros((2, 3), int), pos=np.zeros((3, 3)))])
        d = types.SimpleNamespace(TEKKEN8={})
        with mock.patch('ttt2char.convert.decimate.decimate', side_effect=lambda k, *a, **b: k), \
                mock.patch.object(model.skeleton, 'repose', side_effect=lambda k, donor, log: k):
            first = model._tekken8_decimated(k, d, {}, lambda s: None, {'bdf': 1.0}, 100, None, None)
            first['prims'][0]['pos'] += 5
            second = model._tekken8_decimated(k, d, {}, lambda s: None, {'bdf': 1.0}, 100, None, None)
        self.assertEqual(second['prims'][0]['pos'].max(), 0)


class ClothLike(unittest.TestCase):
    """cloth_like: a cloth of more vertices swings as the plain model's surface under it."""
    @staticmethod
    def cloth(n, first, lift=0.0):
        """A curtain 100 mm wide and 400 long of n rows below body bone 0, its chain the bones `first`, `first` + 1:
        the upper half to the first, the lower to the second, all of its first row to the body."""
        y = np.repeat(np.linspace(0, -400, n), 2)
        pos = np.stack([np.tile([0.0, 100.0], n), y, np.full(2 * n, lift)], 1)
        joints, weights = np.zeros((2 * n, 4), np.int64), np.zeros((2 * n, 4))
        joints[:, 0], weights[:, 0] = np.where(y == 0, 0, np.where(y >= -200, first, first + 1)), 1.0
        tris = np.array([(2 * i + a, 2 * i + b, 2 * i + c) for i in range(n - 1)
                         for a, b, c in ((0, 1, 2), (1, 3, 2))])
        k = dict(prims=[dict(tris=tris, pos=pos, joints=joints, weights=weights)])
        return k, [dict(name='curtain', vertices=np.arange(2 * n))], [dict(bones=[first, first + 1])]

    def test_it_takes_the_plain_surface_s_weights(self):
        k, cloths, chains = self.cloth(5, 7)                                     # (rows at 0, -100, .. -400)
        plain = cloth_like.surfaces(k, cloths, chains)
        k['prims'][0]['weights'][:] = 0                                          # (a copy was taken)
        own, cloths, chains = self.cloth(9, 7, lift=3.0)
        own['prims'][0]['joints'][:, 0] = 7                                      # (its own chain would be another)
        self.assertIsNone(cloth_like.give(own, cloths, chains, plain))
        s = own['prims'][0]
        self.assertTrue(np.allclose(s['weights'].sum(1), 1))
        held = [dict((int(b), round(float(w), 3)) for b, w in zip(j, w) if w > 0)
                for j, w in zip(s['joints'][::2], s['weights'][::2])]
        self.assertEqual([held[i] for i in (0, 2, 4, 6, 8)], [{0: 1.0}, {7: 1.0}, {7: 1.0}, {8: 1.0}, {8: 1.0}])
        self.assertEqual((held[1], held[5]), ({0: 0.5, 7: 0.5}, {7: 0.5, 8: 0.5}))

    def test_what_no_chain_moves_stays(self):
        k, cloths, chains = self.cloth(5, 7)
        k['prims'][0]['joints'][:, 0] = 3
        plain = cloth_like.surfaces(k, cloths, chains)
        own, cloths, chains = self.cloth(5, 7)
        own['prims'][0]['joints'][:, 0] = 4
        self.assertIsNone(cloth_like.give(own, cloths, chains, plain))
        self.assertEqual(set(own['prims'][0]['joints'][:, 0]), {4})

    def test_when_it_cannot(self):
        k, cloths, chains = self.cloth(5, 7)
        plain = cloth_like.surfaces(k, cloths, chains)
        own, cloths, _ = self.cloth(9, 7)
        self.assertIn('chains', cloth_like.give(own, cloths, [dict(bones=[7])], plain))
        own, cloths, chains = self.cloth(9, 7, lift=120.0)
        self.assertIn('curtain lies up to 120 mm', cloth_like.give(own, cloths, chains, plain))

    def test_the_nearest_triangle(self):
        rng = np.random.default_rng(4)
        corners, points = rng.uniform(-1, 1, (60, 3, 3)), rng.uniform(-1.5, 1.5, (700, 3))
        _, on = cloth_like.nearest(points, corners, chunk=100)
        every = [np.linalg.norm(points - decimate._closest(points, np.repeat(t[None], len(points), 0)), axis=1)
                 for t in corners]
        self.assertTrue(np.allclose(np.linalg.norm(points - on, axis=1), np.min(every, axis=0)))


class Halves(unittest.TestCase):
    """wardrobe.parted: a body's own outfit made its two halves' parts, its improved model the same way."""
    def setUp(self):
        self.bon = skeleton([('HARA', -1, (0, 1000, 0)), ('MUNE1_jnt', 0, (0, 1200, 0)), ('KOSHI_jnt', 0, (0, 950, 0)),
                             ('OPT400_hem', 2, (0, 600, 0))])
        self.bon['opt'] = [400]

    def body(self, finer):
        points = [(0, 0, 0), (1, 0, 0), (0, 1, 0), (1, 1, 0)][:4 if finer else 3]
        tris = [(0, 1, 2), (1, 3, 2)][:2 if finer else 1]
        meshes = [mesh(name, points, tris, bone, texture=t)
                  for name, bone, t in (('abc_fac', 1, 1), ('abc_bdu', 1, 2), ('abc_bdl', 3, 3))]
        size = 64 if finer else 32
        textures = [nut.make_texture(np.full((size, size, 4), 40 * i, np.uint8), i, mips=1) for i in (1, 2, 3)]
        return dict(meshes=meshes, version=0x0201, sphere=(0, 0, 0, 1), bone_first=None, bone_last=None), \
            nut.read(nut.write(textures))

    def parted(self, finer, cuts):
        body, textures = self.body(finer)
        skin = nut.make_texture(np.full((8, 8, 4), 9, np.uint8), 0x700, mips=1)
        return wardrobe.parted(body, wardrobe.own_pieces(body, 'abc', self.bon), textures, cuts, [skin], self.bon,
                               'abc', 900)

    def test_the_same_parts_from_both(self):
        cuts = [mesh('hara_O_OBJ', [(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, 2)], 0, texture=0x700)]
        plain, skeletons = self.parted(False, cuts)
        better, _ = self.parted(True, cuts)
        self.assertEqual(sorted(plain), ['.nud', '.nut', 'parts/model/900.nud', 'parts/model/901.nud',
                                         'parts/texture/900.nut', 'parts/texture/901.nut'])
        self.assertEqual(sorted(better), sorted(plain))
        self.assertEqual([s['opt'] for s in skeletons], [[], [400]])
        for files, vertices, size in ((plain, 3, 32), (better, 4, 64)):
            for name, meshes, ids in (('', ['abc_fac', 'hara_O_OBJ'], [1, 0x700]), ('900', ['abc_bdu'], [2]),
                                      ('901', ['abc_bdl'], [3])):
                read = nud.read(files['parts/model/%s.nud' % name if name else '.nud'])
                held = nut.read(files['parts/texture/%s.nut' % name if name else '.nut'])['textures']
                self.assertEqual([m['name'] for m in read['meshes']], meshes)
                self.assertEqual(len(read['meshes'][0]['polys'][0]['verts']), vertices)
                self.assertEqual([t['gidx'] for t in held], ids)
                self.assertEqual(held[0]['w'], size)

    def grid(self, name, x, top, bottom, rows, bone, flags=0x24400099, texture=2):
        """A strip of cloth 100 mm wide, `rows` high rows of two triangles, all on one bone."""
        points = [(x + 100 * i, y, 0) for y in np.linspace(top, bottom, rows + 1) for i in (0, 1)]
        tris = [t for r in range(rows) for t in ((2 * r, 2 * r + 1, 2 * r + 2), (2 * r + 1, 2 * r + 3, 2 * r + 2))]
        return mesh(name, points, tris, bone, flags=flags, texture=texture)['polys'][0]

    def test_each_piece_in_the_half_the_plain_models_is_in(self):
        """A coat whose plain model is the upper half's stays it, however many of its improved model's vertices hang
        below; bare skin parts where the plain one's does."""
        def body(coat, skin, below):
            m = mesh('abc_bdf', [(0, 0, 0), (1, 0, 0), (0, 1, 0)], [(0, 1, 2)], 0)
            coat = [self.grid('', 0, 1500, 700, coat, 1), self.grid('', 100, 700, 600, below, 3)]
            points = np.concatenate([p['verts']['pos'] for p in coat])
            both = mesh('', points, np.concatenate([
                np.array(nud.strip_to_tris(p['indices'])).reshape(-1, 3) + n
                for p, n in zip(coat, (0, len(coat[0]['verts'])))]).tolist() + [(0, 1, len(points) - 1)],
                [1] * len(coat[0]['verts']) + [3] * len(coat[1]['verts']), flags=0x24400099)['polys'][0]
            m['polys'] = [both, self.grid('', 300, 1300, 700, skin, 1, wardrobe.SKIN_FLAGS, 5),
                          self.grid('', 500, 1000, 100, skin, 3, texture=7)]
            half = m['polys'][1]['verts']
            half['bones'][half['pos'][:, 1] < 1000, 0] = 3
            return dict(meshes=[m])
        plain, better = body(4, 6, 1), body(4, 60, 9)
        pieces = wardrobe.own_pieces(plain, 'abc', self.bon, split=True)
        other = wardrobe.own_pieces(better, 'abc', self.bon, split=True)
        self.assertNotEqual(*([p['materials'][0]['textures'][0]['id'] for p in x[wardrobe.UPPER][0]['polys']]
                              for x in (pieces, other)))        # (by its own vertices the coat changes halves)
        like = wardrobe.pieces_like(better['meshes'], pieces)
        for pos in (wardrobe.UPPER, wardrobe.LOWER):
            (a,), (b,) = pieces[pos], like[pos]
            self.assertEqual(*([p['materials'][0]['textures'][0]['id'] for p in x['polys']] for x in (a, b)))
            skin = [next(p for p in x['polys'] if p['materials'][0]['flags'] == wardrobe.SKIN_FLAGS) for x in (a, b)]
            for end in (np.min, np.max):                        # (cut where the plain one is, within a row of its)
                self.assertLessEqual(abs(end(skin[0]['verts']['pos'][:, 1]) - end(skin[1]['verts']['pos'][:, 1])), 50)
            self.assertGreater(len(skin[1]['verts']), len(skin[0]['verts']))
        # (no triangle lost: the two halves are the whole piece)
        count = lambda polys: sum(len(nud.strip_to_tris(p['indices'])) for p in polys)     # noqa: E731
        self.assertEqual(count(p for x in like.values() for p in x[0]['polys']), count(better['meshes'][0]['polys']))

    def test_a_whole_piece_goes_where_its_name_is(self):
        points = [(0, 0, 0), (1, 0, 0), (0, 1, 0)]
        coat, legs = (mesh(n, points, [(0, 1, 2)], 0) for n in ('abc_bdf', 'abc_bdl'))
        pieces = {wardrobe.UPPER: [mesh('abc_bdf', points, [(0, 1, 2)], 3)], wardrobe.LOWER: [mesh('abc_bdl', points,
                                                                                                  [(0, 1, 2)], 3)]}
        self.assertEqual(wardrobe.pieces_like([legs, coat], pieces), {wardrobe.UPPER: [coat], wardrobe.LOWER: [legs]})
        self.assertEqual(wardrobe.pieces_like([legs], pieces), {})

    def test_a_preset_outfits_go_under_its_code(self):
        """wardrobe.for_pack: each body's improved model is parted with it, its files named as the plain ones."""
        contents = {'.nud': b'n', '.nut': b't', '.bon': b'b', 'kza.nud': b'an', 'kza.nut': b'at', 'kza.bon': b'ab',
                    'improved/abc.nud': b'N', 'improved/abc.nut': b'T', 'improved/kza.nud': b'AN',
                    'improved/kza.nut': b'AT', '.xml': b'', 'kza.xml': b''}
        asked = []

        def build(archives, code, source_code, files, own_first=900, improved=None, numbered=(), **_):
            asked.append((own_first, improved))
            self.assertEqual(numbered, {300, 400})      # (the garments' own bones: free in every body)
            plain = {'.nud': b'x', '.nut': b'x', 'parts/model/%d.nud' % own_first: b'x'}
            return dict(plain, **{'improved/' + n: b'X' for n in plain})
        d = types.SimpleNamespace(CODE='abc', SEX='female', DONOR='jun')
        with mock.patch.object(wardrobe, 'source_of', return_value='jun'), \
                mock.patch.object(wardrobe.bonefile, 'read',
                                  side_effect=lambda b: {'opt': [300 if b == b'b' else 400]}), \
                mock.patch.object(wardrobe, 'own_things', return_value=([], {})), \
                mock.patch.object(wardrobe, 'splits', return_value=False), \
                mock.patch.object(wardrobe, 'pack_girth', return_value={}), \
                mock.patch.object(wardrobe, 'build', side_effect=build), \
                mock.patch.object(wardrobe.headwear, 'build', return_value={}), \
                mock.patch.object(wardrobe, 'shop_list', return_value=None), \
                mock.patch.object(wardrobe.nutfile, 'read', return_value={'textures': [{'gidx': 0x10123000}]}):
            out = wardrobe.for_pack(None, d, contents, ['kza'], log=lambda s: None)
        self.assertEqual(asked, [(900, (b'N', b'T')), (904, (b'AN', b'AT'))])
        self.assertEqual({n for n in out if n.startswith('improved/')},
                         {'improved/abc.nud', 'improved/abc.nut', 'improved/parts/model/900.nud', 'improved/kza.nud',
                          'improved/kza.nut', 'improved/parts/model/904.nud'})


class Outfits(unittest.TestCase):
    def build(self, better):
        base = types.SimpleNamespace(CODE='kzm', NAME='K', TEKKEN7_CODE='kzm', ART={'costume': 'x_1'},
                                     TEKKEN7={'costume': '/Game/Character/Item/Sets/KZM/CS_KZM_own'},
                                     PRESETS=[('own', 'Own'), ('swim', 'Swim')], DONOR='jun')

        def convert(*_, improved=None, improved_bytes=0, **__):
            if improved is not None:
                self.assertEqual(improved_bytes, outfits.IMPROVED_TEXTURES)
                improved.update({'.nud': b'swim more', '.nut': b'swim finer'})
            return b'swim', b'swim t', b'bon', {}, None
        with mock.patch.object(outfits, 'definition', return_value=types.SimpleNamespace()), \
                mock.patch.object(outfits.model, 'convert', side_effect=convert), \
                mock.patch.object(outfits, 'relocate', side_effect=lambda n, t, first: (b'%x ' % first + n, t)), \
                mock.patch.object(outfits.bone, 'read', return_value={}), \
                mock.patch.object(outfits.art, 'costume_previews', return_value=b'p'), \
                mock.patch.object(outfits.nut, 'read', side_effect=lambda b: {'textures': [{'gidx': 0}]}), \
                mock.patch.object(outfits.nut, 'write', return_value=b'previews'):
            return outfits.build(None, None, None, base, 0, b'xml', lambda bon, springs: b'mop',
                                 (b'nud', b'nut', b'bon', b'mop'), log=lambda s: None, improved=better)

    def test_each_preset_has_one_with_the_plain_ones_texture_numbers(self):
        files = self.build({'.nud': b'more', '.nut': b'finer'})
        self.assertEqual({n: d for n, d in files.items() if n.startswith('improved/')},
                         {'improved/kza.nud': b'10500000 more', 'improved/kza.nut': b'finer',
                          'improved/kzb.nud': b'10501000 swim more', 'improved/kzb.nut': b'swim finer'})
        self.assertEqual((files['kza.nud'], files['kzb.nud']), (b'10500000 nud', b'10501000 swim'))

    def test_none_without_the_fighters_own(self):
        self.assertFalse([n for n in self.build(None) if n.startswith('improved/')])


if __name__ == '__main__':
    unittest.main()
