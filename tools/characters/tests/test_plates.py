"""Skin under stiff plates (convert/plates.py)."""
import unittest

import numpy as np

from ttt2char.convert import plates

NAMES = ['cha:KOSHI_jnt', 'cha:MOMO_R_jnt', 'cha:MOMO_L_jnt', 'cha:MOMO_F0_L']


def prim(material, pos, bone, part='bdl'):
    n = len(pos)
    joints = np.zeros((n, 4), np.int64)
    joints[:, 0] = bone
    weights = np.zeros((n, 4), np.float32)
    weights[:, 0] = 1
    return dict(material=material, part=part, pos=np.array(pos, float), joints=joints, weights=weights,
                tris=np.array([[i, i + 1, i + 2] for i in range(n - 2)]))


class Under(unittest.TestCase):
    def setUp(self):
        self.plate = prim('plate', [(x, y, 10) for x in range(0, 41, 10) for y in (0, 30)], 3)
        self.maps = {'bdl': np.arange(4), 'bdu': np.arange(4)}

    def under(self, *skins):
        return plates.under([self.plate, *skins], {'plate': ('skin',)}, self.maps, NAMES, lambda line: None)

    def test_skin_goes_with_the_plate_over_it_and_less_and_less_beside_it(self):
        skin = prim('skin', [(x, 15, 0) for x in range(0, 200, 20)], 2)
        plate, out = self.under(skin)
        self.assertIs(plate, self.plate)
        share = np.where(out['joints'] == 3, out['weights'], 0).sum(1)
        np.testing.assert_allclose(share[:3], 1)
        self.assertTrue((np.diff(share[2:]) <= 0).all() and 0 < share[4] < 1)
        np.testing.assert_allclose(share[6:], 0)
        np.testing.assert_allclose(out['weights'].sum(1), 1, atol=1e-6)
        self.assertEqual(set(skin['joints'][:, 0]), {2})                       # (the prim given stays as it was)

    def test_skin_sewn_to_something_else_stays_there(self):
        skin = prim('skin', [(x, 15, 0) for x in range(0, 41, 10)], 2)
        out = self.under(skin, prim('skin', [(0, 15, 0.5), (0, 30, 0), (-20, 15, 0)], 0, 'bdu'))[1]
        share = np.where(out['joints'] == 3, out['weights'], 0).sum(1)
        np.testing.assert_allclose(share, [0, 0.25, 0.5, 0.75, 1], atol=1e-6)

    def test_not_the_other_leg_nor_another_material_or_part(self):
        places = [(x, 15, 0) for x in range(0, 60, 20)]
        for other in (prim('skin', places, 1), prim('boot', places, 2), prim('skin', places, 2, 'bdu')):
            out = self.under(other)[1]
            np.testing.assert_array_equal(out['joints'], other['joints'])
            np.testing.assert_array_equal(out['weights'], other['weights'])
        hips = self.under(prim('skin', places, 0))[1]                           # (the hips have no side)
        self.assertEqual(set(hips['joints'][:, 0]), {3})


if __name__ == '__main__':
    unittest.main()
