"""tekken8/translated.py (Tekken 8's decompressor on another processor) and oodle_helper.c. The helper itself runs on
the made-up program of test_tekken8_oodle.py, where this computer can start x86-64 programs; how it is started, and
what happens when that fails, is shown with a stand-in in Python for the helper and for the virtual machine.

    python3 -m unittest discover tools/characters/tests
"""
import os
import platform
import shutil
import subprocess
import sys
import tempfile
import textwrap
import unittest
from unittest import mock

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

import test_tekken8_oodle as made_up                  # noqa: E402
from ttt2char import InputError, native, source       # noqa: E402
from ttt2char.tekken8 import store, translated        # noqa: E402

BLOCK = b'made-up compressed bytes'
# the helper's part of the talk: a block comes back as it is, "no" is refused, "end" ends it
HELPER = r'''
import struct, sys
i, o = sys.stdin.buffer, sys.stdout.buffer
def text(t): o.write(struct.pack('<I', len(t)) + t); o.flush()
if sys.argv[1].endswith('bad.exe'): text(b'a made-up reason'); sys.exit(1)
text(b'')
while True:
    sizes = i.read(8)
    if len(sizes) < 8: break
    n, size = struct.unpack('<II', sizes)
    data = i.read(n)
    if data == b'end': sys.stderr.write('made-up end'); sys.exit(3)
    if data == b'no': o.write(struct.pack('<i', -4)); text(b'made-up fault'); continue
    o.write(struct.pack('<i', size) + data); o.flush()
'''


def script(folder, name, text):
    path = os.path.join(folder, name)
    with open(path, 'w') as f:
        f.write('#!%s\n%s' % (sys.executable, text))
    os.chmod(path, 0o755)
    return path


@unittest.skipIf(os.name == 'nt', 'a Linux program')
class Case(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp(prefix='ttt2-translated-')
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.exe = os.path.join(self.dir, 'game.exe')
        with open(self.exe, 'wb') as f:
            f.write(made_up.program()[0])

    def patch(self, *args, **kw):
        p = mock.patch.object(*args, **kw)
        self.addCleanup(p.stop)
        return p.start()

    def helper(self, exe=None):
        h = translated.Helper(exe or self.exe)
        self.addCleanup(h.close)
        return h

    def unpack(self, h, data, size=None):
        out = bytearray(len(data) if size is None else size)
        return h.into(memoryview(data), memoryview(out)), bytes(out)


class Started(Case):
    """How the helper is started, with stand-ins."""

    def setUp(self):
        super().setUp()
        self.patch(translated, 'helper_path', return_value=script(self.dir, 'helper', HELPER))

    def test_blocks(self):
        self.patch(translated, 'ways', return_value=[[]])
        h = self.helper()
        big = bytes(range(256)) * 4096
        self.assertEqual(self.unpack(h, BLOCK), (None, BLOCK))
        self.assertEqual(self.unpack(h, big), (None, big))
        self.assertEqual(self.unpack(h, b'no', 5), ('made-up fault', bytes(5)))
        self.assertEqual(self.unpack(h, BLOCK), (None, BLOCK))
        p = h._process
        h.close()
        self.assertEqual(p.returncode, 0)

    def test_it_ends(self):
        self.patch(translated, 'ways', return_value=[[]])
        h = self.helper()
        with self.assertRaisesRegex(IOError, 'stopped .*made-up end'):
            self.unpack(h, b'end')
        with self.assertRaisesRegex(IOError, 'not running'):
            self.unpack(h, BLOCK)

    def test_not_the_game(self):
        self.patch(translated, 'ways', return_value=[[], ['/bin/false']])
        with self.assertRaisesRegex(InputError, 'a made-up reason'):
            self.helper(os.path.join(self.dir, 'bad.exe'))

    def test_the_next_way(self):
        self.patch(translated, 'ways', return_value=[[shutil.which('false')], [os.path.join(self.dir, 'none')], []])
        self.assertEqual(self.unpack(self.helper(), BLOCK), (None, BLOCK))

    def test_no_way(self):
        self.patch(translated, 'ways', return_value=[[shutil.which('false')]])
        with self.assertRaisesRegex(InputError, r'could not run it \(.*false: it ended\).*exported there'):
            self.helper()

    def test_no_answer(self):
        self.patch(translated, 'ways', return_value=[[script(self.dir, 'silent', 'import time\ntime.sleep(60)\n')]])
        self.patch(translated, 'ANSWER', 1)
        with self.assertRaisesRegex(InputError, 'no answer in 1 seconds'):
            self.helper()

    def machine(self, seconds, code=0):
        """A stand-in for muvm: its first command's output goes nowhere, the next ones work once `up` is there."""
        up = os.path.join(self.dir, 'up')
        return script(self.dir, 'muvm', textwrap.dedent('''
            import os, subprocess, sys, time
            if sys.argv[1] == '-i':
                if not os.path.exists(%r): sys.exit('not up yet')
                os.execv(sys.argv[3], sys.argv[3:])
            time.sleep(%r)
            if %r: sys.exit('no KVM here')
            open(%r, 'w').close()
            ''') % (up, seconds, code, up))

    def test_the_virtual_machine_comes_up(self):
        self.patch(translated, 'ways', return_value=[[self.machine(1.2), '-i', '--']])
        self.assertEqual(self.unpack(self.helper(), BLOCK), (None, BLOCK))

    def test_the_virtual_machine_fails(self):
        self.patch(translated, 'ways', return_value=[[self.machine(0.1, 1), '-i', '--']])
        with self.assertRaisesRegex(InputError, 'no KVM here'):
            self.helper()

    def test_the_virtual_machine_takes_too_long(self):
        self.patch(translated, 'ways', return_value=[[self.machine(5), '-i', '--']])
        self.patch(translated, 'MACHINE_UP', 1)
        with self.assertRaisesRegex(InputError, 'not up yet'):
            self.helper()


class Ways(Case):
    def test_by_page_size(self):
        there = {'FEXInterpreter', 'muvm'}
        self.patch(translated.shutil, 'which', side_effect=lambda n: '/usr/bin/' + n if n in there else None)
        self.patch(translated, '_registered', return_value=True)
        fex, muvm = ['/usr/bin/FEXInterpreter'], ['/usr/bin/muvm', '-i', '--']
        pages = self.patch(translated, 'page_size', return_value=4096)
        self.assertEqual(translated.ways(), [[], fex, muvm])
        pages.return_value = 16384
        self.assertEqual(translated.ways(), [muvm])
        there.clear()
        self.assertEqual(translated.ways(), [])
        self.assertFalse(translated.available())

    def test_available_needs_the_helper(self):
        self.patch(translated, 'ways', return_value=[[]])
        prebuilt = self.patch(native, 'prebuilt', return_value=None)
        compiler = self.patch(native, 'cross_compiler', return_value=None)
        self.assertFalse(translated.available())
        prebuilt.return_value = '/kit/native/oodle_helper'
        self.assertTrue(translated.available())
        prebuilt.return_value, compiler.return_value = None, '/usr/bin/clang'
        self.assertTrue(translated.available())

    def test_the_machine_gets_a_copy(self):
        """A prebuilt helper (in the AppImage, which the virtual machine does not see) is copied to the cache."""
        kit, cache = os.path.join(self.dir, 'oodle_helper'), os.path.join(self.dir, 'cache')
        self.patch(native, 'CACHE', cache)
        for content in (b'one', b'two'):
            with open(kit, 'wb') as f:
                f.write(content)
            with mock.patch.dict(os.environ, {'TTT2_NATIVE_OODLE_HELPER': kit}):
                self.assertEqual(translated.helper_path(), kit)
                copy = translated.helper_path(True)
            self.assertEqual(os.path.dirname(copy), cache)
            self.assertTrue(os.access(copy, os.X_OK))
            with open(copy, 'rb') as f:
                self.assertEqual(f.read(), content)
        self.assertEqual(os.listdir(cache), ['oodle_helper.copy'])


class Proton(Case):
    def test_its_wineserver(self):
        from ttt2char.tekken7 import autodump
        plain, arm64 = (os.path.join(self.dir, 'files', b, 'wineserver') for b in ('bin', 'bin-arm64'))
        machine = self.patch(platform, 'machine', return_value='aarch64')
        with mock.patch.dict(os.environ):
            os.environ.pop('PROTON_USE_ARM64', None)
            self.assertEqual(autodump.wineserver_of(self.dir), plain)        # (no such folder: an x86-64 Proton)
            os.makedirs(os.path.dirname(arm64))
            open(arm64, 'w').close()
            self.assertEqual(autodump.wineserver_of(self.dir), arm64)
            os.environ['PROTON_USE_ARM64'] = '0'
            self.assertEqual(autodump.wineserver_of(self.dir), plain)
            del os.environ['PROTON_USE_ARM64']
            machine.return_value = 'x86_64'
            self.assertEqual(autodump.wineserver_of(self.dir), plain)


class Real(Case):
    """oodle_helper.c itself."""

    def setUp(self):
        super().setUp()
        if native.cross_compiler() is None:
            self.skipTest('no Clang with LLD')
        self.patch(native, 'CACHE', os.path.join(self.dir, 'cache'))
        if platform.machine().lower() in ('x86_64', 'amd64'):
            self.patch(translated, 'ways', return_value=[[]])

    def start(self, exe=None):
        if not translated.ways():
            self.skipTest('nothing here runs x86-64 programs')
        return self.helper(exe)

    def test_built_without_a_library(self):
        path = translated.helper_path()
        with open(path, 'rb') as f:
            head = f.read(64)
        self.assertEqual((head[:5], head[18:20]), (b'\x7fELF\x02', b'\x3e\x00'))     # 64 bits, x86-64
        self.assertEqual(translated.helper_path(True), path)                         # (no copy of the cache's own)
        if shutil.which('readelf'):
            text = subprocess.run(['readelf', '-lW', path], capture_output=True, text=True).stdout
            self.assertNotIn('INTERP', text)
            self.assertNotIn('DYNAMIC', text)

    def test_the_decompressor(self):
        h = self.start()
        for _ in range(3):
            self.assertEqual(self.unpack(h, BLOCK), (None, BLOCK))
            why, _ = self.unpack(h, b'x', len(BLOCK))
            self.assertIn('which is not available here', why)                        # (the import's trap)
            why, _ = self.unpack(h, b'xy', len(BLOCK))
            self.assertRegex(why, r'stopped with signal \d+ \(address 0x[0-9a-f]+, code at image offset 0x')

    def test_not_a_program(self):
        for content, why in ((b'hello' * 400, 'no MZ header'), (b'', 'is not a program')):
            with open(self.exe, 'wb') as f:
                f.write(content)
            with self.assertRaisesRegex(InputError, why):
                self.start()

    def test_as_the_store_uses_it(self):
        """The same calls as on x86-64 (store.Oodle), and the same errors."""
        self.start().close()
        self.patch(source, 'runs_x86_64', return_value=False)
        self.patch(store.Oodle, '_instance', None)
        oodle = store.Oodle.get(self.exe)
        self.addCleanup(oodle.helper.close)
        self.assertIsInstance(oodle, store.TranslatedOodle)
        self.assertEqual(oodle.decompress(BLOCK, len(BLOCK)), BLOCK)
        src, dst = bytearray(b'..' + BLOCK), bytearray(b'-' * (len(BLOCK) + store.SLACK))
        oodle.into(src, 2, len(BLOCK), dst, 3, len(BLOCK))
        self.assertEqual(bytes(dst[:len(BLOCK) + 4]), b'---' + BLOCK + b'-')
        with self.assertRaises(ValueError):
            oodle.into(src, 10, len(src), dst, 0, 4)
        with self.assertRaisesRegex(IOError, 'could not decompress a block'):
            oodle.decompress(b'x', len(BLOCK))


if __name__ == '__main__':
    unittest.main()
