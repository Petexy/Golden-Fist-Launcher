"""The colour registers of an added fighter's own outfit by piece (convert/colour_places.py): made-up bodies."""
import json
import unittest

from test_wardrobe import mesh          # noqa: E402

from ttt2char.convert import colour_places as places
from ttt2char.ttt2 import nud


def cloth(name, first, second=None, size=10.0):
    """A square cloth of `size` mm coloured by registers `first` and `second`."""
    m = mesh(name, [(0, 0, 0), (size, 0, 0), (size, size, 0), (0, size, 0)], [(0, 1, 2), (0, 2, 3)], 0)
    props = [('NU_vReg_04', [0.5, 0.5, 0.5, 500.0 + first])]
    if second is not None:
        props.append(('NU_vReg_07', [0.2, 0.2, 0.2, 500.0 + second]))
    m['polys'][0]['materials'][0]['props'] = props + m['polys'][0]['materials'][0]['props']
    return m


def model(*meshes):
    return nud.write(dict(version=0x0200, sphere=(0, 0, 0, 1), bone_first=0, bone_last=1, meshes=list(meshes)))


def registers(data):
    """{mesh name: its materials' registers} of a model file."""
    return {m['name']: [r for p in m['polys'] for mat in p['materials'] for r in places.registers_of(mat)]
            for m in nud.read(data)['meshes']}


class ByPiece(unittest.TestCase):
    def setUp(self):
        # (a fighter whose lower piece came first, one colour on both pieces and its weapon)
        self.colours = {str(n): [[n / 100.0] * 3, [0.1] * 3, 0.0] for n in range(51, 59)}
        self.contents = {
            '.nud': model(cloth('abc_hed', 57, 58), cloth('abc_wpn0', 53), mesh('abc_fac', [(0, 0, 0)] * 3, [(0, 1, 2)], 0)),
            'parts/model/900.nud': model(cloth('abc_bdu', 53, 54), cloth('abc_bdu_b', 55, 56, size=20.0)),
            'parts/model/901.nud': model(cloth('abc_bdl', 51, 52), cloth('abc_bdl_b', 53, size=1.0)),
            'parts/model/12.nud': model(cloth('cloth', 51)),
            'parts/texture/900.nut': b'NTP3', 'colours.json': json.dumps(self.colours).encode()}

    def test_each_piece_has_its_slots_registers_the_largest_first(self):
        out = places.by_piece(self.contents, 'abc', log=lambda s: None)
        self.assertEqual(registers(out['parts/model/900.nud']), {'abc_bdu': [53, 54], 'abc_bdu_b': [51, 52]})
        self.assertEqual(registers(out['parts/model/901.nud']), {'abc_bdl': [66, 67], 'abc_bdl_b': [68]})
        self.assertEqual(registers(out['.nud']), {'abc_hed': [35, 34], 'abc_wpn0': [places.REST[0]], 'abc_fac': []})

    def test_the_colours_go_with_their_registers(self):
        out = places.by_piece(self.contents, 'abc', log=lambda s: None)
        now = json.loads(out['colours.json'])
        self.assertEqual({int(n): round(v[0][0] * 100) for n, v in now.items()},
                         {51: 55, 52: 56, 53: 53, 54: 54, 66: 51, 67: 52, 68: 53, 35: 57, 34: 58, places.REST[0]: 53})
        self.assertEqual(now['66'][1:], [[0.1] * 3, 0.0])

    def test_garments_and_textures_stay(self):
        out = places.by_piece(self.contents, 'abc', log=lambda s: None)
        self.assertEqual(sorted(out), ['.nud', 'colours.json', 'parts/model/900.nud', 'parts/model/901.nud'])

    def test_what_a_hat_has_of_the_own_head_gets_the_heads_numbers(self):
        """headwear.py's copies of own hair and headgear, made before the numbers are given."""
        self.contents['parts/model/2001.nud'] = model(cloth('abcx_hed', 57, 58, size=90.0), cloth('hat', 36),
                                                      mesh('abcx_scalp', [(0, 0, 0)] * 3, [(0, 1, 2)], 0))
        self.contents['parts/model/2002.nud'] = model(mesh('abcx_har', [(0, 0, 0)] * 3, [(0, 1, 2)], 0))
        without = places.by_piece({k: v for k, v in self.contents.items() if '/20' not in k}, 'abc', log=lambda s: None)
        out = places.by_piece(self.contents, 'abc', log=lambda s: None)
        self.assertEqual(registers(out['parts/model/2001.nud']), {'abcx_hed': [35, 34], 'hat': [36], 'abcx_scalp': []})
        self.assertNotIn('parts/model/2002.nud', out)
        self.assertEqual(without, {k: v for k, v in out.items() if '/20' not in k})

    def test_improved_models_and_outfits_get_the_same_numbers(self):
        self.contents['improved/parts/model/901.nud'] = model(cloth('abc_bdl', 51, 52, size=10.1))
        self.contents['improved/parts/model/900.nud'] = b''             # (the plain one again)
        self.contents['ab1.nud'] = model(cloth('abc_wpn0', 53))
        self.contents['parts/model/905.nud'] = model(cloth('abc_bdl', 51, 52))
        out = places.by_piece(self.contents, 'abc', ['ab1'], log=lambda s: None)
        self.assertEqual(registers(out['improved/parts/model/901.nud'])['abc_bdl'], [66, 67])
        self.assertEqual(registers(out['parts/model/905.nud'])['abc_bdl'], [66, 67])
        self.assertEqual(registers(out['ab1.nud'])['abc_wpn0'], registers(out['.nud'])['abc_wpn0'])
        self.assertNotIn('improved/parts/model/900.nud', out)

    def test_a_whole_body_is_the_upper_pieces(self):
        contents = {'.nud': model(cloth('abc_bdf', 51, 52), cloth('abc_wng', 53)), 'colours.json': self.contents['colours.json']}
        out = places.by_piece(contents, 'abc', log=lambda s: None)
        self.assertEqual(registers(out['.nud']), {'abc_bdf': [51, 52], 'abc_wng': [places.REST[0]]})

    def test_a_fighter_without_colours_is_left(self):
        del self.contents['colours.json']
        self.assertEqual(places.by_piece(self.contents, 'abc'), {})

    def test_more_colours_than_a_slot_has(self):
        surface = {(places.HEAD, n): float(n) for n in range(51, 56)}
        self.assertEqual(places.numbers(surface), {(places.HEAD, 55): 35, (places.HEAD, 54): 34, (places.HEAD, 53): 33,
                                                   (places.HEAD, 52): places.REST[0], (places.HEAD, 51): places.REST[1]})
        self.assertIsNone(places.numbers({(places.BODY, n): 1.0 for n in range(16)}))

    def test_no_register_twice(self):
        every = [r for of in places.REGISTERS.values() for r in of] + list(places.REST)
        self.assertEqual(len(every), len(set(every)))
        self.assertTrue(all(26 <= r <= 95 for r in every))


if __name__ == '__main__':
    unittest.main()
