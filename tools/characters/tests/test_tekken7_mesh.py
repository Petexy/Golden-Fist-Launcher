"""Unit tests of the Tekken 7 skeletal mesh reader's choice of sections (tekken7/mesh.py) on made-up data.

    python3 -m unittest discover tools/characters/tests
"""
import os
import sys
import types
import unittest
from unittest import mock

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import cloth, model          # noqa: E402
from ttt2char.tekken7 import mesh                  # noqa: E402


def section(triangles, disabled=False, copy=-1, mapped=0, base_vertex=0):
    s = mesh.Section()
    s.material_index, s.num_triangles, s.disabled, s.cloth_section = 0, triangles, disabled, copy
    s.cloth_mapping, s.base_vertex, s.num_vertices = mapped, base_vertex, 4
    return s


def of(*sections):
    m = object.__new__(mesh.SkeletalMesh)
    m.lods = [types.SimpleNamespace(sections=list(sections))]
    m.materials = [{'material': '/Game/M_a'}]
    return m


class Drawn(unittest.TestCase):
    def test_the_same_mesh_twice_is_drawn_from_the_disabled_section(self):
        m = of(section(8), section(20, disabled=True, copy=2), section(20, copy=1, mapped=4))
        self.assertEqual(m.drawn(), [0, 1])

    def test_a_copy_of_another_mesh_is_drawn_in_its_place(self):
        m = of(section(8), section(20, disabled=True, copy=3), section(30), section(99, copy=1, mapped=4))
        self.assertEqual(m.drawn(), [0, 3, 2])

    def test_copies_of_each_other(self):                                    # (Akuma's 'niou' outfit: crossed)
        m = of(section(10, disabled=True, copy=3), section(20, disabled=True, copy=2), section(21, copy=1, mapped=4),
               section(10, copy=0, mapped=4))
        self.assertEqual(m.drawn(), [0, 2])

    def test_a_disabled_section_without_a_copy_stays(self):
        self.assertEqual(of(section(5, disabled=True), section(6, disabled=True, copy=9)).drawn(), [0, 1])


class Uvs(unittest.TestCase):
    """A cloth copy's uvs come back by whole tiles (model.load_tekken7_model); the others' stay."""

    def test_whole_tiles(self):
        m = of(section(1, disabled=True, copy=1), section(2, copy=0, mapped=4, base_vertex=4))
        uv = np.array([[1.2, 0.1], [1.3, 0.2], [1.4, 0.3], [1.5, 0.4],
                       [1.2, -0.9], [1.3, -0.8], [2.1, -0.7], [1.5, -0.6]])
        geo = dict(positions=np.zeros((8, 3), np.float32), normals=np.tile(np.float32([0, 0, 1]), (8, 1)),
                   tangents=np.tile(np.float32([1, 0, 0, 1]), (8, 1)), uvs=uv[:, None].astype(np.float32),
                   joints=np.zeros((8, 4), np.int64), weights=np.tile([1.0, 0, 0, 0], (8, 1)),
                   triangles=[np.array([[0, 1, 2]]), np.array([[4, 5, 6], [5, 6, 7]])])
        m.geometry = lambda lod=0: geo
        m.skeleton = dict(names=['BASE'], parents=[-1], pose=np.array([[0, 0, 0, 1, 0, 0, 0, 1, 1, 1]], np.float32))
        with mock.patch.object(model, 'load'), mock.patch.object(model.t7mesh, 'SkeletalMesh', return_value=m):
            k = model.load_tekken7_model(None, [('bdu', '/Game/a')], ['bdu'])
        got = k['prims'][0]['uv']
        np.testing.assert_allclose(got[:4], uv[:4], atol=1e-6)
        np.testing.assert_allclose(got[4:], uv[4:] - [1, -1], atol=1e-6)
        self.assertEqual(sum(len(p['tris']) for p in k['prims']), 2)        # (the copy's two, not the sheet's one)


class Mapping(unittest.TestCase):
    def test_a_vertexs_place_on_the_simulated_mesh(self):
        a = np.zeros(4, mesh.MAPPING)
        a['at'] = [[.5, .25, .25, 3], [1.2, -.2, 0, 0], [0, 0, 1, 0], [.3, .3, .4, 0]]
        a['triangle'] = [[7, 8, 9, 0], [1, 2, 3, 0], [4, 5, 6, 0], [1, 2, 3, 0xFFFF]]
        corners, shares = cloth._on_triangles(a)
        self.assertEqual(corners.tolist(), [[7, 8, 9], [1, 2, 3], [4, 5, 6], [0, 0, 0]])
        np.testing.assert_allclose(shares, [[.5, .25, .25], [1, 0, 0], [0, 0, 1], [0, 0, 0]])
        self.assertEqual(mesh.MAPPING.itemsize, 64)


if __name__ == '__main__':
    unittest.main()
