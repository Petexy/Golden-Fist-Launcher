"""Neural Rendering (DLSS 5) for the game on RDNA 4, the AMD Radeon RX 9000 series (Settings > Display > Get Neural
Rendering in the launcher; get_dlss5.py).

The engine that runs the network on a Radeon is DLSSNR-AMD, a community project (gitlab.com/mochizuki0323/DLSSNR-AMD,
MIT), neither AMD's nor NVIDIA's. Neither it nor anything of NVIDIA's is in this repository or in a release: this
module downloads its source on the player's request, checks it against dlss5.lock.json, builds this project's plugin
(plugins/nr) from it with the player's own tools, and has the engine's own extractor make the network's files from the
nvngx_dlssnr.dll the player chose. The extractor takes two versions of that file and no other, and so does this module.
The result goes into the data folder's dlss5 (~/.local/share/ttt2/dlss5, %LOCALAPPDATA%\\TTT2Ultimate\\dlss5), where the
game looks (runtime/src/gpu/dlss5.h):

    libttt2_nr.so | ttt2_nr.dll      the plugin, built here
    root/                            the engine's shaders (SPIR-V) and tables, built here
    model/                           the network's files, made here from the player's DLL
    DLSSNR-AMD-LICENSE, DLSSNR-AMD-THIRD_PARTY.md   the engine's licence and notices
    dlss5.json                       the plugin's interface version, the engine's commit, the size and SHA-256 of every
                                     file (the game checks them), and `recipe`: what it was made from (recipe_id)

What decides whether it must be made again is recipe_id: the lock, the plugin's sources and the header it shares with
the game. A launcher whose recipe differs offers Update Neural Rendering, which needs no DLL: the network's files are kept.

GitLab makes the archive when asked and may compress it another way one day: it is taken when its SHA-256 is the pinned
one, or else when the files in it are (as fsr4.py does). It is one archive because GitLab allows few of these requests
a minute. The shader compiler is glslang: on Linux its official 16.5.0 program, which compiles the engine's shaders to
what the engine's authors tested; on Windows it is built from the source the game's own setup has (setup_game.py),
because the official program needs Microsoft's C++ runtime.

Everything is made in a folder beside the place it goes to and renamed into it at the end, so the game never sees half
of one. SIGTERM (the launcher's Cancel; KeyboardInterrupt on Windows) stops it with nothing changed.

Written for this project (no third-party code).
"""
import errno
import hashlib
import json
import os
import platform
import re
import shutil
import signal
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import urllib.error
import urllib.request

from . import InputError, fsr4, paths, signals
from .fsr4 import files_digest, sha256_file
from .texts import tr

HERE = os.path.dirname(os.path.abspath(__file__))
LOCK = os.path.join(HERE, 'dlss5.lock.json')
MANIFEST = 'dlss5.json'
MARKER = 'starting.txt'                                 # (the game's: there while it starts DLSS 5)
PREPARE_SECONDS = 900 if os.name == 'nt' else 300       # (Linux: 30 s; AMD's Windows driver: not measured yet)
PLUGIN = 'ttt2_nr.dll' if os.name == 'nt' else 'libttt2_nr.so'
DLL = 'nvngx_dlssnr.dll'
HEADER = 'runtime/src/gpu/vulkan/nr_plugin.h'
PLUGIN_SOURCES = 'plugins/nr'
# what the plugin is made from (its documentation and Python's caches aside)
SOURCE_KINDS = ('.cpp', '.h', '.comp', '.glsl', '.map', '.def', '.py', '.txt')
EXTRACTOR = 'windows/package/model-tools/dlssnr_extract_model.cpp'     # (portable C++: Linux's compiler builds it too)
LICENCES = (('LICENSE', 'DLSSNR-AMD-LICENSE'), ('THIRD_PARTY.md', 'DLSSNR-AMD-THIRD_PARTY.md'))
WORK_SPACE = 400 << 20                                                  # what the sources and the build take
PLUGIN_SPACE = 40 << 20                                                 # the plugin and the shaders, with room


class Kit:
    """The tools that build it: cmake, ninja (or None: make), cc, cxx; `configure`: more of CMake's arguments;
    `static`: the linker's arguments for programs run here; `jobs`; glslang(work, builder) -> the shader compiler,
    None on Linux, where the pinned one is downloaded."""

    def __init__(self, cmake='cmake', ninja=None, cc=None, cxx=None, configure=(), static=(), glslang=None, jobs=None):
        self.cmake, self.ninja, self.cc, self.cxx = cmake, ninja, cc, cxx
        self.configure, self.static, self.glslang = list(configure), list(static), glslang
        self.jobs = jobs or max(1, os.cpu_count() or 1)

    def generator(self):
        return ['-G', 'Ninja', '-DCMAKE_MAKE_PROGRAM=' + self.ninja] if self.ninja else ['-G', 'Unix Makefiles']


def folder():
    """Where the game looks: $TTT2_DLSS5_DIR, else the data folder's dlss5."""
    return os.path.abspath(os.environ.get('TTT2_DLSS5_DIR') or os.path.join(paths.data_root(), 'dlss5'))


def work_root():
    """The cache folder's dlss5: downloads kept, sources and build made and removed."""
    if os.name == 'nt':
        return os.path.join(paths.data_root(), 'cache', 'dlss5')
    return os.path.join(os.environ.get('XDG_CACHE_HOME') or os.path.expanduser('~/.cache'), 'ttt2', 'dlss5')


def load(lock=LOCK):
    with open(lock, encoding='utf-8') as f:
        return json.load(f)


def sources_root():
    """The folder with plugins/nr and the runtime's header below it: the repository, or share/ttt2/dlss5 beside an
    installed importer; None when neither has them."""
    for root in (os.path.join(HERE, '..', '..', '..'), os.path.join(HERE, '..', '..', 'dlss5')):
        if os.path.isfile(os.path.join(root, PLUGIN_SOURCES, 'CMakeLists.txt')) and \
                os.path.isfile(os.path.join(root, HEADER)):
            return os.path.abspath(root)
    return None


def recipe_id(lock=LOCK, root=None):
    """What the files are made from, as one SHA-256: of the lines '<path>\\0<sha256>\\n' of the plugin's sources and the
    shared header ('/' in paths, in the order of their bytes), then the lock's. The launcher works out the same
    (launcher/model/facts.cpp dlss5_recipe). '' without the sources."""
    root = root or sources_root()
    if not root:
        return ''
    names = [HEADER]
    for top, dirs, files in os.walk(os.path.join(root, *PLUGIN_SOURCES.split('/'))):
        dirs[:] = [d for d in dirs if d != '__pycache__']
        names += [os.path.relpath(os.path.join(top, n), root).replace(os.sep, '/') for n in files
                  if os.path.splitext(n)[1] in SOURCE_KINDS]
    names.sort(key=lambda n: n.encode('utf-8'))
    text = b''.join(n.encode('utf-8') + b'\0' + sha256_file(os.path.join(root, n)).encode('ascii') + b'\n' for n in names)
    return hashlib.sha256(text + b'lock\0' + sha256_file(lock).encode('ascii') + b'\n').hexdigest()


def interface_version(root):
    """TTT2_NR_ABI_VERSION of the header the game and the plugin share."""
    with open(os.path.join(root, HEADER), encoding='utf-8') as f:
        m = re.search(r'^#define\s+TTT2_NR_ABI_VERSION\s+(\d+)', f.read(), re.M)
    if not m:
        raise InputError('%s names no interface version' % HEADER)
    return int(m.group(1))


def supported():
    """None where this module can make the files (x86-64 Linux and Windows), else why not."""
    if sys.platform not in ('linux', 'win32') or platform.machine() not in ('x86_64', 'AMD64'):
        return tr('dlss5.only_x86_64', 'Neural Rendering needs an RDNA 4 card (AMD Radeon RX 9000 series) in an x86-64 PC with Linux or Windows.')
    return None


def installed(where=None):
    """dlss5.json's values when every file it lists is there with its size, else None (the game checks the SHA-256)."""
    where = where or folder()
    try:
        with open(os.path.join(where, MANIFEST), encoding='utf-8') as f:
            values = json.load(f)
        files = values['files']
        if files and all(os.path.getsize(os.path.join(where, *e['path'].split('/'))) == e['size'] for e in files):
            return values
    except (OSError, ValueError, KeyError, TypeError, AttributeError):
        pass
    return None


# ---------------------------------------------------------------- the player's DLL and the network's files


def versions_text(pins):
    names = [d['version'] for d in pins['dlls']]
    return tr('dlss5.versions', '{first} or {second}', first=names[0], second=names[1]) if len(names) == 2 else \
        ', '.join(names)


def check_dll(dll, pins):
    """The version of the chosen nvngx_dlssnr.dll; a file that is not one of the two the extractor takes is refused."""
    try:
        with open(dll, 'rb') as f:
            start = f.read(4)
        digest = sha256_file(dll)
    except OSError as e:
        raise InputError(tr('dlss5.cannot_read', 'Cannot read {file}: {why}', file=dll, why=e.strerror or e))
    for d in pins['dlls']:
        if d['sha256'] == digest:
            return d['version']
    if start == b'PK\3\4':
        raise InputError(tr('dlss5.zip', 'This is a ZIP archive. Unpack {name} from it first, then choose that file.',
                            name=DLL))
    raise InputError(tr('dlss5.unknown_dll', 'Neural Rendering needs version {versions} of {name}: the file you chose ({file}) is '
                        'another version or another file.', file=os.path.basename(dll), name=DLL,
                        versions=versions_text(pins)))


def models_in(directory, pins):
    """The network's files in `directory` that are the pinned ones -> their lock entries; [] when a needed one is not
    there or another."""
    found = []
    for e in pins['models']:
        path = os.path.join(directory, e['name'])
        if os.path.isfile(path) and os.path.getsize(path) == e['size'] and sha256_file(path) == e['sha256']:
            found.append(e)
        elif e['needed']:
            return []
    return found


def _link(source, target):
    """The network's files kept: linked where the drive can, else copied."""
    try:
        os.link(source, target)
    except OSError:
        shutil.copyfile(source, target)


# ---------------------------------------------------------------- what building needs


def linux_kit(jobs=None):
    """This PC's tools; what is missing is named with the command that installs it, before anything is downloaded."""
    missing = [m for m in fsr4.missing_tools() if m in ('cmake', 'ninja', 'compiler', 'vulkan')]
    if not (shutil.which('pkg-config') or shutil.which('pkgconf')) and not os.path.isfile('/usr/include/vulkan/vulkan.h'):
        missing.append('vulkan')            # (fsr4 asks pkg-config for it: without that, the header's usual place)
    if missing:
        what = ', '.join(fsr4.WHAT[m] for m in missing)
        distro = fsr4.family()
        if distro is None:
            raise InputError(tr('dlss5.missing', 'Building Neural Rendering needs {what}: install them with the package manager, '
                                'then try again.', what=what))
        names = list(dict.fromkeys(n for m in missing for n in fsr4.PACKAGES[m][distro].split()))
        raise InputError(tr('dlss5.missing_command', 'Building Neural Rendering needs {what}. Install them with: {command}',
                            what=what, command=fsr4.COMMANDS[distro] + ' ' + ' '.join(names)))
    cc, cxx = fsr4.compilers()
    return Kit(shutil.which('cmake'), shutil.which('ninja'), cc, cxx, jobs=jobs)


# ---------------------------------------------------------------- downloading


def _full(error):
    return isinstance(error, OSError) and (error.errno in (errno.ENOSPC, errno.EDQUOT) or
                                           getattr(error, 'winerror', None) in (39, 112))


def full_text(where):
    return tr('dlss5.disk_full', 'The drive of {folder} is full: make room, then try again. Nothing was changed.',
              folder=where)


def check_space(where, needed):
    """A drive with too little room is said before anything is downloaded."""
    if shutil.disk_usage(where).free < needed:
        raise InputError(tr('dlss5.no_space', 'Neural Rendering needs {needed} MB free on the drive of {folder}: make room, then '
                            'try again.', needed=(needed + (1 << 20) - 1) >> 20, folder=where))


def _download(entry, target, done, total, progress):
    shown, before = 0.0, done
    request = urllib.request.Request(entry['url'], headers={'User-Agent': 'ttt2-launcher'})
    try:
        with urllib.request.urlopen(request, timeout=60) as response, open(target + '.part', 'wb') as out:
            while True:
                chunk = response.read(1 << 16)
                if not chunk:
                    break
                out.write(chunk)
                done += len(chunk)
                if done - before > 8 * entry['size']:       # (never the pinned file)
                    break
                if time.monotonic() - shown > 0.2:
                    shown = time.monotonic()
                    progress('progress', min(done, total), total)
    except urllib.error.HTTPError as e:
        if e.code == 429:
            raise InputError(tr('dlss5.busy', '{name} cannot be downloaded now: the server takes only a few requests a '
                                'minute. Wait a minute, then try again.', name=entry['name']))
        raise InputError(tr('fsr4.cannot_download', 'Cannot download {name} ({why}): check the internet connection '
                            'and try again.', name=entry['name'], why=e.reason or e.code))
    except OSError as e:
        if _full(e):
            raise
        raise InputError(tr('fsr4.cannot_download', 'Cannot download {name} ({why}): check the internet connection '
                            'and try again.', name=entry['name'], why=getattr(e, 'reason', None) or e))
    os.replace(target + '.part', target)


def _fetch(entry, downloads, done, total, progress, log):
    """A pinned file in the downloads folder (kept from before when it is the pinned one) -> (path, whether its own
    SHA-256 is the pin's)."""
    path = os.path.join(downloads, entry['sha256'][:16] + '-' + entry['file'])
    if os.path.isfile(path) and sha256_file(path) == entry['sha256']:
        log('%s: already downloaded (%s)' % (entry['name'], path))
    else:
        log('Downloading %s from %s' % (entry['name'], entry['url']))
        _download(entry, path, done, total, progress)
    progress('progress', min(done + entry['size'], total), total)
    return path, sha256_file(path) == entry['sha256']


def not_pinned(name):
    return InputError(tr('dlss5.not_pinned', 'The downloaded {name} is not what the launcher expects (its checksum '
                         'differs): nothing was changed.', name=name))


def _program(archive, name, target):
    """One program out of glslang's archive (nothing else of it is unpacked)."""
    try:
        with tarfile.open(archive, 'r:gz') as t:
            m = t.getmember(name)
            if not m.isfile():
                raise InputError('%s is not a file in %s' % (name, os.path.basename(archive)))
            with t.extractfile(m) as src, open(target, 'wb') as dst:
                shutil.copyfileobj(src, dst, 1 << 20)
    except (tarfile.TarError, EOFError, KeyError) as e:
        raise InputError('%s cannot be unpacked: %s' % (os.path.basename(archive), e))
    os.chmod(target, 0o755)
    return target


# ---------------------------------------------------------------- building


class Builder:
    """Runs the build's programs, their lines into the log and Ninja's or Make's counts into the bar; stop() ends the
    one that runs (Cancel)."""

    def __init__(self, log, progress):
        self.log, self.progress, self.proc = log, progress, None

    def run(self, argv, cwd=None, count=False, env=None):
        """-> the program's lines; one that fails is an InputError with its last error line."""
        self.log('$ ' + ' '.join(argv))
        lines = []
        proc = self.proc = subprocess.Popen(
            argv, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding='utf-8',
            errors='replace', cwd=cwd, env=env, start_new_session=os.name != 'nt',   # (so that stop() ends all it started)
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
        with proc.stdout:
            for line in proc.stdout:
                line = line.rstrip('\r\n')
                self.log(' ' + line if line.startswith('@') else line)      # (its '@' lines are not this task's)
                lines = (lines + [line])[-200:]
                m = count and (re.match(r'\[(\d+)/(\d+)\]', line) or re.match(r'\[\s*(\d+)%\]', line))
                if m:
                    self.progress('progress', int(m.group(1)), int(m.group(2)) if m.lastindex == 2 else 100)
        code = proc.wait()
        self.proc = None
        if code:
            tail = [l for l in lines[-12:] if l.strip()]
            why = next((l for l in reversed(lines) if l.startswith('@error ')), None) or \
                next((l for l in reversed(tail) if 'rror' in l), tail[-1] if tail else 'exit code %d' % code)
            # (CMake ends with "Configuring incomplete": what was wrong stands under its "CMake Error at ...".)
            at = next((i for i, l in enumerate(lines) if l.startswith('CMake Error')), None)
            if at is not None:
                why = next((l.strip() for l in lines[at + 1:at + 4] if l.strip()), why)
            if any('No space left on device' in l or 'not enough space on the disk' in l for l in lines):
                raise OSError(errno.ENOSPC, why)
            raise BuildError(why)
        return lines

    def cmake(self, kit, source, build, options, target):
        self.run([kit.cmake, '-S', source, '-B', build] + kit.generator() +
                 ['-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER=' + kit.cc, '-DCMAKE_CXX_COMPILER=' + kit.cxx] +
                 kit.configure + options)
        self.run([kit.cmake, '--build', build, '--target', target, '-j', str(kit.jobs)], count=True)

    def stop(self):
        proc, self.proc = self.proc, None
        if proc and proc.poll() is None:
            if os.name == 'nt':                     # (CMake's own programs too: ending CMake alone leaves them)
                subprocess.run(['taskkill', '/F', '/T', '/PID', str(proc.pid)], stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            else:
                os.killpg(proc.pid, signal.SIGTERM)
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                if os.name == 'nt':
                    proc.kill()
                else:
                    os.killpg(proc.pid, signal.SIGKILL)


class BuildError(Exception):
    """A program of the build that failed: its error line."""


CHECK = '''import ctypes, sys
library = ctypes.CDLL(sys.argv[1])
for name in sys.argv[2:]: getattr(library, name)
library.ttt2_nr_abi.restype = ctypes.c_uint32
print('interface', library.ttt2_nr_abi())
'''
EXPORTS = ('ttt2_nr_abi', 'ttt2_nr_supported', 'ttt2_nr_patch_device_create', 'ttt2_nr_create', 'ttt2_nr_record',
           'ttt2_nr_set_controls', 'ttt2_nr_destroy', 'ttt2_nr_unload')


def check_plugin(path, version, builder):
    """The plugin loads, in a process of its own (on Windows a loaded DLL cannot be moved), and has the game's
    interface."""
    try:
        said = builder.run([sys.executable, '-I', '-c', CHECK, os.path.abspath(path), *EXPORTS])
    except BuildError as e:
        raise InputError(tr('dlss5.does_not_load', 'The Neural Rendering plugin that was built does not load: {why}', why=e))
    if 'interface %d' % version not in said:
        raise InputError('the Neural Rendering plugin that was built has another interface (%s, not %d)' % (said[-1:], version))


def _files(where):
    """Every file below `where` for the manifest."""
    found = []
    for top, _, names in os.walk(where):
        for name in names:
            path = os.path.join(top, name)
            found.append({'path': os.path.relpath(path, where).replace(os.sep, '/'), 'size': os.path.getsize(path),
                          'sha256': sha256_file(path)})
    return sorted(found, key=lambda e: e['path'].encode('utf-8'))


def _not_ours(where):
    """What of the folder this module did not make (the player's nvngx_dlssnr.dll put there, say), relative to it."""
    try:
        with open(os.path.join(where, MANIFEST), encoding='utf-8') as f:
            listed = {e['path'] for e in json.load(f)['files']}
    except (OSError, ValueError, KeyError, TypeError):
        listed = None
    ours = {'libttt2_nr.so', 'ttt2_nr.dll', 'root', 'model', MANIFEST, MARKER} | {to for _, to in LICENCES}
    found = [name for name in os.listdir(where) if name not in ours]
    for part in ('root', 'model'):
        for top, _, names in os.walk(os.path.join(where, part)):
            for name in names:
                path = os.path.relpath(os.path.join(top, name), where).replace(os.sep, '/')
                # (Without a list to go by: only what is surely none of the network's or the engine's.)
                if path not in listed if listed is not None else part == 'model' and not name.endswith('.bin'):
                    found.append(path)
    return found


def _keep(old, where):
    """What the player put into the old folder goes into the new one. False: some of it could not be moved."""
    kept = True
    for path in _not_ours(old):
        target = os.path.join(where, *path.split('/'))
        try:
            if os.path.lexists(target):
                raise OSError(errno.EEXIST, 'another file has its name')
            os.makedirs(os.path.dirname(target), exist_ok=True)
            os.rename(os.path.join(old, *path.split('/')), target)
        except OSError:
            kept = False
    return kept


def _swap(staged, where):
    """The new folder in the old one's place, with what the player had put there; the old one stays when that fails
    (its files are in use, on Windows)."""
    old = None
    with signals.deferred():
        try:
            if os.path.lexists(where):
                old = tempfile.mkdtemp(prefix='.dlss5-old-', dir=os.path.dirname(where))
                os.rename(where, os.path.join(old, 'dlss5'))
            os.rename(staged, where)
            if old and not _keep(os.path.join(old, 'dlss5'), where):
                old = None                  # (never deleted with something of the player's in it)
        except OSError as e:
            if old and os.path.isdir(os.path.join(old, 'dlss5')) and not os.path.lexists(where):
                try:
                    os.rename(os.path.join(old, 'dlss5'), where)
                except OSError:
                    old = None              # (the next run puts it back: _tidy)
            raise InputError(tr('dlss5.in_use', 'The files in {folder} cannot be replaced ({why}). Quit the game if it '
                                'runs, then try again.', folder=where, why=e.strerror or e))
        finally:
            if old:
                shutil.rmtree(old, ignore_errors=True)


def _tidy(where, work):
    """What a run that was killed left: a folder taken away and not yet replaced goes back, half-made ones go."""
    for parent, start in ((os.path.dirname(where), '.dlss5-'), (work, 'build-')):
        for name in (os.listdir(parent) if os.path.isdir(parent) else []):
            if not name.startswith(start):
                continue
            kept = os.path.join(parent, name, 'dlss5')
            if name.startswith('.dlss5-old-') and os.path.isdir(kept) and not os.path.lexists(where):
                os.rename(kept, where)
            if name.startswith('.dlss5-old-') and os.path.isdir(kept) and not _keep(kept, where):
                continue
            shutil.rmtree(os.path.join(parent, name), ignore_errors=True)


def prepare(game, where, builder, progress, env=None):
    """The game's --dlss5-prepare: the network made once without the game, so that its first start does not wait for
    the driver to compile it. The files are in place by now and stay, whatever comes of it; a driver that cannot do it
    is said. The game's marker file stays only after a crash (then the game leaves DLSS 5 off), not after a Cancel."""
    progress('step', 'prepare', tr('dlss5.preparing', 'Getting the graphics driver ready for Neural Rendering'))
    said, ended, late = [], False, threading.Event()

    def give_up():
        late.set()
        builder.stop()
    timer = threading.Timer(PREPARE_SECONDS, give_up)
    timer.start()
    try:
        said = builder.run([game, '--dlss5-prepare'], env=env)
        ended = True
    except BuildError as e:
        ended = True
        said = [str(e)]                     # (its @error line, or how it crashed)
    finally:
        timer.cancel()
        if not ended and os.path.isfile(os.path.join(where, MARKER)):
            os.remove(os.path.join(where, MARKER))
    if '@done' in said:
        return
    why = next((line[7:] for line in said if line.startswith('@error ')), said[-1] if said else '-')
    if late.is_set():
        why = tr('dlss5.prepare_late', 'no answer from it in {minutes} minutes', minutes=PREPARE_SECONDS // 60)
    raise InputError(tr('dlss5.not_prepared', "Neural Rendering's files are in place, but this PC's graphics driver could not run "
                        'it: {why}', why=why))


# ---------------------------------------------------------------- Get Neural Rendering


def get(dll=None, where=None, work=None, lock=LOCK, kit=None, root=None, log=print, progress=lambda *words: None,
        test_models=None, game=None, game_env=None):
    """Makes everything in `where` (default: folder()) anew -> dlss5.json's values. `dll`: the player's
    nvngx_dlssnr.dll; without it the network's files that are there are kept (an update of the plugin). `kit`: the
    tools (default: this Linux PC's). test_models: a folder with ready network files, for tests: they must be the pinned
    ones too. game: the installed game's program, of this launcher's build, to get the driver ready with (prepare)."""
    why = supported()
    if why:
        raise InputError(why)
    pins = load(lock)
    where = os.path.abspath(where or folder())
    work = os.path.abspath(work or work_root())
    root = root or sources_root()
    if not root:
        raise InputError(tr('dlss5.no_sources', 'This launcher lacks the Neural Rendering plugin\'s source.'))

    _tidy(where, work)

    # What refuses it, before anything is downloaded.
    models, models_from = [], None
    if dll:
        progress('step', 'check', tr('dlss5.checking', 'Checking {name}', name=DLL))
        log('%s: version %s' % (dll, check_dll(dll, pins)))
    else:
        models_from = test_models or os.path.join(where, 'model')
        progress('step', 'check', tr('dlss5.checking_model', "Checking the network's files"))
        models = models_in(models_from, pins)
        if not models:
            if not test_models:             # (files that are not the network's any more: the launcher then asks for the DLL)
                for e in pins['models']:
                    if os.path.lexists(os.path.join(models_from, e['name'])):
                        os.remove(os.path.join(models_from, e['name']))
            raise InputError(tr('dlss5.choose_dll', 'Choose your {name} first (version {versions}).', name=DLL,
                                versions=versions_text(pins)))
    kit = kit or linux_kit()

    builder = Builder(log, progress)
    scratch = staged = None
    try:
        downloads = os.path.join(work, 'downloads')
        os.makedirs(downloads, exist_ok=True)
        os.makedirs(os.path.dirname(where), exist_ok=True)
        check_space(work, WORK_SPACE)
        check_space(os.path.dirname(where), PLUGIN_SPACE + (0 if models else sum(e['size'] for e in pins['models'])))
        scratch = tempfile.mkdtemp(prefix='build-', dir=work)
        staged = tempfile.mkdtemp(prefix='.dlss5-', dir=os.path.dirname(where))
        os.chmod(staged, 0o755)

        engine, glslang_pin = pins['engine'], pins['glslang']
        fetched = [engine] + ([] if kit.glslang else [glslang_pin])
        total, done, got = sum(e['size'] for e in fetched), 0, []
        progress('step', 'download', tr('dlss5.downloading', 'Downloading the Neural Rendering engine for Radeon (DLSSNR-AMD)'))
        for e in fetched:
            got.append(_fetch(e, downloads, done, total, progress, log))
            done += e['size']

        progress('step', 'unpack', tr('dlss5.unpacking', 'Unpacking and checking the source'))
        source = os.path.join(scratch, 'engine')
        archive, same = got[0]
        try:
            fsr4.unpack(archive, source)
        except InputError as e:
            if same:
                raise
            log(str(e))
            raise not_pinned(engine['name'])
        if not same:
            if files_digest(source) != engine['files_sha256']:
                raise not_pinned(engine['name'])
            log('%s: GitLab compressed it another way; its files are the pinned ones' % engine['name'])
        if not kit.glslang and not got[1][1]:
            raise not_pinned(glslang_pin['name'])

        version = interface_version(root)
        progress('step', 'build', tr('dlss5.building_shaders', 'Building the engine\'s shaders'))
        if kit.glslang:
            glslang = kit.glslang(scratch, builder)
        else:
            glslang = _program(got[1][0], glslang_pin['program'], os.path.join(scratch, 'glslang'))
        plugin = os.path.join(root, *PLUGIN_SOURCES.split('/'))
        builder.run([sys.executable, '-I', os.path.join(plugin, 'tools', 'build_nr_root.py'), '--source', source,
                     '--out', os.path.join(staged, 'root'), '--glslang', glslang, '--jobs', str(kit.jobs),
                     '--commit', engine['commit']])

        progress('step', 'build', tr('dlss5.building_plugin', 'Building the Neural Rendering plugin with {compiler}',
                                     compiler=os.path.basename(kit.cxx)))
        build = os.path.join(scratch, 'plugin')
        builder.cmake(kit, plugin, build, ['-DTTT2_NR_SOURCE=' + source, '-DTTT2_NR_GLSLANG=' + glslang,
                                           '-DTTT2_NR_ABI_DIR=' + os.path.dirname(os.path.join(root, HEADER))],
                      'ttt2_nr')
        built = os.path.join(build, PLUGIN)
        if not os.path.isfile(built):
            raise BuildError('the build made no %s' % PLUGIN)
        shutil.copyfile(built, os.path.join(staged, PLUGIN))
        check_plugin(os.path.join(staged, PLUGIN), version, builder)

        os.makedirs(os.path.join(staged, 'model'))
        if dll:
            progress('step', 'build', tr('dlss5.making_model', "Making the network's files from your {name}", name=DLL))
            extractor = os.path.join(scratch, 'extract.exe' if os.name == 'nt' else 'extract')
            builder.run([kit.cxx, '-std=c++17', '-O2', '-w', os.path.join(source, *EXTRACTOR.split('/')), '-o',
                         extractor] + (['-municode'] if os.name == 'nt' else []) + kit.static)
            builder.run([extractor, os.path.abspath(dll), os.path.join(staged, 'model')])
            models = models_in(os.path.join(staged, 'model'), pins)
            if not models:
                raise BuildError('the files made from %s are not the expected ones' % DLL)
        else:
            for e in models:
                (shutil.copyfile if test_models else _link)(os.path.join(models_from, e['name']), os.path.join(staged, 'model', e['name']))

        progress('step', 'install', tr('dlss5.installing', 'Checking it and putting the files in place'))
        for name, to in LICENCES:
            shutil.copyfile(os.path.join(source, name), os.path.join(staged, to))
        if os.name != 'nt':
            os.chmod(os.path.join(staged, PLUGIN), 0o755)
        values = {'format': 1, 'interface': version, 'system': 'windows-x86_64' if os.name == 'nt' else 'linux-x86_64',
                  'engine': engine['commit'], 'engine_name': '%s %s' % (engine['name'], engine['version']),
                  'plugin': PLUGIN, 'recipe': recipe_id(lock, root), 'files': _files(staged)}
        with open(os.path.join(staged, MANIFEST), 'w', encoding='utf-8', newline='\n') as f:
            json.dump(values, f, indent=1)
            f.write('\n')
        _swap(staged, where)
        log('Neural Rendering is ready in %s (%d files, interface %d)' % (where, len(values['files']), version))
        if game:
            prepare(game, where, builder, progress, game_env)
        return values
    except BuildError as e:
        raise InputError(tr('dlss5.build_failed', 'Building Neural Rendering stopped with an error: {why}', why=e))
    except OSError as e:
        if _full(e):
            raise InputError(full_text(work if scratch is None or e.filename is None or
                                       str(e.filename).startswith(work) else os.path.dirname(where)))
        raise
    finally:
        builder.stop()
        for path in (scratch, staged):
            if path:
                shutil.rmtree(path, ignore_errors=True)
