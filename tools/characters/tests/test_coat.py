"""Unit tests of what the importer writes for the port's own cloth (coat.py) on made-up data (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import os
import struct
import sys
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import chains, cloth, coat  # noqa: E402

DOWN = np.array([[0.0, 1, 0], [-1, 0, 0], [0, 0, 1]])          # a leg's bone: its X axis down (columns: the axes)


def skeleton():
    """Hips, two thighs, a skirt's chains of three links (front, back, side, and a tail hung from an arm)."""
    names, parent, world = ['cha:HARA'], [-1], [np.eye(4)]

    def add(name, up, at, rot=DOWN):
        m = np.eye(4)
        m[:3, :3], m[:3, 3] = rot, at
        names.append('cha:' + name), parent.append(up), world.append(m)
        return len(names) - 1
    hips = add('KOSHI_jnt', 0, (0, 1000, 0))
    thighs = [add('MOMO_%s_jnt' % s, hips, (x, 900, 0)) for s, x in (('R', -100), ('L', 100))]
    arm = add('UDE_R_jnt', 0, (-600, 1300, 0))
    for s, x, thigh in zip('RL', (-100, 100), thighs):
        add('HIZA_%s_jnt' % s, thigh, (x, 550, 0))
    made, number = [], cloth.OPT_FIRST
    for up, x, z in ((hips, 0, 130), (hips, 0, -130), (hips, 220, 0), (arm, -600, 0)):
        bones = []
        for j in range(3):
            bones.append(add('OPT%d_cloth' % number, bones[-1] if bones else up, (x, 1050 - 150 * j, z)))
            number += 1
        made.append(bones)
    world = np.array(world)
    local = np.array([w if p < 0 else np.linalg.inv(world[p]) @ w for w, p in zip(world, parent)])
    from ttt2char.ttt2 import bone
    skel = dict(names=names, parent=parent, opt=list(range(cloth.OPT_FIRST, number)))
    skel['t'], skel['r'], skel['s'] = local[:, :3, 3], np.zeros((len(names), 3)), np.ones((len(names), 3))
    return skel, world, made, bone


def leg(x, radius=80.0, first=900, last=460):
    """Skin of a leg, a tube."""
    turn = np.linspace(0, 2 * np.pi, 48, endpoint=False)
    return np.array([(x + radius * np.cos(t), y, radius * np.sin(t))
                     for y in np.linspace(first, last, 40) for t in turn])


class Coat(unittest.TestCase):
    def setUp(self):
        self.skel, self.world, self.made, bone = skeleton()
        saved = bone.world_matrices
        self.addCleanup(setattr, bone, 'world_matrices', saved)
        bone.world_matrices = lambda skel: self.world             # (its turned bones without their angles)
        self.pos = np.concatenate([leg(-100), leg(100)])
        half = len(self.pos) // 2
        self.bones = np.array([[2, 1]] * half + [[3, 1]] * half)
        self.weights = np.tile([0.9, 0.1], (len(self.pos), 1))
        first, second = self.made[0][1:]                           # a strip of cloth over the front chain, 200 mm wide
        x, y = np.meshgrid(np.arange(-100, 101, 10.0), np.arange(1050, 749, -10.0))
        self.cloth = np.stack([x.ravel(), y.ravel(), np.full(x.size, 130.0)], 1)
        low = np.clip((1050 - self.cloth[:, 1]) / 300, 0, 1)
        self.cloth_bones = np.tile([1, first, second], (x.size, 1))
        self.cloth_weights = np.stack([1 - low, low * (1 - low), low * low], 1)
        self.chains = [dict(bones=b, neighbours=set(n), loose=[0.0, 200.0, 400.0]) for b, n in zip(
            self.made, ({2}, {2}, {0, 1}, ()))]
        self.parents = [self.skel['names'][self.skel['parent'][b[0]]] for b in self.made]
        coat.choose(self.chains, self.parents)

    def block(self):
        return coat.block(self.skel, self.made, self.chains, (self.pos, self.bones, self.weights),
                          (self.cloth, self.cloth_bones, self.cloth_weights))

    def test_a_piece_is_as_thick_as_the_skin_on_it(self):
        body = coat.pieces(self.skel, self.pos, self.bones, self.weights)
        self.assertEqual([p['bones'] for p in body], [[2, 2], [3, 3]])        # (no skin on hips and shins: no pieces of theirs)
        for p in body:
            self.assertEqual(p['reach'].shape, (coat.SLICES, coat.ANGLES))
            np.testing.assert_allclose(p['reach'], 80, atol=1.0)
            np.testing.assert_allclose(p['middle'], 0, atol=1.0)
            np.testing.assert_allclose((p['from'], p['to']), (0, 400), atol=12)            # (50 past the knee)

    def test_a_skirt_that_is_skin_has_a_piece_between_the_legs(self):
        x, y = np.meshgrid(np.arange(-90, 91, 15.0), np.arange(900, 400, -20.0))
        front = np.stack([x.ravel(), y.ravel(), np.full(x.size, 120.0)], 1)
        right = 0.5 - front[:, :1] / 180
        skin = np.concatenate([self.pos, front, front * [1, 1, -1]])
        bones = np.concatenate([self.bones, np.tile([2, 3], (2 * len(front), 1))])
        weights = np.concatenate([self.weights, np.tile(np.concatenate([right, 1 - right], 1), (2, 1))])
        body = coat.pieces(self.skel, skin, bones, weights)
        self.assertEqual([p['bones'] for p in body], [[2, 2], [3, 3], [2, 3]])
        lap = body[2]
        np.testing.assert_allclose(lap['bind'][:3, 3], (0, 900, 0))
        np.testing.assert_allclose(self.world[2] @ lap['in_bones'][0], lap['bind'], atol=1e-9)
        np.testing.assert_allclose(self.world[3] @ lap['in_bones'][1], lap['bind'], atol=1e-9)
        ahead = [lap['bind'][:3, 1] @ (0, 0, 1), lap['bind'][:3, 2] @ (0, 0, 1)]
        turn = int(round(np.arctan2(ahead[1], ahead[0]) / (2 * np.pi) * coat.ANGLES)) % coat.ANGLES
        self.assertAlmostEqual(lap['reach'][5][turn], 120, delta=5)

    def test_what_is_worn_over_the_cloth_is_no_body(self):
        body = coat.pieces(self.skel, self.pos, self.bones, self.weights)
        coat.held_back(body[1], np.array([[100.0, 700.0, 60.0]]))  # (cloth 60 mm in front of the left leg's bone)
        self.assertAlmostEqual(body[1]['reach'].min(), 60, delta=1)
        self.assertGreater((body[1]['reach'] > 79).sum(), 0.9 * body[1]['reach'].size)     # (there alone)
        before = body[0]['reach'].copy()
        coat.held_back(body[0], np.array([[100.0, 700.0, 60.0]]))  # (far from the right one)
        np.testing.assert_array_equal(body[0]['reach'], before)

    def test_points_of_the_drawn_cloth(self):
        at, joints, shares = coat.points(self.made[:3], self.cloth, self.cloth_bones, self.cloth_weights)
        apart = np.linalg.norm(at[:, None] - at[None], axis=2) + 1e6 * np.eye(len(at))
        self.assertGreaterEqual(apart.min(), coat.APART)
        to_them = np.linalg.norm(self.cloth[:, None] - at[None], axis=2).min(1)
        self.assertLess(to_them[self.cloth[:, 1] < 950].max(), coat.APART)                 # (none far from one)
        self.assertGreaterEqual(shares.sum(1).min(), coat.HELD)                            # (none sewn on at the hips)
        lowest = at[:, 1].argmin()
        self.assertEqual(joints[lowest].tolist(), [2, -1, -1, -1])                         # (the first chain's last)
        self.assertAlmostEqual(shares[lowest, 0], 1.0)

    def test_which_chains_the_port_moves(self):
        self.assertEqual([c['hangs'] for c in self.chains], [True, True, True, False])     # (the arm's: the title)
        c = self.chains[0]
        for parent in ('cha:KOSHI_jnt', 'cha:HARA'):
            self.assertTrue(coat.hangs(c, parent))
        for parent in ('cha:MOMO_F0_L', 'cha:MUNE2_jnt', 'cha:ATAMA_jnt_assist', 'cha:UDE_R_jnt'):
            self.assertFalse(coat.hangs(c, parent))
        for own in ('hair', 'limb', 'leg', 'spring'):
            self.assertFalse(coat.hangs(dict(c, **{own: True}), 'cha:KOSHI_jnt'))
        self.assertFalse(coat.hangs({k: v for k, v in c.items() if k != 'loose'}, 'cha:KOSHI_jnt'))
        self.assertFalse(coat.hangs(dict(c, bones=[5]), 'cha:KOSHI_jnt'))

    def test_a_sheet_is_moved_whole(self):
        self.chains[1]['spring'] = {'flags': 1}                             # (the back's has springs of its own)
        coat.choose(self.chains, self.parents)
        self.assertEqual([c['hangs'] for c in self.chains], [False] * 4)       # (the side's beside it, the front's)

    def test_not_with_wide_trousers(self):
        coat.choose(self.chains, self.parents[:2] + ['cha:MOMO_50_L'] + self.parents[3:])
        self.assertEqual([c['hangs'] for c in self.chains], [False] * 4)

    def test_cords_that_stand_out_hang_from_the_hips(self):
        names, parents, world = ['Hip'], [-1], [np.eye(4)]
        for name, lean, link in (('Hip__offset_L_OPT00', 0.6, 150.0), ('Hip__offset_R_OPT00', 0.1, 150.0),
                                 ('Hip_front_OPT00', 0.6, 40.0), ('Spine2_OPT00', 0.6, 150.0)):
            for j in range(4):
                m = np.eye(4)
                m[:3, 3] = 100 + j * link * np.sin(lean), 1000 - j * link * np.cos(lean), 0
                names.append('%s%d' % (name, j + 1)), parents.append(len(names) - 2 if j else 0), world.append(m)
        n = len(names)
        k = {'bones': {'names': names, 'parents': parents, 'world': np.array(world)},
             'parts': {'bdl': {'names': names, 'parents': parents, 'remap': np.arange(n)}},
             'prims': [{'joints': np.repeat(np.arange(n), 20)[:, None], 'weights': np.ones((20 * n, 1))}]}
        self.assertEqual(chains.cords(k, [[1, 2]]), [])                    # (a definition has it already)
        cord, = chains.cords(k)                  # not what hangs as it is modelled, is short, or not from the hips
        self.assertEqual((cord['bones'], cord['parent'], list(cord['neighbours'])), ([1, 2, 3, 4], 0, []))
        self.assertEqual(k['bones']['names'][1:6], [cloth.NAME % (80, 0, j) for j in range(4)] + [
            'Hip__offset_R_OPT001'])
        self.assertEqual(cord['loose'], [0.0] + [chains.ANYWHERE] * 3)
        for b in cord['bones']:                  # (their X axes along it: the port turns them about the others)
            np.testing.assert_allclose(k['bones']['world'][b][:3, 0], [np.sin(0.6), -np.cos(0.6), 0], atol=1e-6)
        self.assertTrue(coat.hangs(cord, 'cha:KOSHI_jnt'))

    def test_the_block(self):
        b = self.block()
        self.assertEqual(b[:4], b'COAT')
        self.assertEqual(struct.unpack_from('>II', b, 4), (coat.VERSION, len(b)))
        self.assertEqual(struct.unpack_from('>4f', b, 12), (coat.THICK, 0, 1000, 0))
        at = 28
        self.assertEqual(struct.unpack_from('>I', b, at)[0], 2)
        self.assertEqual(struct.unpack_from('>I', b, at + 4)[0], 2)
        at += 4 + 2 * coat.PIECE
        self.assertEqual(struct.unpack_from('>I', b, at)[0], 3)
        self.assertEqual(struct.unpack_from('>I', b, at + 4)[0], 1)                        # (hung from the hips)
        np.testing.assert_allclose(struct.unpack_from('>12f', b, at + 8), (0, -1, 0, 1, 0, 0, 0, 0, 1, 0, 1000, 0))
        self.assertEqual(struct.unpack_from('>IIf', b, at + 8 + coat.FRAME), (3, cloth.OPT_FIRST, 0))
        self.assertEqual(struct.unpack_from('>If', b, at + 20 + coat.FRAME + coat.FRAME), (cloth.OPT_FIRST + 1, 200))
        at += 4 + 3 * (4 + coat.FRAME + 4 + 3 * (8 + coat.FRAME))
        self.assertEqual(struct.unpack_from('>5I', b, at), (2, 0, 2, 1, 2))
        points, = struct.unpack_from('>I', b, at + 20)
        self.assertEqual(at + 24 + 44 * points, len(b))
        joint, share = struct.unpack_from('>If', b, at + 24 + 12 + 8 * 3)                  # (no fourth)
        self.assertEqual((joint, share), (0xffffffff, 0.0))
        for c in self.chains:
            c['hangs'] = False
        self.assertEqual(self.block(), b'')

    def test_it_follows_the_titles_data_and_comes_back_out(self):
        head = struct.pack('>f', 5.0) + bytes(28) + struct.pack('>I', 0) + bytes(12) + struct.pack('>I', 0) + bytes(12)
        entry = (struct.pack('>I11fI', cloth.TEMPLATE_FIRST, 30, 10, 70, 200, .05, -.05, .2, -.04, 1, 1, .05, 0x60)
                 + bytes(cloth.MOP_ENTRY - 0x34))
        template = head[:cloth.MOP_COUNT] + struct.pack('>I', 1) + bytes(12) + entry + bytes(16)
        made = dict(entries=[(400, 0, 210.0, None)], capsules=[], pairs=[], links=[])
        plain, b = cloth.spring_file(head + b'REST', template, made), self.block()
        self.assertEqual(coat.of(plain), b'')
        out = cloth.spring_file(head + b'REST', template, dict(made, coat=b))
        self.assertEqual(out, plain[:-4] + b + b'REST')
        self.assertEqual(coat.of(out), b)

    def test_a_coat_lies_on_the_trousers_it_can_be_worn_with(self):
        b, names = self.block(), self.skel['names']
        self.assertEqual(coat.over(b, names, []), b)
        reach = lambda data: [np.frombuffer(data, '>f4', coat.SLICES * coat.ANGLES, 32 + k * coat.PIECE + 16
                                            + 8 * coat.SLICES).reshape(coat.SLICES, coat.ANGLES) for k in (0, 1)]
        wide = leg(-100, radius=105.0)
        bones = np.array([['MOMO_R_jnt', 'KOSHI_jnt']] * len(wide))
        out = coat.over(b, names, [(wide, bones, np.tile([0.9, 0.1], (len(wide), 1)))])
        self.assertEqual(len(out), len(b))
        (right, left), (right_now, left_now) = reach(b), reach(out)
        np.testing.assert_array_equal(left_now, left)
        self.assertTrue((right_now >= right - 1e-4).all())
        behind = right_now[3]                                       # (the cloth is in front of it: none holds it back)
        self.assertAlmostEqual(float(behind.max()), 105.0, delta=1.0)
        narrow = leg(-100, radius=60.0)
        self.assertEqual(coat.over(b, names, [(narrow, bones, np.tile([0.9, 0.1], (len(narrow), 1)))]), b)

    def test_a_piece_of_an_outfit_numbers_its_bones_anew(self):
        b, names = self.block(), self.skel['names']
        self.assertEqual(coat.renumbered(b, names, names), b)
        self.assertEqual(coat.renumbered(b'', names, names), b'')
        fewer = ['cha:x'] + [n for n in names if n != 'cha:MOMO_R_jnt']     # (one before them, a leg less)
        out = coat.renumbered(b, names, fewer)
        self.assertEqual(len(out), len(b) - coat.PIECE)
        self.assertEqual(struct.unpack_from('>II', out, 4), (coat.VERSION, len(out)))
        self.assertEqual(struct.unpack_from('>III', out, 28), (1, 3, 3))                   # (the left leg)
        self.assertEqual(struct.unpack_from('>II', out, 32 + coat.PIECE), (3, 2))          # (the hips)
        self.assertEqual(coat.renumbered(b, names, [n for n in names if n != 'cha:KOSHI_jnt']), b'')


if __name__ == '__main__':
    unittest.main()
