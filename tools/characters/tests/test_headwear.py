"""The game's hats and hairstyles on an added fighter's head (convert/headwear.py): made-up heads, hair and pictures."""
import ast
import inspect
import unittest
from unittest import mock

import numpy as np

from ttt2char.convert import headwear as H, itemdb
from ttt2char.ttt2 import bxml, nud as nudfile, nut as nutfile

from test_wardrobe import el, mesh, skeleton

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


def area(t):
    return float(np.linalg.norm(np.cross(t[:, 1] - t[:, 0], t[:, 2] - t[:, 0]), axis=1).sum() / 2)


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


def hat_over(radius, low):
    """A bowl over the head down to the height low * radius."""
    points, tris = ball(radius, rings=30, around=48, low=low)
    return points[np.array(tris)]


class Hair_under_a_hat(unittest.TestCase):
    head = A_head(80)

    def test_nothing_comes_through_and_what_hangs_below_stays(self):
        hat = H.Hat(hat_over(100, 0.2), self.head)
        points = np.array([(0.0, 130, 0), (0, 90, 90), (0, -300, -60), (0, -80, 300)])
        to, far = H.under(points, hat, self.head)
        self.assertLess(np.linalg.norm(to[0]), 100)                     # over the crown: inside the hat
        self.assertTrue(np.allclose(to[2], points[2]))                  # hangs down the back: as it was
        self.assertLessEqual(far[3], H.PULL)                            # beside the rim, far out: never flattened to it

    def test_a_tail_tied_high_goes_below_the_rim_whole(self):
        joints = [('HARA', -1, (0, -100, 0)), (H.HEAD_BONES[0], 0, (0, 0, 0)), (H.HEAD_BONES[1], 1, (0, 0, 0)),
                  ('OPT100', 2, (85, 40, 0)), ('OPT101', 3, (200, 40, 0))]
        bon = skeleton(joints)
        # a tail that stands out at the side, level with the hat, thick as a wrist
        x = np.linspace(90, 500, 30)
        tail = np.concatenate([np.stack([x, np.full(30, y), np.full(30, z)], 1)
                               for y, z in ((30, 0), (50, 0), (40, 15))])
        tris = [(i, i + 1, i + 30) for i in range(29)] + [(i + 1, i + 31, i + 30) for i in range(29)]
        hair = shape('x_har', tail, tris, bone=3)
        hat = H.Hat(hat_over(100, 0.1), self.head)
        meshes, moved = H.under_hat([hair], hat, self.head, 2, bon)
        self.assertLess(moved[3](np.array([(85.0, 40, 0)]))[0, 1], 40)  # its chain goes down with it
        now = meshes[0]['polys'][0]['verts']['pos'].astype(float)
        self.assertAlmostEqual(np.ptp(now[:, 1]), 20, delta=1)          # as thick as it was, not a stick
        way, r = H.polar(now, self.head.centre)
        inner = hat.inner[H.nearest(way)]
        self.assertLessEqual((np.isfinite(inner) & (r > inner)).mean(), 0.02)

    def test_a_tail_that_finds_no_room_by_moving_down_is_turned_down(self):
        turn = H.turned_down(np.radians(90), np.array((1.0, 0, 0)))
        self.assertTrue(np.allclose(turn @ (1, 0, 0), (0, -1, 0)))
        self.assertTrue(np.allclose(turn @ (0, 0, 1), (0, 0, 1)))
        joints = [('HARA', -1, (0, -100, 0)), (H.HEAD_BONES[0], 0, (0, 0, 0)), (H.HEAD_BONES[1], 1, (0, 0, 0)),
                  ('OPT100', 2, (85, 40, 0))]
        x = np.linspace(90, 500, 30)                # level, under a brim that reaches as far as it does
        tail = np.concatenate([np.stack([x, np.full(30, y), np.full(30, z)], 1) for y, z in ((30, 0), (50, 0))])
        tris = [(i, i + 1, i + 30) for i in range(29)]
        brim = np.array([(-600.0, -60, -600), (600, -60, -600), (600, -60, 600), (-600, -60, 600)])
        hat = H.Hat(np.concatenate([hat_over(100, 0.0), brim[[[0, 1, 2], [0, 2, 3]]]]), self.head)
        hat.inner = np.where(H.SPHERE[:, 1] > -0.6, np.fmin(hat.inner, 110), np.nan)
        moved = H.tails([shape('x_har', tail, tris, bone=3)], hat, self.head, skeleton(joints))
        self.assertFalse(np.allclose(moved[3].turn, np.eye(3)))

    def test_glasses_stay_under_a_brim_and_a_horn_goes(self):
        hat = H.Hat(hat_over(100, 0.2), self.head)
        keeps = H.beside_hat(hat, self.head)
        self.assertTrue(keeps(np.array([(x, 0.0, 95.0) for x in range(-60, 61, 5)])))
        self.assertFalse(keeps(np.array([(0.0, y, 40.0) for y in range(60, 200, 5)])))


class Long_faces(unittest.TestCase):
    """The title's caps are cut from its own head: their long faces lie on that one and inside another's."""

    def test_faces_along_the_skin_are_divided_without_cracks(self):
        points, tris = ball(100, rings=8, around=10, low=0.0)
        cap = shape('cap', points, tris)
        cap['polys'][0]['verts']['uv'][:, 0, 0] = points[:, 0]
        cap['polys'][0]['verts']['bones'][:, 0] = np.where(points[:, 0] > 0, 3, 4)
        got = H.divided(cap['polys'][0], lambda p: np.ones(len(p), bool))
        v = got['verts']
        t = H.strip_triangles(got['indices'])
        pos = v['pos'].astype(float)
        edges = np.linalg.norm(pos[t] - pos[np.roll(t, -1, 1)], axis=2)
        self.assertLessEqual(edges.max(), H.EDGE + 1e-3)
        self.assertAlmostEqual(area(pos[t]), area(H.triangles(cap['polys'])), delta=1)     # nothing lost or doubled
        self.assertTrue(np.allclose(v['uv'][:, 0, 0], pos[:, 0], atol=0.1))                # its picture stays put
        self.assertTrue(np.allclose(np.linalg.norm(v['nrm'][:, :3], axis=1), 1, atol=1e-3))
        self.assertTrue(np.allclose(v['w'].sum(1), 1))
        places, at = np.unique(np.round(pos, 2), axis=0, return_inverse=True)   # (points in one place are one)
        sides = np.sort(np.stack([at[t], at[np.roll(t, -1, 1)]], 2).reshape(-1, 2), 1)
        sides, times = np.unique(sides[sides[:, 0] != sides[:, 1]], axis=0, return_counts=True)
        self.assertLess(np.abs(places[sides[times == 1]][..., 1]).max(), 0.1)   # open at its rim alone

    def test_what_stands_off_the_skin_stays(self):
        points, tris = ball(100, rings=8, around=10)
        cap = shape('cap', points, tris)
        self.assertIs(H.divided(cap['polys'][0], lambda p: np.zeros(len(p), bool)), cap['polys'][0])


class On_the_hair(unittest.TestCase):
    def test_a_band_goes_round_the_head_inside_a_tail(self):
        head = A_head(80)
        head.outer = head.skull
        points, tris = ball(95)
        way = points / np.linalg.norm(points, axis=1)[:, None]
        tail = way[:, 0] > 0.9                              # stands out at the side
        points = points * np.where(tail, 4.0, 1.0)[:, None]
        got = H.surface(head, [shape('x_har', points, tris)])
        beside = H.nearest(np.array([(1.0, 0.0, 0.0), (0.0, 1.0, 0.0)]))
        self.assertLess(got[beside[0]], 110)
        self.assertAlmostEqual(got[beside[1]], 95, delta=2)

    def test_own_ears_give_way_and_a_mask_the_hair_was_cut_for_stays(self):
        head = A_head(80)
        head.crown, head.joint = 80, np.zeros(3)
        points, tris = ball(90)
        whole = shape('x_har', points, tris)
        cut = shape('x_har', points, [t for t in tris if points[list(t), 1].mean() < 70])
        points, tris = ball(100, low=0.4)
        ears = shape('x_hed', points * (1, 1.4, 1), tris)
        glasses = np.array([(0.0, 0, 90)])
        for hair, goes in ((whole, True), (cut, False)):
            keeps = H.under_ears(head, [hair], [ears])
            self.assertEqual(keeps(points * (1, 1.4, 1)), not goes)
            self.assertTrue(keeps(glasses))

    def test_a_scaled_item_touches_the_hair_as_the_title_places_it(self):
        bones = skeleton([('HARA_ROT1', -1, (0, 0, 0)), (H.HEAD_BONES[1], 0, (0, 0, 0)), ('TE_R_jnt', 0, (90, 0, 0))])
        points, tris = ball(10, rings=6, around=8)
        item = dict(meshes=[shape('lamp', points, tris)])

        def side(joint, y, scale):
            turn = dict(rx=0, ry=0, rz=0, rw=1)
            return el('OffsetA', dict(Joint=joint, tx=0, ty=y, tz=0, **turn, sx=scale, sy=scale, sz=scale).items())
        offset = el('Offset', dict(Name='lamp', Path='head').items(), [
            side(H.HEAD_BONES[1], 210, 0.5), side('TE_R_jnt', 210, 0.5), side(H.HEAD_BONES[1], 210, 0.001)])
        small, big = A_head(100), A_head(120)
        got = H.placed_on_hair(offset, item, bones, bones, small, small.skull, big, big.skull)
        way = [float(dict(c['attrs'])['ty']) for c in got['children']]
        # 210 x 0.5 = 105: its lowest point on a head of 100; on one of 120 its middle is at 125
        self.assertAlmostEqual(way[0] * 0.5, 125, delta=0.5)
        self.assertEqual(way[1:], [210, 210])


class A_headdress(unittest.TestCase):
    def test_what_closes_the_head_but_hangs_on_the_body_gives_way(self):
        points, tris = ball(90, low=-1.0)
        scarf = shape('abc_hed', np.concatenate([points, points * (3, 1, 3) - (0, 300, 0)]),
                      tris + [tuple(i + len(points) for i in t) for t in tris], bone=0)
        coat = shape('abc_bdu', points - (0, 400, 0), tris, bone=0)
        face = shape('abc_fac', points * 0.9, tris, bone=0)
        crown = H.Hat(hat_over(100, 0.7), Hair_under_a_hat.head)
        self.assertEqual(crown.low, 0)                          # (sits on top: the scarf stays)
        self.assertGreater(H.Hat(hat_over(100, 0.0), Hair_under_a_hat.head).low, 0.9)
        got = H.headdress(dict(meshes=[scarf, coat, face]), 'abc', Hair_under_a_hat.head, {'abc_fac'})
        self.assertEqual([m['name'] for m in got], ['abc_hed'])


class A_head_without_a_skull(unittest.TestCase):
    """Azazel: what is over the brows is horn, in other meshes than his face."""
    def test_it_is_turned_down_and_the_import_goes_on(self):
        joints = {H.HEAD_JOINT: np.zeros(3), H.BROW_JOINT: np.array([0.0, 60.0, 80.0])}
        points, tris = ball(100.0)
        whole = H.Head(shape('abc_fac', points, tris), joints)
        self.assertGreater(whole.crown, 90)
        tris = np.array(tris)
        low = tris[(points[tris][:, :, 1] < 60).all(1)]
        used = np.unique(low)
        with self.assertRaises(H.NoSkull):
            H.Head(shape('abc_fac', points[used], np.searchsorted(used, low)), joints)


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
            return el('Instance', [('index', str(index))],
                      [el('Data', [('EquipPos', H.HEAD_PLACE), ('EquipType', kind)])])
        db = bxml.write([el('InstanceInfo', [], [instance(1, H.HAIR_KIND), instance(2, itemdb.DEFAULT_COSTUME)]),
                         el('OffsetInfo')])
        rows = [el('Item', [('instances', '1_1_0'), ('colorgara', '1_0_0_104_0|1_1_0_104_0|0_0_0_104_0')]),
                el('Item', [('instances', '1_1_0'), ('colorgara', '1_0_0_104_0')]),
                el('Item', [('instances', '1_1_0'), ('colorgara', '1_0_0_33_0')]),
                el('Item', [('instances', '0_2_0'), ('colorgara', '1_0_0_104_0')])]
        shop = bxml.write([el('Fighter', [], [el('Equipment', [], rows)])])
        rows = bxml.parse(H.recoloured(shop, db, 57))[0]['children'][0]['children']
        got = [dict(i['attrs'])['colorgara'] for i in rows]
        # hair rows: their hair from the donor's colour; ties, other hats' colours and rows chosen otherwise stay
        self.assertEqual(got, ['1_0_0_57_0|1_1_0_104_0|0_0_0_104_0', '1_0_0_57_0', '1_0_0_33_0', '1_0_0_104_0'])

    def test_black_hair_with_red_ribbons_is_not_red(self):
        shop = np.array([(150.0, 60, 30), (55, 52, 50), (210, 170, 90)])
        self.assertEqual(H.shop_colour(H.own_hair_colour([], {}, np.array((57.0, 53, 51))), shop), 2)
        self.assertEqual(H.shop_colour((175, 146, 107), shop), 3)


class Wigs(unittest.TestCase):
    def test_an_outfit_with_hair_of_its_own_gets_the_bare_scalp(self):
        def el(tag, attrs=(), children=()):
            return dict(tag=tag, attrs=list(attrs), children=list(children))

        def outfit(index, *texts):
            return el('Instance', [('index', index)], [
                el('Hides', [], [el('Hide', [('ObjectName', t)]) for t in texts]),
                el('Model', [('section', 'A')], [el('Group', [('mi', '117')])])])
        db = [el('Instances', [], [outfit('427', 'abc_har'), outfit('12', 'abc_bdu'), outfit('13', 'rule')]),
              el('Offsets')]
        patch = el('Group', [('mi', '2003')])
        got = bxml.parse(H._with_items(bxml.write(db), [], {}, patch, ['abc_har_1p']))[0]['children']
        groups = [[dict(g['attrs'])['mi'] for g in i['children'][1]['children']] for i in got]
        self.assertEqual(groups, [['117', '2003'], ['117'], ['117']])


class Bodies_of_one_head(unittest.TestCase):
    def test_a_skirts_bones_do_not_make_another_head(self):
        joints = [('HARA', -1, (0, 0, 0)), (H.HEAD_JOINT, 0, (0, 90, 0)), (H.HEAD_BONES[1], 1, (0, 90, 0))]
        plain = skeleton(joints)
        # the preset's skirt comes before the head's bones: every number after it is another
        skirt = skeleton([joints[0], ('OPT100_A_SKIRTS_LONG_BONE_NAME', 0, (0, -20, 0)), (H.HEAD_JOINT, 0, (0, 90, 0)),
                          (H.HEAD_BONES[1], 2, (0, 90, 0))])
        points, tris = ball(80, rings=6, around=8)
        one = H._same_head([shape('x_har', points, tris, bone=2)], plain, {5: dict(mips=[b'hair'])})
        self.assertEqual(one, H._same_head([shape('x_har', points, tris, bone=3, texture=9)], skirt,
                                           {9: dict(mips=[b'hair'])}))      # (the same picture under another number)
        self.assertNotEqual(one, H._same_head([shape('x_har', points * 1.01, tris, bone=2)], plain,
                                              {5: dict(mips=[b'hair'])}))
        self.assertNotEqual(one, H._same_head([shape('x_har', points, tris, bone=2)], plain, {5: dict(mips=[b'red'])}))

    def test_a_head_is_kept_under_the_name_it_is_looked_up_by(self):
        """(A loop in between gave the name another meaning: every outfit's hats were fitted anew, 18 s each.)"""
        build = ast.parse(inspect.getsource(H.build)).body[0]
        names = {n.slice.id for n in ast.walk(build) if isinstance(n, ast.Subscript) and isinstance(n.value, ast.Name)
                 and n.value.id == 'earlier' and isinstance(n.slice, ast.Name)}
        self.assertEqual(len(names), 1)
        given = [n for n in ast.walk(build) if isinstance(n, ast.Name) and n.id in names and isinstance(n.ctx, ast.Store)]
        self.assertEqual(len(given), 1)

    def test_another_hair_does_not_overwrite_the_first_bodys_parts(self):
        taken = {}
        first = H._Parts(2000, taken)
        self.assertEqual(first.add('mi', b'ears on this hair', 8), ('mi', '8'))
        self.assertEqual(first.add('ti', b'ears', 8), ('ti', '8'))
        second = H._Parts(2060, taken)
        self.assertEqual(second.add('ti', b'ears', 8), ('ti', '8'))              # the same file: made once
        self.assertEqual(second.add('mi', b'ears on that hair', 8), ('mi', '2060'))
        self.assertEqual(taken['parts/model/8.nud'], b'ears on this hair')
        self.assertEqual(list(second.files), ['parts/model/2060.nud'])
        third = H._Parts(2060, taken)                       # (its numbers start where the second's already are)
        self.assertEqual(third.add('mi', b'other ears'), ('mi', '2061'))
        self.assertEqual(taken['parts/model/2060.nud'], b'ears on that hair')


if __name__ == '__main__':
    unittest.main()
