"""Where the worn items sit on an added fighter (convert/places.py): made-up bodies of boxes."""
import types
import unittest
from unittest import mock

import numpy as np

from test_itemdb import SHARED, el, find, group, instance
from ttt2char.convert import headwear, itemdb, places
from ttt2char.ttt2 import bxml

# the joints of the made-up bodies: name, parent, where (mm: x to its left, y up, z forward)
JOINTS = (('KOSHI_jnt', -1, (0, 1000, 0)), ('MUNE2_jnt', 0, (0, 1300, 0)), ('KUBI_jnt', 1, (0, 1500, 0)),
          ('ATAMA_jnt', 2, (0, 1600, 0)), ('L_Eye_Joint', 3, (30, 1650, 80)), ('R_Eye_Joint', 3, (-30, 1650, 80)),
          ('MOMO_L_jnt', 0, (90, 950, 0)), ('KATA_L_jnt', 1, (180, 1450, 0)), ('TE_L_jnt', 7, (700, 1450, 0)),
          ('NAKA3_L', 8, (850, 1450, 0)))
NAMES = [name for name, _, _ in JOINTS]
FACES = np.array([(0, 1, 3), (0, 3, 2), (4, 6, 7), (4, 7, 5), (0, 4, 5), (0, 5, 1), (2, 3, 7), (2, 7, 6), (0, 2, 6),
                  (0, 6, 4), (1, 5, 7), (1, 7, 3)])


def skeleton(**moved):
    """The joints in world axes; moved: {name: where} other places."""
    where = [np.array(moved.get(name, at), float) for name, _, at in JOINTS]
    parents = [p for _, p, _ in JOINTS]
    return dict(names=NAMES, parent=parents, t=np.array([w - (where[p] if p >= 0 else 0)
                                                        for w, p in zip(where, parents)]),
                r=np.zeros((len(NAMES), 3)), s=np.ones((len(NAMES), 3)))


def box(name, low, high, joint=None):
    """A box as a mesh; joint: the bone it hangs from (None: an item's model, bound to nothing)."""
    corners = np.array([(x, y, z) for x in (low[0], high[0]) for y in (low[1], high[1]) for z in (low[2], high[2])])
    kind = [('pos', 'f4', 3)] + ([('bones', 'u1', 4), ('w', 'f4', 4)] if joint else [])
    verts = np.zeros(8, kind)
    verts['pos'] = corners
    if joint:
        verts['bones'], verts['w'] = NAMES.index(joint), (1, 0, 0, 0)
    strip = [i for f in FACES for i in (*f, 0xFFFF)]
    return dict(name=name, polys=[dict(verts=verts, indices=np.array(strip))])


def head(half=70.0, nose=100.0, up=0.0):
    return box('abc_fac', (-half, 1560 + up, -90), (half, 1760 + up, nose), 'ATAMA_jnt')


def body(back=-120.0, coat=None, bon=None, more=(), face=None, eyes=None, head_back=0.0):
    """A body whose back lies at z = back, in an upper and a lower piece; coat: the back of its upper piece."""
    coat = back if coat is None else coat
    upper = dict(meshes=[box('abc_bdu_o', (-200, 1050, coat), (200, 1480, 120), 'MUNE2_jnt')])
    lower = dict(meshes=[box('abc_bdl_o', (-180, 500, back), (180, 1050, 120), 'KOSHI_jnt')])
    base = dict(meshes=[face or head()] + list(more))
    return places.Body(bon or skeleton(), base, {'upper': [upper], 'lower': [lower]}, eyes, head_back)


PACK = dict(meshes=[box('pack', (-60, -80, -30), (60, 80, 30))])                    # a thing worn on the back
LENSES = dict(meshes=[box('front', (-65, -20, -3), (65, 20, 0)), box('left', (72, 10, -130), (74, 14, 0)),
                      box('right', (-74, 10, -130), (-72, 14, 0))])                 # glasses: a front, two temples
MODELS = {1: PACK, 2: LENSES}
BACK, HEAD, HAND = ('back', 'upper/back'), ('eyes', 'head/glasses'), ('grip', 'upper/hand')


def offset(key, joint, t, scale=1.0):
    names = ('tx', 'ty', 'tz', 'rx', 'ry', 'rz', 'rw', 'sx', 'sy', 'sz')
    values = [('Joint', joint)] + [(n, '%g' % v) for n, v in zip(names, (*t, 0, 0, 0, 1, scale, scale, scale))]
    return el('Offset', [('Name', key[0]), ('Path', key[1])], [el('OffsetA', values), el('OffsetB', values)])


def database(extra=()):
    return bxml.write([
        el('InstanceInfo', [], [
            instance('abc_upb_1p', 1, itemdb.DEFAULT_COSTUME, place='upper'),
            instance('cmn_pack', 200, SHARED, [group([('mci', '1')], BACK)]),
            instance('cmn_glasses', 201, SHARED, [group([('mci', '2')], HEAD)], place=itemdb.GLASSES),
            instance('cmn_sword', 202, SHARED, [group([('mci', '1')], HAND)])] + list(extra)),
        el('OffsetInfo', [], [offset(BACK, 'MUNE2', (0, 0, -160)), offset(HEAD, 'ATAMA_jnt', (0, 50, 106)),
                              offset(HAND, 'TE_L', (90, -10, 0))])])


def fitting(donor=None):
    return places.Fitting(donor or body(), lambda name, number: MODELS[number])


def place_of(db, key, part=0):
    """(translation, scale) of an Offset."""
    o = next(o for o in bxml.parse(db)[1]['children'] if places._key(o) == key)
    p = places.Part(o['children'][part])
    return p.t, p.s


def named(db, label, section):
    """The Offsets an Instance's Model section names."""
    return [places._key(o) for c in find(db, label)['children'] if c['tag'] == 'Model'
            and dict(c['attrs'])['section'] == section for g in c['children'] for o in g['children']]


class Clothes(unittest.TestCase):
    OWN = ('back／200', 'upper/back')

    def test_the_gap_over_the_own_outfit_is_the_donors(self):
        """The donor's back is at -120, the pack's inner side at -130; a coat 60 mm further out moves it 60 mm."""
        db = places.fitted(database(), body(coat=-180), fitting(), {'upper': 'abc_upb_1p', 'lower': 'abc_lob_1p'})
        t, s = place_of(db, self.OWN)
        np.testing.assert_allclose(t, (0, 0, -220), atol=1)
        np.testing.assert_allclose(s, 1)

    def test_the_same_body_changes_nothing(self):
        db = places.fitted(database(), body(), fitting(), {'upper': 'abc_upb_1p'})
        np.testing.assert_allclose(place_of(db, self.OWN)[0], (0, 0, -160), atol=0.1)
        for key, t in ((BACK, (0, 0, -160)), (HEAD, (0, 50, 106)), (HAND, (90, -10, 0))):
            np.testing.assert_allclose(place_of(db, key)[0], t, atol=0.1)

    def test_over_a_garment_the_donors_place_stays(self):
        """Section A, taken over the wardrobe's garments, names the donor's Offset; section B, under the condition of
        the own piece the item lies on, the measured one."""
        db = places.fitted(database(), body(coat=-180), fitting(), {'upper': 'abc_upb_1p', 'lower': 'abc_lob_1p'})
        self.assertEqual(named(db, 'cmn_pack', 'A'), [BACK])
        self.assertEqual(named(db, 'cmn_pack', 'B'), [self.OWN])
        np.testing.assert_allclose(place_of(db, BACK)[0], (0, 0, -160))
        conditions = next(c for c in find(db, 'cmn_pack')['children'] if c['tag'] == 'ModelBConditions')
        self.assertEqual([dict(c['attrs'])['Name'] for c in conditions['children']], ['abc_upb_1p'])

    def test_a_body_in_one_piece_has_the_measured_place_always(self):
        own = places.Body(skeleton(), dict(meshes=[
            head(), box('abc_bdf_o', (-200, 500, -180), (200, 1480, 120), 'MUNE2_jnt')]))
        db = places.fitted(database(), own, fitting(), {})
        self.assertEqual(named(db, 'cmn_pack', 'A'), [self.OWN])
        self.assertFalse([c for c in find(db, 'cmn_pack')['children'] if c['tag'] == 'ModelBConditions'])
        np.testing.assert_allclose(place_of(db, self.OWN)[0], (0, 0, -220), atol=1)
        self.assertNotIn(BACK, [places._key(o) for o in bxml.parse(db)[1]['children']])       # (named no more)

    def test_two_models_on_one_offset_move_once(self):
        """A sword and its scabbard."""
        two = instance('cmn_two', 203, SHARED, [group([('mci', '1')], BACK), group([('mci', '1')], BACK)])
        db = places.fitted(database([two]), body(coat=-180), fitting(), {'upper': 'abc_upb_1p'})
        np.testing.assert_allclose(place_of(db, ('back／203', 'upper/back'))[0], (0, 0, -220), atol=1)

    def test_a_things_side_is_where_it_lies_against_the_donor(self):
        placed = fitting().points('mci', 1) + (0, 1300, -160)
        direction, gap = places.Fitting.lying(body(), places.BACK, placed)
        np.testing.assert_allclose(direction, (0, 0, -1))
        self.assertAlmostEqual(gap, 10, delta=0.1)
        direction, _ = places.Fitting.lying(body(), places.BACK, placed + (240, 0, 160))       # (at its left side)
        np.testing.assert_allclose(direction, (1, 0, 0))

    def test_what_is_hidden_stays_hidden(self):
        hidden = instance('cmn_hidden', 204, SHARED, [group([('mci', '1')], ('no', 'upper/back'))])
        d = bxml.parse(database([hidden]))
        d[1]['children'].append(offset(('no', 'upper/back'), 'MUNE2', (0, 0, 0), 0))
        db = places.fitted(bxml.write(d), body(coat=-180), fitting(), {'upper': 'abc_upb_1p'})
        self.assertFalse(place_of(db, ('no', 'upper/back'))[1].any())
        self.assertEqual(named(db, 'cmn_hidden', 'A'), [('no', 'upper/back')])

    def test_a_thing_with_a_hidden_twin_is_measured(self):
        """A staff has a second model that is out only in the move, hidden at the hips till then: by a scale of a
        thousandth, as in the title. It is the staff on the back that counts."""
        staff = instance('cmn_staff', 207, SHARED, [group([('mci', '1')], BACK), group([('mci', '1')], ('no', 'hips'))])
        d = bxml.parse(database([staff]))
        d[1]['children'].append(offset(('no', 'hips'), 'KOSHI_jnt', (0, 0, 0), 0.001))
        db = places.fitted(bxml.write(d), body(coat=-180), fitting(), {'upper': 'abc_upb_1p'})
        np.testing.assert_allclose(place_of(db, ('back／207', 'upper/back'))[0], (0, 0, -220), atol=1)
        self.assertEqual(named(db, 'cmn_staff', 'B'), [('back／207', 'upper/back'), ('no', 'hips')])
        np.testing.assert_allclose(place_of(db, ('no', 'hips'))[1], 0.001)

    def test_garments_are_no_things(self):
        coat = instance('abc_coat', 205, 'garment', [group([('mi', '7')])])
        self.assertFalse(places.placed(coat))
        umbrella = instance('abc_umbrella', 206, 'garment', [group([('mi', '1')], BACK)])
        self.assertTrue(places.placed(umbrella))
        db = places.fitted(database([coat, umbrella]), body(coat=-180), fitting(), {'upper': 'abc_upb_1p'})
        self.assertEqual(find(db, 'abc_coat'), coat | dict(children=find(db, 'abc_coat')['children']))
        np.testing.assert_allclose(place_of(db, ('back／206', 'upper/back'))[0], (0, 0, -220), atol=1)

    def test_what_is_on_the_hair_has_its_place_already(self):
        """Hats, ears and sirens come with an Offset made for this fighter's hair (headwear.py)."""
        ears = instance('abc_ears', 208, SHARED, [group([('mci', '1')], BACK)], place=headwear.HEAD_PLACE)
        self.assertTrue(places.placed(ears))
        db = places.fitted(database([ears]), body(coat=-180), fitting(), {'upper': 'abc_upb_1p'})
        self.assertEqual(named(db, 'abc_ears', 'A'), [BACK])
        np.testing.assert_allclose(place_of(db, BACK)[0], (0, 0, -160))
        self.assertFalse(named(db, 'abc_ears', 'B'))


class Heads(unittest.TestCase):
    def fit(self, own):
        db = places.fitted(database(), own, fitting(), {'upper': 'abc_upb_1p'})
        return db, *place_of(db, HEAD)

    def test_glasses_stay_at_the_height_of_the_eyes_and_before_the_nose(self):
        bon = skeleton(L_Eye_Joint=(30, 1675, 80), R_Eye_Joint=(-30, 1675, 80))
        _, t, s = self.fit(body(bon=bon, face=head(nose=112.0, up=25)))
        np.testing.assert_allclose(t, (0, 75, 118), atol=0.6)
        np.testing.assert_allclose(s, 1, atol=0.02)

    def test_a_wider_head_has_wider_glasses(self):
        _, _, s = self.fit(body(face=head(half=77.0)))
        np.testing.assert_allclose(s, 80 / 73, atol=0.02)          # (3 mm beside the head, as on the donor)
        _, _, s = self.fit(body(face=head(half=140.0)))            # (horns are not a head's width)
        np.testing.assert_allclose(s, places.FACE_SPAN, atol=1e-3)

    def test_the_own_glasses_give_way(self):
        own = box('abc_item0', (-60, 1635, 90), (60, 1665, 105), 'ATAMA_jnt')
        db, t, _ = self.fit(body(more=[own]))
        hides = [dict(h['attrs'])['ObjectName'] for c in find(db, 'cmn_glasses')['children'] if c['tag'] == 'Hides'
                 for h in c['children']]
        self.assertEqual(hides, ['abc_item0'])
        np.testing.assert_allclose(t, (0, 50, 106), atol=0.6)      # (on the face, not on them)

    def test_nothing_else_is_taken_for_glasses(self):
        for name, joint, up in (('abc_item1', 'ATAMA_jnt', 60), ('abc_har_o', 'ATAMA_jnt', 0),
                                ('abc_all', 'MUNE2_jnt', 0)):
            own = box(name, (-60, 1635 + up, 90), (60, 1665 + up, 105), joint)
            self.assertEqual(body(more=[own]).eyewear, [], name)

    def test_a_head_that_hangs_from_another_bone(self):
        """Glasses name the head's assist joint. A face whose joints hang on the head's own bone does not turn with
        that one: its glasses name the bone it does turn with."""
        def with_assist(face_on):
            bon = skeleton()
            n = len(NAMES)
            return dict(names=NAMES + ['ATAMA_jnt_assist', 'ATAMA_Joint'], parent=bon['parent'] + [3, face_on(n)],
                        t=np.concatenate([bon['t'], [(0, 10, 0), (0, 0, 0)]]), r=np.zeros((n + 2, 3)),
                        s=np.ones((n + 2, 3)))
        d = bxml.parse(database())
        for o in d[1]['children']:
            if places._key(o) == HEAD:
                for c in o['children']:
                    c['attrs'] = [(k, 'ATAMA_jnt_assist' if k == 'Joint' else v) for k, v in c['attrs']]
        donor = fitting(body(bon=with_assist(lambda assist: assist)))
        for face_on, joint in ((lambda assist: assist, 'ATAMA_jnt_assist'), (lambda assist: 3, 'ATAMA_jnt')):
            own = body(bon=with_assist(face_on))
            db = places.fitted(bxml.write(d), own, donor, {'upper': 'abc_upb_1p'})
            o = next(o for o in bxml.parse(db)[1]['children'] if places._key(o) == HEAD)
            self.assertEqual({places.Part(c).joint for c in o['children']}, {joint})
            m = own.world[places._joint(own.names, joint)]
            np.testing.assert_allclose(m[:3, :3] @ place_of(db, HEAD)[0] + m[:3, 3], (0, 1660, 106), atol=0.6)

    def test_eyes_drawn_elsewhere(self):
        """A definition's EYES: where the glasses go when the eye joints are not at the eyes."""
        _, t, _ = self.fit(body(face=head(up=40), eyes=(30, 1690, 80)))
        np.testing.assert_allclose(t, (0, 90, 106), atol=0.6)


class HeadBack(unittest.TestCase):
    """A fighter that stands with its chest leant forward has its head over its back: Gon."""
    POLE = dict(meshes=[box('pole', (-10, -200, -10), (10, 500, 10))])

    def pole(self, head_back, **own):
        """The lowest and the highest point of a pole on the back, and the head as it stands."""
        fit = places.Fitting(body(), lambda name, number: self.POLE)
        own = body(head_back=head_back, **own)
        db = bxml.parse(places.fitted(database(), own, fit, {'upper': 'abc_upb_1p'}))
        o = next(o for o in db[1]['children'] if places._key(o) == ('back／200', 'upper/back'))
        part = places.Part(o['children'][0])
        m = own.place(NAMES.index('MUNE2_jnt'), part.t, part.q, part.s)
        placed = fit.points('mci', 1) @ m[:3, :3].T + m[:3, 3]
        return (m @ (0, -200, 0, 1))[:3], (m @ (0, 500, 0, 1))[:3], own, placed

    def test_a_pole_leans_back_with_the_chest(self):
        low, high, own, placed = self.pole(30.0)
        angle = np.degrees(np.arctan2(low[2] - high[2], high[1] - low[1]))
        self.assertTrue(any(abs(angle - 30 * times) < 0.1 for times in places.LEANS), angle)
        self.assertFalse(places.Fitting.in_head(own, placed))
        gap = own.relief('trunk', (0, 0, -1)).gap(placed)
        self.assertGreater(np.percentile(gap, places.TOUCH), 0)        # (and out of the back)

    def test_it_stands_as_the_donors_with_an_upright_chest(self):
        for degrees in (0.0, 16.0):
            low, high, _, _ = self.pole(degrees)
            self.assertAlmostEqual(high[2], low[2], delta=0.1)

    def test_a_things_rotation_turns_about_the_bodys_axis(self):
        """Whatever axes the joint has: as a matrix, the lean before the joint's and the item's own rotation."""
        world = np.eye(4)
        world[:3, :3] = places.quaternion((0.5, 0.5, -0.5, 0.5))
        q = np.array([0.1, -0.3, 0.2, 0.9]) / np.linalg.norm([0.1, -0.3, 0.2, 0.9])
        np.testing.assert_allclose(world[:3, :3] @ places.quaternion(places.leant(world, q, 25.0)),
                                   places._tilt(25.0) @ world[:3, :3] @ places.quaternion(q), atol=1e-12)
        np.testing.assert_allclose(places._tilt(90.0) @ (0, 1, 0), (0, 0, -1), atol=1e-12)          # (up goes back)

    def test_how_far_the_head_is_turned_back(self):
        """From the first frame of the standing move; the chest's own lean is not in it."""
        turn = np.radians(-25.0) / 2
        up = places.quaternion((np.sin(turn), 0, 0, np.cos(turn)))
        moves = types.SimpleNamespace(aliases={places.STANDING: 3}, tables=dict(moves={3: dict(anim=places.PACKED)}))
        with mock.patch.multiple(places.motion, pack_items=lambda pack: [(0, 0)],
                                 mota_offsets=lambda pack, start: ('<', [64])), \
                mock.patch.multiple(places.animation, decode_frame=lambda *a: np.zeros((23, 3)),
                                    header=lambda *a: dict(type=0),
                                    local_rotation=lambda values, kind: np.stack([np.eye(3), up])), \
                mock.patch.object(places.motbin, 'read', lambda data: moves):
            pack = {'.moveset': b'', '.motion': b''}
            self.assertAlmostEqual(places.head_back(pack, skeleton()), 25.0)
        self.assertEqual(places.head_back({}, skeleton()), 0.0)


class Scales(unittest.TestCase):
    """The title puts an item at its Offset's translation times its scale."""

    def test_a_place_is_read_and_written_in_mm(self):
        part = places.Part(offset(BACK, 'MUNE2', (10, -20, 40), 0.5)['children'][0])
        np.testing.assert_allclose(part.t, (5, -10, 20))
        part.write((30, 0, -60), (1.5, 1.5, 1.5))
        self.assertEqual([v for _, v in part.element['attrs']],
                         ['MUNE2', '20', '0', '-40', '0', '0', '0', '1', '1.5', '1.5', '1.5'])

    def test_a_thing_that_vanishes_stays_gone(self):
        part = places.Part(offset(BACK, 'MUNE2', (0, 0, 0), 0)['children'][0])
        part.write(part.t, part.s)
        self.assertEqual([v for _, v in part.element['attrs']][1:4] + [v for _, v in part.element['attrs']][8:],
                         ['0'] * 6)

    def test_a_scaled_things_gap_is_kept(self):
        """The pack at half its size: its inner side 15 mm from its middle, 5 mm from the donor's back."""
        d = bxml.parse(database())
        d[1]['children'][0] = offset(BACK, 'MUNE2', (0, 0, -280), 0.5)
        db = places.fitted(bxml.write(d), body(coat=-180), fitting(), {'upper': 'abc_upb_1p'})
        o = next(o for o in bxml.parse(db)[1]['children'] if places._key(o) == ('back／200', 'upper/back'))
        self.assertEqual([dict(c['attrs'])[n] for c in o['children'] for n in ('tz', 'sz')], ['-400', '0.5'] * 2)


class Hands(unittest.TestCase):
    def test_a_longer_hand_holds_a_thing_further_out(self):
        db = places.fitted(database(), body(bon=skeleton(NAKA3_L=(916, 1450, 0))), fitting(),
                           {'upper': 'abc_upb_1p'})
        t, s = place_of(db, HAND)
        np.testing.assert_allclose(t, np.array((90, -10, 0)) * (216 / 150) ** 0.5, atol=0.05)
        np.testing.assert_allclose(s, 1)

    def test_a_giant_has_a_giants_auras(self):
        """Those of the title's fighter with the nearest trunk: the donor's are 560 mm here, the big ones' made up."""
        def given(trunk):
            own = body(bon=skeleton(MOMO_L_jnt=(0, 1500 - trunk, 0)))
            with mock.patch.object(itemdb, 'with_auras') as gives:
                places._auras('the items', own, places.Fitting(body(), None, [(800.0, 'large'), (1000.0, 'huge')]))
            return [call.args for call in gives.call_args_list]
        for trunk, files in ((450, None), (640, None), (700, 'large'), (850, 'large'), (1300, 'huge')):
            self.assertEqual(given(trunk), [('the items', files)] if files else [], trunk)

    def test_a_giants_things_are_larger(self):
        giant = skeleton(MOMO_L_jnt=(90, 400, 0))                  # (its trunk twice as tall)
        size = places.size_of(body(bon=giant), body())
        self.assertAlmostEqual(size, (places.Body.length(body(bon=giant), 'KUBI_jnt', 'MOMO_L_jnt')
                                      / places.Body.length(body(), 'KUBI_jnt', 'MOMO_L_jnt')) ** (1 / 3))
        self.assertGreater(size, 1.2)
        self.assertEqual(places.size_of(body(bon=skeleton(MOMO_L_jnt=(90, 910, 0))), body()), 1)     # (a tall man's)


if __name__ == '__main__':
    unittest.main()
