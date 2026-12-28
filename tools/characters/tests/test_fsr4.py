"""Get FSR 4 for Linux (ttt2char/fsr4.py, get_fsr4.py) with made-up sources and AMD files from a made-up lock (file://
URLs): nothing is downloaded and nothing is built (the build and the library's check are stood in for); the real lock
is only read.

    python3 -m unittest discover tools/characters/tests
"""
import contextlib
import errno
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
from unittest import mock

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sys.path.insert(0, HERE)

from ttt2char import InputError                       # noqa: E402
from ttt2char import fsr4                             # noqa: E402

ROOT = os.path.abspath(os.path.join(HERE, '..', '..'))
WINDOWS_LOCK = os.path.join(ROOT, 'tools', 'windows-bootstrap.lock.json')


def archive(path, top, files, extra=None, level=9):
    """A .tar.gz at `path` holding `files` ({path: text}) in the folder `top` (extra: add(tarfile) for odd entries)."""
    with tarfile.open(path, 'w:gz', compresslevel=level) as t:
        info = tarfile.TarInfo(top)
        info.type = tarfile.DIRTYPE
        t.addfile(info)
        for name, text in sorted(files.items()):
            data = text.encode('utf-8')
            info = tarfile.TarInfo(top + '/' + name)
            info.size = len(data)
            info.mode = 0o755 if name.endswith('.sh') else 0o644
            t.addfile(info, io.BytesIO(data))
        if extra:
            extra(t)
    return path


def digest_of(files):
    folder = tempfile.mkdtemp()
    try:
        for name, text in files.items():
            os.makedirs(os.path.dirname(os.path.join(folder, name)) or folder, exist_ok=True)
            with open(os.path.join(folder, name), 'w', newline='') as f:  # (as the archive: no CRLF on Windows)
                f.write(text)
        return fsr4.files_digest(folder)
    finally:
        shutil.rmtree(folder)


def entry(path, name, **more):
    with open(path, 'rb') as f:
        data = f.read()
    e = {'name': name, 'url': 'file://' + path, 'file': os.path.basename(path), 'size': len(data),
         'sha256': hashlib.sha256(data).hexdigest(), 'commit': '0' * 40}
    e.update(more)
    return e


class Fsr4(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.mkdtemp()
        self.base = {'LICENSE': 'MIT License\n', 'CMakeLists.txt': 'project(x)\n', 'src/vk_thunks.cpp': 'old\n',
                     'third_party/SPIRV-Tools/.keep': ''}
        self.fixes = {'LICENSE': 'MIT License\n', 'src/vk_thunks.cpp': 'new\n', 'src/other.cpp': 'not taken\n'}
        self.tools = {'CMakeLists.txt': 'project(spirv-tools)\n', 'source/opt.cpp': '\n'}
        sources = [
            entry(archive(os.path.join(self.dir, 'base.tar.gz'), 'ffx-vk-linux-abc', self.base), 'ffx-vk-linux',
                  files_sha256=digest_of(self.base)),
            entry(archive(os.path.join(self.dir, 'fixes.tar.gz'), 'ffx-vk-linux-def', self.fixes), 'fixes',
                  files_sha256=digest_of(self.fixes), take=['src/vk_thunks.cpp']),
            entry(archive(os.path.join(self.dir, 'tools.tar.gz'), 'SPIRV-Tools-123', self.tools), 'SPIRV-Tools',
                  files_sha256=digest_of(self.tools), into='third_party/SPIRV-Tools')]
        amd = []
        for name, text in (('amd_fidelityfx_loader_vk.dll', 'MZ loader'), ('amd_fidelityfx_upscaler_vk.dll', 'MZ up'),
                           ('license.md', 'AMD licence')):
            with open(os.path.join(self.dir, name), 'w') as f:
                f.write(text)
            amd.append(entry(os.path.join(self.dir, name), name, kind='licence' if name == 'license.md' else 'dll'))
            amd[-1].pop('commit')
        amd[2]['as'] = fsr4.AMD_LICENCE
        self.pins = {'sdk': '2.4.0', 'sources': sources, 'amd': amd}
        self.lock = self.write_lock(self.pins)
        self.where = os.path.join(self.dir, 'data', 'ttt2', 'fsr4')
        self.work = os.path.join(self.dir, 'cache', 'ttt2', 'fsr4')
        self.built = []

    def tearDown(self):
        shutil.rmtree(self.dir)

    def write_lock(self, pins):
        path = os.path.join(self.dir, 'lock-%d.json' % len(os.listdir(self.dir)))
        with open(path, 'w') as f:
            json.dump(pins, f)
        return path

    def fake_build(self, source, build, cc, cxx, jobs, progress, log, procs):
        """The build stood in for: what the sources were, and a library made of them."""
        with open(os.path.join(source, 'src', 'vk_thunks.cpp')) as f:
            self.built.append({'thunks': f.read(), 'tools': os.path.isfile(os.path.join(source, 'third_party',
                                                                                         'SPIRV-Tools', 'source',
                                                                                         'opt.cpp')),
                               'keep': os.path.exists(os.path.join(source, 'third_party', 'SPIRV-Tools', '.keep')),
                               'other': os.path.exists(os.path.join(source, 'src', 'other.cpp'))})
        os.makedirs(build, exist_ok=True)
        library = os.path.join(build, fsr4.BRIDGE)
        with open(library, 'wb') as f:
            f.write(b'\x7fELF built from ' + self.built[-1]['thunks'].encode())
        progress('progress', 99, 99)
        return library

    def get(self, lock=None, **more):
        with mock.patch.object(fsr4, 'missing_tools', return_value=[]), \
                mock.patch.object(fsr4, 'compilers', return_value=('/usr/bin/cc', '/usr/bin/c++')), \
                mock.patch.object(fsr4, '_build', side_effect=self.fake_build), \
                mock.patch.object(fsr4, 'check_library'), \
                mock.patch.object(fsr4, 'supported', return_value=None):
            lines, said = [], []
            values = fsr4.get(self.where, self.work, lock or self.lock, log=lines.append,
                              progress=lambda *w: said.append(w), **more)
            return values, lines, said

    def test_gets_builds_and_records(self):
        values, lines, said = self.get()
        self.assertEqual(sorted(os.listdir(self.where)),
                         sorted([fsr4.BRIDGE, 'amd_fidelityfx_loader_vk.dll', 'amd_fidelityfx_upscaler_vk.dll',
                                 fsr4.AMD_LICENCE, fsr4.BRIDGE_LICENCE, fsr4.RECORD]))
        # (the pull request's file taken, only it; the submodule's archive in its folder, the empty one replaced)
        self.assertEqual(self.built, [{'thunks': 'new\n', 'tools': True, 'keep': False, 'other': False}])
        self.assertEqual(values['bridge'], fsr4.BRIDGE)
        self.assertEqual(values['bridge_sha256'], fsr4.sha256_file(os.path.join(self.where, fsr4.BRIDGE)))
        self.assertEqual(values['lock'], fsr4.lock_id(self.lock))
        self.assertEqual(values['sdk'], '2.4.0')
        with open(os.path.join(self.where, fsr4.BRIDGE_LICENCE)) as f:
            self.assertEqual(f.read(), 'MIT License\n')
        with open(os.path.join(self.where, fsr4.AMD_LICENCE)) as f:
            self.assertEqual(f.read(), 'AMD licence')
        self.assertEqual([w[1] for w in said if w[0] == 'step'], ['download', 'unpack', 'build', 'install'])
        total = sum(e['size'] for e in self.pins['sources'] + self.pins['amd'])
        self.assertIn(('progress', total, total), said)
        # (nothing left beside it or in the cache but the downloads)
        self.assertEqual(os.listdir(os.path.dirname(self.where)), ['fsr4'])
        self.assertEqual(sorted(os.listdir(self.work)), ['downloads'] + ['lock'] * (os.name == 'posix'))
        if os.name == 'posix':
            self.assertEqual(oct(os.stat(self.where).st_mode & 0o777), '0o755')
        # Again: the downloads kept are used, the folder replaced whole.
        values2, lines2, _ = self.get()
        self.assertEqual(sum('already downloaded' in line for line in lines2), 6)
        self.assertEqual(values2['bridge_sha256'], values['bridge_sha256'])
        self.assertEqual(fsr4.installed(self.where, self.lock), values2)

    @unittest.skipUnless(os.name == 'posix', 'the lock is for Linux')
    def test_the_second_of_two_takes_what_the_first_made(self):
        # (The launcher and the game can both start one: the second waits, and builds nothing itself.)
        inside, go = threading.Event(), threading.Event()
        build = self.fake_build

        def slow_build(*args):
            inside.set()
            self.assertTrue(go.wait(30))
            return build(*args)
        self.fake_build = slow_build
        ended, waiting = {}, threading.Event()

        def second():
            ended['values'] = fsr4.get(self.where, self.work, self.lock,
                                       log=lambda line: waiting.set() if 'waiting' in line else None)
        first = threading.Thread(target=lambda: ended.update(first=self.get()[0]))
        first.start()
        self.assertTrue(inside.wait(30))
        other = threading.Thread(target=second)
        other.start()
        self.assertTrue(waiting.wait(30))
        self.assertNotIn('values', ended)
        go.set()
        first.join(30)
        other.join(30)
        self.assertEqual(len(self.built), 1)
        self.assertEqual(ended['values'], ended['first'])

    def test_how_it_ends_says_why(self):
        # (The game's OPTIONS go by the exit code: get_fsr4.py.)
        import get_fsr4
        for error, code in ((fsr4.MissingTools('no CMake'), 3), (fsr4.NoDownload('no internet'), 4),
                            (InputError('another'), 1), (OSError('disk full'), 1)):
            with mock.patch.object(fsr4, 'get', side_effect=error), mock.patch.object(sys, 'argv', ['get_fsr4.py']), \
                    mock.patch('ttt2char.signals.stop_on_signals'), contextlib.redirect_stderr(io.StringIO()), \
                    self.assertRaises(SystemExit) as ended:
                get_fsr4.main()
            self.assertEqual(ended.exception.code, code)
        with mock.patch.object(fsr4, 'missing_tools', return_value=['cmake']), \
                mock.patch.object(fsr4, 'supported', return_value=None), self.assertRaises(fsr4.MissingTools):
            fsr4.get(self.where, self.work, self.lock)

    def test_a_full_disk_is_no_download_problem(self):
        target = os.path.join(self.dir, 'got')
        for number, kind in ((errno.ENOSPC, InputError), (errno.ECONNRESET, fsr4.NoDownload), (None, fsr4.NoDownload)):
            why = OSError(number, 'why') if number else urllib.error.URLError('no such host')
            with mock.patch('urllib.request.urlopen', side_effect=why), self.assertRaises(InputError) as said:
                fsr4._download('https://example.invalid/x', target, 1, 0, 1, lambda *words: None, 'x')
            self.assertIs(type(said.exception), kind)

    def test_recompressed_archive_is_taken_by_its_files(self):
        # GitHub's archive of the same commit compressed another way: other bytes, the same files.
        other = archive(os.path.join(self.dir, 'base2.tar.gz'), 'ffx-vk-linux-abc', self.base, level=1)
        self.assertNotEqual(fsr4.sha256_file(other), self.pins['sources'][0]['sha256'])
        self.pins['sources'][0]['url'] = 'file://' + other
        _, lines, _ = self.get(self.write_lock(self.pins))
        self.assertTrue(any('compressed it another way' in line for line in lines))
        self.assertTrue(os.path.isfile(os.path.join(self.where, fsr4.BRIDGE)))

    def test_other_files_are_refused(self):
        self.get()                                       # (a folder from before stays as it was)
        before = fsr4.sha256_file(os.path.join(self.where, fsr4.RECORD))
        shutil.rmtree(os.path.join(self.work, 'downloads'))     # (else the pinned one kept from before is taken)
        changed = dict(self.base, **{'src/pe.cpp': 'evil\n'})
        self.pins['sources'][0]['url'] = 'file://' + archive(os.path.join(self.dir, 'evil.tar.gz'), 'x', changed)
        with self.assertRaisesRegex(InputError, 'its files differ'):
            self.get(self.write_lock(self.pins))
        self.assertEqual(fsr4.sha256_file(os.path.join(self.where, fsr4.RECORD)), before)
        # An AMD file that is not AMD's: refused before anything is built.
        with open(self.lock) as f:
            self.pins = json.load(f)
        shutil.rmtree(os.path.join(self.work, 'downloads'))
        with open(os.path.join(self.dir, 'amd_fidelityfx_upscaler_vk.dll'), 'w') as f:
            f.write('MZ another')
        self.built.clear()
        with self.assertRaisesRegex(InputError, "is not the file of AMD's FidelityFX SDK 2.4.0"):
            self.get(self.write_lock(self.pins))
        self.assertEqual(self.built, [])
        self.assertEqual(os.listdir(os.path.dirname(self.where)), ['fsr4'])

    def test_unpack_refuses_what_leads_out(self):
        def link(t):
            info = tarfile.TarInfo('top/link')
            info.type = tarfile.SYMTYPE
            info.linkname = '/etc/passwd'
            t.addfile(info)

        def up(t):
            info = tarfile.TarInfo('top/../../escape')
            info.size = 1
            t.addfile(info, io.BytesIO(b'x'))

        def second(t):
            info = tarfile.TarInfo('other/file')
            info.size = 1
            t.addfile(info, io.BytesIO(b'x'))
        for name, extra, why in (('link', link, 'entry it must not'), ('up', up, 'entry it must not'),
                                 ('second', second, 'more than one top folder')):
            path = archive(os.path.join(self.dir, name + '.tar.gz'), 'top', {'a': 'b'}, extra)
            target = os.path.join(self.dir, 'out-' + name)
            with self.assertRaisesRegex(InputError, why):
                fsr4.unpack(path, target)
            self.assertFalse(os.path.exists(os.path.join(self.dir, 'escape')))

    def test_files_digest(self):
        a = {'b/c.txt': 'x', 'a.txt': 'y'}
        self.assertEqual(digest_of(a), digest_of(dict(reversed(list(a.items())))))
        self.assertNotEqual(digest_of(a), digest_of({'b/c.txt': 'x', 'a.txt': 'z'}))
        self.assertNotEqual(digest_of(a), digest_of({'b/d.txt': 'x', 'a.txt': 'y'}))
        folder = os.path.join(self.dir, 'linked')
        os.makedirs(folder)
        os.symlink('/etc/hostname', os.path.join(folder, 'link'))
        with self.assertRaises(InputError):
            fsr4.files_digest(folder)

    def test_missing_tools_named_with_the_distribution_command(self):
        missing = ['cmake', 'openssl', 'libdrm', 'vulkan']
        texts = [fsr4.missing_text(missing, d) for d in range(4)]
        self.assertTrue(texts[0].endswith('sudo pacman -S --needed cmake openssl libdrm vulkan-headers '
                                          'vulkan-icd-loader'))
        self.assertTrue(texts[1].endswith('sudo apt install cmake libssl-dev libdrm-dev libvulkan-dev'))
        self.assertTrue(texts[2].endswith('sudo dnf install cmake openssl-devel libdrm-devel vulkan-loader-devel '
                                          'vulkan-headers'))
        self.assertTrue(texts[3].endswith('sudo zypper install cmake libopenssl-devel libdrm-devel vulkan-devel '
                                          'vulkan-headers'))
        self.assertIn('CMake 3.20 or newer', texts[0])
        self.assertIn('install them with the package manager', fsr4.missing_text(['ninja'], -1))
        # Before anything is downloaded.
        with mock.patch.object(fsr4, 'missing_tools', return_value=['cmake']), \
                mock.patch.object(fsr4, 'supported', return_value=None), \
                mock.patch.object(fsr4, 'image_based', return_value=False), \
                mock.patch.object(fsr4, 'family', return_value=1):
            with self.assertRaisesRegex(InputError, 'sudo apt install cmake'):
                fsr4.get(self.where, self.work, self.lock)
        self.assertFalse(os.path.exists(self.work))

    def test_on_an_image_based_system_no_command(self):
        def told(release, ostree=False):
            with mock.patch('builtins.open', mock.mock_open(read_data=release)), \
                    mock.patch.object(fsr4.os.path, 'exists', return_value=ostree):
                return fsr4.missing_text(['cmake'])
        for release in ('ID=steamos\nID_LIKE=arch\n', 'ID=fedora\nVARIANT_ID=silverblue\n', 'ID=bazzite\nID_LIKE="fedora"\n',
                        'ID="opensuse-microos"\nID_LIKE="suse opensuse"\n'):
            self.assertIn('toolbox or distrobox', told(release))
            self.assertNotIn('sudo', told(release))
        self.assertIn('toolbox or distrobox', told('ID=fedora\n', ostree=True))
        self.assertIn('sudo dnf install', told('ID=fedora\n'))
        self.assertIn('sudo pacman', told('ID=cachyos\nID_LIKE=arch\n'))

    def test_only_x86_64_linux(self):
        with mock.patch.object(fsr4.platform, 'machine', return_value='aarch64'):
            self.assertIn('x86-64', fsr4.supported())
            with self.assertRaisesRegex(InputError, 'x86-64'):
                fsr4.get(self.where, self.work, self.lock)

    def test_status(self):
        with mock.patch.dict(os.environ, {'TTT2_FSR4_DIR': self.where}):
            s = fsr4.status(self.lock)
            self.assertEqual((s['folder'], s['ready'], s['current']), (self.where, False, False))
            self.assertEqual(s['size'], sum(e['size'] for e in self.pins['sources'] + self.pins['amd']))
            self.get()
            s = fsr4.status(self.lock)
            self.assertEqual((s['ready'], s['current']), (True, True))
            self.assertEqual((fsr4.status(self.write_lock(dict(self.pins, sdk='2.4.1')))['current']), False)
            os.remove(os.path.join(self.where, 'amd_fidelityfx_loader_vk.dll'))
            self.assertFalse(fsr4.status(self.lock)['ready'])

    def test_the_real_lock(self):
        pins = fsr4.load()
        self.assertEqual([s['name'] for s in pins['sources']],
                         ['ffx-vk-linux', 'ffx-vk-linux-rdna4', 'SPIRV-Tools', 'SPIRV-Headers'])
        for s in pins['sources']:
            self.assertTrue(s['url'].startswith('https://codeload.github.com/') and s['url'].endswith(s['commit']))
            self.assertEqual(len(s['sha256']), 64)
            self.assertEqual(len(s['files_sha256']), 64)
        self.assertEqual(pins['sources'][0]['licence'], 'MIT')
        self.assertEqual(pins['sources'][1]['licence'], 'MIT')
        # AMD's files: the same pins as Windows' Set Up Game.
        if os.path.isfile(WINDOWS_LOCK):
            with open(WINDOWS_LOCK) as f:
                windows = json.load(f)['fsr4']
            for e in pins['amd']:
                self.assertEqual((e['url'], e['sha256']), (windows[e['name']]['url'], windows[e['name']]['sha256']))
        sizes = {e['name']: e['size'] for e in pins['amd']}
        self.assertEqual(sizes['amd_fidelityfx_loader_vk.dll'], 39184)
        self.assertEqual(sizes['amd_fidelityfx_upscaler_vk.dll'], 36135696)


if __name__ == '__main__':
    unittest.main()
