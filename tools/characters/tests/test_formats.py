"""Unit tests of the importer's formats and helpers on made-up data (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import lzma
import os
import struct
import sys
import tempfile
import unittest
import zlib
from unittest import mock

import numpy as np

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

from ttt2char import bc, lz4, pack                        # noqa: E402
from ttt2char.convert import art, chains, colours, movelist, sizes, strips, tiger, tintblocks  # noqa: E402
from ttt2char.tekken7 import autodump, pak, tkmvst, wwise  # noqa: E402
from ttt2char.ttt2 import archive, bone, bxml, dsp, motion, nud, nus3bank, nut  # noqa: E402


class Archive(unittest.TestCase):
    def test_keys(self):
        # a name's key: CRC-32 with the register starting at zero; a pack member: continued over base-4 digits
        self.assertEqual(archive.key_of('abc.nud'), zlib.crc32(b'abc.nud', 0xFFFFFFFF))
        base = archive.key_of('pack')
        self.assertEqual(archive.member_key(base, 0), base)
        self.assertEqual(archive.member_key(base, 6), zlib.crc32(bytes([2, 1]), base))      # 6 = 1*4 + 2

    def test_scramble_and_pack(self):
        data = bytes(range(256)) * 3 + b'tail'
        once = archive.scramble(data, 0x1234ABCD)
        self.assertNotEqual(once, data)
        self.assertEqual(archive.scramble(once, 0x1234ABCD), data)
        stored = archive.pack(data, 0x55AA55AA)
        self.assertEqual(archive.unpack(stored, 0x55AA55AA), data)

    def test_index(self):
        def chunk(tag, payload):
            return struct.pack('>I', 8 + len(payload)) + tag + payload
        keys, sizes = [0x11111111, 0x22222222], [20, 32]
        offsets, at = [], 0
        for size in sizes:
            offsets.append(at | (size % 16))
            at += (size + 15) & ~15
        offsets.append(at)
        ofs = (chunk(b'ftyp', b'nrfo\0\1\0\1') + chunk(b'head', bytes(20)) +
               chunk(b'ofsi', b''.join(struct.pack('>II', k, 0) for k in keys)) +
               chunk(b'ofsd', b''.join(struct.pack('>I', o) for o in offsets)))
        index = archive.parse_index(ofs)
        self.assertEqual([e[0] for e in index], keys)
        self.assertEqual([e[3] for e in index], sizes)


class Lz4(unittest.TestCase):
    def test_literals_and_matches(self):
        # token 0x4F: 4 literals "abcd", then a match of 4 + 15 + 1 = 20 bytes at distance 4 (overlapping copy);
        # last sequence: 5 literals
        block = bytes([0x4F]) + b'abcd' + struct.pack('<H', 4) + bytes([1]) + bytes([0x50]) + b'vwxyz'
        self.assertEqual(lz4.decompress_block(block, 4 + 20 + 5), b'abcd' * 6 + b'vwxyz')


class Textures(unittest.TestCase):
    def test_bc1_bc3(self):
        y, x = np.mgrid[0:16, 0:16]
        img = np.stack([64 + x * 4, 64 + y * 4, np.full_like(x, 128), 128 + (x + y) * 2], -1).astype(np.uint8)
        for fmt in (0, 2):
            t = nut.make_texture(img, 0x10408000, fmt, mips=3)
            self.assertEqual(len(t['mips']), 3)
            back = nut.read(nut.write(dict(textures=[t])))['textures'][0]
            out = nut.decode(back)[0] if isinstance(nut.decode(back), list) else nut.decode(back)
            rgb = np.asarray(out)[..., :3].astype(int)
            self.assertLess(np.abs(rgb - img[..., :3].astype(int)).mean(), 4, 'format %d' % fmt)


    def test_solid_alpha(self):
        """solid: a blended strand's alpha steepened about the test's reference: the same texels pass it."""
        img = np.zeros((8, 8, 4), np.uint8)
        img[..., :3] = 200
        img[:, ::2, 3] = (100, 70, 100, 70)[0]
        img[:, 1::2, 3] = 70
        t = nut.make_texture(img, 1, 2, mips=2, solid=85)
        a = np.asarray(nut.decode(t))[..., 3].astype(int)
        self.assertGreater(a[0, 0], 130)                                 # 85 + (100 - 85) x 4
        self.assertLess(a[0, 1], 85)                                     # still fails the test
        plain = np.asarray(nut.decode(nut.make_texture(img, 1, 2, mips=2)))[..., 3].astype(int)
        self.assertLess(plain[0, 0], 110)

    def test_a_texture_another_follows_ends_on_16_bytes(self):
        """The game walks the file rounding each texture's end up to 16: a 4 x 4 texture with its smaller levels
        (24 bytes) is filled up when another comes after it, and left as it is when it is the last."""
        small = nut.make_texture(np.full((4, 4, 4), 90, np.uint8), 1, 0, mips=3)
        self.assertEqual(sum(len(m) for m in small['mips']) % 16, 8)
        big = nut.make_texture(np.full((8, 8, 4), 200, np.uint8), 2, 0, mips=1)
        alone, pair = nut.write([small]), nut.write([small, big])
        self.assertEqual(len(alone) % 16, 8)
        self.assertEqual((len(pair) - len(nut.write([big])) + 16) % 16, 0)       # the small one's record: whole 16s
        back = nut.read(pair)
        self.assertEqual([t['gidx'] for t in back['textures']], [1, 2])
        self.assertEqual(back['textures'][1]['mips'], big['mips'])
        self.assertEqual(nut.write(back), pair)                                    # (read and written again: the same)


class Skeleton(unittest.TestCase):
    def test_round_trip(self):
        n = 3
        s = dict(scale=0.98, parent=[-1, 0, 1], t=np.arange(9, dtype=np.float32).reshape(3, 3),
                 r=np.zeros((3, 3), np.float32), opt=[7], params=[1.0] * 8, names=['root', 'a', 'b'],
                 s=np.ones((n, 3), np.float32))
        d = bone.write(s)
        back = bone.read(d)
        self.assertEqual(back['names'], s['names'])
        self.assertEqual(back['parent'], s['parent'])
        self.assertTrue(np.array_equal(back['t'], s['t']))
        self.assertEqual(bone.write(back), d)


class ItemDatabase(unittest.TestCase):
    def test_round_trip(self):
        tree = [dict(tag='InstanceInfo', attrs=[], children=[
                    dict(tag='Instance', attrs=[('label', 'x_1p'), ('index', '1')], children=[
                        dict(tag='Data', attrs=[('Name', 'one'), ('EquipType', 'kind')], children=[]),
                        dict(tag='Model', attrs=[('section', 'A')], children=[])])]),
                dict(tag='OffsetInfo', attrs=[], children=[])]
        d = bxml.write(tree)
        self.assertEqual(d[:4], b'BXML')
        self.assertEqual(bxml.write(bxml.parse(d)), d)


class Model(unittest.TestCase):
    def test_round_trip(self):
        vt, ut = 0x13, 0x12
        verts = np.zeros(3, nud.vertex_dtype(vt, ut))
        verts['pos'] = [[0, 0, 0], [1, 0, 0], [0, 1, 0]]
        verts['pw'] = 100.0
        verts['bones'] = [[1, 0, 0, 0]] * 3
        verts['w'] = [[1, 0, 0, 0]] * 3
        material = dict(flags=0x94010161, zero=0, src=0, dst=0, alpha_test=0, alpha_func=0, ref=0, cull=0x405,
                        u1=0, u2=0, zoff=0, textures=[dict(id=0x10408000, pad4=bytes(6), map=0, wrap_s=1,
                                                         wrap_t=1, min=1, mag=1, mip=1, b17=0, tail=bytes(6))],
                        props=[('NU_colorSamplerUV', [1.0, 1.0, 0.0, 0.0])])
        model = dict(version=0x0201, sphere=(0, 0, 0, 2), bone_first=0, bone_last=1, meshes=[
            dict(name='m', sphere=(0, 0, 0, 2), center=(0, 0, 0), sort_bias=0.0, zero=0, boneflag=4, singlebind=-1,
                 polys=[dict(vtype=vt, uvtype=ut, pflag=0, tail=bytes(12),
                             indices=np.array([0, 1, 2], np.uint16), verts=verts, materials=[material])])])
        d = nud.write(model)
        self.assertEqual(d[:4], b'NDP3')
        self.assertEqual(nud.write(nud.read(d)), d)


class Strips(unittest.TestCase):
    def test_stripify(self):
        rng = np.random.default_rng(1)
        grid = [(r * 6 + c, r * 6 + c + 1, (r + 1) * 6 + c) for r in range(5) for c in range(5)]
        tris = [grid[i] for i in rng.permutation(len(grid))]
        self.assertTrue(strips.check(tris, strips.stripify(tris)))


class Movesets(unittest.TestCase):
    def test_lzma_container(self):
        header = bytearray(0x100)
        header[:4] = b'TKM2'
        struct.pack_into('<I', header, 0x50, 0x100)
        payload = bytes(range(200)) * 10
        struct.pack_into('<Q', header, 0x58, len(payload))
        header[0x60] = 2
        packed = bytes(header) + lzma.compress(payload)
        out = tkmvst.decompress(packed)
        self.assertEqual(out[0x100:], payload)


class Voice(unittest.TestCase):
    def test_fnv(self):
        self.assertEqual(wwise.fnv('ABC'), wwise.fnv('abc'))          # ids hash the lower-case name
        h = 2166136261
        for c in b'abc':
            h = ((h * 16777619) & 0xFFFFFFFF) ^ c
        self.assertEqual(wwise.fnv('abc'), h)

    def test_wwise_ima(self):
        # one mono block: header {sample 0, step index 0}, codes 4 then 0 (low half first), then zeros
        block = struct.pack('<hBB', 0, 0, 0) + bytes([0x04]) + bytes(31)
        fmt = struct.pack('<HHIIHH', 2, 1, 48000, 27000, 36, 4) + struct.pack('<HHI', 6, 0, 0)
        body = b'WAVE' + b'fmt ' + struct.pack('<I', len(fmt)) + fmt + b'data' + struct.pack('<I', len(block)) + block
        rate, a = wwise.decode_wem(b'RIFF' + struct.pack('<I', len(body)) + body)
        self.assertEqual((rate, a.shape), (48000, (1, 64)))
        self.assertEqual(a[0, :2].tolist(), [7, 8])      # step 7: +7; then index 2 (step 9): +9 >> 3

    def test_dsp_round_trip(self):
        t = np.arange(14 * 200)
        x = (8000 * np.sin(t * 0.05) + 3000 * np.sin(t * 0.31)).astype(np.int16)
        rate, back = dsp.read_idsp(dsp.idsp([x, x // 2], 32000))
        self.assertEqual(rate, 32000)
        for orig, got in zip((x, x // 2), back):
            e = got.astype(float) - orig.astype(float)
            self.assertGreater(10 * np.log10((orig.astype(float) ** 2).mean() / max((e ** 2).mean(), 1e-9)), 20)

    def test_nus3bank(self):
        def tone(name, audio, link=None, at=0):
            n = name.encode() + b'\0'
            head = (bytes(4) + b'\x7f' + bytes(3)) if link else (bytes(4) + bytes([0xff, 0xff, 0x27, 0x84]) + b'\x7f' + bytes(3))
            t = bytearray(head + bytes([len(n)]) + n)
            while len(t) % 4:
                t.append(0)
            if link:
                t += b'\xff\xff\xff\xff' + struct.pack('<II', len(link), 1) + b''.join(
                    struct.pack('<fIIII', 1.0, k, 0, 0, 0) for k in link)
            else:
                t += struct.pack('<IIII', 0, 8, at, len(audio)) + bytes(16) + b'\xff\xff\xff\xff' + struct.pack(
                    '<III', 48000, 1, 10) + bytes(8)
            return bytes(t)
        tones = [tone('a_01', b'AAAA' * 4), tone('b_02', b'BB' * 8, at=16), tone('l_00', None, link=[0, 1])]
        table, body = struct.pack('<I', len(tones)), b''
        for t in tones:
            table += struct.pack('<II', 4 + 8 * len(tones) + len(body), len(t))
            body += t
        pack = b'AAAA' * 4 + b'BB' * 8
        chunks = [(b'BINF', struct.pack('<II', 0, 3) + bytes([5]) + b'test\0' + bytes(2) + struct.pack('<I', 7)),
                  (b'TONE', table + body), (b'PACK', pack)]
        toc = struct.pack('<I', len(chunks)) + b''.join(t + struct.pack('<I', len(d)) for t, d in chunks)
        rest = b'BANKTOC ' + struct.pack('<I', len(toc)) + toc + b''.join(t + struct.pack('<I', len(d)) + d
                                                                         for t, d in chunks)
        data = b'NUS3' + struct.pack('<I', len(rest)) + rest
        b = nus3bank.Bank(data)
        self.assertEqual(b.write(), data)
        self.assertEqual([b.name(i) for i in range(3)], ['a_01', 'b_02', 'l_00'])
        self.assertEqual([k for _, k in b.links(2)], [0, 1])
        b.replace(1, b'CCCCCCCC', 32000, 1, 4)
        k = b.append(b.renamed(0, 'a_09'), audio=b'DDDD')
        b2 = nus3bank.Bank(b.write())
        self.assertEqual((b2.audio[1], b2.format(1), b2.name(k), b2.audio[k]), (b'CCCCCCCC', (32000, 1, 4), 'a_09', b'DDDD'))
        # one bank of a fighter's shouts, then its win quotes: the link tone plays the moved tones
        from ttt2char.convert import voice
        merged, first = voice.merge(data, data)
        m = nus3bank.Bank(merged)
        self.assertEqual(first, 3)
        self.assertEqual([m.name(i) for i in range(6)], ['a_01', 'b_02', 'l_00'] * 2)
        self.assertEqual([k for _, k in m.links(5)], [3, 4])
        self.assertEqual((m.audio[3], m.audio[4]), (b'AAAA' * 4, b'BB' * 8))


class CommandList(unittest.TestCase):
    @staticmethod
    def mvlt(commands=None, icons=0, inputs=(bytes([0x20, 0x80, 3, 1]),)):
        """A Tekken 7 MVLT: a move (its 12 commands, icons and one demo of `inputs`), then a drill."""
        strings = bytearray(b'\0')                      # offset 0: the empty string
        def put(s):
            strings.extend(s.encode() + b'\0')
            return len(strings) - len(s.encode()) - 1
        commands = commands or ['cmd%d' % i for i in range(12)]
        names = [put('jp'), put('Move'), put('reading'), put('Move')] + [put(c) for c in commands]
        so = 0x20
        names = [so + o for o in names]
        entry = bytearray(372)
        struct.pack_into('<16I', entry, 0, *names)
        struct.pack_into('<HHHH', entry, 0x44, 0, 1, 0, 1)
        struct.pack_into('<I', entry, 0x14C, icons)
        drill = bytearray(372)
        struct.pack_into('<16I', drill, 0, *names)
        struct.pack_into('<HHHH', drill, 0x44, 0xFFFF, 0, 15, 0)
        while len(strings) % 4:
            strings.append(0)
        eo = so + len(strings)
        do = eo + 2 * 372
        io = do + 24
        demo = struct.pack('<8HIHH', 0, 2000, 0, 0, 0, 0, 0, len(inputs), 0, 0, 0)
        return struct.pack('<4sHHIIIIII', b'MVLT', 1000, 2, 2, 1, so, eo, do, io) + bytes(strings) + bytes(entry) + \
            bytes(drill) + demo + b''.join(inputs)

    def test_convert(self):
        out = movelist.convert(self.mvlt(), log=lambda s: None)
        magic, ver, _, n, nd, so2, eo2, do2, io2 = struct.unpack_from('>4sHHIIIIII', out, 0)
        self.assertEqual((magic, ver, n, nd), (b'MVLT', 2, 1, 1))
        first = struct.unpack_from('>12I', out, eo2)
        self.assertEqual(out[so2 + first[1]:].split(b'\0')[0], b'Move')
        self.assertEqual(out[so2 + first[4]:].split(b'\0')[0], b'cmd1')     # en <- Tekken 7's [5]
        self.assertEqual(out[io2:io2 + 4], bytes([0x80, 0x20, 3, 1]))          # buttons, direction swapped

    def test_bound_icon(self):
        """The icon names the press the definition's bounds mark (convert/move_overrides.py command_bounds), not
        Tekken 7's screw hit; the presses of a stance's way in, before the command's own, are not counted."""
        def icons(m, bounds=None):
            out = movelist.convert(m, log=lambda s: None, bounds=bounds)
            eo = struct.unpack_from('>I', out, 0x14)[0]
            return struct.unpack_from('>HH', out, eo + 84)
        two = '\ue016'                                   # the glyph of 2 (U+E014 + mask)
        d2 = self.mvlt(['', 'During Stance %s (or %s)' % (two, '\ue015')] + [''] * 10, icons=0x100,
                       inputs=[bytes([0x40, 0x10, 1, 1]), bytes([0, 0, 1, 0]), bytes([0, 0x10, 1, 1]),
                               bytes([0, 0, 1, 0])])
        self.assertEqual(movelist.command_presses('During Stance %s (or %s)' % (two, '\ue015')), 1)
        self.assertEqual(icons(d2), (0, 0))                                     # the screw: no bound
        walked = []
        def bounds(presses):
            walked.append(presses)
            return {2: True}
        self.assertEqual(icons(d2, bounds), (0, 0x100))                         # its 1st press, after d+2
        self.assertEqual(walked, [[(0x4, 2, 0), (0x20, 2, 2)]])
        self.assertEqual(icons(d2, lambda presses: {1: True}), (0, 0))          # the way in's press


class Colours(unittest.TestCase):
    def players(self, f, c1, c2):
        """What player 1 and player 2 see of a tint: its two textures as the pack stores them, mixed and compressed
        again by the title."""
        shape, (a, b) = c1.shape[:2], f['ends']
        colour, mask = (bc.decode_bc1(blocks.tobytes(), shape[1], shape[0])[..., :3] / 255
                        for blocks in tintblocks.encode(c1, c2, a, b))
        return (tintblocks.title_blocks(bc.blockify(colours.mixed(colour, mask[..., 1], mask[..., 2], a[p:p + 3],
                                                                  b[p:p + 3]))) for p in (0, 3))

    def test_tint_and_palette(self):
        grid = np.zeros((32, 64, 3, 3), '>f4')
        texts = ['<Colors>\n\t<Color id="0" palette="51" x="64" y="32" s="0" />\n</Colors>']
        pal = colours.Palette(grid.tobytes(), texts)
        c1 = np.full((8, 8, 3), 0.9)
        c1[:, 4:] = (0.8, 0.1, 0.1)                     # red in both
        c2 = c1.copy()
        c2[:, :4] = (0.2, 0.2, 0.25)                     # white -> dark in 2P
        f = colours.tint(c1, c2, pal)
        for got, want in zip(self.players(f, c1, c2), (c1, c2)):
            off = np.abs(got - bc.blockify(want))        # (red in both: it stays so)
            self.assertLess(off.max(), 12 / 255)
            self.assertLess(off.mean(1).max(), 4 / 255)
        (e1, q1, e2, q2), _ = f['groups']
        self.assertNotEqual(e1[:2], (64, 32))            # a cell the game uses is never taken
        g = np.frombuffer(pal.grid_bytes(), '>f4').reshape(32, 64, 3, 3)
        self.assertTrue(np.allclose(g[e2[1] - 1, e2[0] - 1, 1], q2, atol=1e-6))
        xml = colours.palette_xml(texts[0], 61, {51: e1})
        self.assertIn('<Color id="61" palette="51" x="%d" y="%d" s="9" />' % e1[:2], xml)
        self.assertIsNone(colours.tint(c1, c1 + 0.01, pal))

    def test_tint_keeps_the_weave(self):
        """Every shade of a woven pattern in both players' colours: two palette colours, each texel its own shade."""
        weave = np.linspace(0.4, 1.0, 16)[None, :, None] * np.ones((16, 1, 1))
        c1, c2 = weave * (0.6, 0.7, 0.7), weave * (0.3, 0.32, 0.3)
        c1[8:], c2[8:] = weave[8:] * (0.7, 0.2, 0.2), weave[8:] * (0.2, 0.3, 0.8)
        f = colours.tint(c1, c2, colours.Palette(np.zeros((32, 64, 3, 3), '>f4').tobytes(), []))
        for got, want in zip(self.players(f, c1, c2), (c1, c2)):
            self.assertLess(np.abs(got - bc.blockify(want)).max(), 12 / 255)
            self.assertLess(np.abs((got - bc.blockify(want)).mean(1)).max(), 4 / 255)
        self.assertLessEqual(max(max(q1.max(), q2.max()) for _, q1, _, q2 in f['groups']), colours.PALETTE_MOST)

    def test_tint_player_1_first(self):
        """More colours than two palettes hold (white stripes, purple and grey, all changing): player 1's come out
        right, player 2's as near as they can."""
        c1, c2 = np.zeros((20, 20, 3)), np.zeros((20, 20, 3))
        c1[:12], c2[:12] = (0.3, 0.2, 0.6), (0.5, 0.65, 0.05)        # purple -> lime
        c1[12:], c2[12:] = (0.15, 0.15, 0.15), (0.6, 0.6, 0.6)       # dark grey -> light grey
        c1[16:, :4], c2[16:, :4] = (0.9, 0.9, 0.9), (0.55, 0.7, 0.1)  # a white stripe -> lime
        f = colours.tint(c1, c2, colours.Palette(np.zeros((32, 64, 3, 3), '>f4').tobytes(), []))
        one, two = self.players(f, c1, c2)
        self.assertLess(np.abs((one - bc.blockify(c1)).mean(1)).max(), 5 / 255)
        self.assertLess(np.abs((two - bc.blockify(c2)).mean(1))[:20].max(), 12 / 255)

    def test_tint_by_what_is_on_the_body(self):
        """Three changes for two palettes: the one that fills the texture but shows on no triangle does not count."""
        c1, c2 = np.zeros((32, 32, 3)), np.zeros((32, 32, 3))
        c1[:24], c2[:24] = (0.8, 0.7, 0.4), (0.4, 0.4, 0.45)
        c1[24:, :16], c2[24:, :16] = (0.65, 0.15, 0.2), (0.14, 0.14, 0.14)
        c1[24:, 16:], c2[24:, 16:] = (0.16, 0.17, 0.18), (0.7, 0.5, 0.15)
        square = dict(material='top', pos=np.array([(0, 0, 0), (100, 0, 0), (0, 25, 0), (100, 25, 0)], float),
                      uv=np.array([(0, 0.75), (1, 0.75), (0, 1), (1, 1)]) - (0, 1e-6), tris=[(0, 1, 2), (1, 3, 2)])
        places = sizes.places([square], 32, 32)
        self.assertAlmostEqual(places[2].sum(), 2500)
        self.assertGreaterEqual(places[0].min(), 23)
        f = colours.tint(c1, c2, colours.Palette(np.zeros((32, 64, 3, 3), '>f4').tobytes(), []), places)
        one, two = self.players(f, c1, c2)
        self.assertLess(np.abs((one - bc.blockify(c1)).mean(1)).max(), 8 / 255)
        self.assertLess(np.abs((two - bc.blockify(c2)).mean(1))[48:].max(), 5 / 255)

    def test_tint_bright(self):
        """A nearly white block's line ends past white: its ends stay in 5, 6 and 5 bits (64 of 63 was magenta)."""
        rng = np.random.default_rng(1)
        white = np.clip(1.004 - 0.03 * rng.random((1500, 16, 1)) ** 2 - 0.004 * rng.random((1500, 16, 3)), 0, 1)
        x = np.concatenate([white, white * 0.2], -1).astype(np.float32)
        blocks = tintblocks._Blocks(x, np.ones(6), np.full(6, 0.5))
        ends = np.stack(tintblocks._one_value(blocks, rng)[:2])
        self.assertGreaterEqual(ends.min(), 0)
        self.assertTrue((ends <= (31, 63, 31)).all())

    def test_tint_even(self):
        """A light cloth, bluer in its shade, that is dark grey for player 2 (two palettes hold it only nearly): its
        hue does not jump from one block to the next (15 of 255 where the mask's shares were eighths)."""
        rows = np.array([(96, 103, 123, 36, 35, 36), (146, 158, 187, 42, 43, 48), (182, 193, 215, 50, 52, 58)]) / 255
        line = np.stack([np.interp(np.linspace(0, 2, 64), (0, 1, 2), rows[:, i]) for i in range(6)], -1)
        x = np.broadcast_to(line, (64, 64, 6))
        f = dict(ends=(np.array((1.98, 0.67, 0.65, 1.71, 0.64, 2.0)), np.array((0.92, 1.01, 1.18, 0.21, 0.23, 0.28))))
        for got, wanted in zip(self.players(f, x[..., :3], x[..., 3:]), (x[..., :3], x[..., 3:])):
            off = (got - bc.blockify(wanted)).mean(1).reshape(16, 16, 3).mean(0)
            self.assertLess(np.abs(np.diff(off, axis=0)).max(), 9 / 255)

    def test_title_blocks(self):
        """The title's own compressor: a block's ends rounded, its diagonal by the way its channels go together."""
        ramp = np.linspace(0, 1, 16)[:, None]
        up = np.repeat(ramp * 0.5 + 0.25, 3, 1)
        got = tintblocks.title_blocks(np.stack([up, np.concatenate([1 - up[:, :1], up[:, 1:]], 1)]))
        self.assertLess(np.abs(got[0] - up).max(), 0.1)
        self.assertLess(np.abs(got[1, :, 0] - (1 - up[:, 0])).max(), 0.1)          # (red falls as the others rise)
        self.assertEqual(len(np.unique(got[0], axis=0)), 4)

    def test_fine_blocks(self):
        """A nearly even picture: each block's own colour to a third of what 5 and 6 bits hold."""
        rng = np.random.default_rng(4)
        skin = np.repeat(np.repeat(rng.uniform(100, 180, (16, 16, 3)), 4, 0), 4, 1) + rng.normal(0, 0.5, (64, 64, 3))
        img = np.concatenate([np.clip(skin + 0.5, 0, 255), np.full((64, 64, 1), 255)], 2).astype(np.uint8)
        off = [np.abs((bc.blockify(bc.decode_bc1(bc.encode(img, 0, fine=fine), 64, 64)[..., :3].astype(float))
                       - bc.blockify(img[..., :3].astype(float))).mean(1)).mean() for fine in (False, True)]
        self.assertLess(off[1], 0.8)
        self.assertLess(off[1], 0.7 * off[0])

    def test_palette_offset(self):
        """A palette colour's cell: the colour, and what the game adds to a shade before it multiplies the two."""
        pal = colours.Palette(np.ones((32, 64, 3, 3), '>f4').tobytes(), [])
        tint, added = pal.place((0.5, 1.5, 0.2), True, 0.0), pal.place((0.5, 0.6, 0.2))
        g = np.frombuffer(pal.grid_bytes(), '>f4').reshape(32, 64, 3, 3)
        np.testing.assert_allclose(g[tint[1] - 1, tint[0] - 1], [(0.5, 1.5, 0.2), (0, 0, 0), (0, 0, 0)])
        np.testing.assert_allclose(g[added[1] - 1, added[0] - 1], [(0.5, 0.6, 0.2)] * 3)

    def test_drawn_triangles(self):
        """Two triangles side by side over a mask drawn in a band of the left one: the right one draws nothing; with a
        margin reaching it, both; UVs past 1 repeat the texture; a triangle smaller than a texel finds its texel."""
        mask = np.zeros((64, 64), np.uint8)
        mask[:, 20:28] = 255                                    # texels x 20..27 drawn
        uv = np.array([[0, 0], [0.5, 0], [0, 1], [0.5, 1], [1.0, 0]], np.float64)
        left, right = [0, 1, 2], [1, 4, 3]                       # (texels x 0..32 / x 32..64)
        self.assertEqual(colours.drawn_triangles(uv, [left, right], mask, 150).tolist(), [True, False])
        self.assertEqual(colours.drawn_triangles(uv, [left, right], mask, 150, margin=6).tolist(), [True, True])
        self.assertEqual(colours.drawn_triangles(uv + [1.0, 0], [left, right], mask, 150).tolist(), [True, False])
        tiny = np.array([[0.375, 0.5], [0.3751, 0.5], [0.375, 0.5001], [0.7, 0.5], [0.7001, 0.5], [0.7, 0.5001]])
        self.assertEqual(colours.drawn_triangles(tiny, [[0, 1, 2], [3, 4, 5]], mask, 150).tolist(), [True, False])
        self.assertFalse(colours.drawn_triangles(uv, [left, right], mask // 2, 150).any())   # (under the ref)
        self.assertEqual(colours.drawn_triangles(uv, np.zeros((0, 3), np.int64), mask, 150).tolist(), [])


class Lettering(unittest.TestCase):
    @staticmethod
    def name(widths, spaces=()):
        """A made-up name picture: opaque bars as letters (3 pixels apart, wider at `spaces`), a dark shadow."""
        pic = np.zeros((20, 8 + sum(widths) + 3 * len(widths) + 8 * len(spaces) + 8, 4), np.float32)
        x = 8
        for i, w in enumerate(widths):
            if i in spaces:
                x += 8
            pic[5:15, x:x + w] = (0.8, 0.8, 0.8, 1.0)
            x += w + 3
        solid = pic[..., 3] == 1.0
        for dy in (-1, 0, 1):
            for dx in (-1, 0, 1):
                near = np.roll(np.roll(solid, dy, 0), dx, 1) & ~solid
                pic[near] = (0.0, 0.0, 0.0, 0.5)
        return pic

    def test_letters(self):
        letters = art.Letters()
        letters.learn('AB C', self.name([4, 6, 5], spaces=(2,)))
        letters.learn('BA', self.name([6, 4]))
        self.assertEqual(sorted(letters.glyphs), ['A', 'B', 'C'])
        pic = letters.picture('CAB')
        cols = np.nonzero((pic[..., 3] > 0.95).any(0))[0]
        runs = np.split(cols, np.nonzero(np.diff(cols) > 1)[0] + 1)
        self.assertEqual([len(r) for r in runs], [5, 4, 6])              # C, A, B as learnt
        self.assertEqual([runs[i + 1][0] - runs[i][-1] - 1 for i in range(2)], [3, 3])
        self.assertTrue(0.4 < pic[10, cols[0] - 1, 3] < 0.6)            # the shadow next to a letter
        self.assertIsNone(letters.picture('Q'))


class Tiger(unittest.TestCase):
    @staticmethod
    def matrix(t, r):
        m = np.eye(4)
        m[:3, :3] = bone.matrix_from_euler_xyz(np.asarray(r, np.float64))
        m[:3, 3] = t
        return m

    def test_bones_and_channels(self):
        skel = dict(scale=1.0, parent=[-1], t=np.array([[0, 1000, 0]], np.float32), r=np.zeros((1, 3), np.float32),
                    s=np.ones((1, 3), np.float32), opt=[0], params=[1.0] * 8, names=['cha:HARA_ROT1'],
                    names_raw=None)
        root = self.matrix((0, 900, -400), (np.pi / 2, 0, 0))
        body = root @ self.matrix((300, 0, 0), (0, 0.3, 0))
        s, first = tiger.append_bones(skel, dict(names=['Root', 'Body'], parents=[-1, 0], world=[root, body]))
        self.assertEqual((first, s['names'][1:], s['parent'], s['opt']),
                         (1, ['cha:OPT600_Root', 'cha:OPT601_Body'], [-1, 0, 1], [0, 600, 601]))
        hide = self.matrix((0, tiger.HIDE_Y, 0), (0, 0, 0))
        w = bone.world_matrices(bone.read(bone.write(s)))
        self.assertTrue(np.allclose(w[1], hide @ root, atol=1e-2) and np.allclose(w[2], hide @ body, atol=1e-2))
        moved = self.matrix((0, 0, 200), (0, 0, 0))
        worlds = np.array([[root, body], [moved @ root, moved @ body @ self.matrix((0, 0, 0), (0.2, 0, 0))]])
        ch = tiger.channels(worlds, s, first, [0, 1])
        self.assertEqual([d for d, _ in ch], [11, 7, 3, 11, 7, 3])
        hara = bone.world_matrices(s)[0]
        for f in range(2):
            r = hara @ self.matrix(ch[0][1][f], ch[1][1][f])
            b = r @ self.matrix(ch[3][1][f], ch[4][1][f])
            self.assertTrue(np.allclose(r, worlds[f][0], atol=1e-3) and np.allclose(b, worlds[f][1], atol=1e-3))
        self.assertTrue(np.allclose(ch[0][1][2], s['t'][1]) and np.allclose(ch[4][1][2], s['r'][2]))  # parked
        a = tiger.raw_animation(ch)
        self.assertEqual(struct.unpack_from('>HHI6I', a, 0), (0xC8, 6, 3, 11, 7, 3, 11, 7, 3))
        self.assertEqual(len(a), 8 + 6 * 4 + 3 * 6 * 12)

    def test_spring_file(self):
        def mop(numbers, fill):
            out = struct.pack('>f', 5.0) + bytes(28) + struct.pack('>I', len(numbers)) + bytes(12)
            for n in numbers:
                out += struct.pack('>I', n) + bytes([fill + n % 7]) * (tiger.MOP_ENTRY - 4)
            return out + bytes(16)
        donor, template = mop([0], 1), mop([600, 601], 9)
        out = tiger.spring_file(donor, template, 3)
        n, = struct.unpack_from('>I', out, 0x20)
        entries = [out[0x30 + 0x60 * k:0x30 + 0x60 * (k + 1)] for k in range(n)]
        self.assertEqual([struct.unpack_from('>I', e)[0] for e in entries], [0, 600, 601, 602])
        self.assertEqual(entries[0], donor[0x30:0x90])
        self.assertTrue(all(e[4:] == template[0x34:0x90] for e in entries[1:]))
        self.assertEqual((out[:0x20], len(out)), (donor[:0x20], 0x30 + 0x60 * 4 + 16))

    def test_replace_mota(self):
        old = motion.extend_mota(b'MOTA\x00\x01\x00\x00' + struct.pack('>II', 0x14, 0) + bytes(4), [b'a' * 8, b'b' * 4])
        new = motion.replace_mota(old, [b'c' * 6])
        e, offs = motion.mota_offsets(new)
        self.assertEqual((e, len(offs), new[offs[0]:offs[0] + 6]), ('>', 1, b'c' * 6))


class Places(unittest.TestCase):
    def test_choose_slot(self):
        with tempfile.TemporaryDirectory() as folder:
            def install(code, slot=None):
                os.makedirs(os.path.join(folder, code))
                with open(os.path.join(folder, code, 'character.ini'), 'w') as f:
                    f.write('code = %s\ndonor = jun\n' % code + ('slot = %d\n' % slot if slot is not None else ''))
            self.assertEqual(pack.choose_slot(folder, 'aaa'), 0)
            install('bbb', 1)
            self.assertEqual((pack.choose_slot(folder, 'aaa'), pack.choose_slot(folder, 'bbb')), (0, 1))
            install('ccc')                                  # an old pack naming no place: the first free one
            self.assertEqual(pack.places_of(pack.installed(folder)), {'bbb': 1, 'ccc': 0})
            self.assertEqual((pack.choose_slot(folder, 'aaa'), pack.choose_slot(folder, 'ccc')), (2, 0))
        self.assertEqual(pack.place(0), dict(id=64, row=58, column=19, grid_row=0, anchor='edd', columns=0))
        self.assertEqual((pack.place(5)['row'], pack.place(7)['column'], pack.place(7)['id']), (69, 23, 71))
        self.assertEqual(pack.place(len(pack.CELLS) + len(pack.ROW_CELLS))['anchor'], None)
        cells = [(c[0], c[1]) for c in pack.CELLS]
        self.assertEqual(len(set(cells)), len(cells))


class Chains(unittest.TestCase):
    def test_turn(self):
        for a, b in (((1, 0, 0), (0, -1, 0)), ((0, 1, 0), (0.6, 0, -0.8)), ((1, 0, 0), (-1, 0, 0))):
            a, b = np.array(a, float), np.array(b, float)
            r = chains.turn(a, b)
            self.assertTrue(np.allclose(r @ a, b) and np.allclose(r @ r.T, np.eye(3)))
            self.assertAlmostEqual(np.linalg.det(r), 1.0)

    def model(self):
        """A head bone and a three-bone chain sticking out along +x (the head scaled 1.2, as Tekken 7's are)."""
        world = np.tile(np.eye(4), (4, 1, 1))
        world[0][:3, :3] *= 1.2
        world[1:, :3, 3] = [(100, 0, 0), (300, 0, 0), (500, 0, 0)]
        world[1:, :3, :3] *= 1.2
        pos = np.array([[200.0, 10, 0], [400, -10, 0], [50, 0, 0]])
        joints = np.array([[1, 2] + [0] * 6, [2, 3] + [0] * 6, [0] * 8])
        weights = np.array([[0.5, 0.5] + [0] * 6, [1.0] + [0] * 7, [1.0] + [0] * 7])
        streams = dict(pos=pos, nrm=np.tile([0.0, 1, 0], (3, 1)), tan=np.tile([1.0, 0, 0, 1], (3, 1)),
                       joints=joints, weights=weights)
        return dict(bones=dict(names=['Head', 'Hair_OPT001', 'Hair_OPT002', 'Hair_OPT003end'],
                               parents=[-1, 0, 1, 2], world=world),
                    prims=[dict(streams), dict(streams)],
                    parts=dict(har=dict(names=['Head', 'X', 'Hair_OPT001', 'Hair_OPT002', 'Hair_OPT003end'],
                                        parents=[-1, 0, 0, 2, 3], remap=np.array([0, 0, 1, 2, 3]))))

    def test_drape(self):
        k = self.model()
        bones = chains.find(k, 'har', 'Hair_OPT001')
        self.assertEqual(bones, [1, 2, 3])
        moved = chains.drape(k, [(bones, [(0, -1, 0)])])           # one direction for every link: straight down
        w = k['bones']['world']
        self.assertEqual(moved, 2)
        self.assertTrue(np.allclose(w[1:, :3, 3], [(100, 0, 0), (100, -200, 0), (100, -400, 0)]))
        p = k['prims'][0]['pos']
        self.assertTrue(np.allclose(p[1], (90, -300, 0)))           # 100 along the second link, 10 off it
        self.assertTrue(np.allclose(p[2], (50, 0, 0)))              # the head's vertex stays
        self.assertTrue(np.allclose(p[0], (110, -100, 0)))          # on two bones that turn alike
        self.assertTrue(np.allclose(k['prims'][1]['pos'], p))       # shared streams moved once

    def test_bones_and_springs(self):
        k = self.model()
        bones = chains.find(k, 'har', 'Hair_OPT001')
        chains.drape(k, [(bones, [(0, -1, 0)])])
        skel = dict(scale=1.0, parent=[-1], t=np.array([[0, 0, 0]], np.float32), r=np.zeros((1, 3), np.float32),
                    s=np.ones((1, 3), np.float32), opt=[0], params=[1.0] * 8, names=['cha:ATAMA_jnt_assist'],
                    names_raw=None)
        s, made = chains.append_bones(skel, k, [bones], [0])
        self.assertEqual((made, s['parent'], s['opt']), ([[1, 2, 3]], [-1, 0, 1, 2], [0, 300, 301, 302]))
        self.assertEqual(s['names'][1], 'cha:OPT300_Hair_OPT001')
        w = bone.world_matrices(bone.read(bone.write(s)))
        for i, b in enumerate(bones):
            frame = k['bones']['world'][b].copy()
            frame[:3, :3] /= np.linalg.norm(frame[:3, :3], axis=0)
            self.assertTrue(np.allclose(w[1 + i], frame, atol=1e-3))
        self.assertTrue(np.allclose(s['t'][2], (200, 0, 0), atol=1e-3))   # a link along its parent's x axis

        def mop(numbers, colliders, fill):
            out = struct.pack('>f', 5.0) + bytes(28) + struct.pack('>I', len(numbers)) + bytes(12)
            for n in numbers:
                out += struct.pack('>I', n) + bytes([fill]) * (chains.MOP_ENTRY - 4)
            out += struct.pack('>I', len(colliders)) + bytes(12)
            return out + b''.join(struct.pack('>II', 1, c) + bytes(chains.MOP_COLLIDER - 8) for c in colliders)
        out = chains.spring_file(mop([0], [], 1), mop([150, 160], [73], 2), [300, 301], template=160)
        n, = struct.unpack_from('>I', out, chains.MOP_COUNT)
        entries = [out[0x30 + 0x60 * i:0x30 + 0x60 * (i + 1)] for i in range(n)]
        self.assertEqual([struct.unpack_from('>I', e)[0] for e in entries], [0, 300, 301])
        self.assertTrue(entries[0][4:] == bytes([1]) * 0x5C and entries[2][4:] == bytes([2]) * 0x5C)
        at = 0x30 + 0x60 * n
        self.assertEqual(struct.unpack_from('>I4xII', out, at)[0], 1)
        self.assertEqual(struct.unpack_from('>II', out, at + 16), (1, 73))
        self.assertEqual(len(out), at + 16 + chains.MOP_COLLIDER)

    def test_hanging_chains_swing_like_the_games_longest_hair(self):
        """Each bone takes the template tail's entry as far along it, with its own length, and touches what its chain can
        reach and it does not rest in."""
        def entry(number, flags, first):
            return struct.pack('>I11fI', number, first, 20, 80 - first, 300, .5, -.5, .5, -.5, 1, 1, .5, flags).ljust(
                chains.MOP_ENTRY, b'\0')
        tail = [entry(chains.SPRING_FIRST + i, 0x60 if i < 8 else 0, 40 - i) for i in range(chains.SPRING_LINKS)]
        template = (struct.pack('>f', 5.0) + bytes(28) + struct.pack('>I', len(tail)) + bytes(12) + b''.join(tail)
                    + bytes(16))
        # a head at 1600, a chain of five down its side from there (100 mm each), another bone, a chain of two
        names = ['cha:ATAMA_jnt'] + ['cha:OPT30%d_a' % i for i in range(5)] + ['cha:OPT800_blade', 'cha:OPT305_b',
                                                                                'cha:OPT306_b']
        skel = dict(names=names, parent=[-1, 0, 1, 2, 3, 4, 0, 0, 7], opt=[0, 300, 301, 302, 303, 304, 800, 305, 306],
                    t=np.array([(0, 1600, 0), (200, 0, 0)] + [(0, -100, 0)] * 4 + [(0, 0, 0), (-200, 0, 0), (0, -50, 0)], float),
                    r=np.zeros((9, 3)), s=np.ones((9, 3)))
        self.assertEqual(chains.of_skeleton(skel), [[1, 2, 3, 4, 5], [7, 8]])
        size = np.array([60.0, 60.0, 60.0])
        far, round_a_bone = (0, np.array([200.0, -900.0, 0.0]), size), (0, np.array([200.0, -300.0, 0.0]), size)
        made = chains.swinging(skel, template, [far, round_a_bone])
        self.assertEqual([e[:3] for e in made['entries']],
                         [(300, 0, 100.0), (301, 1, 100.0), (302, 2, 100.0), (303, 3, 100.0), (304, 4, 100.0),
                          (305, 0, 50.0), (306, 1, 50.0)])
        # (400 mm of the 500 a whole tail's entries take: up to its sixth bone; 50 mm: hardly past the first)
        self.assertEqual([e[3]['parameters'][0] for e in made['entries']], [40, 38, 37, 35, 34, 40, 39])
        with mock.patch.object(chains, 'SHORT', 400.0):
            whole = chains.swinging(skel, template, [])['entries']
        self.assertEqual([e[3]['parameters'][0] for e in whole], [40, 38, 36, 34, 32, 40, 39])
        self.assertEqual([e[3]['flags'] for e in whole], [0x60, 0x60, 0x60, 0x60, 0, 0x60, 0x60])
        self.assertEqual(made['pairs'], [(304, 1)])      # (303 rests in it, 302 and the short chain do not reach it)
        self.assertEqual((len(made['capsules']), made['links']), (2, []))
        with self.assertRaises(ValueError):
            chains.swinging(skel, template[:chains.MOP_COUNT] + bytes(16), [])

    def test_locks(self):
        """The hair's own chains that hang and hold vertices, but the named ones; they keep their shape, and their bones'
        X axes come to lie along the links (align)."""
        def chain(name, at, step, n=3):
            return [('%s_OPT%03d' % (name, i + 1), np.add(at, np.multiply(step, i))) for i in range(n)]
        groups = [chain('Tail', (0, 1700, -80), (0, -100, -20)), chain('Named', (50, 1700, 0), (0, -100, 0)),
                  chain('Up', (0, 1700, 0), (0, 60, 0)), chain('Short', (80, 1700, 0), (0, -30, 0)),
                  chain('Bare', (-80, 1700, 0), (0, -100, 0))]
        names, parents, world = ['Head'], [-1], [np.eye(4)]
        for group in groups:
            for i, (name, at) in enumerate(group):
                parents.append(0 if i == 0 else len(names) - 1)
                names.append(name)
                world.append(np.eye(4))
                world[-1][:3, 3] = at
        count = 40 * (len(names) - 1)
        joints = np.repeat(np.arange(1, len(names)), 40)[:, None]
        weights = np.where(np.char.startswith(np.array(names)[joints], 'Bare'), 0.0, 1.0)
        prims = [dict(pos=np.zeros((count, 3)), nrm=np.ones((count, 3)), tan=np.ones((count, 4)), joints=joints,
                      weights=weights, tris=np.arange(count)[:count // 3 * 3].reshape(-1, 3))]
        part = dict(names=names, parents=parents, remap=np.arange(len(names)))
        k = dict(bones=dict(names=names, parents=parents, world=np.array(world)), prims=prims, parts={'har': part})
        self.assertEqual(chains.locks(k, [[4, 5, 6]]), [('har', [1, 2, 3])])
        self.assertEqual(chains.locks(k), [('har', [1, 2, 3]), ('har', [4, 5, 6])])
        self.assertEqual(chains.locks(dict(k, parts={'bdu': part})), [])        # (cloth is convert/cloth.py's)
        other = dict(part, names=[x.replace('Tail_OPT003', 'Tai_OPT003') for x in names])       # (a bone named otherwise)
        self.assertEqual(chains.locks(dict(k, parts={'har': other}))[0], ('har', [1, 2, 3]))
        self.assertEqual(chains.find(dict(k, parts={'har': other}), 'har', 'Tail_OPT001'), [1, 2])
        before = k['bones']['world'].copy()
        chains.align(k, [[1, 2, 3]])
        self.assertEqual(chains.drape(k, [([1, 2, 3], None)]), 0)
        self.assertTrue(np.array_equal(k['bones']['world'][:, :3, 3], before[:, :3, 3]) and not prims[0]['pos'].any())
        for b in (1, 2, 3):
            self.assertTrue(np.allclose(k['bones']['world'][b][:3, 0], chains._unit([0, -100, -20])))
        self.assertTrue(np.array_equal(k['bones']['world'][4:], before[4:]))


class Materials(unittest.TestCase):
    def test_classify(self):
        from ttt2char.convert.model import classify
        self.assertEqual(classify('MI_CH_x_skin_face', 'M_CH_skin_wet_SSP', None), ('skin', True, False))
        self.assertEqual(classify('MI_CH_knm_knm_face', 'M_CH_skin_wet_SSP_metallic', None), ('skin', True, False))
        self.assertEqual(classify('MI_CH_x_Eyes', 'M_CH_Eye_IN', None), ('eye', False, False))
        self.assertEqual(classify('MI_CH_mrx_eye', 'M_CH_mrx_eye', None), ('eye', False, False))
        self.assertIsNone(classify('MI_CH_x_Eye_ADD', 'M_CH_Eye_ADD', None))
        self.assertIsNone(classify('MI_CH_tear', 'M_CH_tear', None))
        self.assertEqual(classify('MI_CH_x_teeth', 'M_CH_simple_skin', None), ('mouth', False, False))
        self.assertEqual(classify('MI_CH_mouth', 'M_CH_simple_skin', None), ('mouth', True, False))
        self.assertEqual(classify('MI_CH_x_eyelash', 'M_CH_trans', None), ('overlay', False, True))
        self.assertEqual(classify('MI_CH_x_har_1p', 'M_CH_AnisoHair_Pass1', None), ('hair', False, True))
        lace = np.ones((8, 8), np.float32)
        lace[:2] = 0
        self.assertEqual(classify('MI_CH_x_bdu', 'M_CH_Base_mask', lace), ('cloth', True, True))
        self.assertEqual(classify('MI_CH_x_bdu', 'M_CH_Base', np.ones((8, 8))), ('cloth', True, False))

    def test_prop_material_slots(self):
        """M_CH_Prop (the weapon items' base: Negan's knife) names its colour and normal maps 'Diffuse_Map' and
        'Normal_Map': the albedo is its colour texture, the normal map is its 'Normal'."""
        from ttt2char.convert.model import bake_albedo
        from ttt2char.tekken7.material import Materials as Tekken7Materials
        mats = Tekken7Materials(None)
        prop = {'vectors': {}, 'scalars': {}, 'textures': {'Diffuse_Map': '/Game/T_D', 'Normal_Map': '/Game/T_N'},
                'overrides': {}, 'base': '/Game/M_CH_Prop.M_CH_Prop', 'base_class': 'Material'}
        mats._resolve = lambda path: prop
        mats._defaults['/Game/M_CH_Prop.M_CH_Prop'] = {'vectors': {}, 'scalars': {}, 'textures': {}, 'fixed': []}
        eff = mats.effective('/Game/MI_CH_knife.MI_CH_knife')
        self.assertEqual((eff['base'], eff['textures']['Normal']), ('M_CH_Prop', '/Game/T_N'))

        class Textures:
            @staticmethod
            def exists(path):
                return path in ('/Game/T_D', '/Game/T_N')

            @staticmethod
            def linear(path):
                return np.full((4, 4, 3), 0.25 if path == '/Game/T_D' else 0.5, np.float32), None
        rgb, alpha = bake_albedo(eff, Textures())
        self.assertTrue(np.allclose(rgb, 0.25))
        self.assertIsNone(alpha)
        prop['textures'] = {'Diffuse': '/Game/T_D', 'Normal': '/Game/T_X', 'Normal_Map': '/Game/T_N'}
        self.assertEqual(mats.effective('/Game/MI_CH_x.MI_CH_x')['textures']['Normal'], '/Game/T_X')   # its own kept

    def test_a_masked_helmet_takes_its_colours_and_glow(self):
        """M_CH_Base_machieru_face (Gigas's helmet) names its colour texture 'Diffuse': mixed from its colours by
        the mask as any other cloth, and its glow map lights it in the fourth."""
        from ttt2char.convert.model import bake_albedo

        class Textures:
            images = {'d': (0.5, 0.5, 0.5), 'm': (1.0, 0.0, 0.0), 'e': (0.0, 0.0, 0.0), 'lit': (0.5, 0.5, 0.5)}

            @classmethod
            def exists(cls, path):
                return path in cls.images

            @classmethod
            def linear(cls, path):
                return np.full((4, 4, 3), cls.images[path], np.float32), np.ones((4, 4), np.float32)
        colours = {'Color0%d' % (i + 1): dict(zip('rgba', c + (1.0,)))
                   for i, c in enumerate(((0.2, 0.1, 0.05), (1.0, 1.0, 1.0), (1.0, 1.0, 1.0), (1.0, 0.1, 0.0)))}
        eff = {'base': 'M_CH_Base_machieru_face', 'vectors': colours, 'scalars': {},
               'textures': {'Diffuse': 'd', 'MaskMap': 'm', 'Emissive': 'e'}}
        np.testing.assert_allclose(bake_albedo(eff, Textures)[0][0, 0], (0.1, 0.05, 0.025), atol=1e-6)
        eff['textures']['Emissive'] = 'lit'
        np.testing.assert_allclose(bake_albedo(eff, Textures)[0][0, 0], (1.0, 0.218, 0.025), atol=1e-3)

    def test_hair_of_several_dyes(self):
        """A *_mask hair shader mixes up to four colours by its mask (Kunimitsu's black hair with violet and crimson
        ends); how much of a texel is not of the first; a beard's (Metallic 0) HairTipsAdd is no part of its colour."""
        from ttt2char.convert.model import bake_albedo, hair_colour

        class Textures:
            mask = np.zeros((4, 4, 3), np.float32)

            @staticmethod
            def exists(path):
                return path is not None

            @classmethod
            def linear(cls, path):
                return cls.mask if path == 'm' else np.full((4, 4, 3), 0.5, np.float32), np.ones((4, 4), np.float32)
        Textures.mask[..., 0], Textures.mask[2:, :, 1] = 1, 1        # (red: Color01, green over it: Color03)
        black, white, crimson = (0.02, 0.02, 0.02), (0.8, 0.8, 0.8), (0.4, 0.0, 0.05)
        eff = {'base': 'M_CH_AnisoHair_Pass1_mask', 'scalars': {}, 'textures': {'ColorTexture': 'd', 'MaskMap': 'm'},
               'vectors': {'Color0%d' % (i + 1): dict(zip('rgba', c + (1.0,)))
                           for i, c in enumerate((black, white, crimson, white))}}
        rgb, share = bake_albedo(eff, Textures)[0], hair_colour(eff, Textures, (4, 4))[1]
        np.testing.assert_allclose(rgb[0, 0], np.array(black) / 2, atol=1e-6)
        np.testing.assert_allclose(rgb[3, 0], np.array(crimson) / 2, atol=1e-6)
        self.assertEqual((share[0, 0], share[3, 0]), (0, 1))
        eff['base'] = 'M_CH_AnisoHair_Pass1'
        self.assertIsNone(hair_colour(eff, Textures, (4, 4))[1])
        eff['fixed'], eff['scalars'] = ['g'], {'HairTipsAdd': 5.0, 'Metallic': 0.0}
        np.testing.assert_allclose(bake_albedo(eff, Textures)[0][3, 0], np.array(black) / 2, atol=1e-6)
        eff['scalars']['Metallic'] = 0.6
        np.testing.assert_allclose(bake_albedo(eff, Textures)[0][3, 0], black, atol=1e-6)

    def test_every_skin_takes_its_multiply(self):
        """Tekken 7's skin materials have several bases with the same colour terms: Multiply makes Leroy (0.18, a
        _metallic base) and Akuma (0.4, M_CH_skin_wet) dark on light textures."""
        from ttt2char.convert.model import bake_albedo
        from ttt2char.convert.srgb import hue_turn

        class Textures:
            @staticmethod
            def exists(path):
                return path is not None

            @staticmethod
            def linear(path):
                return np.full((4, 4, 3), (0.4, 0.2, 0.1), np.float32), None
        for base in ('M_CH_skin_wet_SSP', 'M_CH_skin_wet_SSP_metallic', 'M_CH_skin_wet', 'M_CH_skin_wet_ao_SSP'):
            eff = {'base': base, 'textures': {'Diffuse': '/Game/T_D'}, 'vectors': {},
                   'scalars': {'Multiply': 0.25, 'Desaturation': 0.0}}
            np.testing.assert_allclose(bake_albedo(eff, Textures())[0][0, 0], (0.1, 0.05, 0.025), atol=1e-6)
            eff['textures']['Specular'] = '/Game/T_S'       # (its blue shades the folds: the _ao base has another map)
            shaded = (0.1, 0.05, 0.025) if '_ao' in base else (0.01, 0.005, 0.0025)
            np.testing.assert_allclose(bake_albedo(eff, Textures())[0][0, 0], shaded, atol=1e-6)
        turned = hue_turn(np.array([[[0.4, 0.2, 0.1]]], np.float32), np.float32(2 * np.pi / 3))
        np.testing.assert_allclose(turned[0, 0], (0.1, 0.4, 0.2), atol=1e-6)
        eff = {'base': 'M_CH_skin_wet', 'textures': {'Diffuse': '/Game/T_D'}, 'vectors': {}, 'scalars': {'Hue': -0.02}}
        redder = bake_albedo(eff, Textures())[0][0, 0]
        self.assertGreater(redder[2], 0.1)                      # (turned from yellow to red: more blue, as bright)
        self.assertAlmostEqual(float(redder.sum()), 0.7, places=5)

    def test_texture_budget(self):
        from ttt2char.convert.model import TextureBank
        bank = TextureBank()
        img = np.zeros((128, 128, 4), np.uint8)
        a = bank.add(('img', 'a', 0, False), img, 0)
        n = bank.add(('nrm', 'n'), img, 2)
        bank.add(('img', 'b', 2, True), img, 2)
        size = sum(len(m) for t in bank.textures for m in t['mips'])
        self.assertEqual(bank.fit(size), 0)
        self.assertEqual(bank.fit(size - 1), 1)                 # the normal map first (BC3, as big as b)
        t = bank.textures[n - bank.first]
        self.assertEqual((t['w'], t['h'], len(t['mips']), t['gidx']), (64, 64, 3, n))
        self.assertEqual(bank.textures[a - bank.first]['w'], 128)
        self.assertEqual(bank.fit(0), 2)                        # down to 64 at most
        self.assertTrue(all(t['w'] == 64 for t in bank.textures))
        new = bank.keep([n, bank.first + 2])                    # a's left out: the others numbered again
        self.assertEqual(new, {n: bank.first, bank.first + 2: bank.first + 1})
        self.assertEqual([t['gidx'] for t in bank.textures], [bank.first, bank.first + 1])
        self.assertEqual(bank.reliefs, {0})
        self.assertEqual(len(bank.sources), 2)

    def test_texture_budget_dry_run(self):
        """fit(dry=True) halves nothing and says what fit() would; halved() is the image fit() leaves."""
        from ttt2char.convert.model import TextureBank
        bank = TextureBank()
        rng = np.random.default_rng(1)
        for i, side in enumerate((256, 128, 128)):
            bank.add(('img', i, 2, True), rng.integers(0, 256, (side, side, 4), dtype=np.uint8), 2)
        size = sum(len(m) for t in bank.textures for m in t['mips'])
        dry = bank.fit(size // 3, dry=True)
        self.assertEqual([t['w'] for t in bank.textures], [256, 128, 128])
        expect = [bank.halved(i, dry.get(i, 0)) for i in range(3)]
        self.assertEqual(bank.fit(size // 3), sum(dry.values()))
        self.assertTrue(all((bank.sources[i] == expect[i]).all() for i in range(3)))
        self.assertEqual(bank.textures[0]['w'], 256 >> dry.get(0, 0))


class Cells(unittest.TestCase):
    def test_cells(self):
        # every cell its own (column, row), the top-row ends first, the columns beyond the grid after
        cells = [(c[0], c[1]) for c in pack.CELLS]
        self.assertEqual(len(set(cells)), len(cells))
        self.assertTrue(all(r == 0 and 0 <= c <= 22 for c, r in cells[:7]))
        self.assertTrue(all(c < 0 or c > 22 for c, _ in cells[7:]))
        self.assertEqual(pack.place(9), dict(id=73, row=73, column=23, grid_row=1, anchor='kum', columns=1))
        # the new top row: every column but the '?' one, from the centre out
        row = [(c[0], c[1]) for c in pack.ROW_CELLS]
        self.assertEqual(sorted(row), [(c, -1) for c in range(-2, 25) if c != 11])
        self.assertEqual([abs(c - 11) for c, _ in row], sorted(abs(c - 11) for c, _ in row))
        self.assertEqual(pack.place(19), dict(id=83, row=83, column=12, grid_row=-1, anchor='kum', columns=-10))
        every = cells + row
        self.assertEqual(len(set(every)), len(every))
        # the grid has the new row only for a fighter past the title's grid's room
        self.assertFalse(pack.needs_new_row(range(19)))
        self.assertFalse(pack.needs_new_row([]))
        self.assertTrue(pack.needs_new_row([0, 19]))

    def test_cells_as_the_port(self):
        # roster.cpp kCells, kRowCells: the same cells in the same order
        import re
        with open(os.path.join(pack.REPOSITORY, 'runtime', 'src', 'title', 'roster.cpp')) as f:
            text = f.read()
        for name, cells in (('kCells', pack.CELLS), ('kRowCells', pack.ROW_CELLS)):
            body = re.search(name + r'\[\] = \{(.*?)\};', text, re.S).group(1)
            port = [(int(c), int(r)) for c, r in re.findall(r'\{(-?\d+), (-?\d+)\}', body)]
            self.assertEqual(port, [(c[0], c[1]) for c in cells], name)


class Effects(unittest.TestCase):
    def test_textures_of(self):
        from ttt2char.convert import effects
        alo = b'OELA' + bytes(12) + b'AL_EFFECT\0tfm_x00.nut\0tfm_cmn_part03.nut\0\0'
        self.assertEqual(effects.textures_of(alo), ['tfm_x00.nut', 'tfm_cmn_part03.nut'])
        self.assertEqual(effects.textures_of(b'OELA'), [])


def _fstring(s):
    b = s.encode('latin1') + b'\0'
    return struct.pack('<i', len(b)) + b


def write_pak(path, files):
    """A version-3 pak of uncompressed entries {name: data} (each flagged encrypted, as Tekken 7's are)."""
    body, records = b'', []
    for name, data in files.items():
        record = struct.pack('<qqqi', len(body), len(data), len(data), 0) + bytes(20) + b'\1' + struct.pack('<I', 0)
        records.append(_fstring(name) + record)
        body += record + data                      # the record's copy in front of the data (53 bytes)
    index = _fstring('../../../') + struct.pack('<i', len(files)) + b''.join(records)
    with open(path, 'wb') as f:
        f.write(body + index + struct.pack('<IIqq', pak.PAK_MAGIC, 3, len(body), len(index)) + bytes(20))


class EncryptedFiles(unittest.TestCase):
    def test_saved_copies(self):
        package = b'\xc1\x83\x2a\x9e' + bytes(12)
        files = {'TekkenGame/Content/Character/Item/Sets/ABC/CS_ABC.uasset': package,
                 'TekkenGame/Content/Character/Item/Sets/ABC/CS_ABC_2.uasset': b'\x09\xf8\x48\xc6' + bytes(12),
                 'TekkenGame/Content/WwiseAudio/Windows/AkBankVoiceABC.bnk': b'\x13\x2e\xf7\x04' + bytes(4),
                 'TekkenGame/Content/WwiseAudio/Windows/AkBankVoiceXYZ.bnk': b'BKHD' + bytes(4)}
        with tempfile.TemporaryDirectory() as d:
            os.mkdir(os.path.join(d, 'Paks'))
            write_pak(os.path.join(d, 'Paks', 'a.pak'), files)
            saved = os.path.join(d, 'files')
            paks = pak.Paks(os.path.join(d, 'Paks'), saved=saved)
            self.assertEqual(paks.read('/Game/Character/Item/Sets/ABC/CS_ABC'), package)
            with self.assertRaises(pak.EncryptedError):
                paks.read('/Game/Character/Item/Sets/ABC/CS_ABC_2')
            self.assertEqual([e.path.rsplit('/', 1)[1] for e in autodump.unsaved_files(paks, 'abc')],
                             ['CS_ABC_2.uasset', 'AkBankVoiceABC.bnk'])
            self.assertEqual(autodump.unsaved_files(paks, 'xyz'), [])
            # a plain copy of another size (a mod's, say) is not the file: still encrypted, still asked for
            target = os.path.join(saved, 'TekkenGame', 'Content', 'Character', 'Item', 'Sets', 'ABC', 'CS_ABC_2.uasset')
            os.makedirs(os.path.dirname(target))
            for other in (package[:8], package + b'more'):
                with open(target, 'wb') as f:
                    f.write(other)
                with self.assertRaises(pak.EncryptedError):
                    paks.read('/Game/Character/Item/Sets/ABC/CS_ABC_2')
                self.assertEqual([e.path.rsplit('/', 1)[1] for e in autodump.unsaved_files(paks, 'abc')],
                                 ['CS_ABC_2.uasset', 'AkBankVoiceABC.bnk'])
            # the game's reading of it, saved below its pak path
            with open(target, 'wb') as f:
                f.write(package)
            self.assertEqual(paks.read('/Game/Character/Item/Sets/ABC/CS_ABC_2'), package)
            self.assertEqual([e.path.rsplit('/', 1)[1] for e in autodump.unsaved_files(paks, 'abc')],
                             ['AkBankVoiceABC.bnk'])
            paks.close()


if __name__ == '__main__':
    unittest.main()
