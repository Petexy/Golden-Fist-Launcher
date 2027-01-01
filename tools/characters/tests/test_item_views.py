"""The pictures of hats and garments on an added fighter (convert/item_views.py): made-up models, textures, lists."""
import json
import unittest

import numpy as np

from test_wardrobe import el, mesh, skeleton          # noqa: E402

from ttt2char.convert import item_views, wardrobe
from ttt2char.ttt2 import archive, bone, bxml, nud, nut

GREY, RED, GREEN, BLUE = (128, 128, 128, 255), (220, 20, 20, 255), (20, 220, 20, 255), (20, 20, 220, 255)
BON = skeleton([('HARA', -1, (0, 1000, 0)), ('ATAMA_jnt_assist', 0, (0, 1500, 0)), ('MUNE1_jnt', 0, (0, 1100, 0)),
                ('KUBI_jnt', 2, (0, 1400, 0)), ('KATA_R_jnt', 2, (-200, 1350, 0)), ('KATA_L_jnt', 2, (200, 1350, 0)),
                ('OPT803_blade', 0, (0, 1000, 100)), ('OPT120_tip', 6, (0, 1000, 200))])
MODELS, TEXTURES = 0x1000, 0x2000


def texture(colour, number, size=8):
    return nut.make_texture(np.full((size, size, 4), colour, np.uint8), number, fmt=0, mips=1)


def board(name, x0, x1, y0, y1, z=0.0, number=5, bone=1):
    """A square facing the front, with texture `number`."""
    m = mesh(name, [(x0, y0, z), (x1, y0, z), (x1, y1, z), (x0, y1, z)], [(0, 1, 2), (0, 2, 3)], bone, texture=number)
    poly = m['polys'][0]
    if 'nrm' in poly['verts'].dtype.names:
        poly['verts']['nrm'][:, 2] = 1
    return m


def model(*meshes):
    return dict(version=0x0200, sphere=(0, 0, 0, 1), bone_first=0, bone_last=1, meshes=list(meshes))


class Archives:
    def __init__(self, files):
        self.where = files

    def has(self, key):
        return key in self.where

    def read(self, key):
        return self.where[key]


class Drawing(unittest.TestCase):
    def draw(self, canvas, points, colour, cut=0.0):
        n = len(points)
        canvas.draw(np.array(points, np.float64), np.tile([0.0, 0.0, 1.0], (n, 1)), np.zeros((n, 2)),
                    np.array([(0, 1, 2)]), np.full((1, 1, 4), colour, np.float32), cut)

    def test_the_nearest_stays(self):
        # two triangles over one another, the nearer one drawn first; a third outside the picture
        canvas = item_views.Canvas(12)
        self.draw(canvas, [(0, 0, 5), (24, 0, 5), (0, 24, 5)], (1, 0, 0, 1))
        self.draw(canvas, [(0, 0, 1), (12, 0, 1), (0, 12, 1)], (0, 1, 0, 1))
        self.draw(canvas, [(-50, -50, 9), (-20, -50, 9), (-50, -20, 9)], (0, 0, 1, 1))
        out = canvas.picture()
        self.assertEqual(out.shape, (12 // item_views.SAMPLES,) * 2 + (4,))
        np.testing.assert_allclose(out[0, 0, 3], 1)
        self.assertGreater(out[0, 0, 0], 0.5)
        self.assertLess(out[0, 0, 1], 0.3)

    def test_sizes(self):
        # triangles of every size cover what they should
        for size in (2, 9, 40, 90):
            canvas = item_views.Canvas(90)
            self.draw(canvas, [(0, 0, 0), (size, 0, 0), (0, size, 0)], (1, 1, 1, 1))
            self.assertAlmostEqual(canvas.colour[:, 3].sum(), size * size / 2, delta=size)

    def test_holes(self):
        canvas = item_views.Canvas(12)
        self.draw(canvas, [(0, 0, 5), (24, 0, 5), (0, 24, 5)], (1, 0, 0, 0.2), cut=0.4)
        self.assertEqual(canvas.picture().max(), 0)

    def test_strips(self):
        strip = np.array([0, 1, 2, 3, 0xFFFF, 4, 5, 6, 6, 7, 8], '>u2')
        self.assertEqual(item_views.strip_triangles(strip).tolist(), [[0, 1, 2], [1, 2, 3], [4, 5, 6], [6, 7, 8]])
        self.assertEqual(len(item_views.strip_triangles([])), 0)


class Colours(unittest.TestCase):
    def test_a_rows_registers(self):
        shop = [((n / 10,) * 3, (0, 0, 0)) for n in range(1, 6)]
        self.assertEqual(item_views.row_colours({'colorgara': '0_0_0_2_-1|0_1_0_5_-1|1_0_0_1_-1|0_2_0_99_-1'}, shop),
                         {31: shop[1], 32: shop[4], 26: shop[0]})
        self.assertEqual(item_views.row_colours({}, shop), {})

    def test_shop_colours(self):
        grid = np.zeros((32, 64, 3, 3), '>f4')
        grid[1, 2] = [(1.0, 0.5, 0.0), (0, 0, 0), (0.25, 0.25, 0.25)]
        files = {item_views.SHOP_GRID: grid.tobytes(), item_views.SHOP_COLOURS:
                 b'<Color x="3" y="2" s="9"/>\n<Color x="3" y="2" s="4"/>'}
        whole, half = item_views.shop_colours(Archives(files))
        np.testing.assert_allclose(whole[0], (1, 0.5, 0))
        np.testing.assert_allclose(half[0], (1, 0.75, 0.5))
        np.testing.assert_allclose(half[1], (0.25,) * 3)
        self.assertEqual(item_views.shop_colours(Archives({})), [])

    def test_mixing(self):
        # colours.py's mixing: the mask's blue goes from the first colour to the second, its green keeps the texel's own
        texture = np.full((1, 3, 4), 0.5, np.float32)
        mask = np.array([[(1, 0, 0, 1), (1, 0, 1, 1), (1, 1, 0, 1)]], np.float32)
        props = [('NU_vReg_04', (0, 0, 0, 231)), ('NU_vReg_07', (0, 0, 0, 132))]
        out = item_views.coloured(texture, mask, props, {31: ((1, 0, 0), (0.5,) * 3), 32: ((0, 1, 0), (0,) * 3)})
        np.testing.assert_allclose(out[0, :, :3], [(1, 0, 0), (0, 0.5, 0), (0.5, 0.5, 0.5)], atol=1e-6)
        # no register, or no mask: the texture as it is
        self.assertIs(item_views.coloured(texture, mask, [('NU_vReg_04', (0, 0, 0, 0))], {}), texture)
        self.assertIs(item_views.coloured(texture, None, props, {}), texture)


class Hats(unittest.TestCase):
    """A body of three boards (a face, hair over it, a coat under it: the default top's) and three hats: one with a
    model of its own that hides the hair, one the fighters share that hangs from the head's joint, one whose model is
    not there."""

    def setUp(self):
        member = archive.member_key
        shared = model(board('hcc_hair', -10, 10, 0, 20, number=8))
        lamp = model(board('cmn_lamp', -40, 40, 0, 80, number=9))
        self.donor = bxml.write([el('InstanceInfo', [], [
            el('Instance', [('label', 'abc_hair%d' % n), ('index', str(90 + n))], [
                el('Data', [('EquipType', item_views.HAIR)]),
                el('Model', [('section', 'A')], [el('Group', [('mci', str(n)), ('tci', '1'),
                                                             ('Filename', 'cmn/hcc_hair.nud')])])]) for n in (1, 2)] + [
            el('Instance', [('label', 'abc_lamp'), ('index', '3')], [el('Model', [('section', 'A')], [
                el('Group', [('mci', '3'), ('tci', '3'), ('Filename', 'cmn/cmn_lamp.nud')])])])]),
            el('OffsetInfo')])
        self.archives = Archives({
            member(MODELS, 1): nud.write(shared), member(MODELS, 2): nud.write(shared),
            member(MODELS, 3): nud.write(lamp), member(TEXTURES, 1): nut.write([texture(GREY, 8)]),
            member(TEXTURES, 3): nut.write([texture(BLUE, 9)])})
        turn = [('tx', '0'), ('ty', '200'), ('tz', '60'), ('rx', '0'), ('ry', '0'), ('rz', '0'), ('rw', '1'),
                ('sx', '1'), ('sy', '1'), ('sz', '1')]

        def instance(index, *groups, hides=()):
            return el('Instance', [('label', 'x'), ('index', str(index))], [
                el('Data', [('EquipType', 'x')]), el('Model', [('section', 'A')], list(groups)), el('Model')] +
                ([el('Hides', [], [el('Hide', [('ObjectName', n)]) for n in hides])] if hides else []))

        def item(label, instances, **more):
            return el('Item', [('label', label), ('instances', instances)] + sorted(more.items()))
        there = el('Offset', [('Path', 'head'), ('Name', 'lamp'), ('Condition', 'Normal')])
        held = el('Offset', [('Path', 'hand'), ('Name', 'lamp'), ('Condition', 'Changed')])
        self.files = {
            '.bon': bone.write(BON),
            '.nud': nud.write(model(board('new_fac', -80, 80, 1420, 1620, 50, number=1),
                                    board('new_har', -80, 80, 1560, 1700, 60, number=2),
                                    board('new_blade', -300, 300, 1000, 1700, 300, number=1, bone=7),
                                    board('kubiA_O_OBJ', -300, 300, 1000, 1700, 300, number=1))),
            '.nut': nut.write([texture(GREY, 1), texture(RED, 2)]),
            'parts/model/901.nud': nud.write(model(board('new_coat', -200, 200, 1200, 1420, 40, number=3))),
            'parts/texture/901.nut': nut.write([texture(BLUE, 3)]),
            'parts/model/902.nud': nud.write(model(board('new_skirt', -200, 200, 0, 1200, 40, number=2))),
            'parts/texture/902.nut': nut.write([texture(RED, 2)]),
            'parts/model/8.nud': nud.write(model(
                board('abc_shirt', -150, 150, 1080, 1440, 45, number=4),
                board('abc_sleeve', 270, 700, 1300, 1400, 45, number=4),
                board('abc_sleeve', -700, -270, 1300, 1400, 45, number=4))),
            'parts/model/7.nud': nud.write(model(board('new_cap', -80, 80, 1640, 1720, 60, number=4))),
            'parts/texture/7.nut': nut.write([texture(GREEN, 4)]),
            'colours.json': json.dumps({'51': [[1, 1, 1], [0, 0, 0], 0.0]}).encode(),
            '.xml': bxml.write([el('InstanceInfo', [], [
                instance(1, el('Group', [('mi', '901'), ('ti', '901')])),
                instance(11, el('Group', [('mi', '7'), ('ti', '7')]), hides=['new_har']),
                instance(12, el('Group', [('mci', '3'), ('tci', '3')], [there, held]),
                         el('Group', [('mci', '99'), ('tci', '3')], [el('Type', [('name', 'later')])])),
                instance(13, el('Group', [('mi', '55'), ('ti', '7')])),
                instance(2, el('Group', [('mi', '902'), ('ti', '902')])),
                instance(14, el('Group', [('mi', '8'), ('ti', '7')]))]),
                el('OffsetInfo', [], [el('Offset', [('Path', 'head'), ('Name', 'lamp')], [
                    el('OffsetA', [('Joint', 'ATAMA_jnt_assist')] + turn)])])]),
            wardrobe.SHOP_FILE: bxml.write([el('Fighter', [('id', '7')], [el('Equipment', [('Position', '0')], [
                item('abc_abc_hed_cap', '0_11_-1'), item('abc_abc_hed_lamp', '0_12_-1'),
                item('abc_abc_hed_gone', '0_13_-1'), item('abc_abc_upb_1p', '8_1_-1', defitem='True'),
                item('abc_abc_lob_1p', '12_2_-1', defitem='True'), item('abc_abc_upb_shirt', '8_14_-1')])])])}

    def test_common_packs(self):
        self.assertEqual(item_views.common_packs(self.archives, bxml.parse(self.donor)), (MODELS, TEXTURES))
        self.assertEqual(item_views.common_packs(Archives({}), bxml.parse(self.donor)), (None, None))

    def views(self, *labels, size=32, said=None):
        return item_views.views(self.archives, self.files, self.donor, labels, size, {803}, said)

    @staticmethod
    def seen(picture, colour):
        """The share of the picture whose colour is mostly `colour` (0 red, 1 green, 2 blue)."""
        rest = [c for c in range(3) if c != colour]
        return float(((picture[..., colour] > 2 * picture[..., rest].max(-1)) & (picture[..., 3] > 0.5)).mean())

    def test_hats(self):
        said = []
        out = self.views('abc_abc_hed_cap', 'abc_abc_hed_lamp', 'abc_abc_hed_gone', 'abc_other', said=said.append)
        self.assertEqual(sorted(out), ['abc_abc_hed_cap', 'abc_abc_hed_lamp'])
        self.assertEqual(len(said), 1)                                      # (.. and the third is told of)
        cap, lamp = out['abc_abc_hed_cap'], out['abc_abc_hed_lamp']
        self.assertEqual(cap.shape, (32, 32, 4))
        self.assertGreater(self.seen(cap, 1), 0.05)                         # the cap
        self.assertEqual(self.seen(cap, 0), 0)                              # .. and no hair, which it hides
        self.assertGreater(self.seen(cap, 2), 0.05)                         # the default top at the bottom
        self.assertGreater(cap[-3:, 14:18, 2].min(), 0.3)
        self.assertGreater(self.seen(lamp, 0), 0.05)                        # the hair stays under the lamp
        self.assertGreater(self.seen(lamp[:10], 2), 0.05)                   # .. which stands on the head
        self.assertEqual(cap[0, 0, 3], 0)       # nothing beside the fighter: the bare body's cuts and what its moves
        #                                         take out, boards over all of it here, are not drawn

    def test_an_offsets_size_counts_for_its_place(self):
        def moved(size):
            values = dict.fromkeys(('ty', 'tz', 'rx', 'ry', 'rz'), '0')
            values.update(Joint='ATAMA_jnt_assist', tx='10', rw='1', sx=size, sy='1', sz='1')
            offset = bxml.parse(bxml.write([el('Offset', [], [el('OffsetA', list(values.items()))])]))[0]
            return item_views.placed(offset, BON)[:3, 3]
        np.testing.assert_allclose(moved('1.5') - moved('1'), [5, 0, 0], atol=1e-3)

    def test_garments(self):
        shirt = self.views('abc_abc_upb_shirt')['abc_abc_upb_shirt']
        self.assertGreater(self.seen(shirt, 1), 0.2)                        # the shirt
        self.assertEqual(self.seen(shirt, 2), 0)                            # .. in the place of the default top
        self.assertGreater(self.seen(shirt[-6:], 0), 0.2)                   # over the default skirt
        self.assertEqual(shirt[4:9, :3, 3].max(), 0)                        # its sleeves hang down at the sides
        self.assertEqual(shirt[4:9, -3:, 3].max(), 0)

    def test_arms_down(self):
        points = np.array([(0, 1390, 0), (400, 1350, 0), (-400, 1350, 0), (400, 500, 0)], np.float64)
        normals = np.tile([0.0, 1.0, 0.0], (4, 1))
        joints = dict(zip((n.split(':')[1] for n in BON['names']), bone.world_matrices(BON)[:, :3, 3]))
        out, turned = item_views.arms_down(points, normals, joints.get)
        a = np.radians(item_views.ARMS)
        reach = (200 + 200 * np.cos(a), 1350 - 200 * np.sin(a))
        np.testing.assert_allclose(out, [(0, 1390, 0), (*reach, 0), (-reach[0], reach[1], 0), (400, 500, 0)], atol=1e-9)
        np.testing.assert_allclose(turned[1], (np.sin(a), np.cos(a), 0), atol=1e-9)
        np.testing.assert_allclose(turned[[0, 3]], normals[[0, 3]])

    def test_a_place_on_the_own_outfit(self):
        # an item with a second Model for the own outfit: that one is drawn while the pieces its conditions name are on
        db = bxml.parse(self.files['.xml'])
        lamp = db[0]['children'][2]
        own = el('Model', [('section', 'B')], [el('Group', [('mi', '7'), ('ti', '7')])])
        lamp['children'][2:] = [own, el('ModelBConditions', [], [el('ModelBCondition', [('Name', 'abc_upb_1p')])])]
        self.files['.xml'] = bxml.write(db)
        self.assertEqual(self.seen(self.views('abc_abc_hed_lamp')['abc_abc_hed_lamp'], 1), 0)   # (named otherwise here)
        db[0]['children'][0]['attrs'] = [('label', 'abc_upb_1p'), ('index', '1')]
        self.files['.xml'] = bxml.write(db)
        picture = self.views('abc_abc_hed_lamp')['abc_abc_hed_lamp']
        self.assertGreater(self.seen(picture, 1), 0)


if __name__ == '__main__':
    unittest.main()
