"""The pictures CUSTOMIZE mode shows of an added fighter's own things (convert/art.py panel_files, item_files; the
sources' panels and piece_pictures), on made-up pictures and containers (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import os
import sys
import types
import unittest

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char.convert import art                      # noqa: E402
from ttt2char.source import Tekken7Source, Tekken8Source               # noqa: E402
from ttt2char.ttt2 import nut                         # noqa: E402

W, H = 64, 128                                        # a made-up panel's size
FRAME = (0, 255, 0)
FIGHTER = {'jun': 42}


def panel(colour, number):
    """One of the title's panels: a green frame 4 wide round a picture of one colour."""
    img = np.full((H, W, 4), 255, np.uint8)
    img[..., :3] = FRAME
    img[4:-4, 4:-4, :3] = colour
    return nut.write([nut.make_texture(img, number, fmt=2, mips=1)])


def item(grey, number):
    img = np.full((32, 32, 4), 255, np.uint8)
    img[..., :3] = grey
    return nut.make_texture(img, number, fmt=0, mips=1)


class Archives:
    def __init__(self, files):
        self.files = files

    def has(self, key):
        return key in self.files

    def read(self, key):
        return self.files[key]


class Rpx:
    def __init__(self, words):
        self.words = words

    def u32(self, address):
        return self.words.get(address, 0)


def figure(colour, at=70, width=24, h=200, w=160):
    """An artist's picture: a figure (a striped column at `at`) on nothing."""
    img = np.zeros((h, w, 4), np.uint8)
    img[20:180, at - width // 2:at + width // 2] = tuple(colour) + (255,)
    img[20:180:4, at - width // 2:at + width // 2, :3] = 20
    return img


class Source:
    """A picture source with pictures by path."""
    game = 'tekken7'

    def __init__(self, pictures, panels=(), pieces=None):
        self.pictures, self.panel_list, self.pieces = pictures, list(panels), pieces or {}

    def picture(self, path):
        return self.pictures[path]

    def panels(self, d):
        return self.panel_list

    def piece_pictures(self, d):
        return self.pieces


def definition(**kw):
    return types.SimpleNamespace(CODE='abc', TEKKEN7_CODE='xyz', TEKKEN8_CODE='xyz',
                                 ART=dict({'bust': ('/a_DEF', (80, 60, 30))}, **kw))


class Panels(unittest.TestCase):
    def setUp(self):
        colours = [(200, 40, 40), (40, 40, 200), (120, 120, 120), (10, 10, 10), (220, 220, 60), (0, 90, 120)]
        self.archives = Archives({100 + i: panel(c, i) for i, c in enumerate(colours)})
        self.rpx = Rpx({art.PANEL_TABLE + 8 * i: 100 + i for i in range(len(colours))})

    def made(self, source, d=None):
        files = art.panel_files(source, self.archives, self.rpx, d or definition())
        return {name: nut.read(data)['textures'] for name, data in files.items()}

    def test_framed(self):
        files = self.made(Source({'/a_DEF': figure((250, 250, 250), at=80), '/a_FUJ': figure((250, 0, 0))},
                                 ['/a_DEF', '/a_FUJ']))
        self.assertEqual(sorted(files), ['art/panel_1.nut', 'art/panel_2.nut'])
        for name, white in (('art/panel_1.nut', True), ('art/panel_2.nut', False)):
            (texture,), out = files[name], None
            self.assertEqual((texture['w'], texture['h'], texture['fmt'], len(texture['mips'])), (W, H, 2, 1))
            out = nut.decode(texture).astype(int)
            self.assertTrue((np.abs(out[:3, :, :3] - FRAME) < 12).all())          # the title's frame stays
            middle = out[H // 2 + 2, W // 2 - 3:W // 2 + 3, :3].mean(0)            # the figure is in the middle
            self.assertGreater(middle[0], 100)
            self.assertEqual(middle[1] > 100, white)

    def test_order(self):
        # the usual one first, then the artists both games have for nearly everybody, then the others: PANELS at most
        paths = ['/a'] + ['/a_%s' % n for n in ('BKU', 'BNS01', 'BNS02', 'BNS03', 'FAN01', 'FUJ', 'JBS', 'JUN', 'YAM')]
        self.assertEqual(art.panel_paths(paths), ['/a', '/a_FUJ', '/a_JUN', '/a_YAM', '/a_JBS', '/a_BKU', '/a_BNS01',
                                                  '/a_BNS02'])
        self.assertEqual(art.panel_paths(['/a_DEF']), ['/a_DEF'])

    def test_no_panels(self):
        # a game without panels of the fighter: its bust alone
        self.assertEqual(sorted(self.made(Source({'/a_DEF': figure((250, 250, 250))}))), ['art/panel_1.nut'])

    def test_unreadable(self):
        said = []
        files = art.panel_files(Source({'/a_DEF': figure((9, 9, 250))}, ['/a_DEF', '/a_gone']), self.archives, self.rpx,
                                definition(), said.append)
        self.assertEqual(sorted(files), ['art/panel_1.nut'])
        self.assertIn('a_gone', said[0])

    def test_no_table(self):
        self.assertEqual(art.panel_files(Source({}), Archives({}), Rpx({}), definition()), {})


class View(unittest.TestCase):
    def test_follows_the_figure(self):
        for at in (40, 80, 120):
            out = art.panel_view(art._float(figure((200, 200, 200), at=at)), 40, 80)
            shown = np.nonzero(out[40, :, 3] > 0.5)[0]
            self.assertAlmostEqual((shown[0] + shown[-1]) / 2, 20, delta=2)

    def test_window(self):
        # the opaque part is as tall as the window
        out = art.panel_view(art._float(figure((200, 200, 200))), 60, 100, window=(10, 20, 50, 90))
        rows = np.nonzero(out[..., 3].max(1) > 0.5)[0]
        self.assertAlmostEqual(rows[0], 20, delta=1)
        self.assertAlmostEqual(rows[-1], 89, delta=1)

    def test_stays_inside(self):
        # a picture with a background of its own: no gap at its side though the figure stands at the edge
        img = figure((200, 200, 200), at=20)
        img[img[..., 3] == 0] = (90, 90, 90, 255)
        out = art.panel_view(art._float(img), 40, 80)
        self.assertGreater(out[..., 3].min(), 0.9)

    def test_empty(self):
        self.assertEqual(art.panel_view(np.zeros((50, 50, 4), np.float32), 20, 40).max(), 0.0)


class Items(unittest.TestCase):
    LIST = ('<Infos>\n<Info Index="0" Name="jun_hcc_fro_a" />\n<Info Index="1" Name="jun_jun_hed_1p" />\n'
            '<Info Index="2" Name="jun_jun_lob_1p" />\n<Info Index="3" Name="jun_jun_upb_1p" />\n'
            '<Info Index="4" Name="jun_jun_upb_2p" />\n</Infos>')

    def setUp(self):
        self.archives = Archives({7: nut.write([item((128, 128, 128), 50 + i) for i in range(5)]),
                                  8: b'\xef\xbb\xbf' + self.LIST.encode()})
        self.rpx = Rpx({art.ITEM_PICTURES + 4 * 42: 7, art.ITEM_LISTS + 4 * 42: 8})

    def made(self, source, d):
        files = art.item_files(source, self.archives, self.rpx, d, 42)
        self.assertEqual(list(files), [art.ITEM_FILE])
        return {t['gidx']: nut.decode(t).astype(int) for t in nut.read(files[art.ITEM_FILE])['textures']}

    def test_own_pictures(self):
        red = np.zeros((40, 40, 4), np.uint8)
        red[:, 10:30] = (220, 0, 0, 255)
        costume = np.zeros((100, 60, 4), np.uint8)
        costume[:50, 20:40] = (0, 200, 0, 255)
        costume[50:, 20:40] = (0, 0, 200, 255)
        out = self.made(Source({'/head': red, '/costume': costume}, pieces={'hed': '/head'}),
                        definition(costume='/costume'))
        self.assertEqual(sorted(out), [1, 2, 3])                                 # its own three, by number
        self.assertTrue((np.abs(out[1][16, 0, :3] - 128) < 8).all())             # on the title's grey
        self.assertGreater(out[1][16, 16, 0], 200)
        self.assertGreater(out[3][8, 16, 1], 180)                                # the top: the costume's upper half
        self.assertGreater(out[2][24, 16, 2], 180)                               # the bottom: its lower one

    def test_without_costume(self):
        head = np.full((40, 40, 4), 255, np.uint8)
        self.assertEqual(sorted(self.made(Source({'/head': head}, pieces={'hed': '/head'}), definition())), [1])

    def test_no_container(self):
        self.assertEqual(art.item_files(Source({}), self.archives, self.rpx, definition(), 3), {})


class Names(unittest.TestCase):
    def test_tekken7(self):
        root = 'TekkenGame/Content/UI_Common/Texture2D/ReplaceImages/'
        files = [root + n + '.uasset' for n in (
            'VS_CH_L/VS_CH_L_XYZ_TK7_JUN', 'VS_CH_L/VS_CH_L_XYZ_7FR_BNS', 'VS_CH_L/VS_CH_L_XYZ_TK7_DEF',
            'VS_CH_L/VS_CH_L_XYA_TK7_DEF', 'CUS_ITEM/XYZ/CUS_ITEM_XYZ_HAR_1P', 'CUS_ITEM/XYZ/CUS_ITEM_XYZ_BDU_1P_CUS',
            'CUS_ITEM/XYZ/CUS_ITEM_XYZ_BDL_1P', 'CUS_ITEM/XYZ/CUS_ITEM_XYZ_BDL_1P_CUS')]
        index = {f.lower(): f for f in files}
        from ttt2char.tekken7.pak import Paks
        paks = types.SimpleNamespace(index=index, find=lambda p: index.get(Paks.object_to_file(p).lower()))
        source = Tekken7Source(paks)
        self.assertEqual([p.rsplit('/', 1)[1] for p in source.panels(definition())],
                         ['VS_CH_L_XYZ_TK7_DEF', 'VS_CH_L_XYZ_7FR_BNS', 'VS_CH_L_XYZ_TK7_JUN'])
        self.assertEqual({k: p.rsplit('/', 1)[1] for k, p in source.piece_pictures(definition()).items()},
                         {'hed': 'CUS_ITEM_XYZ_HAR_1P', 'upb': 'CUS_ITEM_XYZ_BDU_1P_CUS', 'lob': 'CUS_ITEM_XYZ_BDL_1P'})
        self.assertIsNotNone(paks.find(source.panels(definition())[0]))

    def test_tekken8(self):
        root = 'Polaris/Content/UI/Rep_Texture/Makuai_Character_L/T_UI_Makuai_Character_L_'
        store = types.SimpleNamespace(
            find=lambda p: [root + n for n in ('xyz_FUJ.uasset', 'xyz_FUJ.ubulk', 'xyz.uasset', 'xyzw.uasset')],
            exists=lambda p: p.endswith('xyz_har_1p'))
        source = Tekken8Source(store)
        start = '/Game/UI/Rep_Texture/Makuai_Character_L/T_UI_Makuai_Character_L_'
        self.assertEqual(source.panels(definition()), [start + 'xyz', start + 'xyz_FUJ'])
        self.assertEqual(list(source.piece_pictures(definition())), ['hed'])


if __name__ == '__main__':
    unittest.main()
