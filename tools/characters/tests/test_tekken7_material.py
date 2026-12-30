"""Unit tests of ttt2char.tekken7.material: two materials of one name in a costume told apart, on made-up paths and
colours (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.tekken7.material import Materials, category, tell_apart   # noqa: E402

MESHES = '/Game/Character/Item/Meshes/abc/%s/abc_1p/%s.%s'
JACKET = MESHES % ('Upper', 'MI_CH_abc_1p_02', 'MI_CH_abc_1p_02')
SKIRT = MESHES % ('Lower', 'MI_CH_abc_1p_02', 'MI_CH_abc_1p_02')
BELT = MESHES % ('Lower', 'MI_CH_abc_1p_belt', 'MI_CH_abc_1p_belt')
RED, BLUE = {'Color01': {'r': 1.0, 'g': 0.0, 'b': 0.0}}, {'Color01': {'r': 0.0, 'g': 0.0, 'b': 1.0}}


def costume():
    """A jacket, a skirt whose material has the jacket's name, and a belt; the paths of the first of each name."""
    prims = [dict(material=ref.split('.')[-1], ref=ref) for ref in (JACKET, SKIRT, BELT)]
    prims.append(dict(material='None', ref=None))
    return prims, {'MI_CH_abc_1p_02': JACKET, 'MI_CH_abc_1p_belt': BELT}


class Category(unittest.TestCase):
    def test_of_an_item_s_files(self):
        self.assertEqual(category(SKIRT), 'lower')
        self.assertEqual(category('/Game/Character/Item/Customize/ABC/LOWER/CCI_ABC_bdl_1p.CCI_ABC_bdl_1p'), 'lower')
        self.assertEqual(category('/Game/Character/Item/Meshes/abc/Hair/abc_har_1p/MI_CH_abc.MI_CH_abc'), 'hair')

    def test_of_other_files(self):
        for path in ('/Game/Character/Common/shader/MaterialInstance/skin/abc/MI_CH_abc_skin_face', '', 'MI_CH_abc',
                     '/Game/Character/Item/Meshes/abc/MI_CH_abc.MI_CH_abc'):
            self.assertEqual(category(path), '', path)


class TellApart(unittest.TestCase):
    def test_two_of_a_name(self):
        prims, paths = costume()
        one = {'MI_CH_abc_1p_02': RED, ('upper', 'MI_CH_abc_1p_02'): RED, ('lower', 'MI_CH_abc_1p_02'): BLUE}
        self.assertEqual(tell_apart(prims, paths, one, None), ['MI_CH_abc_1p_02'])
        self.assertEqual([p['material'] for p in prims],
                         ['MI_CH_abc_1p_02', 'MI_CH_abc_1p_02@lower', 'MI_CH_abc_1p_belt', 'None'])
        self.assertEqual(paths['MI_CH_abc_1p_02'], JACKET)
        self.assertEqual(paths['MI_CH_abc_1p_02@lower'], SKIRT)
        self.assertEqual((one[JACKET], one[SKIRT]), (RED, BLUE))

    def test_colours_only_one_item_names(self):
        """An item without colours of its own takes none of the other's."""
        prims, paths = costume()
        one = {'MI_CH_abc_1p_02': RED, ('upper', 'MI_CH_abc_1p_02'): RED}
        tell_apart(prims, paths, one)
        self.assertEqual((one[JACKET], one[SKIRT]), (RED, {}))

    def test_names_of_their_own(self):
        prims, paths = costume()
        prims, before = [prims[0], prims[2], prims[3]], dict(paths)
        colours = {'MI_CH_abc_1p_02': RED}
        self.assertEqual(tell_apart(prims, paths, colours), [])
        self.assertEqual((paths, colours), (before, {'MI_CH_abc_1p_02': RED}))

    def test_effective_takes_its_own_colours(self):
        """Materials.effective: a material's colours by its path before its name."""
        class Made(Materials):
            def __init__(self):
                super().__init__(None)

            def _resolve(self, path, max_depth=8):
                return {'base': '/Game/M_CH_Base.M_CH_Base', 'base_class': 'Material', 'scalars': {}, 'vectors': {},
                        'textures': {}, 'overrides': {}}

            def base_defaults(self, base_path):
                return {'vectors': {}, 'scalars': {}, 'textures': {}, 'fixed': []}
        colours = {'MI_CH_abc_1p_02': RED, SKIRT: BLUE}
        self.assertEqual(Made().effective(SKIRT, colours)['vectors'], BLUE)
        self.assertEqual(Made().effective(JACKET, colours)['vectors'], RED)

    def test_blend_of_the_base_or_an_instance_s_own(self):
        materials, own = Materials(None), {}
        materials._resolve = lambda path: {'base': '/Game/M.M', 'base_class': 'Material', 'scalars': {}, 'vectors': {},
                                           'textures': {}, 'overrides': own}
        materials._defaults['/Game/M.M'] = {'vectors': {}, 'scalars': {}, 'textures': {}, 'fixed': [],
                                            'blend': 'BLEND_Masked'}
        self.assertEqual(materials.effective('/Game/MI.MI')['blend'], 'BLEND_Masked')
        own.update(BlendMode='BLEND_Translucent')                    # (kept in the file, not switched on)
        self.assertEqual(materials.effective('/Game/MI.MI')['blend'], 'BLEND_Masked')
        own.update(bOverride_BlendMode=True)
        self.assertEqual(materials.effective('/Game/MI.MI')['blend'], 'BLEND_Translucent')


if __name__ == '__main__':
    unittest.main()
