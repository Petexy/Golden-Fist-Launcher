"""Unit tests of Tekken 8 trails and effects on a fighter's body (Angel Jin: claws and light blades on his arms) on
made-up data (no game files needed): trails8.assets keyed by TracePartsId, body sockets, effects8's 'row' parts and
'bone_frame' turn, the moveset converter's row parts, the trails' looks (tint, add).

    python3 -m unittest tools/characters/tests/test_tekken8_body_trails.py
"""
import os
import sys
import types
import unittest
from unittest import mock

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import effects8, moveset, trails8 as T      # noqa: E402

LIST = T.LIST % ('abc', 'ABC')


class Enum(int):
    """An enum value as uprops reads it (an int printing its name)."""
    def __new__(cls, value, name):
        got = int.__new__(cls, value)
        got.name = name
        return got

    def __str__(self):
        return '%s(%d)' % (self.name, int(self))


def fake_store(rows, kind_lists=None):
    """{path: asset} for trails8._asset: a KisekiList of `rows` (each (TracePartsId or None, joint, kind list path))."""
    assets = {LIST: {'PartsDataAssetTable': ['row%d' % n for n in range(len(rows))]}}
    for n, (pid, joint, kinds) in enumerate(rows):
        a = {'FirstEffectPartsId': joint, 'FirstSocketOffset': {'X': 2.0},
             'SecondEffectPartsId': joint, 'SecondSocketOffset': None,
             'PartsSettingTable': [{'KindDataAssetList': kinds, 'Width': 1.5, 'FrameScale': 'curve'}]}
        if pid is not None:
            a['TracePartsId'] = pid
        assets['row%d' % n] = a
    assets['curve'] = {'FloatCurve': {'Keys': [{'Time': 0.0, 'Value': 1.0}]}}
    for path, mat in (kind_lists or {'kinds': 'blade'}).items():
        assets[path] = {'KindSettingTable': [{'TraceKindId': 4, 'KindDataAsset': path + '_k'}]}
        assets[path + '_k'] = {'MeshSetting': path + '_m', 'MaterialArray': [mat]}
        assets[path + '_m'] = {'SkeletalMesh': 'SK_trail.SK_trail'}
    return assets


class Assets(unittest.TestCase):
    def read(self, assets):
        with mock.patch.object(T, '_asset', lambda store, path: assets[path]):
            return T.assets(None, 'abc')

    def test_keyed_by_trace_parts_id_not_the_row(self):
        parts, _ = self.read(fake_store([(None, 'L_Index3', 'kinds'), (Enum(3, 'TRC_PT_ARMS3'), 'L_Index3', 'kinds'),
                                         (Enum(6, 'TRC_PT_ARMS6'), 'R_LowerArm', 'kinds')]))
        self.assertEqual(sorted(parts), [1, 3, 6])
        self.assertEqual(parts[6]['first'], ('R_LowerArm', (2.0, 0.0, 0.0)))

    def test_rows_in_order_keep_their_places(self):     # (Victor's and Clive's: ids 0, 1, 2 as their rows)
        parts, _ = self.read(fake_store([(Enum(0, 'TRC_PT_WEAPON0'), 'W', 'kinds'), (None, 'W', 'kinds'),
                                         (Enum(2, 'TRC_PT_ARMS2'), 'W', 'kinds')]))
        self.assertEqual(sorted(parts), [0, 1, 2])

    def test_each_row_has_its_own_kinds(self):
        parts, first = self.read(fake_store([(None, 'J', 'kinds'), (Enum(5, 'TRC_PT_ARMS5'), 'J', 'other')],
                                            {'kinds': 'blade', 'other': 'claw'}))
        self.assertEqual(parts[1]['kinds'][4]['materials'], ['blade'])
        self.assertEqual(parts[5]['kinds'][4]['materials'], ['claw'])
        self.assertIs(first, parts[1]['kinds'])

    def test_parts_id(self):
        self.assertEqual(T.parts_id({}), T.PARTS_DEFAULT)
        self.assertEqual(T.parts_id({'TracePartsId': Enum(7, 'TRC_PT_ARMS7')}), 7)
        self.assertEqual(T.parts_id({'TracePartsId': 'TRC_PT_ARMS8(8)'}), 8)
        self.assertEqual(T.parts_id({'TracePartsId': 'TRC_PT_ARMS8'}), 8)


class BodySockets(unittest.TestCase):
    def sampler(self, sockets, weapons=()):
        s = T.Sampler.__new__(T.Sampler)
        s.sockets, s.weapons = sockets, {w['bone']: w for w in weapons}
        s.skeleton = types.SimpleNamespace(index={'TE_L_jnt': 13, 'UDE_R_jnt': 8})
        return s

    def test_a_body_joint_is_a_bone_with_the_offset_along_its_axes(self):
        s = self.sampler({'L_Index3': (T.BODY, 'TE_L_jnt', (220.8, 0.0, 51.7))})
        (weapon, bone), place = s.socket_of('L_Index3', (2.0, 0.0, 0.0))
        self.assertIsNone(weapon)
        self.assertEqual(bone, 13)
        np.testing.assert_allclose(place, [220.8 + 2.0 * T.SOCKET_MM, 0.0, 51.7])

    def test_unknown_joints_and_bones(self):
        s = self.sampler({'X': (T.BODY, 'NOT_A_BONE', (0.0, 0.0, 0.0))})
        self.assertIsNone(s.socket_of('X', (1.0, 0.0, 0.0)))
        self.assertIsNone(s.socket_of('Y', (1.0, 0.0, 0.0)))

    def test_a_weapon_joint_is_unchanged(self):
        s = self.sampler({}, [{'bone': 'W'}])
        (weapon, bone), place = s.socket_of('W', (1.0, 2.0, 0.0))
        self.assertEqual(weapon, {'bone': 'W'})
        self.assertIsNone(bone)
        np.testing.assert_allclose(place, T.socket((1.0, 2.0, 0.0)))


class RowParts(unittest.TestCase):
    def test_a_definition_can_name_the_rows_part(self):
        d = types.SimpleNamespace(TEKKEN8_EFFECTS={67: 'row', 60: 8, 23: (0, 'floor')})
        spec = effects8.parts(d)
        self.assertEqual(spec[67][0], effects8.ROW)
        self.assertEqual(spec[60][0], 8)
        self.assertEqual(spec[23], (0, True))

    def test_row_parts_above_ttt2s_map_to_its_records(self):
        for t8, ttt2 in moveset.ROW_PARTS8.items():
            self.assertGreater(t8, moveset.EFFECT_PARTS)
            self.assertLessEqual(ttt2, moveset.EFFECT_PARTS)


class BoneFrame(unittest.TestCase):
    def test_tekken8s_x_is_the_bones_x(self):
        turn = effects8.BONE_TURN
        to_ttt2 = lambda v: np.array([-v[1], v[2], v[0]])     # (particles: Cascade -> TTT2 axes)
        np.testing.assert_allclose(to_ttt2(turn @ [1.0, 0.0, 0.0]), [1.0, 0.0, 0.0])
        self.assertAlmostEqual(float(np.linalg.det(turn)), 1.0)
        np.testing.assert_allclose(turn @ turn.T, np.eye(3), atol=1e-12)

    def test_the_ids_named_are_turned_for_the_bone(self):
        conv = effects8.Converter.__new__(effects8.Converter)
        conv.tune = {'bone_frame': (66,)}
        seen = {}

        def system8(system, floor, cap_frames, once, source, at):
            seen[source] = (conv.bone_frame, conv.turn)
            return {}
        conv._system8 = system8
        conv.system8(None, source=66)
        conv.system8(None, source=60)
        self.assertTrue(seen[66][0])
        np.testing.assert_allclose(seen[66][1], effects8.BONE_TURN)
        self.assertEqual(seen[60], (False, None))
        self.assertIsNone(conv.turn)


class TrailLooks(unittest.TestCase):
    """TEKKEN8_TRAIL_LOOKS 'tint' (the picture's colour x it), 'add' (the trail drawn as a light) and 'lines' (the base
    texture's shape cuts the layer)."""

    def baked(self, **look):
        kind = dict(materials=['a'], edge=False, **look)
        gold = lambda store, eff, u, v, cache=None, lines=False: (np.broadcast_to(np.array([20.0, 16.0, 10.0], np.float32),
                                                                     u.shape + (3,)), np.full(u.shape, 0.8, np.float32))
        materials = types.SimpleNamespace(effective=lambda path: {})
        with mock.patch.object(T, 'layer', gold):
            return T.bake(None, materials, kind, [(0.0, 1.0), (1.0, 1.0)], along=16, across=8)

    def test_tint_multiplies_the_colour_only(self):
        plain, tinted = self.baked(), self.baked(tint=(1.0, 0.5, 0.25))
        inside = plain[..., 3] > 0
        self.assertTrue(inside.any())
        np.testing.assert_array_equal(plain[..., 3], tinted[..., 3])
        np.testing.assert_allclose(tinted[..., 0][inside], plain[..., 0][inside], atol=1.0)
        np.testing.assert_allclose(tinted[..., 1][inside], plain[..., 1][inside] * 0.5, atol=1.0)
        np.testing.assert_allclose(tinted[..., 2][inside], plain[..., 2][inside] * 0.25, atol=1.0)

    def test_add_draws_the_model_and_its_emitter_additively(self):
        made = {}
        conv = types.SimpleNamespace(store=None, materials=types.SimpleNamespace(m=types.SimpleNamespace(
            effective=lambda path: {'scalars': {}, 'vectors': {}})), models={}, stats={'emitters': 0},
            textures=types.SimpleNamespace(bake=lambda key, rgba, largest: ('tex', 7)),
            _doc=lambda: {'emitters': []}, _append=lambda doc, e, t, m: doc['emitters'].append(e))
        far = np.array([[0.0, 0.0, 100.0 * f] for f in range(4)])
        trail = dict(far=far, near=far * 0.5, seen=far, tail=3, kind=dict(materials=['a'], edge=False, add=True),
                     kind_id=0, scale=[(0.0, 1.0)], width=1.0, blade=200.0)
        with mock.patch.object(T, 'bake', lambda *a, **k: np.zeros((4, 4, 4))), \
                mock.patch.object(T, 'model', lambda *a: made.setdefault('model', a[-1])), \
                mock.patch.object(T, 'emitter', lambda *a: made.setdefault('emitter', a[-1]) and {}), \
                mock.patch.object(T.alo, 'write', lambda doc: b''):
            T.effects(conv, {5: trail})
            self.assertEqual(made, {'model': True, 'emitter': True})
            made.clear()
            trail['kind'] = dict(materials=['a'], edge=False)
            T.effects(conv, {5: trail})
            self.assertEqual(made, {'model': False, 'emitter': False})


    def test_tail_at_most_the_looks(self):
        self.assertEqual(T.tail_of(30, {'tail': 10}), 10)
        self.assertEqual(T.tail_of(8, {'tail': 10}), 8)
        self.assertEqual(T.tail_of(30, {}), 30)
        self.assertEqual(T.tail_of(0, {}), 1)

    def test_lines_cut_by_the_base_texture(self):
        # Angel Jin's claws: a base texture of thin stripes (its colour also its alpha), a full mask, Alpha 10 (the
        # band filled whole); with lines the gaps between the stripes stay clear and have no colour
        stripes = np.zeros((4, 8, 4), np.float32)
        stripes[:, ::4] = 1.0
        full = np.ones((4, 8, 4), np.float32)
        eff = {'scalars': {'Alpha': 10.0, 'MaskPower': 4.0, 'MaskMult': 3.0, 'ColorPower': 2.0},
               'vectors': {'BaseTexColor': {'r': 1.0, 'g': 0.8, 'b': 0.5}}, 'switches': {},
               'textures': {'BaseTexture': 'stripes', 'MaskTexture': 'mask'}}
        u, v = np.meshgrid((np.arange(8) + 0.5) / 8.0, np.full(2, 0.3), indexing='xy')
        with mock.patch.object(T, '_image', lambda store, path, cache: {'stripes': stripes, 'mask': full}.get(path)):
            band_colour, band = T.layer(None, eff, u, v)
            colour, opacity = T.layer(None, eff, u, v, lines=True)
        self.assertTrue((band == 1.0).all())                    # (the old look: one flat band)
        self.assertEqual(opacity[0, 0], 1.0)
        self.assertLess(opacity[0, 2], 0.01)                    # (between two stripes: clear)
        self.assertLess(colour[0, 2].max(), 0.01)
        self.assertGreater(band_colour[0, 2].max(), 0.1)

if __name__ == '__main__':
    unittest.main()
