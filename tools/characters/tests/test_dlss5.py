"""Get Neural Rendering (ttt2char/dlss5.py, get_dlss5.py) with a made-up engine, DLL and network files from a made-up lock
(file:// URLs): nothing is downloaded and nothing is built (the programs of the build are stood in for); the real lock
is only read.

    python3 -m unittest discover tools/characters/tests
"""
import hashlib
import io
import json
import os
import shutil
import sys
import tarfile
import tempfile
import threading
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..'))
sys.path.insert(0, HERE)

from ttt2char import InputError, dlss5                # noqa: E402
from test_fsr4 import archive, digest_of, entry       # noqa: E402

DLL_BYTES = b'MZ the player\'s file'
MODELS = {'CC_SILVER_AARDWOLD.bin': b'silver', 'CC_SMALL_FP8.bin': b'small'}


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'wb') as f:
        f.write(data)
    return path


def sha(data):
    return hashlib.sha256(data).hexdigest()


class Dlss5(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.engine = {'LICENSE': 'MIT License\n', 'THIRD_PARTY.md': 'others\n', 'linux/src/core/nr_runtime.cpp': '\n',
                       dlss5.EXTRACTOR: 'int main(){}\n'}
        glslang = os.path.join(self.dir, 'glslang.tar.gz')
        with tarfile.open(glslang, 'w:gz') as t:
            info = tarfile.TarInfo('bin/glslang')
            info.size = 3
            t.addfile(info, io.BytesIO(b'ELF'))
        path = archive(os.path.join(self.dir, 'engine.tar.gz'), 'engine-abc', self.engine)
        self.pins = {
            'recipe': 1,
            'engine': entry(path, 'DLSSNR-AMD', files_sha256=digest_of(self.engine), version='v1', commit='c' * 40),
            'glslang': entry(glslang, 'glslang', program='bin/glslang'),
            'dlls': [{'version': '310.9.16', 'sha256': sha(DLL_BYTES)}, {'version': '310.8.0', 'sha256': sha(b'MZ old')}],
            'models': [{'name': n, 'size': len(d), 'sha256': sha(d), 'needed': n == 'CC_SILVER_AARDWOLD.bin'}
                       for n, d in MODELS.items()]}
        self.lock = self.write_lock()
        self.root = os.path.join(self.dir, 'tree')
        write(os.path.join(self.root, dlss5.PLUGIN_SOURCES, 'CMakeLists.txt'), b'project(x)\n')
        write(os.path.join(self.root, dlss5.PLUGIN_SOURCES, 'src', 'a.cpp'), b'a')
        write(os.path.join(self.root, dlss5.HEADER), b'#pragma once\n#define TTT2_NR_ABI_VERSION 7\n')
        self.dll = write(os.path.join(self.dir, 'game', dlss5.DLL), DLL_BYTES)
        self.where = os.path.join(self.dir, 'data', 'ttt2', 'dlss5')
        self.work = os.path.join(self.dir, 'cache', 'ttt2', 'dlss5')
        self.ran, self.makes, self.fail = [], dict(MODELS), None

    def tearDown(self):
        shutil.rmtree(self.dir)

    def write_lock(self):
        path = os.path.join(self.dir, 'lock-%d.json' % len(os.listdir(self.dir)))
        with open(path, 'w') as f:
            json.dump(self.pins, f)
        return path

    def run_stub(self, argv, cwd=None, count=False, env=None):
        """The build's programs: what each would leave."""
        words = [os.path.basename(a) for a in argv]
        what = 'shaders' if 'build_nr_root.py' in words else 'check' if dlss5.CHECK in argv else \
            'extractor' if any(w == os.path.basename(dlss5.EXTRACTOR) for w in words) else \
            'prepare' if '--dlss5-prepare' in argv else 'extract' if words[0] in ('extract', 'extract.exe') else 'cmake'
        self.ran.append(what)
        if self.fail and self.fail[0] == what:
            raise self.fail[1]
        if what == 'shaders':
            out = argv[argv.index('--out') + 1]
            write(os.path.join(out, 'dlssnr-amd', 'shaders', 'shader-constants.txt'), b'constants')
            self.assertEqual(argv[argv.index('--commit') + 1], 'c' * 40)
            self.assertTrue(os.path.isfile(argv[argv.index('--glslang') + 1]))
        elif what == 'cmake' and '--build' in argv:
            write(os.path.join(argv[argv.index('--build') + 1], dlss5.PLUGIN), b'ELF plugin')
        elif what == 'extract':
            self.assertEqual(argv[1], self.dll)
            for name, data in self.makes.items():
                write(os.path.join(argv[2], name), data)
        if what == 'prepare':
            self.assertTrue(dlss5.installed(self.where))     # (the files are in place by then)
            return ['engine line', '@step dlss5 x', '@done']
        return ['interface 7'] if what == 'check' else []

    def get(self, dll=None, lock=None, **more):
        said = []
        kit = dlss5.Kit('cmake', 'ninja', 'cc', 'c++', jobs=1)
        with mock.patch.object(dlss5.Builder, 'run', side_effect=self.run_stub), \
                mock.patch.object(dlss5, 'supported', return_value=None), \
                mock.patch.object(dlss5, 'WORK_SPACE', 1), mock.patch.object(dlss5, 'PLUGIN_SPACE', 1):
            values = dlss5.get(dll, self.where, self.work, lock or self.lock, kit, self.root, log=lambda line: None,
                               progress=lambda *w: said.append(w), **more)
        return values, said

    def left(self):
        """Nothing beside the folder and nothing in the cache but the downloads."""
        self.assertIn(os.listdir(os.path.dirname(self.where)), ([], ['dlss5']))
        self.assertEqual(os.listdir(self.work), ['downloads'])

    def test_makes_everything_and_the_manifest(self):
        values, said = self.get(self.dll)
        self.left()
        self.assertEqual(self.ran, ['shaders', 'cmake', 'cmake', 'check', 'extractor', 'extract'])
        with open(os.path.join(self.where, dlss5.MANIFEST), encoding='utf-8') as f:
            made = json.load(f)
        self.assertEqual(made, values)
        self.assertEqual((made['format'], made['interface'], made['plugin'], made['engine']),
                         (1, 7, dlss5.PLUGIN, 'c' * 40))
        self.assertEqual(made['system'], 'windows-x86_64' if os.name == 'nt' else 'linux-x86_64')
        self.assertEqual(made['recipe'], dlss5.recipe_id(self.lock, self.root))
        # Every file but the manifest, as it is.
        here = sorted(p.relative_to(self.where).as_posix() for p in Path(self.where).rglob('*') if p.is_file())
        self.assertEqual(sorted([e['path'] for e in made['files']] + [dlss5.MANIFEST]), here)
        for e in made['files']:
            with open(os.path.join(self.where, *e['path'].split('/')), 'rb') as f:
                data = f.read()
            self.assertEqual((e['size'], e['sha256']), (len(data), sha(data)))
        self.assertIn('DLSSNR-AMD-LICENSE', here)
        self.assertNotIn(self.dir, json.dumps(made))         # (none of this PC's folders in it)
        self.assertEqual([w[1] for w in said if w[0] == 'step'],
                         ['check', 'download', 'unpack', 'build', 'build', 'build', 'install'])
        self.assertEqual(dlss5.installed(self.where), made)
        os.remove(os.path.join(self.where, dlss5.PLUGIN))
        self.assertIsNone(dlss5.installed(self.where))

    def test_an_update_needs_no_dll(self):
        with self.assertRaisesRegex(InputError, 'Choose your nvngx_dlssnr.dll first'):
            self.get()
        self.assertEqual(self.ran, [])
        self.get(self.dll)
        self.ran.clear()
        write(os.path.join(self.root, dlss5.PLUGIN_SOURCES, 'src', 'a.cpp'), b'b')
        write(os.path.join(self.where, 'starting.txt'), b'the game stopped')
        values, _ = self.get()
        self.assertEqual(self.ran, ['shaders', 'cmake', 'cmake', 'check'])
        self.assertEqual(values['recipe'], dlss5.recipe_id(self.lock, self.root))
        self.assertEqual(len([e for e in values['files'] if e['path'].startswith('model/')]), 2)
        self.assertFalse(os.path.exists(os.path.join(self.where, 'starting.txt')))
        self.left()
        # Damaged network files: said, and taken away, so that the launcher asks for the DLL.
        write(os.path.join(self.where, 'model', 'CC_SILVER_AARDWOLD.bin'), b'silvex')
        with self.assertRaisesRegex(InputError, 'Choose your nvngx_dlssnr.dll first'):
            self.get()
        self.assertIsNone(dlss5.installed(self.where))

    def test_the_players_own_files_in_the_folder_stay(self):
        # (The DLL chosen from the very folder it goes into, notes, a file among the network's.)
        self.dll = write(os.path.join(self.where, dlss5.DLL), DLL_BYTES)
        self.get(self.dll)
        own = {dlss5.DLL: DLL_BYTES, 'notes/a.txt': b'a', 'model/mine.dll': b'm', 'root/mine.txt': b'r'}
        for name, data in own.items():
            write(os.path.join(self.where, *name.split('/')), data)

        def there():
            for name, data in own.items():
                with open(os.path.join(self.where, *name.split('/')), 'rb') as f:
                    self.assertEqual(f.read(), data, name)
        for dll in (self.dll, None):                         # (again, and an update)
            write(os.path.join(self.where, 'root', 'old.spv'), b'old')
            with open(os.path.join(self.where, dlss5.MANIFEST), encoding='utf-8') as f:
                made = json.load(f)
            made['files'].append({'path': 'root/old.spv', 'size': 3, 'sha256': sha(b'old')})
            write(os.path.join(self.where, dlss5.MANIFEST), json.dumps(made).encode())
            values, _ = self.get(dll)
            there()
            self.assertFalse(os.path.exists(os.path.join(self.where, 'root', 'old.spv')))
            self.assertFalse({e['path'] for e in values['files']} & set(own))
            self.left()
        # Damaged network files are taken away, nothing else; a killed run's old folder gives the player's files back.
        write(os.path.join(self.where, 'model', 'CC_SILVER_AARDWOLD.bin'), b'silvex')
        with self.assertRaisesRegex(InputError, 'Choose your nvngx_dlssnr.dll first'):
            self.get()
        there()
        old = os.path.join(os.path.dirname(self.where), '.dlss5-old-x', 'dlss5')
        write(os.path.join(old, dlss5.PLUGIN), b'old')
        write(os.path.join(old, 'more.txt'), b'more')
        self.get(self.dll)
        there()
        self.assertTrue(os.path.isfile(os.path.join(self.where, 'more.txt')))
        self.left()

    def test_an_older_dll_has_one_network(self):
        self.dll = write(os.path.join(self.dir, 'game', 'old.dll'), b'MZ old')
        del self.makes['CC_SMALL_FP8.bin']
        values, _ = self.get(self.dll)
        self.assertEqual([e['path'] for e in values['files'] if e['path'].startswith('model/')],
                         ['model/CC_SILVER_AARDWOLD.bin'])

    def test_other_dlls_are_refused_before_anything_is_downloaded(self):
        for data, why in ((b'MZ another version', 'Neural Rendering needs version 310.9.16 or 310.8.0 of nvngx_dlssnr.dll'),
                          (b'PK\3\4 zipped', 'ZIP archive')):
            with self.assertRaisesRegex(InputError, why):
                self.get(write(os.path.join(self.dir, 'x.dll'), data))
        with self.assertRaisesRegex(InputError, 'Cannot read'):
            self.get(os.path.join(self.dir, 'none.dll'))
        self.assertFalse(os.path.exists(self.work))
        self.assertEqual(self.ran, [])

    def test_ready_network_files_must_be_the_pinned_ones(self):
        ready = os.path.join(self.dir, 'ready')
        write(os.path.join(ready, 'CC_SILVER_AARDWOLD.bin'), b'silver')
        self.assertTrue(self.get(test_models=ready)[0])
        write(os.path.join(ready, 'CC_SILVER_AARDWOLD.bin'), b'silveR')
        with self.assertRaises(InputError):
            self.get(test_models=ready)
        self.assertTrue(os.path.isfile(os.path.join(ready, 'CC_SILVER_AARDWOLD.bin')))

    def test_archives_are_checked(self):
        # The same files compressed another way are taken, other files are not, nor other bytes of glslang.
        first = self.pins['engine']['url']
        self.pins['engine']['url'] = 'file://' + archive(os.path.join(self.dir, 'e2.tar.gz'), 'engine-abc', self.engine,
                                                         level=1)
        self.get(self.dll, self.write_lock())
        with open(os.path.join(self.where, dlss5.MANIFEST), 'rb') as f:
            before = f.read()
        shutil.rmtree(self.work)
        self.pins['engine']['url'] = 'file://' + archive(os.path.join(self.dir, 'e3.tar.gz'), 'engine-abc',
                                                         dict(self.engine, LICENSE='changed\n'))
        with self.assertRaisesRegex(InputError, 'downloaded DLSSNR-AMD is not what the launcher expects'):
            self.get(self.dll, self.write_lock())
        shutil.rmtree(self.work)
        self.pins['engine']['url'] = first
        self.pins['glslang']['url'] = 'file://' + write(os.path.join(self.dir, 'g'), b'not it')
        with self.assertRaisesRegex(InputError, 'downloaded glslang is not'):
            self.get(self.dll, self.write_lock())
        with open(os.path.join(self.where, dlss5.MANIFEST), 'rb') as f:
            self.assertEqual(f.read(), before)
        self.left()

    def test_what_goes_wrong_is_said_and_leaves_nothing(self):
        for what, error, why in (
                ('cmake', dlss5.BuildError('x.cpp:1: error: no'), 'Building Neural Rendering stopped with an error: x.cpp:1'),
                ('extract', dlss5.BuildError('weight files differ'), 'weight files differ'),
                ('shaders', OSError(28, 'No space left on device'), 'is full: make room')):
            self.fail = (what, error)
            with self.assertRaisesRegex(InputError, why):
                self.get(self.dll)
            self.left()
        self.fail = ('cmake', KeyboardInterrupt())       # (Cancel on Windows; SystemExit on Linux goes the same way)
        with self.assertRaises(KeyboardInterrupt):
            self.get(self.dll)
        self.left()
        self.fail = None
        self.makes = {'CC_SILVER_AARDWOLD.bin': b'other'}
        with self.assertRaisesRegex(InputError, 'not the expected ones'):
            self.get(self.dll)
        self.assertFalse(os.path.exists(self.where))
        # No network, the server's limit, a drive without room.
        shutil.rmtree(self.work)
        for error, why in ((urllib.error.URLError('no route'), 'check the internet connection'),
                           (urllib.error.HTTPError('u', 429, 'Too Many', None, io.BytesIO()), 'Wait a minute'),
                           (urllib.error.HTTPError('u', 404, 'Not Found', None, io.BytesIO()), 'Not Found')):
            with mock.patch('urllib.request.urlopen', side_effect=error), self.assertRaisesRegex(InputError, why):
                self.get(self.dll)
            self.left()
        with mock.patch.object(dlss5.shutil, 'disk_usage', return_value=mock.Mock(free=0)), \
                self.assertRaisesRegex(InputError, 'MB free on the drive'):
            self.get(self.dll)

    def test_the_driver_is_made_ready_last(self):
        _, said = self.get(self.dll, game='/games/ttt2')
        self.assertEqual((self.ran[-1], said[-1][1]), ('prepare', 'prepare'))
        marker = os.path.join(self.where, dlss5.MARKER)
        for error, kept in ((dlss5.BuildError('@error no device'), True), (KeyboardInterrupt(), False)):
            write(marker, b'x')
            self.fail = ('prepare', error)
            with mock.patch.object(dlss5, '_tidy'), self.assertRaises((InputError, KeyboardInterrupt)) as raised:
                dlss5.prepare('/games/ttt2', self.where, mock.Mock(run=self.run_stub), lambda *w: None)
            self.assertEqual(os.path.exists(marker), kept)
            if kept:
                self.assertRegex(str(raised.exception), "files are in place, but .*could not run it: no device$")
        self.assertTrue(dlss5.installed(self.where))

    def test_cmakes_own_error_is_the_one_said(self):
        text = '-- Working\nCMake Error at x.cmake:2 (message):\n  Could NOT find Python3\n\n-- Configuring incomplete, errors occurred!\n'
        with self.assertRaisesRegex(dlss5.BuildError, '^Could NOT find Python3$'):
            dlss5.Builder(lambda *_: None, lambda *_: None).run(
                [sys.executable, '-c', 'import sys; sys.stdout.write(%r); sys.exit(1)' % text])

    def test_a_driver_that_does_not_answer_is_said(self):
        self.get(self.dll)
        stopped = threading.Event()

        def run(argv, **_):
            self.assertTrue(stopped.wait(10))
            raise dlss5.BuildError('exit code -15')
        with mock.patch.object(dlss5, 'PREPARE_SECONDS', 0.05), self.assertRaisesRegex(InputError, 'no answer from it'):
            dlss5.prepare('/games/ttt2', self.where, mock.Mock(run=run, stop=stopped.set), lambda *w: None)
        self.assertTrue(dlss5.installed(self.where))

    def test_an_interrupted_swap_is_put_right(self):
        self.get(self.dll)
        parent = os.path.dirname(self.where)
        os.makedirs(os.path.join(parent, '.dlss5-old-x'))
        os.rename(self.where, os.path.join(parent, '.dlss5-old-x', 'dlss5'))
        os.makedirs(os.path.join(parent, '.dlss5-half'))
        os.makedirs(os.path.join(self.work, 'build-half'))
        self.get()                                          # (the network's files are the old folder's)
        self.left()

    def test_recipe(self):
        lock = write(os.path.join(self.dir, 'r', 'lock'), b'{}')
        root = os.path.join(self.dir, 'r', 'tree')
        write(os.path.join(root, dlss5.PLUGIN_SOURCES, 'CMakeLists.txt'), b'project(x)\n')
        write(os.path.join(root, dlss5.PLUGIN_SOURCES, 'src', 'a.cpp'), b'a')
        write(os.path.join(root, dlss5.PLUGIN_SOURCES, 'README.md'), b'0')
        write(os.path.join(root, dlss5.PLUGIN_SOURCES, 'src', '__pycache__', 'x.py'), b'0')
        write(os.path.join(root, dlss5.HEADER), b'#define A 1\n')
        # (The launcher works out the same of the same tree: launcher/model/tests/units.cpp dlss5().)
        self.assertEqual(dlss5.recipe_id(lock, root), '471ac3805fb17b2ffb4ef02b2b52fc397d6d6855fd925afc7ea7bf5b0e326bf2')

    def test_the_real_lock(self):
        pins = dlss5.load()
        self.assertEqual(pins['engine']['commit'], '94190508acf079c8aa330c7bd2d778fdc0ca24b9')
        self.assertIn('sha=' + pins['engine']['commit'], pins['engine']['url'])
        self.assertTrue(pins['engine']['url'].startswith('https://gitlab.com/api/v4/projects/'))
        self.assertTrue(pins['glslang']['url'].startswith('https://github.com/KhronosGroup/glslang/releases/download/'))
        self.assertEqual([d['version'] for d in pins['dlls']], ['310.9.16', '310.8.0'])
        for e in [pins['engine'], pins['glslang']] + pins['dlls'] + pins['models']:
            self.assertRegex(e['sha256'], '^[0-9a-f]{64}$')
        self.assertEqual([e['name'] for e in pins['models'] if e['needed']], ['CC_SILVER_AARDWOLD.bin'])


if __name__ == '__main__':
    unittest.main()
