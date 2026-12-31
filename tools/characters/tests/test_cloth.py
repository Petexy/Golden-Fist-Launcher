"""Unit tests of the cloth converter (cloth.py) and its spring file on made-up data (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import os
import struct
import sys
import types
import unittest
from unittest import mock

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import chains, cloth          # noqa: E402
from ttt2char.ttt2 import bone                       # noqa: E402


def skirt(rows=12, around=24, radius=18.0, top=110.0, step=8.0):
    """A made-up skirt as Tekken 7 keeps a clothing asset (centimetres, Z up): rings of vertices from the waist
    down, the top ring pinned, the max distance growing downward."""
    v, md = [], []
    for r in range(rows):
        for a in range(around):
            t = 2 * np.pi * a / around
            rr = radius + r * 1.5
            v.append((rr * np.cos(t), rr * np.sin(t), top - r * step))
            md.append(0.0 if r == 0 else 10.0 * r)
    tris = []
    for r in range(rows - 1):
        for a in range(around):
            i, j = r * around + a, r * around + (a + 1) % around
            tris += [(i, j, i + around), (j, j + around, i + around)]
    return types.SimpleNamespace(vertices=np.array(v), max_distance=np.array(md), triangles=np.array(tris),
                                 bone_names=['Hip'], bones=np.zeros((len(v), 4), np.int64),
                                 weights=np.tile([1.0, 0, 0, 0], (len(v), 1)))


def model(asset):
    """A loaded model (as load_tekken7_model gives it) whose only vertices are the skirt's, skinned to Hip, and a
    body column inside it."""
    sim = cloth._points(asset.vertices)
    body_r = np.linspace(0, 2 * np.pi, 16, endpoint=False)
    body = np.array([(80 * np.cos(t), y, 80 * np.sin(t)) for y in np.linspace(0, 1500, 30) for t in body_r])
    pos = np.concatenate([sim, body])
    nrm = np.concatenate([np.zeros_like(sim), body * [1, 0, 1]])
    nrm /= np.maximum(np.linalg.norm(nrm, axis=1, keepdims=True), 1e-9)
    n = len(pos)
    joints = np.zeros((n, 8), np.int64)
    weights = np.zeros((n, 8))
    weights[:, 0] = 1.0
    world = np.tile(np.eye(4), (2, 1, 1))
    world[1, :3, 3] = (0, 1100, 0)
    tris = np.concatenate([asset.triangles, len(sim) + np.array([[0, 1, 2]])])
    prim = dict(part='bdu', material='m', pos=pos, nrm=nrm, tan=np.zeros((n, 4)), uv=np.zeros((n, 2)),
                joints=joints, weights=weights, tris=tris)
    k = {'bones': dict(names=['BASE', 'Hip'], parents=[-1, 0], world=world), 'prims': [prim], 'parts': {}}
    joints[:, 0] = 1
    return k, np.arange(len(sim))


def springs_of(k, chains_):
    """cloth.springs of chains (rig()'s, of k's bones) in a made-up skeleton -> (its result, the chains'
    bone indices in it, its bone names)."""
    names = ['cha:HARA_ROT1', 'cha:KOSHI_jnt', 'cha:HIZA_R_jnt', 'cha:HIZA_L_jnt']
    world = [np.eye(4) for _ in names]
    world[1][1, 3], world[2][1, 3], world[3][1, 3] = 1100, 500, 500
    made, number = [], cloth.OPT_FIRST
    for c, chain in enumerate(chains_):
        idx = []
        for j, b in enumerate(chain['bones']):
            idx.append(len(names))
            names.append('cha:OPT%d_cloth0_%d_%d' % (number, c, j))
            world.append(k['bones']['world'][b])
            number += 1
        made.append(idx)
    for name, y in (('MOMO_R_jnt', 1000), ('MOMO_L_jnt', 1000), ('ASHI_R_jnt', 100), ('ASHI_L_jnt', 100),
                    ('MUNE1_jnt', 1150), ('MUNE2_jnt', 1300), ('KUBI_jnt', 1500), ('ATAMA_jnt', 1600)):
        names.append('cha:' + name)
        world.append(np.eye(4))
        world[-1][:3, 3] = (100 if '_L_' in name else -100 if '_R_' in name else 0, y, 0)
    for name in [a for pair in cloth.OTHER for a in pair]:
        if 'cha:' + name not in names:
            names.append('cha:' + name)
            world.append(np.eye(4))
            world[-1][:3, 3] = (500, 1400, 0)
    world[2][:3, 3], world[3][:3, 3] = (-100, 500, 0), (100, 500, 0)
    skel = dict(names=names, parent=[-1] * len(names))
    body = np.array([(x, y, z) for x in (-100, 100) for y in range(150, 1000, 25) for z in (-60, 60)]
                    + [(x, y, z) for x in (-60, 60) for y in range(1000, 1500, 25) for z in (-90, 90)], float)
    cloth_bone = types.SimpleNamespace(world_matrices=lambda s: np.array(world))
    saved, cloth.bone = cloth.bone, cloth_bone
    try:
        return cloth.springs(skel, made, chains_, body), made, names
    finally:
        cloth.bone = saved


class Rig(unittest.TestCase):
    def setUp(self):
        self.asset = skirt()
        self.k, self.drawn = model(self.asset)
        self.made = cloth.rig(self.k, [dict(part='bdu', asset=self.asset, vertices=self.drawn, name='skirt')],
                              log=lambda s: None)

    def test_chains_round_the_waist_hanging_down(self):
        self.assertGreaterEqual(len(self.made), 6)
        world = self.k['bones']['world']
        for c in self.made:
            ys = [world[b][1, 3] for b in c['bones']]
            self.assertTrue(all(a > b for a, b in zip(ys, ys[1:])))           # each bone below the one before
            self.assertEqual(c['parent'], 1)                                   # hung from Hip
            self.assertEqual(len(c['neighbours']), 2)                          # a closed ring: two neighbours each
            x = world[c['bones'][0]][:3, 0]
            self.assertLess(x[1], -0.8)                                        # local X points down

    def test_skinned_to_the_chains_below_the_waist_only(self):
        s = self.k['prims'][0]
        first = min(b for c in self.made for b in c['bones'])
        sim = self.asset.max_distance
        cloth_w = np.where(s['joints'] >= first, s['weights'], 0).sum(1)[self.drawn]
        np.testing.assert_allclose(s['weights'].sum(1), 1.0, atol=1e-9)
        self.assertTrue(np.all(cloth_w[sim == 0] == 0))                        # the pinned ring keeps Hip
        self.assertTrue(np.all(cloth_w[sim >= 30] > 0.99))                     # the skirt below hangs on chains
        self.assertTrue(np.all((s['weights'] > 0).sum(1) <= 8))

    def test_a_finer_mesh_moves_with_the_sheet_under_it(self):
        """Where Tekken 7 draws another mesh than it simulates, each of its vertices takes the chains of its triangle's
        corners by its place on it, two at one place the same; one Tekken 7 does not simulate keeps its own bones."""
        asset = skirt()
        k, _ = model(asset)
        sim, t = cloth._points(asset.vertices), asset.triangles
        rng = np.random.default_rng(1)
        shares = rng.dirichlet((1, 1, 1), len(t))
        corners, shares = np.concatenate([t, t]), np.concatenate([shares, shares])        # (all twice: a seam)
        shares[-1] = 0                                                                   # (not simulated)
        fine = (sim[corners] * shares[..., None]).sum(1)
        fine[-1] = fine[len(t) - 1] + [0, 1, 0]
        s = k['prims'][0]
        for key in ('pos', 'nrm', 'tan', 'uv', 'joints', 'weights'):
            row = s[key][:1] if key != 'pos' else fine[:1]
            s[key] = np.concatenate([fine if key == 'pos' else np.repeat(row, len(fine), 0), s[key][len(sim):]])
        s['tris'] = np.arange(len(fine)).reshape(-1, 3)
        drawn = np.arange(len(fine))
        made = cloth.rig(k, [dict(part='bdu', asset=asset, vertices=drawn, name='skirt',
                                  mapped=(drawn, corners, shares))], log=lambda s: None)
        first = min(b for c in made for b in c['bones'])
        whole = np.array([np.bincount(j, w, len(k['bones']['names']))
                          for j, w in zip(s['joints'][drawn], s['weights'][drawn])])
        n = len(t)
        np.testing.assert_allclose(whole[:n - 1], whole[n:-1], atol=1e-12)
        self.assertEqual(whole[-1, first:].sum(), 0)
        plain, _ = model(asset)                                                          # (the sheet itself, skinned)
        cloth.rig(plain, [dict(part='bdu', asset=asset, vertices=np.arange(len(sim)), name='skirt')],
                  log=lambda s: None)
        p = plain['prims'][0]
        sheet = np.array([np.bincount(j, w, whole.shape[1]) for j, w in zip(p['joints'][:len(sim)], p['weights'])])
        want = (sheet[corners] * shares[..., None]).sum(1)
        self.assertLess(np.abs(whole[:n] - want[:n]).max(), 0.2)           # (four bones a vertex: _largest)

    def test_a_patch_that_only_wobbles_stays_on_its_limb(self):
        """A coat's sleeve in the same asset as its hanging sides (Katarina's: 20 and 50 mm for 1514): no chain."""
        sleeve = skirt(rows=6, radius=6.0, top=150.0, step=4.0)
        n = len(self.asset.vertices)
        both = types.SimpleNamespace(
            vertices=np.concatenate([self.asset.vertices, sleeve.vertices + (70.0, 0, 0)]),
            max_distance=np.concatenate([self.asset.max_distance, sleeve.max_distance / 10.0]),
            triangles=np.concatenate([self.asset.triangles, sleeve.triangles + n]))
        k, drawn = model(both)
        made = cloth.rig(k, [dict(part='bdu', asset=both, vertices=drawn, name='coat', moves=cloth.FREE_MIN)],
                         log=lambda s: None)
        self.assertEqual(len(made), len(self.made))
        s = k['prims'][0]
        first = min(b for c in made for b in c['bones'])
        on_chains = np.where(s['joints'] >= first, s['weights'], 0).sum(1)[drawn]
        self.assertTrue((on_chains[n:] == 0).all())
        self.assertTrue((on_chains[:n][self.asset.max_distance >= 30] > 0.99).all())

    def test_cloth_follows_its_skin_as_far_as_it_may_leave_it(self):
        """Under a belt, where Tekken 7 lets the cloth move 2 cm, it stays 0.8 on the hips and thighs."""
        asset = skirt()
        asset.max_distance = np.repeat([0.0, 2.0, 5.0] + [30.0] * 9, 24)
        k, drawn = model(asset)
        made = cloth.rig(k, [dict(part='bdu', asset=asset, vertices=drawn, name='tunic', moves=cloth.FREE_MIN)],
                         log=lambda s: None)
        s = k['prims'][0]
        first = min(b for c in made for b in c['bones'])
        on_chains = np.where(s['joints'] >= first, s['weights'], 0).sum(1)[drawn].reshape(12, 24)
        for row, share in enumerate((0.0, 0.2, 0.5, 1.0, 1.0)):
            np.testing.assert_allclose(on_chains[row], share, atol=0.1)

    def test_a_flowing_sheet_hangs_as_one_behind_the_body(self):
        """A shawl from the neck, 1000 mm wide at its end, modelled flying behind (Shaheen's scarf): a chain a strip of
        it, all hanging, spread as it was, behind the body and what else is worn; a narrow ribbon is no sheet."""
        rows, across = 9, 15
        s = np.linspace(-1, 1, across)
        v = [(s_ * (8 + 42 * r / 8), 0.0 - (10 + 8 * r), 150.0 - 8 * r) for r in range(rows) for s_ in s]
        v = np.array(v)[:, [0, 1, 2]] * (1, 1, 1)                          # (Tekken 7's axes: Y back or front, Z up)
        tris = [t for r in range(rows - 1) for a in range(across - 1) for i in [r * across + a]
                for t in ((i, i + 1, i + across), (i + 1, i + across + 1, i + across))]
        asset = types.SimpleNamespace(vertices=v, max_distance=np.repeat(12.0 * np.arange(rows), across),
                                      triangles=np.array(tris))
        k, drawn = model(asset)
        before = k['prims'][0]['pos'][drawn].copy()
        flow = np.sign((before[-1] - before[0])[2])
        made = cloth.rig(k, [dict(part='hed', asset=asset, vertices=drawn, name='scarf', moves=cloth.FREE_MIN)],
                         log=lambda s: None)
        after = k['prims'][0]['pos'][drawn]
        self.assertGreaterEqual(len(made), 4)
        ends = after.reshape(rows, across, 3)[-1]
        self.assertLess(ends[:, 1].max(), before.reshape(rows, across, 3)[-1][:, 1].max() - 80)      # (it hangs)
        self.assertGreater(np.ptp(ends[:, 0]), 500)                        # (no slab: as wide as it was made, nearly)
        self.assertGreater((after[3 * across:, 2] * flow).min(), 80.0)     # (behind the body, 80 mm thick)
        thin = types.SimpleNamespace(vertices=v * (0.1, 1, 1), max_distance=asset.max_distance,
                                     triangles=asset.triangles)
        k, drawn = model(thin)
        self.assertEqual(len(cloth.rig(k, [dict(part='hed', asset=thin, vertices=drawn, name='ribbon',
                                                moves=cloth.FREE_MIN)], log=lambda s: None)), 1)

    def test_a_jacket_pinned_on_the_chest_hangs_from_the_hips_below_the_waist(self):
        """Skinned to the chest down to the fourth row and to the hips from there (Reina's jacket): what the chest has
        stays with it, the chains start below and hang from the hips; one all skinned to the chest hangs from it."""
        for hips_from, parent in ((4, 1), (12, 2)):
            k, drawn = model(self.asset)
            world = np.tile(np.eye(4), (3, 1, 1))
            world[1:, :3, 3] = (0, 1100, 0), (0, 1300, 0)
            k['bones'] = dict(names=['BASE', 'Hip', 'Spine2'], parents=[-1, 0, 1], world=world)
            s = k['prims'][0]
            row = np.arange(len(drawn)) // 24
            s['joints'][drawn, 0] = np.where(row < hips_from, 2, 1)
            made = cloth.rig(k, [dict(part='bdu', asset=self.asset, vertices=drawn, name='jacket')], log=lambda s: None)
            self.assertEqual({c['parent'] for c in made}, {parent})
            first = min(b for c in made for b in c['bones'])
            on_chains = np.where(s['joints'] >= first, s['weights'], 0).sum(1)[drawn]
            if parent == 1:
                self.assertTrue((on_chains[row < 4] == 0).all())
                self.assertTrue((on_chains[row > 5] > 0.99).all())
            else:
                self.assertTrue((on_chains[row > 1] > 0.99).all())

    def test_a_point_sticking_out_below_the_line_does_not_carry_the_cloth(self):
        """A grid whose upper three rows are above the waist, and one point of the fourth: it goes with its own row; the
        rows' ends, half their neighbours above, stay."""
        tris = np.array([t for r in range(5) for c in range(6) for a in [r * 7 + c]
                         for t in ((a, a + 1, a + 7), (a + 1, a + 8, a + 7))])
        adjacency = cloth._edges(tris, 42)[1]
        above = np.arange(42) < 21
        self.assertEqual(cloth._without_tongues(above, adjacency).tolist(), above.tolist())
        for point in (24, 26):                                              # (two of its six neighbours above)
            with_one = above.copy()
            with_one[point] = True
            self.assertEqual(cloth._without_tongues(with_one, adjacency).tolist(), above.tolist())

    def test_a_coat_past_the_hips_hangs_from_them(self):
        """Pinned on the chest and skinned to it down to the shins (Katarina's coat): it is the chest's to 120 mm above
        the hips' joint, and its chains start there and hang from the hips; as narrow as a ribbon it hangs whole."""
        for radius, parent in ((18.0, 1), (4.0, 2)):
            asset = skirt(rows=16, radius=radius, top=150.0, step=7.0)
            if radius < 10:
                asset.vertices[:, :2] *= 4.0 / np.linalg.norm(asset.vertices[:, :2], axis=1).max()
            k, drawn = model(asset)
            world = np.tile(np.eye(4), (3, 1, 1))
            world[1:, :3, 3] = (0, 1000, 0), (0, 1300, 0)
            k['bones'] = dict(names=['BASE', 'Hip', 'Spine2'], parents=[-1, 0, 1], world=world)
            s = k['prims'][0]
            s['joints'][drawn, 0] = 2
            made = cloth.rig(k, [dict(part='bdu', asset=asset, vertices=drawn, name='coat', moves=cloth.FREE_MIN)],
                             log=lambda s: None)
            self.assertEqual({c['parent'] for c in made}, {parent})
            self.assertEqual({'past_hips' in c for c in made}, {parent == 1})
            first = min(b for c in made for b in c['bones'])
            on_chains = np.where(s['joints'] >= first, s['weights'], 0).sum(1)[drawn]
            y = cloth._points(asset.vertices)[:, 1]
            self.assertEqual((on_chains[(y > 1000 + cloth.HIPS_UP) & (y < 1400)] == 0).all(), parent == 1)
            self.assertTrue((on_chains[y < 900] > 0.99).all())

    def _on_two(self, asset, joint, hips):
        """rig()'s chains of a cloth whose vertices are skinned to bone `joint` each (1 the hips, 2 the chest), the hips'
        joint `hips` mm up -> (the chains, how much of each vertex is on them, their bones' world matrices)."""
        k, drawn = model(asset)
        world = np.tile(np.eye(4), (3, 1, 1))
        world[1:, :3, 3] = (0, hips, 0), (0, 1300, 0)
        k['bones'] = dict(names=['BASE', 'Hip', 'Spine2'], parents=[-1, 0, 1], world=world)
        s = k['prims'][0]
        s['joints'][drawn, 0] = joint
        made = cloth.rig(k, [dict(part='bdu', asset=asset, vertices=drawn, name='coat', moves=cloth.FREE_MIN)],
                         log=lambda s: None)
        first = min(b for c in made for b in c['bones'])
        return made, np.where(s['joints'] >= first, s['weights'], 0).sum(1)[drawn], k['bones']['world']

    def test_a_coat_the_chest_has_below_the_hips_swings_from_them(self):
        """Pinned on the chest and skinned to it to 130 mm under the hips' joint, to the hips from there (Noctis's hooded
        coat): its chains start at that joint, not where the chest's skin ends."""
        asset = skirt(rows=16, top=150.0, step=7.0)
        y = cloth._points(asset.vertices)[:, 1]
        made, on_chains, world = self._on_two(asset, np.where(y > 865, 2, 1), 1000)
        self.assertEqual({c['parent'] for c in made}, {1})
        for c in made:
            self.assertAlmostEqual(world[c['bones'][0]][1, 3], 1000, delta=70)      # (a row's height)
        self.assertTrue((on_chains[y > 1000] == 0).all())
        self.assertTrue((on_chains[y < 865] > 0.99).all())

    def test_a_coats_skirt_pinned_at_the_waist_hangs_from_the_hips(self):
        """Its pinned line skinned to the hips, the two rows over that to the chest (the skirt of Noctis's king's jacket):
        it hangs from the hips. A jacket that ends there stays the chest's."""
        for rows, parent in ((16, 1), (9, 2)):
            asset = skirt(rows=rows, top=120.0, step=5.0)
            row = np.arange(len(asset.vertices)) // 24
            asset.max_distance = np.where(row <= 2, 0.0, 10.0 * (row - 2))
            made = self._on_two(asset, np.where(row < 2, 2, 1), 1100)[0]
            self.assertEqual({c['parent'] for c in made}, {parent}, rows)

    def test_a_coat_lying_on_a_skirt_goes_with_it(self):
        """A skirt of six rows that stays skinned (half to each thigh) under a coat of twelve: the coat takes its weights
        where it lies on it and hangs on its chains below, whose joints may not leave the skirt further up (Eliza's tails
        made an S: held there, the joints under them 5 cm further in); over trousers it hangs all the way."""
        k, drawn = model(self.asset)
        world = np.tile(np.eye(4), (4, 1, 1))
        world[1:, :3, 3] = (0, 1100, 0)
        k['bones'] = dict(names=['BASE', 'Hip', 'L_UpLeg', 'R_UpLeg'], parents=[-1, 0, 1, 1], world=world)
        s = k['prims'][0]
        inner = np.nonzero(np.arange(len(drawn)) < 24 * 6)[0]
        n = len(s['pos'])
        for key in ('pos', 'nrm', 'tan', 'uv', 'joints', 'weights'):
            s[key] = np.concatenate([s[key], s[key][inner]])
        under = np.arange(n, n + len(inner))
        s['pos'][under] *= (0.92, 1, 0.92)                                  # (15 to 20 mm under the coat)
        s['joints'][under, :2] = 2, 3
        s['weights'][under, :2] = 0.5, 0.5
        self.assertFalse(cloth._trousers(k, under))
        before = s['pos'].copy()
        made = cloth.rig(k, [dict(part='bdu', asset=self.asset, vertices=drawn, name='coat', over=under)],
                         log=lambda s: None)
        first = min(b for c in made for b in c['bones'])
        legs = np.where((s['joints'] >= 2) & (s['joints'] < first), s['weights'], 0).sum(1)[drawn].reshape(12, 24)
        on_chains = np.where(s['joints'] >= first, s['weights'], 0).sum(1)[drawn].reshape(12, 24)
        self.assertTrue((legs[2:6] > 0.99).all())
        self.assertTrue((on_chains[8:] > 0.99).all())
        height, hem = k['bones']['world'][:, 1, 3], s['pos'][under][:, 1].min()
        for c in made:
            for b, may in zip(c['bones'], c['loose']):
                if not hem > height[b] > hem - cloth.LYING_OFF:              # (between: as it lies there)
                    self.assertEqual(may == 0, height[b] >= hem)
        off = np.linalg.norm(s['pos'][drawn] - before[drawn], axis=1).reshape(12, 24)       # (held off the skirt)
        self.assertTrue((off[0] == 0).all())
        self.assertTrue((abs(off[4:6] - cloth.LYING_UP) < 1).all())
        self.assertTrue((s['pos'][under] == before[under]).all())
        s['weights'][under, :2] = 0.9, 0.1
        self.assertTrue(cloth._trousers(k, under))

    def test_a_lining_hangs_from_where_its_face_does(self):
        """Two layers 4 mm apart, 10 mm steps down: the lining's hang, measured round the side, comes down to the
        face's; a layer 20 mm off keeps its own."""
        face = np.array([[0.0, -10.0 * i, 0.0] for i in range(10)])
        pos = np.concatenate([face, face - [0, 0, 4], face - [0, 0, 20]])
        hang = np.concatenate([10.0 * np.arange(10), 10.0 * np.arange(10) + 80, np.full(10, 90.0)])
        out = cloth._with_the_face(pos, np.arange(30), hang)
        self.assertEqual(out[:20].tolist(), list(10.0 * np.arange(10)) * 2)
        self.assertEqual(out[20:].tolist(), [90.0] * 10)

    def test_what_is_fastened_on_a_cloth_goes_with_it(self):
        """A button 3 mm off a sheet of cloth takes its move and its weights there; one 30 mm off, a sheet as large as
        the cloth and another part's button stay."""
        y, x = np.mgrid[0:5, 0:5] * 25.0
        sheet = np.stack([x.ravel(), y.ravel(), np.zeros(25)], 1)
        tris = np.array([t for r in range(4) for c in range(4) for a in [r * 5 + c]
                         for t in ((a, a + 1, a + 5), (a + 1, a + 6, a + 5))])
        button = np.array([(35.0, 35, 3), (45, 35, 3), (40, 45, 3)])
        pos = np.concatenate([sheet, button, button + [0, 0, 27], sheet + [0, 0, 2], button])
        joints, weights = np.zeros((len(pos), 8), np.int64), np.zeros((len(pos), 8))
        weights[:, 0] = 1.0
        joints[:25, :2] = 1, 2                                              # (the cloth: from bone 1 below to bone 2)
        weights[:25, 0], weights[:25, 1] = 1 - y.ravel() / 100, y.ravel() / 100
        three = np.array([[0, 1, 2]])
        k = {'prims': [dict(part='bdu', tris=tris), dict(part='bdu', tris=np.concatenate([three + 25, three + 28])),
                       dict(part='bdu', tris=tris + 31), dict(part='bdl', tris=three + 56)]}
        is_cloth = np.arange(len(pos)) < 25
        on = cloth._fastened(k, is_cloth, np.arange(25), 'bdu', pos)
        self.assertEqual(on[0].tolist(), [25, 26, 27])
        np.testing.assert_allclose((pos[on[1]] * on[2][:, :, None]).sum(1), button - [0, 0, 3], atol=1e-9)
        was = pos.copy()
        pos[:25, 2] += y.ravel() / 4                                        # (moved forward, the more the lower)
        cloth._carry(pos, joints, weights, was, on)
        np.testing.assert_allclose(pos[25:28, 2], 3 + button[:, 1] / 4, atol=1e-6)
        self.assertTrue((pos[28:] == was[28:]).all())
        self.assertEqual(joints[27, :2].tolist(), [1, 2])
        np.testing.assert_allclose(weights[27, :2], [55 / 100, 45 / 100], atol=1e-6)
        self.assertTrue((joints[28:] == 0).all())

    def test_what_lies_under_a_cloth_is_held_back_from_it(self):
        """A sheet 300 mm wide and 400 long in front of a body, pinned along its top; a shirt 5 mm behind it and
        trousers 20 mm behind: both go in as far, most in the sheet's middle, not at its open sides, its top or its end;
        what lies before it or 60 mm behind stays."""
        y, x = np.mgrid[0:9, 0:7] * 50.0
        sim = np.stack([x.ravel() - 150, 1200 - y.ravel(), np.full(63, 100.0)], 1)
        sim[:, 2] -= (sim[:, 0] / 30) ** 2                                  # (round the body)
        tris = np.array([t for r in range(8) for c in range(6) for a in [r * 7 + c]
                         for t in ((a, a + 1, a + 7), (a + 1, a + 8, a + 7))])
        hang = y.ravel()
        at = [(0.0, 1080.0), (165, 1080), (0, 1200), (0, 860)]
        pos = np.array([(a, b, 100 - (a / 30) ** 2 - under) for under in (5, 20, -12, 60) for a, b in at])
        was = pos.copy()
        self.assertEqual(cloth._held_back(pos, np.arange(16), sim, tris, hang, 15.0), 2)
        moved = was - pos
        np.testing.assert_allclose(moved[[0, 4]], [(0, 0, 15)] * 2, atol=0.5)
        self.assertTrue((np.delete(moved, [0, 4], 0) == 0).all())

    def test_the_weights_taken_from_a_skirt_are_evened_within_a_piece(self):
        """A row of vertices 10 mm apart whose weights jump from the hips (1) to a thigh (2): evened over the piece they
        belong to, and the more the further below the pinned line."""
        pos = np.array([[10.0 * i, 0, 0] for i in range(40)], np.float32)
        below = [{1: 1.0} if i < 20 else {1: 0.5, 2: 0.5} for i in range(40)]
        ids, one = np.arange(40), np.zeros(40, int)
        thigh = np.array([b.get(2, 0.0) for b in cloth._evened(pos, ids, one, below, np.full(40, 200.0))])
        self.assertLess(np.diff(thigh).max(), 0.03)
        self.assertTrue((np.diff(thigh) >= -1e-9).all())
        apart = cloth._evened(pos, ids, np.arange(40) // 20, below, np.full(40, 200.0))
        self.assertTrue(all(abs(b.get(2, 0.0) - a.get(2, 0.0)) < 1e-6 for a, b in zip(apart, below)))
        self.assertEqual(cloth._evened(pos, ids, one, below, np.zeros(40)), below)
        self.assertTrue(all(abs(sum(b.values()) - 1) < 1e-6 for b in cloth._evened(pos, ids, one, below, 5.0 * ids)))

    def test_a_strip_lying_on_swinging_cloth_moves_with_it(self):
        """A belt's end 40 mm wide, modelled 45 degrees to the side, 25 mm off the skirt it lies on: it hangs down close
        to the skirt, on the skirt's chains, and has none of its own."""
        asset = skirt(around=60)
        k, drawn = model(asset)
        s = k['prims'][0]
        down = np.arange(12) * 25.0 * np.sin(np.radians(45))
        radius = 205 + down * 15 / 80
        turn = [(down + x) / radius for x in (-20.0, 20.0)]
        belt = np.stack([np.stack([radius * np.sin(t), 1100 - down, radius * np.cos(t)], 1) for t in turn],
                        1).reshape(-1, 3)
        tris = np.array([t for r in range(0, 22, 2) for t in ((r, r + 1, r + 2), (r + 1, r + 3, r + 2))])
        end = types.SimpleNamespace(vertices=belt[:, [0, 2, 1]] / 10, triangles=tris,
                                    max_distance=np.repeat(down, 2) / 5)
        n = len(s['pos'])
        for key in ('nrm', 'tan', 'uv', 'joints', 'weights'):
            s[key] = np.concatenate([s[key], s[key][:len(belt)]])
        s['pos'] = np.concatenate([s['pos'], belt])
        both = [dict(part='bdu', asset=a, vertices=v, name=x, moves=cloth.FREE_MIN) for a, v, x in (
            (asset, drawn, 'skirt'), (end, n + np.arange(len(belt)), 'belt'))]
        self.assertEqual(cloth._upon(s['pos'], both), {1: 0})
        self.assertEqual(cloth._upon(s['pos'], both[::-1]), {0: 1})
        made = cloth.rig(k, both, log=lambda s: None)
        self.assertTrue(all('cloth0_' in k['bones']['names'][b] for c in made for b in c['bones']))
        first = min(b for c in made for b in c['bones'])
        tip = both[1]['vertices'][-2:]
        self.assertGreater(np.where(s['joints'][tip] >= first, s['weights'][tip], 0).sum(1).min(), 0.99)
        whole = s['pos'][tip].mean(0) - belt[:2].mean(0)
        self.assertLess(np.degrees(np.arctan2(abs(whole[0]), -whole[1])), 30)
        level = s['pos'][drawn][np.abs(s['pos'][drawn][:, 1] - s['pos'][tip][:, 1].mean()) <= 40]
        off = np.linalg.norm(s['pos'][tip][:, [0, 2]], axis=1).mean() - np.linalg.norm(level[:, [0, 2]], axis=1).max()
        self.assertTrue(-10 < off < 20, off)

    def test_a_tails_edges_go_with_its_tip(self):
        """Two tails of 3 columns with a slit between them from row 4 on, 10 rows down, and a short strip beside them that
        ends at row 4. First by the root nearest the pinned line: of the second tail the inner column is the first one's
        down to row 6, the outer one the strip's down to row 5."""
        rows, wide = 10, 7
        at = lambda column, row: column * rows + row
        there = lambda column, row: 0 <= column < wide and 0 <= row < (5 if column == 6 else rows)
        chain, hang, adjacency = np.full(wide * rows, -1), np.zeros(wide * rows), [[] for _ in range(wide * rows)]
        for column in range(wide):
            for row in range(rows):
                if not there(column, row):
                    continue
                hang[at(column, row)] = row * 50.0
                chain[at(column, row)] = 0 if column < 3 or (column == 3 and row < 7) else 2 if column == 6 or (
                    column == 5 and row < 6) else 1
                near = [(column, row - 1), (column, row + 1)]
                near += [(o, row) for o in (column - 1, column + 1) if row < 4 or {o, column} not in ({2, 3}, {5, 6})]
                adjacency[at(column, row)] = [at(*o) for o in near if there(*o)]
        now = cloth._with_their_tips(chain, hang, adjacency)
        for row in range(rows):
            self.assertEqual([now[at(column, row)] for column in (0, 1, 2, 4)], [0, 0, 0, 1], row)
            if row >= 4:
                self.assertEqual([now[at(3, row)], now[at(5, row)]], [1, 1], row)
        self.assertEqual({now[at(6, row)] for row in range(5)}, {2})
        self.assertEqual({now[at(6, row)] for row in range(5, rows)}, {-1})

    def test_the_largest_weights_come_and_go_at_nothing(self):
        self.assertEqual(cloth._largest({1: 0.7, 2: 0.3}), [(1, 0.7), (2, 0.3)])
        a = dict(cloth._largest({1: 0.5, 2: 0.2, 3: 0.15, 4: 0.0751, 5: 0.0749}))
        b = dict(cloth._largest({1: 0.5, 2: 0.2, 3: 0.15, 4: 0.0749, 5: 0.0751}))
        for bone in range(1, 6):                 # (the fourth and fifth change places: hardly a weight moves)
            self.assertAlmostEqual(a.get(bone, 0.0), b.get(bone, 0.0), delta=0.001)
        self.assertEqual(a[1], 0.5)
        self.assertEqual(len(cloth._largest({n: 0.2 for n in range(5)})), 4)

    def test_long_cloth_parents_only_when_named(self):
        chains_ = [{'bones': [1, 2, 3]}, {'bones': [4, 5, 6, 7]}, {'bones': [8, 9, 10, 11], 'spring': {'flags': 1}}]
        names = ['cha:A', 'cha:B', 'cha:CHEST']
        self.assertEqual(cloth.long_cloth_parents(chains_, [0, 1, 1], names, {'links': 4}), [0, 1, 1])
        self.assertEqual(cloth.long_cloth_parents(chains_, [0, 1, 1], names, {'links': 4, 'parent': 'CHEST'}), [0, 2, 1])

    def test_hang_from_moves_long_chains_off_the_named_bones_only(self):
        chains_ = [{'bones': [1, 2]}, {'bones': [3, 4, 5, 6]}, {'bones': [7, 8, 9, 10]}, {'bones': [11, 12, 13, 14]}]
        names = ['cha:MUNE2_jnt', 'cha:KATA_0_R_jnt', 'cha:KATA_0_L_jnt', 'cha:UDE_R_jnt']
        spec = {'links': 4, 'from': ('KATA_0_R_jnt', 'KATA_0_L_jnt'), 'parent': 'MUNE2_jnt'}
        # the short chain on the arm's helper and the long one on the forearm stay; the long ones on the helper move
        self.assertEqual(cloth.hang_from(chains_, [1, 1, 2, 3], names, None), [1, 1, 2, 3])
        self.assertFalse(any(c.get('limb') for c in chains_))
        self.assertEqual(cloth.hang_from(chains_, [1, 1, 2, 3], names, spec), [1, 0, 0, 3])
        # (the moved ones keep an arm's treatment: not settled, no capsules, the template's limits)
        self.assertEqual([bool(c.get('limb')) for c in chains_], [False, True, True, False])

    def test_hair_last_keeps_each_kinds_order_and_renumbers_neighbours(self):
        a, b, c, d = ({'bones': [1], 'hair': True, 'neighbours': {1}}, {'bones': [2], 'hair': True, 'neighbours': {0}},
                      {'bones': [3], 'neighbours': {3}}, {'bones': [4], 'neighbours': {2}})
        out = cloth.hair_last([a, b, c, d])
        self.assertEqual([x['bones'] for x in out], [[3], [4], [1], [2]])
        self.assertEqual([x['neighbours'] for x in out], [{1}, {0}, {3}, {2}])
        self.assertIs(out[0], c)

    def test_swing_limits_follow_each_links_own_axes(self):
        spring = {'flags': 0x60, 'swing': {'back': (0.0, 0.0, -1.0), 'towards': 0.1, 'against': 0.04, 'across': 0.02}}
        # a link along -Y with its own Y facing back: back is its +Y, reached by a positive angle about Z
        frame = np.eye(4)
        frame[:3, :3] = np.stack([[0.0, -1.0, 0.0], [0.0, 0.0, -1.0], [1.0, 0.0, 0.0]], 1)
        y_up, y_down, z_up, z_down = cloth._swing_limits(spring, frame)['limits']
        self.assertAlmostEqual(z_up, 0.1)
        self.assertAlmostEqual(z_down, -0.04)
        self.assertAlmostEqual(y_up, 0.02)
        self.assertAlmostEqual(y_down, -0.02)
        # its Y facing sideways, its Z forward: back is its -Z, reached by a positive angle about Y
        frame[:3, :3] = np.stack([[0.0, -1.0, 0.0], [1.0, 0.0, 0.0], [0.0, 0.0, 1.0]], 1)
        y_up, y_down, z_up, z_down = cloth._swing_limits(spring, frame)['limits']
        self.assertAlmostEqual(y_up, 0.1)
        self.assertAlmostEqual(y_down, -0.04)
        self.assertAlmostEqual(z_up, 0.02)
        self.assertAlmostEqual(z_down, -0.02)

    def test_swing_limits_per_length(self):
        spring = {'flags': 0x60, 'swing': {'back': (0.0, 0.0, -1.0), 'towards': 0.1, 'against': 0.04, 'across': 0.02,
                                           'per': 100.0}}
        frame = np.eye(4)
        frame[:3, :3] = np.stack([[0.0, -1.0, 0.0], [0.0, 0.0, -1.0], [1.0, 0.0, 0.0]], 1)
        y_up, y_down, z_up, z_down = cloth._swing_limits(spring, frame, 250.0)['limits']
        self.assertAlmostEqual(z_up, 0.25)                      # a link 2.5 x 'per' long swings 2.5 x as far
        self.assertAlmostEqual(z_down, -0.1)
        self.assertAlmostEqual(y_up, 0.05)
        self.assertAlmostEqual(cloth._swing_limits(spring, frame)['limits'][2], 0.1)    # (no length: as given)
        del spring['swing']['per']
        self.assertAlmostEqual(cloth._swing_limits(spring, frame, 250.0)['limits'][2], 0.1)   # (no 'per': per link)

    def test_long_cloth_takes_the_definitions_spring(self):
        spec = {'links': 4, 'spring': {'flags': 0x60}}
        own = {'flags': 1}
        chains = [{'bones': [1, 2, 3, 4]}, {'bones': [5, 6]}, {'bones': [7, 8, 9, 10, 11], 'spring': own}]
        cloth.long_cloth(chains, spec)
        self.assertIs(chains[0]['spring'], spec['spring'])
        self.assertNotIn('spring', chains[1])
        self.assertIs(chains[2]['spring'], own)

    def test_a_cloths_own_spring_and_body_parent(self):
        k, drawn = model(self.asset)
        k['bones'] = dict(names=['BASE', 'Hip', 'OPT1_bustL'], parents=[-1, 0, 1],
                          world=np.concatenate([k['bones']['world'], k['bones']['world'][1:]]))
        k['prims'][0]['joints'][:, 0] = 2                                  # (skinned to a bone the game swings)
        own = dict(flags=0x60, parameters=(20.0, 70.0, 40.0), limits=(1.0, -1.0, 1.5, -1.5), last=0.2)
        made = cloth.rig(k, [dict(part='bdu', asset=self.asset, vertices=drawn, name='skirt', spring=own)],
                         log=lambda s: None)
        self.assertEqual({c['parent'] for c in made}, {2})
        self.assertTrue(all(c['spring'] is own for c in made))
        k, drawn = model(self.asset)
        k['bones'] = dict(names=['BASE', 'Hip', 'OPT1_bustL'], parents=[-1, 0, 1],
                          world=np.concatenate([k['bones']['world'], k['bones']['world'][1:]]))
        k['prims'][0]['joints'][:, 0] = 2
        made = cloth.rig(k, [dict(part='bdu', asset=self.asset, vertices=drawn, name='skirt', body_parent=True)],
                         log=lambda s: None)
        self.assertEqual({c['parent'] for c in made}, {1})                 # (Hip, not the bust)
        self.assertNotIn('spring', made[0])
        self.assertNotIn('spring', self.made[0])                          # (none of its own: Tekken 7's cloth)

    def test_never_onto_a_chain_of_the_other_leg(self):
        """A skirt hung from the left thigh (its pinned ring skinned to it): its vertices skinned to the right thigh
        alone stay skinned to it (they would join the legs, as Miary Zo's ankle boards did), those skinned to both
        thighs or to the hips go on the chains."""
        k, drawn = model(self.asset)
        world = np.tile(np.eye(4), (4, 1, 1))
        world[1:, :3, 3] = (0, 1100, 0)
        k['bones'] = dict(names=['BASE', 'Hip', 'L_UpLeg', 'R_UpLeg'], parents=[-1, 0, 1, 1], world=world)
        s = k['prims'][0]
        sim, x = self.asset.max_distance, cloth._points(self.asset.vertices)[:, 0]
        s['joints'][drawn[sim == 0], 0] = 2                                 # (the ring: the chains hang from L_UpLeg)
        right = drawn[(sim >= 30) & (x < -5)]
        both = drawn[(sim >= 30) & (np.abs(x) <= 5)]
        s['joints'][right, 0] = 3
        s['joints'][both, 0], s['joints'][both, 1] = 3, 2
        s['weights'][both, 0], s['weights'][both, 1] = 0.5, 0.5
        lines = []
        made = cloth.rig(k, [dict(part='bdu', asset=self.asset, vertices=drawn, name='skirt')], log=lines.append)
        self.assertEqual({c['parent'] for c in made}, {2})
        first = min(b for c in made for b in c['bones'])
        on_chains = np.where(s['joints'] >= first, s['weights'], 0).sum(1)
        self.assertTrue(len(right) and (on_chains[right] == 0).all())
        self.assertTrue((s['joints'][right, 0] == 3).all())
        self.assertTrue(len(both) and (on_chains[both] > 0.99).all())
        self.assertTrue((on_chains[drawn[(sim >= 30) & (x > 5)]] > 0.99).all())
        self.assertTrue(any('%d vertices left skinned to their own arm or leg' % len(right) in l for l in lines))

    def _legged(self, **options):
        """The skirt with its pinned ring on the hips, its left half (x > 0) skinned below it to the left thigh, its
        right half to the right one; -> rig()'s chains, k, the drawn vertices."""
        k, drawn = model(self.asset)
        world = np.tile(np.eye(4), (4, 1, 1))
        world[1:, :3, 3] = (0, 1100, 0)
        k['bones'] = dict(names=['BASE', 'Hip', 'L_UpLeg', 'R_UpLeg'], parents=[-1, 0, 1, 1], world=world)
        s = k['prims'][0]
        free, x = self.asset.max_distance > 0, cloth._points(self.asset.vertices)[:, 0]
        s['joints'][drawn[free & (x > 0)], 0] = 2
        s['joints'][drawn[free & (x < 0)], 0] = 3
        made = cloth.rig(k, [dict(part='bdu', asset=self.asset, vertices=drawn, name='skirt', **options)],
                         log=lambda s: None)
        return made, k, drawn

    def test_a_cloth_skinned_to_a_thigh_hangs_from_it(self):
        """Tekken 8 skins Miary Zo's sarong below her hip to her left thigh alone: hung from the hips, her stance
        turned the thigh into the cloth's rest."""
        made, _, _ = self._legged(leg_parent=True, leg_moves=True)
        parents = {c['parent'] for c in made}
        self.assertEqual(parents, {2, 3})                                  # (each half from its own thigh)
        for c in made:
            self.assertEqual(c['leg'], 'L' if c['parent'] == 2 else 'R')
        made, _, _ = self._legged()
        self.assertEqual({c['parent'] for c in made}, {1})                 # (without it: the hips, as Tekken 7's)
        self.assertNotIn('leg', made[0])

    def test_held_by_no_leg_it_stays_on_the_hips(self):
        """Skinned to the hips (Reina's jacket), or half and half to both thighs: no leg holds it."""
        k, drawn = model(self.asset)
        world = np.tile(np.eye(4), (4, 1, 1))
        world[1:, :3, 3] = (0, 1100, 0)
        k['bones'] = dict(names=['BASE', 'Hip', 'L_UpLeg', 'R_UpLeg'], parents=[-1, 0, 1, 1], world=world)
        s = k['prims'][0]
        free = drawn[self.asset.max_distance > 0]
        s['joints'][free, 0], s['joints'][free, 1], s['joints'][free, 2] = 1, 2, 3
        s['weights'][free, 0], s['weights'][free, 1], s['weights'][free, 2] = 0.2, 0.4, 0.4
        made = cloth.rig(k, [dict(part='bdu', asset=self.asset, vertices=drawn, name='skirt', leg_parent=True)],
                         log=lambda s: None)
        self.assertEqual({c['parent'] for c in made}, {1})

    def test_hung_from_a_thigh_it_keeps_its_own_weights_longer(self):
        """The chain's root rides the thigh: a vertex a link below the waist is still on the chain, one 80 mm below it
        (past BLEND, within LEG_BLEND) keeps its own weights in part."""
        def on_chains(k, drawn, made):
            s = k['prims'][0]
            first = min(b for c in made for b in c['bones'])
            return np.where(s['joints'] >= first, s['weights'], 0).sum(1)[drawn]
        made, k, drawn = self._legged(leg_parent=True)
        hung = on_chains(k, drawn, made)
        made, k, drawn = self._legged()
        plain = on_chains(k, drawn, made)
        row = self.asset.max_distance.astype(int) // 10                    # (10 cm a row, 80 mm apart)
        self.assertTrue((plain[row == 1] > 0.99).all())
        self.assertAlmostEqual(float(np.median(hung[row == 1])), 81.0 / cloth.LEG_BLEND, delta=0.07)
        x = cloth._points(self.asset.vertices)[:, 0]
        self.assertTrue((hung[(row >= 3) & (np.abs(x) > 100)] > 0.99).all())
        self.assertTrue((hung[row == 0] == 0).all() and (plain[row == 0] == 0).all())

    def test_limbs(self):
        names = ['BASE', 'Hip', 'L_UpLeg', 'L_Leg', 'sim_ankle_board', 'R_UpLeg', 'Spine1', 'R_Arm', 'R_Hand']
        k = {'bones': dict(names=names, parents=[-1, 0, 1, 2, 3, 1, 1, 6, 7])}
        got = [cloth._limb(k, i) for i in range(len(names))]
        self.assertEqual(got, [None, None, ('leg', 'L'), ('leg', 'L'), ('leg', 'L'), ('leg', 'R'), None,
                               ('arm', 'R'), ('arm', 'R')])

    def test_spring_entries_pairs_and_links(self):
        with mock.patch.object(cloth, 'CLOSE', np.inf):                        # (this skirt hangs wide)
            sp, made, names = springs_of(self.k, self.made)
        self.assertEqual(len(sp['entries']), sum(map(len, made)))
        tops = {cloth.OPT_FIRST + sum(map(len, made[:c])) for c in range(len(made))}
        bones = [names[b][4:-4] for b, _, _ in sp['capsules']]                 # (a skirt all round the legs:)
        leg = [c for c, b in enumerate(bones) if b[:4] in ('MOMO', 'HIZA')]
        shins, knees = {c for c in leg[:4] if bones[c].startswith('HIZA')}, set(leg[4:6])
        self.assertEqual({bones[c] for c in knees}, {'HIZA_R', 'HIZA_L'})
        for n in tops:                                                        # (the top bone's end: the next's joint)
            touched, below = ({c for m, c in sp['pairs'] if m == number} for number in (n, n + 1))
            self.assertLessEqual(touched, below)
            self.assertFalse(touched & shins)
            self.assertIn(len(touched & set(leg)), (4, 6))                     # (thighs, knees; the seats behind)
            self.assertIn(len(below & set(leg)), (6, 8))
        for c in leg[:6]:                                                     # (a bone touches a limb's one of three)
            self.assertTrue({n for n, cap in sp['pairs'] if cap > leg[5] and bones[cap] == bones[c]})
        for n, j, _, limits in sp['entries']:
            self.assertEqual(limits[0], cloth.OUTWARD_BELOW if j else cloth.OUTWARD_TOP)
        self.assertTrue(sp['links'])
        self.assertTrue(sp['pairs'])
        self.assertGreaterEqual(len(sp['capsules']), 5)                       # (a made-up body: no hips)
        caps = {names[b]: size for b, _, size in sp['capsules'][::-1]}
        self.assertGreater(caps['cha:MOMO_R_jnt'][1], cloth.LEG_MARGIN)          # round the thigh: its radius and more
        self.assertEqual({j for _, _, j in sp['links']}, set(range(min(map(len, made)))))


class Hair(unittest.TestCase):
    """What of Tekken 8's hair swings (rig 'hair'): its own spring entries, no capsules."""

    def setUp(self):
        self.asset = skirt()
        self.k, self.drawn = model(self.asset)

    def test_rig_marks_the_hairs_chains_and_leaves_out_what_makes_none(self):
        lines = []
        made = cloth.rig(self.k, [dict(part='har', asset=self.asset, vertices=self.drawn, name='hair', hair=True),
                                  dict(part='har', asset=skirt(rows=2), vertices=np.zeros(0, np.int64), name='short',
                                       hair=True)], log=lines.append)
        self.assertGreaterEqual(len(made), 6)
        self.assertTrue(all(c.get('hair') for c in made))
        self.assertEqual([x.split(':')[0].strip() for x in lines], ['hair'])     # (no line for a cloth making none)
        k, drawn = model(self.asset)
        self.assertNotIn('hair', cloth.rig(k, [dict(part='bdu', asset=self.asset, vertices=drawn, name='skirt')],
                                           log=lambda s: None)[0])

    def test_hair_has_its_own_entries_and_touches_no_capsule(self):
        made = cloth.rig(self.k, [dict(part='bdu', asset=self.asset, vertices=self.drawn, name='skirt')],
                         log=lambda s: None)
        own = dict(flags=0x60, parameters=(20.0, 70.0, 20.0), limits=(0.6, -0.6, 1.2, -0.05), last=0.2)
        mixed = [dict(c, hair=True, spring=own) if i % 2 else c for i, c in enumerate(made)]
        sp, bones, names = springs_of(self.k, mixed)
        number = {i: int(names[i].split('_')[0][7:]) for chain in bones for i in chain}
        hair = {number[i] for c, chain in zip(mixed, bones) if c.get('hair') for i in chain}
        rest = {number[i] for c, chain in zip(mixed, bones) if not c.get('hair') for i in chain}
        self.assertEqual({e[0] for e in sp['entries']}, hair | rest)               # (every bone has its entry ..
        self.assertTrue(all(e[3] is own for e in sp['entries'] if e[0] in hair))   # .. the hair's its own)
        self.assertFalse({n for n, _ in sp['pairs']} & hair)                       # (no pairs for the hair)
        self.assertTrue({n for n, _ in sp['pairs']} & rest)
        world = np.tile(np.eye(4), (3, 1, 1))                     # a chain 130 mm behind the chest ..
        world[:, :3, 3] = [(0, 1200.0 - 60 * j, -130.0) for j in range(3)]
        n = len(self.k['bones']['world'])
        k = dict(self.k, bones=dict(self.k['bones'], world=np.concatenate([self.k['bones']['world'], world])))
        back = dict(part='har', bones=[n, n + 1, n + 2], neighbours=set(), parent=0)
        sizes = lambda sp: [tuple(np.round(c[2], 3)) for c in sp['capsules']]
        plain, _, _ = springs_of(k, made)
        cloth_, _, _ = springs_of(k, made + [back])
        hair_, _, _ = springs_of(k, made + [dict(back, hair=True, spring=own)])
        self.assertNotEqual(sizes(cloth_), sizes(plain))                 # .. as cloth it fits the chest's capsule,
        self.assertEqual(sizes(hair_), sizes(plain))                     # as hair not
        self.assertEqual(len(hair_['pairs']), len(plain['pairs']))
        self.assertGreater(len(cloth_['pairs']), len(plain['pairs']))
        self.assertEqual(len(hair_['entries']), len(plain['entries']) + 3)


def entry(number, pairs=0, links=0):
    e = bytearray(cloth.MOP_ENTRY)
    struct.pack_into('>I11f', e, 0, number, 30, 10, 70, 200, .05, -.05, .2, -.04, 1, 1, .05)
    struct.pack_into('>III', e, 0x30, 0x60, pairs, links)
    return bytes(e)


def mop(entries, capsules=(), tail=b''):
    return (struct.pack('>f', 5.0) + bytes(28) + struct.pack('>I', len(entries)) + bytes(12) + b''.join(entries)
            + struct.pack('>I', len(capsules)) + bytes(12) + b''.join(capsules) + tail)


class SpringFile(unittest.TestCase):
    def template(self):
        caps = [struct.pack('>II', 1, b) + bytes(cloth.MOP_CAPSULE - 8) for b in (26, 25, 52, 56)]
        return mop([entry(cloth.TEMPLATE_FIRST + j) for j in range(cloth.TEMPLATE_LINKS)], caps)

    def test_pairs_before_links_and_capsules_numbered_after_the_old(self):
        old_pair = struct.pack('>II8x', 7, 0)
        old_link = struct.pack('>IIff36x', 7, 8, 0.8, 50.0)
        old = mop([entry(7, 1, 1), entry(8)], [struct.pack('>II', 1, 73) + bytes(cloth.MOP_CAPSULE - 8)],
                  old_pair + old_link)
        sp = dict(entries=[(400, 0, 210.0, None), (401, 1, 190.0, (cloth.OUTWARD, None)), (402, 0, 210.0, None),
                           (403, 1, 190.0, (cloth.OUTWARD, cloth.DRAPED_INWARD))],
                  capsules=[(3, (50.0, 0, 0), (100.0, 150, 120)), (14, (200.0, 0, 0), (240.0, 130, 110)),
                            (17, (200.0, 0, 0), (240.0, 130, 110))],
                  pairs=[(401, 2)], links=[(400, 402, 0), (401, 403, 1)])
        out = cloth.spring_file(old, self.template(), sp)
        entries, capsules, pairs, links, rest = cloth.parse(out)
        self.assertEqual(len(entries), 6)
        self.assertEqual(len(capsules), 4)
        self.assertEqual(struct.unpack_from('>II', capsules[3]), (1, 17))
        self.assertEqual(struct.unpack_from('>3f', capsules[3], 32), (200.0, 0.0, 0.0))
        self.assertEqual(struct.unpack_from('>3f', capsules[3], 48), (240.0, 130.0, 110.0))
        self.assertEqual(rest, b'')
        self.assertEqual(pairs, old_pair + struct.pack('>II8x', 401, 1 + 2))
        self.assertEqual(links[:cloth.MOP_LINK], old_link)
        a, b, stiffness, value = struct.unpack_from('>IIff', links, cloth.MOP_LINK * 2)
        self.assertEqual((a, b, value), (401, 403, 80.0))
        self.assertAlmostEqual(stiffness, 0.8, 6)
        e = {struct.unpack_from('>I', x)[0]: x for x in entries}
        self.assertEqual(struct.unpack_from('>II', e[400], 0x34), (0, 1))
        self.assertEqual(struct.unpack_from('>II', e[401], 0x34), (1, 1))
        self.assertAlmostEqual(struct.unpack_from('>f', e[401], 16)[0], 190.0, 3)
        np.testing.assert_allclose(struct.unpack_from('>4f', e[401], 20), (.05, -.05, cloth.OUTWARD, -.04),
                                   atol=1e-6)                                  # (only the outward limit wider)
        np.testing.assert_allclose(struct.unpack_from('>4f', e[403], 20), (.05, -.05, cloth.OUTWARD,
                                                                          -cloth.DRAPED_INWARD), atol=1e-6)
        np.testing.assert_allclose(struct.unpack_from('>4f', e[400], 20), (.05, -.05, .2, -.04), atol=1e-6)

    def test_a_chains_own_spring_entry(self):
        own = dict(flags=0x60, parameters=(20.0, 70.0, 40.0), limits=(1.05, -1.05, 1.57, -1.57), last=0.2)
        out = cloth.spring_file(mop([]), self.template(), dict(entries=[(400, 0, 80.0, own), (401, 1, 24.0, None)],
                                                                capsules=[], pairs=[], links=[]))
        entries = cloth.parse(out)[0]
        e = struct.unpack('>I11fI', entries[0][:0x34])
        np.testing.assert_allclose(e[1:12], (20, 70, 40, 80, 1.05, -1.05, 1.57, -1.57, 1, 1, 0.2), atol=1e-6)
        self.assertEqual(e[12], 0x60)
        self.assertEqual(entries[1], cloth.parse(cloth.spring_file(                        # (the other: Lars's)
            mop([]), self.template(), dict(entries=[(401, 1, 24.0, None)], capsules=[], pairs=[], links=[])))[0][0])

    def test_hair_entries_keep_the_cloth_pairs_and_links(self):
        cl = cloth.spring_file(mop([]), self.template(), dict(entries=[(400, 0, 200.0, None), (401, 1, 200.0, None)],
                                                               capsules=[(3, (0, 0, 0), (100, 100, 100))],
                                                               pairs=[(401, 0)], links=[]))
        lili = mop([entry(160)], [struct.pack('>II', 1, 73) + bytes(cloth.MOP_CAPSULE - 8)])
        out = chains.spring_file(cl, lili, [800], template=160, links=False)
        entries, capsules, pairs, links, rest = cloth.parse(out)
        self.assertEqual(len(entries), 3)
        self.assertEqual(pairs, struct.pack('>II8x', 401, 0))
        self.assertEqual(rest, b'')


class Drape(unittest.TestCase):
    def test_flowing_chain_hangs_hanging_one_stays(self):
        body = np.array([[0.0, 0.0, 0.0]])
        normals = np.array([[0.0, 0.0, 1.0]])
        flowing = np.array([[0, 1400, 300], [0, 1250, 150], [0, 1100, 0.0]])           # 45 degrees behind
        dirs = cloth._drape(flowing + [0, 0, 500], body, normals)
        self.assertIsNotNone(dirs)
        for d in dirs:
            self.assertLess(np.degrees(np.arccos(-d[1])), np.degrees(cloth.HANG) + 0.1)
        hanging = np.array([[0, 1400, 0], [30, 1200, 0], [60, 1000, 0.0]])            # 8.5 degrees out
        self.assertIsNone(cloth._drape(hanging + [0, 0, 500], body, normals))

    def test_kept_outside_the_body(self):
        body = np.array([[0.0, y, 0.0] for y in range(0, 1500, 20)])
        normals = np.tile([0.0, 0.0, 1.0], (len(body), 1))
        flowing = np.array([[0, 1400, 10], [0, 1300, -90], [0, 1200, -190.0]])        # flowing into the body
        dirs = cloth._drape(flowing, body, normals)
        p = flowing[0].copy()
        for i, d in enumerate(dirs):
            p = p + np.linalg.norm(flowing[i + 1] - flowing[i]) * d
            self.assertGreater(p[2], cloth.MARGIN - 1)

    def _sleeve(self, bone=4, **options):
        """A made-up sleeve: a tube round the right forearm (T7 bone R_ForeArm, along -X 1300 mm up), pinned at the
        elbow and modelled along the arm to the wrist, all of it skinned to bone (4: the forearm, 2: the chest);
        -> rig()'s chains, k, the drawn vertices, their positions before, the log."""
        rows, around = 6, 12
        v, md = [], []
        for r in range(rows):
            for a in range(around):
                t = 2 * np.pi * a / around
                v.append((-30.0 - 6.0 * r, 6.0 * np.cos(t), 130.0 + 6.0 * np.sin(t)))
                md.append(0.0 if r == 0 else 3.0 * r)
        tris = []
        for r in range(rows - 1):
            for a in range(around):
                i, j = r * around + a, r * around + (a + 1) % around
                tris += [(i, j, i + around), (j, j + around, i + around)]
        asset = types.SimpleNamespace(vertices=np.array(v), max_distance=np.array(md), triangles=np.array(tris),
                                      bone_names=['R_ForeArm'], bones=np.zeros((len(v), 4), np.int64),
                                      weights=np.tile([1.0, 0, 0, 0], (len(v), 1)))
        k, drawn = model(asset)
        world = np.tile(np.eye(4), (5, 1, 1))
        world[1, :3, 3], world[2, :3, 3] = (0, 1100, 0), (0, 1400, 0)
        world[3, :3, 3], world[4, :3, 3] = (-150, 1300, 0), (-300, 1300, 0)
        k['bones'] = dict(names=['BASE', 'Hip', 'Spine2', 'R_Arm', 'R_ForeArm'], parents=[-1, 0, 1, 2, 3],
                          world=world)
        k['prims'][0]['joints'][drawn, 0] = bone
        before = k['prims'][0]['pos'][drawn].copy()
        lines = []
        made = cloth.rig(k, [dict(part='bdu', asset=asset, vertices=drawn, name='coat', **options)], log=lines.append)
        return made, k, drawn, before, lines

    def test_sleeves_keep_the_shape_they_were_modelled_in(self):
        """Katarina's coat sleeves: chains hung from a forearm, modelled along it. Draped (the default) they hang
        down from the elbow in the T-pose and stand out sideways from arms lowered; 'sleeves' naming the forearm
        leaves them along the arm, their vertices where they were."""
        made, k, drawn, before, lines = self._sleeve()
        self.assertEqual({c['parent'] for c in made}, {4})
        self.assertTrue(any('cloth modelled flowing' in l for l in lines))
        self.assertGreater(np.abs(k['prims'][0]['pos'][drawn] - before).max(), 50.0)
        made, k, drawn, before, lines = self._sleeve(sleeves=('UDE_R_jnt',))
        self.assertEqual({c['parent'] for c in made}, {4})
        self.assertFalse(any('cloth modelled flowing' in l for l in lines))
        np.testing.assert_array_equal(k['prims'][0]['pos'][drawn], before)
        for c in made:                                                     # (each link along the arm, -X)
            w = k['bones']['world'][c['bones']]
            self.assertLess(np.abs(w[-1, 1, 3] - w[0, 1, 3]), 5.0)
            self.assertLess(w[-1, 0, 3], w[0, 0, 3] - 20.0)

    def test_sleeves_leave_cloth_hung_from_the_body_draped(self):
        """'sleeves' is about chains hung from the joints it names: the same tube skinned to the chest, or to the
        forearm with only the upper arm named, is draped as before."""
        made, k, drawn, before, lines = self._sleeve(bone=2, sleeves=('UDE_R_jnt',))
        self.assertEqual({c['parent'] for c in made}, {2})
        self.assertTrue(any('cloth modelled flowing' in l for l in lines))
        self.assertGreater(np.abs(k['prims'][0]['pos'][drawn] - before).max(), 50.0)
        made, k, drawn, before, lines = self._sleeve(sleeves=('KATA_0_R_jnt',))
        self.assertEqual({c['parent'] for c in made}, {4})
        self.assertTrue(any('cloth modelled flowing' in l for l in lines))


def skeleton():
    """A made-up TTT2 skeleton: the 22 body bones in the game's order, every local frame the world's but the legs'
    (local X down them, as the game's)."""
    from ttt2char.ttt2 import bone
    rows = [('HARA_ROT1', -1, (0, 1100, 0)), ('MUNE1_jnt', 0, (0, 0, 0)), ('MUNE2_jnt', 1, (0, 150, 0)),
            ('KOSHI_jnt', 0, (0, 0, 0)), ('KUBI_jnt', 2, (0, 250, 0)), ('ATAMA_jnt', 4, (0, 100, 0)),
            ('SAKOTSU_R_jnt', 2, (-100, 200, 0)), ('KATA_R_jnt', 6, (-100, 0, 0)), ('UDE_R_jnt', 7, (-300, 0, 0)),
            ('TE_R_jnt', 8, (-250, 0, 0)), ('SAKOTSU_L_jnt', 2, (100, 200, 0)), ('KATA_L_jnt', 10, (100, 0, 0)),
            ('UDE_L_jnt', 11, (300, 0, 0)), ('TE_L_jnt', 12, (250, 0, 0)), ('MOMO_R_jnt', 3, (-100, -100, 0)),
            ('HIZA_R_jnt', 14, (450, 0, 0)), ('ASHI_R_jnt', 15, (450, 0, 0)), ('MOMO_L_jnt', 3, (100, -100, 0)),
            ('HIZA_L_jnt', 17, (450, 0, 0)), ('ASHI_L_jnt', 18, (450, 0, 0)), ('TSUMASAKI_R_jnt', 16, (0, 0, 0)),
            ('TSUMASAKI_L_jnt', 19, (0, 0, 0))]
    down = bone.euler_xyz_from_matrix(np.array([[0, 1, 0], [-1, 0, 0], [0, 0, 1.0]]))     # local X -> world -Y
    r = [down if n.startswith('MOMO') else np.zeros(3) for n, _, _ in rows]
    return dict(names=['cha:' + n for n, _, _ in rows], parent=[p for _, p, _ in rows],
                t=np.array([t for _, _, t in rows], float), r=np.array(r))


def legs_and_trunk():
    """Body vertices (mm): legs 70 mm thick round x = +-100, a trunk 120 mm thick."""
    ring = np.linspace(0, 2 * np.pi, 12, endpoint=False)
    legs = [(x + 70 * np.cos(t), y, 70 * np.sin(t)) for x in (-100, 100) for y in range(150, 1000, 25) for t in ring]
    trunk = [(120 * np.cos(t), y, 120 * np.sin(t)) for y in range(1000, 1500, 25) for t in ring]
    return np.array(legs + trunk, float)


class Settle(unittest.TestCase):
    def test_cloth_rests_outside_a_thigh_that_stands_forward(self):
        from ttt2char.ttt2 import animation, bone
        asset = skirt(radius=17.0)
        k, drawn = model(asset)
        made = cloth.rig(k, [dict(part='bdu', asset=asset, vertices=drawn, name='skirt')], log=lambda s: None)
        skel = skeleton()
        values = np.zeros((len(animation.BODY_BONES), 3), np.float32)
        for c, b in enumerate(animation.BODY_BONES):
            if b >= 0:
                values[c] = skel['r'][b]
        values[1] = (0, 1100, 0)
        forward = np.radians(40.0)                                             # the left thigh: knee forward (+z)
        tilt = np.array([[1, 0, 0], [0, np.cos(forward), np.sin(forward)], [0, -np.sin(forward), np.cos(forward)]])
        values[animation.BODY_BONES.index(17)] = bone.euler_xyz_from_matrix(
            tilt @ bone.matrix_from_euler_xyz(skel['r'][17]))
        still = (values, animation.RAW)
        posed = cloth.pose(skel, still)
        self.assertGreater(posed[18][2, 3], 250)                               # (the left knee stands forward)
        before = k['bones']['world'].copy()
        pos = k['prims'][0]['pos'].copy()
        body = legs_and_trunk()
        legs = [c for c in cloth.capsules(skel, body) if skel['names'][c[0]][4:8] in ('MOMO', 'HIZA')]
        to_pose = posed[3] @ np.linalg.inv(bone.world_matrices(skel)[3])

        def outside(world, b, t=1.0):
            p, up = (to_pose @ world[b])[:3, 3], (to_pose @ world[b - 1])[:3, 3]
            p = up + t * (p - up)
            return min(np.linalg.norm(((p - posed[at][:3, 3]) @ posed[at][:3, :3] - offset) /
                                      (size + cloth.SETTLE_MARGIN)) for at, offset, size in legs)
        hit = [c for c in made if min(outside(before, b, t) for b in c['bones'][1:] for t in cloth.SETTLE_ALONG) < 1]
        free = [c for c in made if c not in hit]
        self.assertTrue(hit and free)
        turned, moved = cloth.settle(k, made, skel, [3] * len(made), still, body)
        self.assertGreater(turned, 0)
        self.assertGreater(moved, 0)
        world = k['bones']['world']
        for chain in made:
            for b in chain['bones'][1:]:
                for t in cloth.SETTLE_ALONG:
                    self.assertGreater(outside(world, b, t), 0.99)             # outside the leg, standing
        self.assertTrue(all(c.get('draped') for c in hit))
        self.assertFalse(any(c.get('draped') for c in free))
        for c in hit:                                                          # turned off it, at rest too
            self.assertGreater(max(np.linalg.norm(world[b][:3, 3] - before[b][:3, 3]) for b in c['bones']), 1)
        for c in free:                                                         # clear of it: untouched
            np.testing.assert_allclose(world[c['bones'][-1]], before[c['bones'][-1]])
        self.assertTrue(np.any(np.abs(k['prims'][0]['pos'] - pos) > 20))     # its vertices followed
        np.testing.assert_allclose(k['prims'][0]['pos'][len(drawn):], pos[len(drawn):])   # the body did not
        far, _ = model(asset)                                                  # (as far off it as a definition says)
        there = cloth.rig(far, [dict(part='bdu', asset=asset, vertices=drawn, name='skirt')], log=lambda s: None)
        cloth.settle(far, there, skel, [3] * len(there), still, body, 40.0)
        b = min((b for c in hit for b in c['bones'][1:]), key=lambda b: outside(before, b))
        self.assertGreater(outside(far['bones']['world'], b), outside(world, b) + 0.1)


class Capsules(unittest.TestCase):
    def springs(self, x, leg=None, top=-300, body=None, z=0, parent=3, rules=None, **marks):
        """cloth.springs of a chain beside the left shin, `x` mm from the skeleton's middle -> its result, the
        skeleton."""
        skel = skeleton()
        n = len(skel['names'])
        places = np.array([(x, top, z), (0, -150, 0), (0, -250, 0)], float)    # (hung from KOSHI: y 800, 650, 400)
        skel = dict(names=skel['names'] + ['cha:OPT%d_cloth0_0_%d' % (400 + j, j) for j in range(3)],
                    parent=skel['parent'] + [parent, n, n + 1], t=np.concatenate([skel['t'], places]),
                    r=np.concatenate([skel['r'], np.zeros((3, 3))]))
        chain = dict(part='bdf', bones=[0, 1, 2], neighbours=set(), parent=parent, **marks)
        if leg:
            chain['leg'] = leg
        return cloth.springs(skel, [[n, n + 1, n + 2]], [chain], legs_and_trunk() if body is None else body,
                             **({'rules': rules} if rules else {})), skel

    def hung(self, *args, **options):
        """springs()'s capsules -> {capsule's bone: sizes}, the knees' as 'knee R', 'knee L'; the skeleton."""
        out, skel = self.springs(*args, **options)
        sizes = {}
        for b, offset, size in out['capsules']:
            name = skel['names'][b][4:]
            kind = 'knee ' + name[5] if name.startswith('HIZA') and not np.any(offset) else name
            sizes.setdefault(kind, size)
        return sizes, skel

    def test_the_knees(self):
        """An ellipsoid at each knee, forward as thick as the thigh, taller and wider, whether cloth rests inside or
        far outside it, and not for cloth hung from that leg."""
        thigh = {skeleton()['names'][b][4:]: size for b, _, size in cloth.capsules(skeleton(), legs_and_trunk())}
        along, forward, across = cloth.KNEE
        for x in (150, 400):
            sizes, _ = self.hung(x)
            np.testing.assert_allclose(sizes['knee L'] / min(thigh['MOMO_L_jnt'][1:]), [along, across, forward])
        self.assertNotIn('knee L', self.hung(250, 'L')[0])
        self.assertIn('knee R', self.hung(250, 'L')[0])

    def test_a_legs_capsule_from_beyond_it(self):
        """For cloth hanging before or behind the legs a limb's capsule has its middle on the leg's far side: its
        surface toward the cloth stays where and as curved as it was, and what is beside the leg goes toward the cloth
        out of it, not aside."""
        skel = skeleton()
        world = bone.world_matrices(skel)
        caps = cloth.capsules(skel, legs_and_trunk())
        for cap in [c for c in caps if skel['names'][c[0]][4:8] in ('MOMO', 'HIZA')] + cloth.knees(skel, caps):
            for side in (1, -1):
                b, offset, size = cloth.beyond(skel, cap, side)
                moved = offset - cap[1]
                ahead = int(np.abs(moved).argmax())
                self.assertLess(side * moved[ahead] * world[b][2, ahead], 0)
                self.assertAlmostEqual(abs(moved[ahead]), cloth.ACROSS_LEG * cap[2][ahead])
                self.assertAlmostEqual(size[ahead] - abs(moved[ahead]), cap[2][ahead])
                for axis in (0, 3 - ahead):                 # (how far the surface has gone back a fifth of the way)
                    was, now = (z[ahead] * (1 - np.sqrt(1 - (cap[2][axis] / 5 / z[axis]) ** 2)) for z in (cap[2], size))
                    self.assertAlmostEqual(now / was, 1, delta=0.02)

    def test_who_hangs_before_and_who_behind(self):
        """A chain before the legs touches their capsules from beyond them, one behind too and the seats as well, one
        beside them and one hung from a leg their own."""
        def middles(z, leg=None):
            sp, skel = self.springs(150, leg, z=z)
            touched = {c for _, c in sp['pairs']}
            return [np.sign((o * bone.world_matrices(skel)[b][2, :3]).sum().round(3)) for c, (b, o, _) in
                    enumerate(sp['capsules']) if c in touched and 'HIZA' in skel['names'][b]], len(sp['capsules'])
        beside, few = middles(0)
        self.assertEqual(set(beside), {0})
        before, more = middles(100)
        self.assertEqual(set(before), {-1})
        behind, most = middles(-100)
        self.assertEqual(set(behind), {1})
        self.assertEqual((more - few, most - few), (6, 8))
        self.assertNotIn(-1, middles(100, 'L')[0])

    def test_only_close_cloth(self):
        """Cloth hanging wide of the legs keeps their own capsules and swings as before, each piece by itself: thicker
        ones blow a wide coat up."""
        sp, skel = self.springs(150, z=100)
        with mock.patch.object(cloth, 'CLOSE', 0.0):
            wide, _ = self.springs(150, z=100)
        self.assertEqual([e[3][0] for e in wide['entries']], [cloth.OUTWARD] * 3)
        more = sp['capsules'][len(wide['capsules']):]
        self.assertEqual({skel['names'][b][4:8] for b, _, _ in more}, {'MOMO', 'HIZA'})
        body = legs_and_trunk()
        n = len(skel['names']) - 3
        chains, made = [dict(part='bdf'), dict(part='bdl')], [[n, n + 1, n + 2], [n]]
        self.assertEqual(set(cloth.close(skel, made, chains, body)), {n, n + 1, n + 2})
        self.assertEqual(set(cloth.close(skel, made[::-1], chains, body)), {n, n + 1, n + 2})
        self.assertEqual(cloth.close(skel, made, chains, body + [0, 0, 5000.0]), {})
        skel['parent'][n] = skel['names'].index('cha:MOMO_L_jnt')              # (hung from a thigh: goes with it)
        self.assertEqual(cloth.close(skel, made, chains, body), {})
        skel['parent'][n] = skel['names'].index('cha:MUNE2_jnt')               # (from the chest: a scarf's end)
        self.assertEqual(cloth.close(skel, made, chains, body), {})

    def test_the_chest_grows_to_no_cloth_hung_from_the_hips(self):
        """A chain from the waist down. Hung from the chest, the belly's capsule reaches it; hung from the hips it stays
        the body's: the chest turns against them and would throw the cloth up."""
        belly = 'MUNE1_jnt'
        hips, skel = self.hung(250, top=150)
        fitted = {skel['names'][b][4:]: size for b, _, size in cloth.capsules(skel, legs_and_trunk())}
        np.testing.assert_allclose(hips[belly], fitted[belly])
        self.assertGreater(self.hung(250, top=0, parent=2)[0][belly][1], 1.2 * fitted[belly][1])

    def test_a_coat_past_the_hips_stays_on_the_belt(self):
        """Its links from the waist to the hips' joints do not swing in."""
        inward = [e[3][1] for e in self.springs(200, top=100, past_hips=True)[0]['entries']]
        self.assertEqual(inward, [0.0, 0.0, None])
        self.assertEqual([e[3][1] for e in self.springs(200, top=100)[0]['entries']], [None] * 3)

    def test_cloth_that_ends_above_the_middle_of_the_thighs(self):
        """A short jacket keeps out of the legs' own capsules and swings as wide cloth does: no thicker ones from
        beyond them, no seats, and its top bones pass by the thighs."""
        long, skel = self.springs(150, z=-100)
        with mock.patch.object(cloth, 'SHORT', 5.0), mock.patch.object(cloth, 'SKIRT', 5.0):
            brief, _ = self.springs(150, z=-100)
        names = skel['names']
        self.assertGreater(len(long['capsules']), len(brief['capsules']))
        self.assertEqual([e[3][0] for e in brief['entries']], [cloth.OUTWARD] * 3)
        top = {names[brief['capsules'][c][0]][4:8] for number, c in brief['pairs'] if number == 400}
        self.assertFalse(top & {'MOMO', 'HIZA'})
        n = len(names) - 3
        skel['names'] = names[:n + 1] + [x.replace('cloth0_0', 'cloth1_1') for x in names[n + 1:]]
        self.assertEqual(cloth.short(skel, [[n], [n + 1, n + 2]], 0.5), {n})                # (each piece by itself)

    def test_short_cloth_that_is_a_coat_as_the_definition_says(self):
        """A definition's CLOTH_LEGS 'short' in place of SHORT: at 0 a loose shirt is kept out of the legs as a coat."""
        coat, _ = self.springs(150, z=-100)
        with mock.patch.object(cloth, 'SHORT', 5.0), mock.patch.object(cloth, 'SKIRT', 5.0):
            brief, _ = self.springs(150, z=-100)
            shirt, _ = self.springs(150, z=-100, rules={'short': -5.0})
        self.assertNotEqual(brief['pairs'], coat['pairs'])
        self.assertEqual(shirt['pairs'], coat['pairs'])
        self.assertEqual([e[3] for e in shirt['entries']], [e[3] for e in coat['entries']])

    def test_a_short_skirt_lies_on_the_thighs(self):
        """Below SKIRT the thighs push short cloth's top bones too, and all else stays a short jacket's."""
        with mock.patch.object(cloth, 'SHORT', 5.0):
            skirt, skel = self.springs(150, z=100)
            with mock.patch.object(cloth, 'SKIRT', 5.0):
                jacket, _ = self.springs(150, z=100)
        def top(out):
            return {skel['names'][out['capsules'][c][0]][4:8] for number, c in out['pairs'] if number == 400}
        self.assertFalse(top(jacket))
        self.assertLessEqual({'MOMO', 'HIZA'}, top(skirt))
        self.assertEqual([e[3] for e in skirt['entries']], [e[3] for e in jacket['entries']])

    def test_a_lone_strip_lies_on_other_cloth(self):
        """A belt's end keeps STRIP further off a leg than a chain with neighbours."""
        lone, _ = self.springs(150, z=100)
        with mock.patch.object(cloth, 'STRIP', 1e-9):
            plain, skel = self.springs(150, z=100)
        world = bone.world_matrices(skel)
        thicker = 0
        for (b, offset, size), (_, offset0, size0) in zip(lone['capsules'], plain['capsules']):
            ahead = cloth._forward(world[b])
            front, front0 = size[ahead] - abs(offset[ahead]), size0[ahead] - abs(offset0[ahead])
            if abs(front - front0) > 1e-6:
                self.assertAlmostEqual(front - front0, cloth.STRIP)
                thicker += 1
        self.assertEqual(thicker, 6)                        # (both thighs, shins and knees)

    def test_the_thighs_only_touch_short_cloth(self):
        """The margin over that (THIGH_OVER) is for coats: a skirt's hem stood out in spikes round the thigh."""
        with mock.patch.object(cloth, 'SHORT', 5.0):
            brief = self.hung(220, top=100)[0]['MOMO_L_jnt'][1]
        self.assertAlmostEqual(self.hung(220, top=100)[0]['MOMO_L_jnt'][1], brief * cloth.THIGH_OVER)

    def test_the_thighs_under_wide_cloth_as_the_definition_says(self):
        """A definition's CLOTH_LEGS 'wide' in place of THIGH_OVER, under cloth that is not close on the legs only."""
        rules = {'wide': 1.5}
        def thigh(rules=None):
            return self.hung(220, top=100, rules=rules)[0]['MOMO_L_jnt'][1]
        self.assertAlmostEqual(thigh(rules), thigh())
        with mock.patch.object(cloth, 'CLOSE', 0.0):
            self.assertAlmostEqual(thigh(rules), thigh() / cloth.THIGH_OVER * 1.5)

    def test_a_bone_near_a_limbs_end_blows_no_capsule_up(self):
        """An ellipsoid that reaches a bone beside a limb's end would be an egg in its middle."""
        def thigh(lowest):                                  # (the chain's only bone beside the thigh, 120 mm off it)
            with mock.patch.object(cloth, 'SHORT', -5.0):   # (as of a coat, however high it ends)
                return self.hung(220, top=lowest - 700)[0]['MOMO_L_jnt'][1] / cloth.THIGH_OVER
        self.assertAlmostEqual(thigh(775), 120, delta=1)
        self.assertAlmostEqual(thigh(1010), 120 / np.sqrt(0.75), delta=1)

    def test_how_far_the_links_swing(self):
        """The top link comes up with a thigh, those below little further than it; draped chains' not in past their
        rest. Hung from a leg all swing as far as before: the thigh brings the cloth up."""
        def limits(**chain):
            skel = skeleton()
            n = len(skel['names'])
            skel = dict(names=skel['names'] + ['cha:OPT%d_cloth0_0_%d' % (400 + j, j) for j in range(3)],
                        parent=skel['parent'] + [3, n, n + 1], r=np.concatenate([skel['r'], np.zeros((3, 3))]),
                        t=np.concatenate([skel['t'], [(150.0, -300, 0), (0, -150, 0), (0, -250, 0)]]))
            chain = dict(part='bdf', bones=[0, 1, 2], neighbours=set(), parent=3, **chain)
            return [e[3] for e in cloth.springs(skel, [[n, n + 1, n + 2]], [chain], legs_and_trunk())['entries']]
        top, below = cloth.OUTWARD_TOP, cloth.OUTWARD_BELOW
        self.assertEqual(limits(), [(top, None), (below, None), (below, None)])
        self.assertEqual(limits(draped=True), [(top, 0.0), (below, 0.0), (below, 0.0)])
        self.assertEqual(limits(leg='L'), [(cloth.OUTWARD, None)] * 3)

    def test_the_seats(self):
        """An ellipsoid at each hip joint back to where the body's buttock is; none where there is no body."""
        skel = skeleton()
        world = bone.world_matrices(skel)
        for b, offset, size in cloth.seats(skel, legs_and_trunk()):
            hip = world[b][:3, 3]
            seat = np.array([hip + (x, y, -140.0) for x in range(-50, 51, 5) for y in range(-100, 1, 5)])
            _, _, fuller = next(s for s in cloth.seats(skel, np.concatenate([legs_and_trunk(), seat])) if s[0] == b)
            self.assertFalse(offset.any())
            self.assertAlmostEqual(max(fuller), 140 + cloth.SEAT_MARGIN)
            _, _, further = next(s for s in cloth.seats(skel, np.concatenate([legs_and_trunk(), seat]), 20)
                                 if s[0] == b)
            np.testing.assert_allclose(sorted(further - fuller), [0, 0, 20])
        self.assertEqual(cloth.seats(skel, np.full((50, 3), 5000.0)), [])

    def test_the_seats_of_cloth_that_lies_near(self):
        """They reach further back by what the cloth behind the legs lies nearer to the body than SEAT_ROOM."""
        def back(room):
            with mock.patch.object(cloth, 'SEAT_ROOM', room), mock.patch.object(cloth, 'seats', wraps=cloth.seats) as s:
                self.springs(150, z=-100)
            return s.call_args.args[2]
        self.assertEqual(back(0.0), 0.0)
        self.assertAlmostEqual(back(1020.0) - back(1000.0), 20.0)
        self.assertLess(back(1000.0), 1000.0)

    def test_cloth_at_the_legs_as_the_definition_says(self):
        """A definition's CLOTH_LEGS: the links below the top one swing out so far, and behind the legs the seats and
        thighs are so much thicker; the chest's ellipsoid grows so many times at most."""
        rules = {'outward': 0.5, 'seats': 20.0, 'thighs': 40.0}
        for z, seat, thigh in ((-100, 20.0, 40.0), (100, 0.0, 0.0)):
            (plain, skel), (own, _) = self.springs(150, z=z), self.springs(150, z=z, rules=rules)
            self.assertEqual([e[3][0] for e in plain['entries']], [cloth.OUTWARD_TOP] + [cloth.OUTWARD_BELOW] * 2)
            self.assertEqual([e[3][0] for e in own['entries']], [cloth.OUTWARD_TOP] + [0.5] * 2)
            used, more = {c for _, c in own['pairs']}, []
            for c, ((b, _, was), (_, _, now)) in enumerate(zip(plain['capsules'], own['capsules'])):
                self.assertEqual(now[0], was[0])
                if c in used and 'MOMO' in skel['names'][b]:
                    more.append(float(now[1] - was[1]))
                else:
                    np.testing.assert_allclose(now, was, err_msg=str((z, c)))
            self.assertEqual(set(np.round(more, 6)), {seat, thigh})
        chest, body = 5, cloth.capsules(skeleton(), legs_and_trunk())[5][2]
        plain, skel = self.springs(60, top=50, parent=1)         # (a link hangs 150 mm under the chest's joint)
        self.assertEqual(skel['names'][plain['capsules'][chest][0]], 'cha:MUNE1_jnt')
        self.assertTrue((plain['capsules'][chest][2] > 1.5 * body).all())
        kept = self.springs(60, top=50, parent=1, rules={'chest': 1.2})[0]
        np.testing.assert_allclose(kept['capsules'][chest][2], 1.2 * body)

    def test_the_knees_of_uneven_thighs(self):
        """The thinner thigh's knee counts as thick as the other, but no more than KNEE_EVEN of its own."""
        names = skeleton()['names']
        right, left = names.index('cha:MOMO_R_jnt'), names.index('cha:MOMO_L_jnt')
        for other, own in ((105, 105), (300, 100 * cloth.KNEE_EVEN)):          # (thicknesses)
            caps = [(b, np.zeros(3), np.array([200.0, t, t])) for b, t in ((right, other), (left, 100))]
            sizes = [size.min() for _, _, size in cloth.knees(skeleton(), caps)]
            np.testing.assert_allclose(sizes, np.array([other, own]) * min(cloth.KNEE))

    def test_a_legs_capsule_covers_its_pockets(self):
        """Cloth resting on a leg shrinks its capsule to it, but not thinner than what stands out from the leg."""
        names = skeleton()['names']
        body = legs_and_trunk()
        pocket = np.array([(100 + 105, y, z) for y in range(700, 960, 10) for z in range(-20, 21, 10)], float)
        thin = {names[b]: size for b, _, size in cloth.capsules(skeleton(), np.concatenate([body, pocket]))}
        full = {names[b]: size for b, _, size in cloth.capsules(skeleton(), np.concatenate([body, pocket]),
                                                                 cloth.LEG_FULL, cloth.CAPSULE_MARGIN)}
        self.assertGreater(full['cha:MOMO_L_jnt'][1], cloth.SHRINK * thin['cha:MOMO_L_jnt'][1])
        kept, _ = self.hung(160, top=-150, body=np.concatenate([body, pocket]))
        self.assertGreaterEqual(kept['MOMO_L_jnt'][1], full['cha:MOMO_L_jnt'][1] - 1e-6)

    def test_cloth_hung_from_a_leg_grows_no_capsule(self):
        """A chain beside the left shin. Not hung from a leg, the capsules scale to reach it: both shins' (and thighs')
        thicker than the body's, up to GROW (her sarong's tip and the other foot's strands made them eggs 23 cm thick,
        reaching across the other leg). Hung from the left leg, nothing grows."""
        plain, skel = self.hung(250)
        hung, _ = self.hung(250, 'L')
        fitted = {skel['names'][b][4:]: size for b, _, size in cloth.capsules(skel, legs_and_trunk())}
        for name in ('HIZA_R_jnt', 'HIZA_L_jnt'):
            self.assertGreater(plain[name][1], 1.5 * fitted[name][1])
            np.testing.assert_allclose(hung[name], fitted[name])
        np.testing.assert_allclose(hung['KOSHI_jnt'], fitted['KOSHI_jnt'])

    def test_a_legs_own_capsule_may_shrink_to_it(self):
        """A chain resting just inside the left shin's capsule: only that capsule shrinks to touch it (a bone wholly
        inside is never pushed), no further than SHRINK; the other leg's stays."""
        _, skel = self.hung(100)
        fitted = {skel['names'][b][4:]: size for b, _, size in cloth.capsules(skel, legs_and_trunk())}
        hung, _ = self.hung(100 + 0.9 * fitted['HIZA_L_jnt'][1], 'L')
        self.assertLess(hung['HIZA_L_jnt'][1], fitted['HIZA_L_jnt'][1])
        self.assertGreaterEqual(hung['HIZA_L_jnt'][1], cloth.SHRINK * fitted['HIZA_L_jnt'][1] - 1e-6)
        np.testing.assert_allclose(hung['HIZA_R_jnt'], fitted['HIZA_R_jnt'])


class Graph(unittest.TestCase):
    def test_geodesic_from_the_pinned(self):
        pts = np.array([[0, 0, 0], [0, -10, 0], [0, -20, 0], [5, -20, 0.0]])
        _, adj = cloth._edges(np.array([[0, 1, 2], [1, 2, 3]]), 4)
        g, src = cloth._hang(pts, np.array([True, False, False, False]), adj)
        np.testing.assert_allclose(g[:3], [0, 10, 20])
        self.assertTrue(np.all(src == 0))

    def test_spread_covers(self):
        pts = np.array([[x, 0, 0] for x in range(0, 1000, 10)], float)
        chosen = cloth._spread(pts, 100)
        d = np.min(np.abs(pts[:, None, 0] - pts[chosen][None, :, 0]), 1)
        self.assertLessEqual(d.max(), 100)
        self.assertLess(len(chosen), 12)


if __name__ == '__main__':
    unittest.main()
