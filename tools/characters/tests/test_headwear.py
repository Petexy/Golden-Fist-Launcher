"""The game's hats and hairstyles on an added fighter's head (convert/headwear.py): made-up heads, hair and pictures."""
import unittest
from unittest import mock

import numpy as np

from ttt2char.convert import headwear as H, itemdb
from ttt2char.ttt2 import bxml, nud as nudfile, nut as nutfile

from .test_wardrobe import el, mesh, skeleton

EYES = 100.0


def ball(radius, rings=24, around=36, low=-1.0, centre=(0, 0, 0)):
    """A sphere (from its top down to the height `low`): (points, triangles)."""
    points, tris = [], []
    for i in range(rings + 1):
        polar_ = np.pi * i / rings
        for j in range(around):
            a = 2 * np.pi * j / around
            points.append((np.sin(polar_) * np.sin(a), np.cos(polar_), np.sin(polar_) * np.cos(a)))
    points = np.array(points) * radius + centre
    for i in range(rings):
        for j in range(around):
            a, b = i * around + j, i * around + (j + 1) % around
            tris += [(a, a + around, b), (b, a + around, b + around)]
    keep = [t for t in tris if points[list(t), 1].min() >= low * radius + centre[1]]
    return points, keep


def shape(name, points, tris, flags=0x20A00099, texture=5, uv=None, bone=0):
    m = mesh(name, points, tris, np.full(len(points), bone), flags=flags, texture=texture)
    m['polys'][0]['verts']['nrm'][:, :3] = np.asarray(points, float) / np.linalg.norm(points, axis=1)[:, None]
    if uv is not None:
        m['polys'][0]['verts']['uv'][:, 0] = uv
    return m


class A_head:
    """What the functions read of a Head: the middle and the skull in each direction."""

    def __init__(self, radius, centre=(0, 0, 0)):
        self.centre = np.asarray(centre, float)
        self.skull = self.outer = np.full(len(H.SPHERE), float(radius))


class Distances(unittest.TestCase):
    def test_a_ray_meets_the_surface_from_the_middle(self):
        points, tris = ball(80)
        got = H.rays(points[np.array(tris)], np.zeros(3))
        self.assertTrue(np.isfinite(got).all())
        self.assertGreater(got.min(), 79)                       # (faces lie a little inside the ball)
        self.assertLessEqual(got.max(), 80.01)

    def test_hair_is_pressed_only_where_a_hat_holds_it(self):
        r = H.pressed(np.array([60.0, 90, 150, 150]), np.full(4, 80.0), np.array([100.0, 100, 100, np.inf]))
        self.assertEqual(r[0], 60)                              # inside the skull: not touched
        self.assertEqual(r[1], 90)                              # in the free half of the room: as it was
        self.assertLess(r[2], 100)                              # far out: under the hat
        self.assertEqual(r[3], 150)                             # nothing over it: as it was


class Skin_under_hair(unittest.TestCase):
    def test_a_flat_faced_cap_goes_out_until_no_skin_shows(self):
        # a cap of flat faces of 28 mm whose corners lie 0.8 mm over the skull: their middles are under it
        points, tris = ball(80.8, rings=9, around=18, low=0.1)
        tris = points[np.array(tris)]
        head = A_head(80)
        self.assertLess(np.nanmin(H.rays(tris, head.centre)), 80)
        move = H.over_skin(tris, head.skull, head.centre)
        now = H.rays(move(tris.reshape(-1, 3)).reshape(-1, 3, 3), head.centre)
        top = np.isfinite(now) & (H.SPHERE[:, 1] > 0.3)
        self.assertGreater(now[top].min(), 79.9)

    def test_hair_that_clears_the_skin_is_left_alone(self):
        points, tris = ball(84, low=0.0)
        tris = points[np.array(tris)]
        far = H.over_skin(tris, np.full(len(H.SPHERE), 80.0), np.zeros(3))(points)
        self.assertLess(np.abs(far - points).max(), 1e-6)


def painted_head(paint, tattoo=False):
    """A face mesh whose scalp is painted in `paint`, with a brow card over it; and its textures."""
    points, tris = ball(85, rings=60, around=90)
    # the picture: across = round the head (its seam behind, where the faces over it are left out), down = crown to chin
    uv = np.stack([np.arctan2(points[:, 0], points[:, 2]) / (2 * np.pi) + 0.5,
                   np.arccos(np.clip(points[:, 1] / 85, -1, 1)) / np.pi], 1)
    tris = [t for t in tris if np.ptp(uv[list(t), 0]) < 0.5]
    face = shape('x_fac', points, tris, uv=uv)
    image = np.zeros((256, 256, 4), np.uint8)
    image[..., 3] = 255
    image[..., :3] = (200, 160, 140)
    if tattoo:                                              # (thin dark lines on bare skin, a little darker on top)
        image[:96, :, :3] = (182, 143, 123)
        image[:, ::16, :3] = (90, 80, 75)
    else:
        image[:96, :, :3] = paint                           # (down to about 20 degrees over the middle)
    brow = np.array([(-30, 24, 79.0), (30, 24, 79.0), (30, 32, 76.0), (-30, 32, 76.0)])
    card = shape('x_fac', brow, [(0, 1, 2), (0, 2, 3)], flags=0x23000001, texture=6)
    face['polys'] += card['polys']
    return face, {5: nutfile.make_texture(image, 5, 0), 6: nutfile.make_texture(image, 6, 0)}


class Bare_scalp(unittest.TestCase):
    # (the ball's middle is the head's; its eyes a little under it)
    def test_the_paint_goes_and_the_brows_come_along(self):
        face, textures = painted_head((60, 55, 52))
        got = H.bare_scalp(face, textures, A_head(85), 5.0, 99)
        self.assertIsNotNone(got)
        mesh_, texture, paint = got
        self.assertLess(np.abs(np.asarray(paint) - (60, 55, 52)).max(), 8)
        image = nutfile.decode(texture)[..., :3].astype(int)
        self.assertGreater(image[:80].min(), 110)           # no dark texel left on the scalp
        # the skin drawn over the scalp would cover the brows, which lie nearer to the head: they are drawn over it too
        flags = [p['materials'][0]['flags'] >> 24 for p in mesh_['polys']]
        self.assertEqual(flags.count(0x23), 1)
        brow = next(p for p in mesh_['polys'] if p['materials'][0]['flags'] >> 24 == 0x23)
        old = np.linalg.norm(face['polys'][1]['verts']['pos'], axis=1)
        self.assertTrue((np.linalg.norm(brow['verts']['pos'], axis=1) > old + H.SCALP_OUT).all())

    def test_a_bald_head_with_a_tattoo_keeps_it(self):
        face, textures = painted_head(None, tattoo=True)
        self.assertIsNone(H.bare_scalp(face, textures, A_head(85), 5.0, 99))
        with mock.patch.object(H, 'BALD', 0.0):             # (it is the crown's colour that spares it)
            self.assertIsNotNone(H.bare_scalp(face, textures, A_head(85), 5.0, 99))


class Own_things(unittest.TestCase):
    def test_only_what_does_not_reach_through_the_hat_stays(self):
        near = [(80.0, 0, 0), (82, 5, 0), (82, 0, 5)]
        far = [(0.0, 130, 0), (5, 132, 0), (0, 132, 5)]
        m = shape('x_item', np.array(near + far), [(0, 1, 2), (3, 4, 5)])
        left, gone = H.things_left([m], lambda p: (np.linalg.norm(p, axis=1) < 100).all())
        self.assertTrue(gone)
        self.assertEqual(len(H.strip_triangles(left[0]['polys'][0]['indices'])), 1)

    def test_pieces_close_together_are_one_thing(self):
        a = np.array([(0.0, 0, 0), (1, 0, 0)])
        group = H.clusters([a, a + (4, 0, 0), a + (40, 0, 0)])
        self.assertEqual(group[0], group[1])
        self.assertNotEqual(group[0], group[2])


class Database(unittest.TestCase):
    def test_a_hide_is_added_once_beside_the_titles(self):
        inst = el('Instance', [('index', '7')], [el('Data'), el('Model'), el('Hides', [], [
            el('Hide', [('ObjectName', 'x_har')])])])
        H.hides(inst, ['x_har', 'x_gla'])
        box = next(c for c in inst['children'] if c['tag'] == 'Hides')
        self.assertEqual([dict(h['attrs'])['ObjectName'] for h in box['children']], ['x_har', 'x_gla'])
        bare = el('Instance', [], [el('Data'), el('Model')])
        H.hides(bare, ['x_har'])
        self.assertEqual([c['tag'] for c in bare['children']], ['Data', 'Model', 'Hides'])

    def test_copies_hold_no_name_the_item_hides(self):
        name = H.renamed([dict(name='abc_har_1p')], 'abc')[0]['name']
        self.assertNotIn('abc_har', name)

    def test_only_the_donors_first_hair_colour_becomes_the_fighters(self):
        def instance(index, kind):
            return el('Instance', [('index', str(index))], [el('Data', [('EquipPos', H.HEAD_PLACE), ('EquipType', kind)])])
        db = bxml.write([el('InstanceInfo', [], [instance(1, H.HAIR_KIND), instance(2, itemdb.DEFAULT_COSTUME)]),
                         el('OffsetInfo')])
        rows = [el('Item', [('instances', '1_1_0'), ('colorgara', '1_0_0_104_0|1_1_0_104_0|0_0_0_104_0')]),
                el('Item', [('instances', '1_1_0'), ('colorgara', '1_0_0_104_0')]),
                el('Item', [('instances', '1_1_0'), ('colorgara', '1_0_0_33_0')]),
                el('Item', [('instances', '0_2_0'), ('colorgara', '1_0_0_104_0')])]
        shop = bxml.write([el('Fighter', [], [el('Equipment', [], rows)])])
        got = [dict(i['attrs'])['colorgara'] for i in bxml.parse(H.recoloured(shop, db, 57))[0]['children'][0]['children']]
        # hair rows: their hair from the donor's colour; ties, other hats' colours and rows chosen otherwise stay
        self.assertEqual(got, ['1_0_0_57_0|1_1_0_104_0|0_0_0_104_0', '1_0_0_57_0', '1_0_0_33_0', '1_0_0_104_0'])

    def test_black_hair_with_red_ribbons_is_not_red(self):
        shop = np.array([(150.0, 60, 30), (55, 52, 50), (210, 170, 90)])
        self.assertEqual(H.shop_colour(H.own_hair_colour([], {}, np.array((57.0, 53, 51))), shop), 2)
        self.assertEqual(H.shop_colour((175, 146, 107), shop), 3)


class Bodies_of_one_head(unittest.TestCase):
    def test_a_skirts_bones_do_not_make_another_head(self):
        joints = [('HARA', -1, (0, 0, 0)), (H.HEAD_JOINT, 0, (0, 90, 0)), (H.HEAD_BONES[1], 1, (0, 90, 0))]
        plain = skeleton(joints)
        # the preset's skirt comes before the head's bones: every number after it is another
        skirt = skeleton([joints[0], ('SKIRT', 0, (0, -20, 0)), (H.HEAD_JOINT, 0, (0, 90, 0)),
                          (H.HEAD_BONES[1], 2, (0, 90, 0))])
        points, tris = ball(80, rings=6, around=8)
        one = H._same_head([shape('x_har', points, tris, bone=2)], plain)
        self.assertEqual(one, H._same_head([shape('x_har', points, tris, bone=3)], skirt))
        self.assertNotEqual(one, H._same_head([shape('x_har', points * 1.01, tris, bone=2)], plain))


if __name__ == '__main__':
    unittest.main()
