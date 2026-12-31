"""Unit tests of the pieces that hang on a Tekken 7 costume by bones of their own (pendants.py, tekken7/physics.py) on
made-up data (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import os
import sys
import types
import unittest
from unittest import mock

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import pendants, wardrobe      # noqa: E402
from ttt2char.tekken7 import physics                 # noqa: E402
from ttt2char.ttt2 import bone                       # noqa: E402

CHEST_AT = 100.0                    # mm the made-up chest is in front of the spine
SPINE, CORD, MEDAL = 1, 2, 3        # its merged bones


def grid(w, h, at, across, up):
    """(points, triangles, normal) of a sheet of w x h quads of 10 mm from corner `at`."""
    across, up = np.array(across, float), np.array(up, float)
    pos = np.array([np.array(at, float) + 10 * (i * across + j * up) for j in range(h + 1) for i in range(w + 1)])
    tris = []
    for j in range(h):
        for i in range(w):
            a = j * (w + 1) + i
            tris += [(a, a + 1, a + w + 1), (a + 1, a + w + 2, a + w + 1)]
    return pos, np.array(tris), np.cross(across, up)


def necklace(shared=0.0):
    """A loaded model (as load_tekken7_model gives it): a flat chest, skinned to the spine, and a necklace's front with
    a medallion modelled straight out of it (+z) at y 1400, on two bones of its own; shared: the weight the spine has
    of them. -> (model, the medallion's vertices, the joints as pendants.joints has them)."""
    chest = grid(40, 60, (-200, 1000, CHEST_AT), (1, 0, 0), (0, 1, 0))
    cord = grid(2, 5, (-10, 1400, CHEST_AT + 5), (1, 0, 0), (0, 0, 1))
    medal = grid(4, 5, (-20, 1400, CHEST_AT + 55), (1, 0, 0), (0, 0, 1))
    pos, nrm, tris, joints, weights, first = [], [], [], [], [], 0
    for (p, t, n), b in zip((chest, cord, medal), (SPINE, CORD, MEDAL)):
        pos.append(p), nrm.append(np.tile(n, (len(p), 1))), tris.append(t + first)
        j, w = np.zeros((len(p), 8), np.int64), np.zeros((len(p), 8))
        j[:, 0], j[:, 1], w[:, 0], w[:, 1] = b, SPINE, 1.0 if b == SPINE else 1 - shared, 0 if b == SPINE else shared
        joints.append(j), weights.append(w)
        first += len(p)
    world = np.tile(np.eye(4), (4, 1, 1))
    world[SPINE, :3, 3] = (0, 1250, 0)
    out = np.array([[0.0, 0, -1], [0, 1, 0], [1, 0, 0]])         # (x forward, y up)
    world[CORD, :3, :3] = world[MEDAL, :3, :3] = out
    world[CORD, :3, 3], world[MEDAL, :3, 3] = (0, 1400, CHEST_AT + 5), (0, 1400, CHEST_AT + 55)
    n = sum(map(len, pos))
    prim = dict(part='bdu', pos=np.concatenate(pos), nrm=np.concatenate(nrm), tan=np.zeros((n, 4)),
                joints=np.concatenate(joints), weights=np.concatenate(weights), tris=np.concatenate(tris))
    k = {'bones': dict(names=['BASE', 'Spine2', 'x_OPT001@1', 'x_OPT002@2'], parents=[-1, 0, 1, 2], world=world),
         'prims': [prim], 'parts': {}}
    joint = dict(child=np.eye(3), swing=(np.radians(20), np.radians(20)), part='bdu')
    return k, np.arange(n - len(medal[0]), n), {CORD: dict(joint, parent=SPINE, frame=out),
                                                MEDAL: dict(joint, parent=CORD, frame=np.eye(3))}


def skeleton():
    """A TTT2 skeleton of a root and the chest's bone."""
    return dict(names=['cha:BASE', 'cha:MUNE2_jnt'], names_raw=None, parent=[-1, 0], opt=[0, 0],
                t=np.array([(0, 0, 0), (0, 1250, 0)], np.float32), r=np.zeros((2, 3), np.float32),
                s=np.ones((2, 3), np.float32))


def hang(k, falling, chains, maps, first, turns=None):
    """The chains made extra bones as model.convert does it, without a cloth: (skeleton, springs, turns)."""
    entries, turns, body = pendants.pose(k, skeleton(), falling, chains, maps, turns)
    skel, _, made = pendants.append(k, skeleton(), falling, chains, maps, [], [], range(len(chains)), first)
    return skel, pendants.springs(skel, made, entries, body), turns


class Hanging(unittest.TestCase):
    def test_a_piece_of_its_own_hangs(self):
        k, _, falling = necklace()
        self.assertEqual(pendants.find(k, falling), [[CORD, MEDAL]])
        self.assertEqual(pendants.find(k, falling, taken=[CORD, MEDAL]), [])

    def test_what_only_leans_on_such_a_bone_does_not(self):
        k, _, falling = necklace(shared=0.7)
        self.assertEqual(pendants.find(k, falling), [])

    def test_a_sheet_of_several_chains_does_not_open(self):
        k, _, falling = necklace()
        falling[MEDAL] = dict(falling[MEDAL], parent=SPINE)       # two chains side by side ..
        k['bones']['parents'][MEDAL] = SPINE
        s = k['prims'][0]
        on = np.isin(s['joints'][:, 0], (CORD, MEDAL))
        s['joints'][on, 0], s['joints'][on, 1], s['weights'][on, :2] = CORD, MEDAL, 0.5       # .. holding one cloth
        self.assertEqual(pendants.find(k, falling), [])

    def test_a_necklace_is_laid_on_the_chest(self):
        k, medal, falling = necklace()
        self.assertGreater(k['prims'][0]['pos'][medal, 2].max(), CHEST_AT + 100)
        maps = {'bdu': np.array([0, 1, 1, 1])}
        skel, springs, turns = hang(k, falling, [[CORD, MEDAL]], maps, 440)
        z = k['prims'][0]['pos'][medal, 2]
        self.assertGreater(z.min(), CHEST_AT)                     # before the chest, and close to it
        self.assertLess(z.max(), CHEST_AT + 20)
        self.assertLess(k['prims'][0]['pos'][medal, 1].max(), 1360)
        self.assertEqual({i for _, i, _ in turns}, {0, 1})
        # the medallion hangs on the necklace, the necklace on the chest, and both hold their vertices
        self.assertEqual([n[:10] for n in skel['names'][2:]], ['cha:OPT440', 'cha:OPT441'])
        self.assertEqual(skel['parent'][2:], [1, 2])
        self.assertEqual(maps['bdu'].tolist(), [0, 1, 2, 3])
        np.testing.assert_allclose(bone.world_matrices(skel)[3][:3, 3], k['bones']['world'][MEDAL][:3, 3], atol=0.01)
        for number, _, length, spring in springs['entries']:
            other, side, out, inward = spring['limits']
            self.assertIn(number, (440, 441))
            self.assertGreater(length, 30)
            self.assertEqual((out, abs(inward)), (pendants.LYING_OUT, 0.0))
            self.assertEqual((other, side), (pendants.LYING_SIDE, -pendants.LYING_SIDE))

    def test_the_improved_model_hangs_the_same(self):
        maps = {'bdu': np.array([0, 1, 1, 1])}
        k, medal, falling = necklace()
        turns = hang(k, falling, [[CORD, MEDAL]], maps, 440)[2]
        again, _, falling = necklace()
        hang(again, falling, [[CORD, MEDAL]], {'bdu': np.array([0, 1, 1, 1])}, 440, turns)
        np.testing.assert_allclose(again['prims'][0]['pos'][medal], k['prims'][0]['pos'][medal], atol=1e-6)

    def test_what_is_modelled_as_it_hangs_stays(self):
        k, medal, falling = necklace()
        falling[CORD]['swing'] = falling[MEDAL]['swing'] = (np.radians(5), np.radians(5))
        before = k['prims'][0]['pos'].copy()
        self.assertEqual(pendants.lay(k, [[CORD, MEDAL]], falling), [])
        np.testing.assert_array_equal(k['prims'][0]['pos'], before)

    def test_springs_joined_keep_their_capsules(self):
        a = dict(entries=[(402, 'a')], capsules=['a', 'b'], pairs=[(402, 1)], links=[(402, 403)])
        b = dict(entries=[(440, 'b')], capsules=['c'], pairs=[(440, 0)], links=[])
        self.assertEqual(pendants.joined(a, b), dict(entries=[(402, 'a'), (440, 'b')], capsules=['a', 'b', 'c'],
                                                     pairs=[(402, 1), (440, 2)], links=[(402, 403)]))
        self.assertEqual(pendants.joined(None, b), b)
        b = dict(entries=[(400, 'b')], capsules=['c'], pairs=[(400, 0)], links=[])        # (numbered before the cloth)
        self.assertEqual(pendants.joined(a, b), dict(entries=[(400, 'b'), (402, 'a')], capsules=['a', 'b', 'c'],
                                                     pairs=[(400, 2), (402, 1)], links=[(402, 403)]))


class Room(unittest.TestCase):
    """What the pieces may cost: bones, and what a fight loads with the garments worn (wardrobe.piece_skeleton)."""

    def two(self):
        """A necklace in the upper garment and a lower one with a cloth's chain. -> (model, joints, cloth chains)"""
        k, _, falling = necklace()
        s = k['prims'][0]
        legs = grid(4, 40, (-20, 300, 0), (1, 0, 0), (0, 1, 0))
        n = len(s['pos'])
        more = np.zeros((len(legs[0]), 8), np.int64)
        more[:, 0] = 4 + np.arange(len(legs[0])) * 3 // len(legs[0])
        weights = np.zeros((len(legs[0]), 8))
        weights[:, 0] = 1.0
        for key, x in dict(pos=legs[0], nrm=np.tile(legs[2], (len(legs[0]), 1)), tan=np.zeros((len(legs[0]), 4)),
                           joints=more, weights=weights).items():
            s[key] = np.concatenate([s[key], x])
        k['prims'].append(dict(s, part='bdl', tris=legs[1] + n))
        world = np.concatenate([k['bones']['world']] + [np.eye(4)[None]] * 3)
        k['bones'] = dict(names=k['bones']['names'] + ['cloth0_0_%d' % i for i in range(3)],
                          parents=k['bones']['parents'] + [0, 4, 5], world=world)
        return k, falling, [dict(part='bdl', bones=[4, 5, 6], parent=0)]

    def test_the_garment_that_holds_less_comes_first(self):
        cloth, pendant = ({'bdl'}, 86), ({'bdu'}, 2)
        order, listed = wardrobe.chain_order([cloth, pendant], 0, 0, 'lar', {'bdu', 'bdl', 'fac'})
        self.assertEqual(order, [1, 0])                           # (after the cloth: 88 + 88 + 86 = 262)
        self.assertEqual(listed, (88 + 2 + 88, 88 + 14 + 88, 88 + 2 + 13))
        # as they come where that costs nothing, and for a body that is not parted
        self.assertEqual(wardrobe.chain_order([({'bdu'}, 50), pendant], 0, 45, 'lar', {'bdu', 'bdl'}),
                         ([0, 1], (149, 111, 162)))
        self.assertEqual(wardrobe.chain_order([cloth, pendant], 0, 0, 'lar', {'bdf'}), ([0, 1], ()))
        self.assertEqual(wardrobe.chain_order([cloth, pendant], 0, 0, None, {'bdu', 'bdl'}), ([0, 1], ()))

    def test_a_pendant_is_numbered_before_the_other_garments_cloth(self):
        k, falling, cloths = self.two()
        chains, order, left = pendants.placed(k, falling, [[CORD, MEDAL]], cloths, 0, 0, 100, 'lar')
        self.assertEqual((chains, order, left), ([[CORD, MEDAL]], [1, 0], []))
        maps = {part: np.array([0, 1, 1, 1, 0, 0, 0]) for part in ('bdu', 'bdl')}
        pendants.pose(k, skeleton(), falling, chains, maps)
        skel, cloth_made, made = pendants.append(k, skeleton(), falling, chains, maps, cloths, [0], order, 400)
        self.assertEqual([n[:10] for n in skel['names'][2:]], ['cha:OPT40%d' % i for i in range(5)])
        self.assertEqual((cloth_made, made, skel['parent'][2:]), ([[4, 5, 6]], [[2, 3]], [1, 2, 0, 4, 5]))
        self.assertEqual(maps['bdu'][[CORD, MEDAL]].tolist(), [2, 3])

    def test_none_that_costs_the_wardrobe_and_none_without_a_bone(self):
        k, falling, cloths = self.two()
        self.assertEqual(pendants.placed(k, falling, [[CORD, MEDAL]], cloths, 0, 0, 1, 'lar'),
                         ([], [0], [[CORD, MEDAL]]))              # (room for one bone)
        # other extra bones so many that the pieces' two would be over what a fight loads
        self.assertEqual(pendants.placed(k, falling, [[CORD, MEDAL]], cloths, 0, wardrobe.WORN_EXTRA - 20, 9, 'lar'),
                         ([], [0], [[CORD, MEDAL]]))
        # .. and they go when it is lost without them, or there is none
        for others, source in ((wardrobe.WORN_EXTRA, 'lar'), (wardrobe.WORN_EXTRA - 20, None)):
            self.assertEqual(pendants.placed(k, falling, [[CORD, MEDAL]], cloths, 0, others, 9, source)[0],
                             [[CORD, MEDAL]])


class Swing(unittest.TestCase):
    """How far a link swings at most."""

    def test_a_piece_is_not_torn(self):
        k, medal, falling = necklace()
        entries = [[dict(length=50.0, limits=(0.5, -0.5, 1.0, 0.0)), dict(length=50.0, limits=(0.5, -0.5, 1.0, 0.0))]]
        pendants._whole(k, [[CORD, MEDAL]], entries)              # each piece goes with one bone: as it was
        self.assertEqual(entries[0][0]['limits'], (0.5, -0.5, 1.0, 0.0))
        s = k['prims'][0]                                         # the medallion's lower half held by the chest
        low = medal[s['pos'][medal, 2] < s['pos'][medal, 2].mean()]
        s['joints'][low, 0] = SPINE
        pendants._whole(k, [[CORD, MEDAL]], entries)
        for e in entries[0]:
            self.assertLess(max(map(abs, e['limits'])), 0.15)
        world, pos = k['bones']['world'], s['pos'][medal]         # .. nor by two ways at once
        for ways in ((0, 2), (1, 2)):
            turned = np.eye(4)
            for b, e in zip((CORD, MEDAL), entries[0]):
                turn = np.eye(3)
                for n in ways:
                    turn = turn @ pendants._round(world[b][:3, pendants._way(n)[0]], e['limits'][n])
                turned = turned @ pendants._about(world[b][:3, 3], turn)
            swung = np.where(np.isin(medal, low)[:, None], pos, pos @ turned[:3, :3].T + turned[:3, 3])
            long, now = (np.linalg.norm(p[:, None] - p[None], axis=2) for p in (pos, swung))
            self.assertLess((now - long).max(), 2 * pendants.TORN)      # (its corners; its edges: TORN)

    def test_two_from_one_place_stay_apart(self):
        world = np.tile(np.eye(4), (3, 1, 1))
        for b, side in ((1, 1), (2, -1)):                         # a V, open to +z and -z
            x = np.array([1.0, 0, 0.5 * side])
            x /= np.linalg.norm(x)
            world[b, :3, 0], world[b, :3, 1], world[b, :3, 2] = x, (0, 1, 0), np.cross(x, (0, 1, 0))
        k = {'bones': dict(world=world)}
        entries = [[dict(length=80.0, limits=(0.5, -0.5, 0.6, 0.0))] for _ in range(2)]
        pendants._apart(k, [[1], [2]], {1: dict(parent=0), 2: dict(parent=0)}, entries)
        self.assertEqual([e[0]['limits'] for e in entries], [(0.0, -0.5, 0.6, 0.0), (0.5, 0.0, 0.6, 0.0)])


class PhysicsAsset(unittest.TestCase):
    """tekken7/physics.py on a made-up asset."""

    def read(self, objects):
        package = types.SimpleNamespace(exports=[types.SimpleNamespace(class_name=c, at=i) for i, (c, _) in enumerate(
            objects)])
        mesh = types.SimpleNamespace(imports=[types.SimpleNamespace(class_name='PhysicsAsset')],
                                     object_path=lambda i: '/Game/PA_x.PA_x')
        paks = types.SimpleNamespace(find=lambda path: path)
        with mock.patch.object(physics, 'load', lambda _, path: package if 'PA_x' in path else mesh), \
                mock.patch.object(physics, 'read_object', lambda _, e: (objects[e.at][1], None)):
            return physics.hanging(paks, '/Game/SK_x')

    def test_what_falls_and_how_far(self):
        def body(name, **more):
            return 'SkeletalBodySetup', dict(BoneName=name, **more)

        def joint(name, **cone):
            return 'PhysicsConstraintTemplate', dict(DefaultInstance=dict(
                ConstraintBone1=name, ConstraintBone2='Spine2', PriAxis2=dict(X=0.0, Y=1.0, Z=0.0),
                SecAxis2=dict(X=1.0, Y=0.0, Z=0.0), ProfileInstance=dict(ConeLimit=cone)))
        cone = dict(Swing1Motion='EAngularConstraintMotion::ACM_Limited', Swing1LimitDegrees=20.0,
                    Swing2Motion='EAngularConstraintMotion::ACM_Locked')
        kinematic = dict(PhysicsType='PhysType_Kinematic')
        found = self.read([
            body('Spine2', **kinematic), body('medal'), body('lamp', DefaultInstance=dict(bEnableGravity=False)),
            body('fixed', **kinematic), body('loose'),
            joint('medal', **cone), joint('lamp', **cone), joint('fixed', **cone), joint('loose')])
        self.assertEqual(set(found), {'medal', 'loose'})
        self.assertEqual(found['medal']['parent'], 'Spine2')
        np.testing.assert_allclose(found['medal']['swing'], (0.0, np.radians(20)))        # about its 2nd, 3rd axis
        self.assertEqual(found['loose']['swing'], (physics.FREE, physics.FREE))
        np.testing.assert_allclose(found['medal']['frame'][:, 0], (0, 0, 1))              # Unreal's y is z here
        np.testing.assert_allclose(found['medal']['child'][:, 0], (1, 0, 0))

    def test_a_mesh_without_one(self):
        mesh = types.SimpleNamespace(imports=[])
        with mock.patch.object(physics, 'load', lambda *_: mesh):
            self.assertEqual(physics.hanging(None, '/Game/SK_x'), {})


if __name__ == '__main__':
    unittest.main()
