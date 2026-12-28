"""AMD's FSR 4 for the game on Linux (Settings > Display > Upscaling's Get FSR 4 in the launcher; get_fsr4.py).

AMD makes FSR 4 for Vulkan only as two signed Windows DLLs of its FidelityFX SDK. On Linux the game takes them
through ffx-vk-linux, a third-party MIT library (github.com/DuIslingr/ffx-vk-linux) that loads AMD's unchanged
DLLs into a native Linux program and gives it AMD's own FFX API. Neither is in this repository or in a release:
this module downloads them on the player's request, checks every file against fsr4.lock.json, builds the library
with the player's own compiler and CMake in the cache folder, and puts the result in the data folder's fsr4
(~/.local/share/ttt2/fsr4), where the game looks (runtime/src/gpu/vulkan/upscale_provider.cpp):

    libffx_vk_linux.so               the library, built here
    amd_fidelityfx_loader_vk.dll     AMD's two files of FidelityFX SDK 2.4.0, as AMD publishes them
    amd_fidelityfx_upscaler_vk.dll
    AMD-FidelityFX-SDK-license.md    AMD's licence for them
    ffx-vk-linux-LICENSE             the library's MIT licence
    bridge.ini                       what was built from what: the library's SHA-256 (the game checks it), the
                                     lock's SHA-256 (the launcher offers Get FSR 4 again when its lock differs)

What the lock pins (one release of this launcher builds exactly one version):
- ffx-vk-linux's `portable` branch at one commit, and six files of the same project's open pull request #1 (its
  RDNA 4 fixes: the FP8 network's shaders on RADV), taken from that pull request's commit. The pull request changes
  only those six files besides CMakeLists.txt, and `portable` never changed them, so this is the merge of the two.
- SPIRV-Tools and SPIRV-Headers at the commits ffx-vk-linux names as its submodules (GitHub's archives leave
  submodules out), built into the library.
- AMD's two DLLs and AMD's licence text (the same pins as tools/windows-bootstrap.lock.json's fsr4).
GitHub makes a commit's archive when asked: the files in it are always the same, but GitHub may compress it another
way (docs.github.com "Downloading source code archives": six months' notice). So an archive is taken when its
SHA-256 is the pinned one, or else when the files in it are (files_sha256: files_digest()); anything else is refused.
An archive may hold only files and folders inside its one top folder.

The build: CMake (3.20 or newer) with Ninja or Make, a C and C++ compiler, Python 3, pkg-config, and the headers of
OpenSSL, libdrm (with libdrm_amdgpu) and Vulkan (with its registry vk.xml). What is missing is named, with the
command that installs it on the player's distribution, before anything is downloaded. The library is built as the
player's PC wants it (FFXVK_PORTABLE off: no static C++ library needed) and only its own target.

Folders: downloads are kept in the cache folder's fsr4 (~/.cache/ttt2/fsr4/downloads: a second run takes them from
there when they are still the pinned files); the sources and the build go into a folder there that is removed after.
The new fsr4 folder is made whole beside its place and renamed into it, so the game never sees half of one. SIGTERM
(the launcher's Cancel) stops it: the build is ended and nothing in the data folder is changed. The game can start it
too (its OPTIONS > GRAPHICS, through `ttt2-launcher --get-fsr4`); two at once take turns (`lock` in the cache folder's
fsr4), and the second takes what the first made.

Written for this project (no third-party code). x86-64 Linux only (AMD's DLLs are x86-64 Windows code).
"""
import configparser
import contextlib
import ctypes
import errno
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.request

from . import InputError, paths, signals
from .texts import tr

LOCK = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'fsr4.lock.json')
BRIDGE = 'libffx_vk_linux.so'
RECORD = 'bridge.ini'
AMD_LICENCE = 'AMD-FidelityFX-SDK-license.md'
BRIDGE_LICENCE = 'ffx-vk-linux-LICENSE'
# what the game calls in the library (ffx_vk_linux.h): its own loader, and AMD's FFX API
EXPORTS = ('ffxvkLoad', 'ffxvkError', 'ffxCreateContext', 'ffxDestroyContext', 'ffxConfigure', 'ffxQuery',
           'ffxDispatch')
CMAKE_LEAST = (3, 20)

# What building needs, each with its package per distribution family (as the launcher's distro.cpp names them):
# Arch, Debian/Ubuntu, Fedora, openSUSE.
PACKAGES = {
    'cmake': ('cmake', 'cmake', 'cmake', 'cmake'),
    'ninja': ('ninja', 'ninja-build', 'ninja-build', 'ninja'),
    'pkg-config': ('pkgconf', 'pkg-config', 'pkgconf-pkg-config', 'pkg-config'),
    'compiler': ('clang', 'clang build-essential', 'clang gcc-c++', 'clang gcc-c++'),
    'openssl': ('openssl', 'libssl-dev', 'openssl-devel', 'libopenssl-devel'),
    'libdrm': ('libdrm', 'libdrm-dev', 'libdrm-devel', 'libdrm-devel'),
    'vulkan': ('vulkan-headers vulkan-icd-loader', 'libvulkan-dev', 'vulkan-loader-devel vulkan-headers',
               'vulkan-devel vulkan-headers'),
}
WHAT = {'cmake': 'CMake 3.20 or newer', 'ninja': 'Ninja (or Make)', 'pkg-config': 'pkg-config',
        'compiler': 'a C and C++ compiler', 'openssl': "OpenSSL's headers", 'libdrm': "libdrm's headers",
        'vulkan': "Vulkan's headers and registry (vk.xml)"}
COMMANDS = ('sudo pacman -S --needed', 'sudo apt install', 'sudo dnf install', 'sudo zypper install')


class MissingTools(InputError):
    """This PC lacks what the build needs."""


class NoDownload(InputError):
    """A file could not be downloaded."""


def folder():
    """Where the game looks for the files: $TTT2_FSR4_DIR, else the data folder's fsr4."""
    return os.path.abspath(os.environ.get('TTT2_FSR4_DIR') or os.path.join(paths.data_root(), 'fsr4'))


def work_root():
    """The cache folder's fsr4: downloads kept, sources and build made and removed."""
    return os.path.join(os.environ.get('XDG_CACHE_HOME') or os.path.expanduser('~/.cache'), 'ttt2', 'fsr4')


def load(lock=LOCK):
    with open(lock, encoding='utf-8') as f:
        return json.load(f)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, 'rb') as f:
        for chunk in iter(lambda: f.read(1 << 20), b''):
            digest.update(chunk)
    return digest.hexdigest()


def lock_id(lock=LOCK):
    """The lock's own SHA-256: bridge.ini keeps it, and a launcher whose lock differs offers Get FSR 4 again."""
    return sha256_file(lock)


def files_digest(root):
    """The SHA-256 of a folder's files: each regular file's path below `root` ('/' between folders) and its SHA-256,
    one line each ('<path>\\0<sha256>\\n'), in the order of the paths' UTF-8 bytes. Folders count only by their
    files; anything but files and folders is refused."""
    lines = []
    for top, dirs, files in os.walk(root):
        for name in dirs + files:
            path = os.path.join(top, name)
            if os.path.islink(path) or not (os.path.isdir(path) or os.path.isfile(path)):
                raise InputError('%s is not a plain file or folder' % path)
        for name in files:
            path = os.path.join(top, name)
            lines.append(os.path.relpath(path, root).replace(os.sep, '/').encode('utf-8') + b'\0' +
                         sha256_file(path).encode('ascii') + b'\n')
    return hashlib.sha256(b''.join(sorted(lines))).hexdigest()


def supported():
    """None where the launcher can get FSR 4 (x86-64 Linux), else why not."""
    if sys.platform != 'linux' or platform.machine() not in ('x86_64', 'AMD64'):
        return tr('fsr4.only_x86_64', "FSR 4 runs AMD's x86-64 files: the launcher gets it only on x86-64 Linux PCs.")
    return None


def installed(where=None, lock=LOCK):
    """bridge.ini's values when the folder has every file it lists, else None."""
    where = where or folder()
    record = configparser.ConfigParser(interpolation=None)
    try:
        with open(os.path.join(where, RECORD), encoding='utf-8') as f:
            record.read_string('[fsr4]\n' + f.read())
    except (OSError, configparser.Error):
        return None
    values = dict(record['fsr4'])
    names = [values.get('bridge', '')] + [e['name'] for e in load(lock)['amd'] if e.get('kind') == 'dll']
    if not all(names) or not all(os.path.isfile(os.path.join(where, n)) for n in names):
        return None
    return values


def status(lock=LOCK):
    """{folder, ready, current, size, error} for the launcher: where the files go, whether they are there, whether
    they are this launcher's (its lock), the bytes Get FSR 4 downloads, and why it cannot run here (None when it
    can)."""
    error = supported()
    values = installed(lock=lock)
    try:
        pins = load(lock)
        size = sum(s['size'] for s in pins['sources']) + sum(e['size'] for e in pins['amd'])
        current = values is not None and values.get('lock') == lock_id(lock)
    except (OSError, ValueError, KeyError) as e:
        size, current, error = 0, False, error or str(e)
    return {'folder': folder(), 'ready': values is not None, 'current': current, 'size': size, 'error': error}


# ---------------------------------------------------------------- what building needs


def family():
    """The distribution's family (0 Arch, 1 Debian/Ubuntu, 2 Fedora, 3 openSUSE) from os-release, else None."""
    try:
        with open('/etc/os-release', encoding='utf-8') as f:
            text = f.read()
    except OSError:
        return None
    values = dict(re.findall(r'^([A-Z_]+)=["\']?([^"\'\n]*)', text, re.M))
    for word in [values.get('ID', '')] + values.get('ID_LIKE', '').split():
        if word == 'arch':
            return 0
        if word in ('debian', 'ubuntu'):
            return 1
        if word in ('fedora', 'rhel', 'centos'):
            return 2
        if word in ('suse', 'opensuse') or word.startswith('opensuse-'):
            return 3
    return None


def image_based():
    """Whether this system's own files cannot be added to (SteamOS, Bazzite, Fedora's Atomic desktops, NixOS): the
    launcher's rule (launcher/core/distro.cpp)."""
    if os.path.exists('/run/ostree-booted'):
        return True
    try:
        with open('/etc/os-release', encoding='utf-8') as f:
            values = dict(re.findall(r'^([A-Z_]+)=["\']?([^"\'\n]*)', f.read(), re.M))
    except OSError:
        return False
    if values.get('ID') in ('steamos', 'nixos', 'guix') or values.get('VARIANT_ID') in (
            'silverblue', 'kinoite', 'sericea', 'onyx', 'atomic', 'iot', 'coreos'):
        return True
    return any(name in word for word in [values.get('ID', '')] + values.get('ID_LIKE', '').split()
               for name in ('microos', 'aeon', 'kalpa', 'bazzite'))


def image_based_text(what):
    return tr('distro.image_based', "This system's own files cannot be changed with a package manager: {what} must come "
                                    "from a toolbox or distrobox container, or from the system's own way of adding "
                                    "software.", what=what)


def compilers():
    """(C compiler, C++ compiler) as found: $CC/$CXX, else Clang, else GCC; None for one not found."""
    def find(names):
        for name in names:
            if name and shutil.which(name):
                return shutil.which(name)
        return None
    cxx = find([os.environ.get('CXX'), 'clang++', 'g++'])
    cc = find([os.environ.get('CC'), 'clang' if cxx and 'clang' in os.path.basename(cxx) else 'gcc', 'clang', 'gcc',
               'cc'])
    return cc, cxx


def _run(argv):
    try:
        return subprocess.run(argv, capture_output=True, text=True, timeout=60)
    except (OSError, subprocess.SubprocessError):
        return None


def vk_xml(pkg_config):
    """The Vulkan registry the library's build reads, as its CMakeLists.txt looks for it; None when there is none."""
    places = ['/usr/share/vulkan/registry/vk.xml']
    done = _run([pkg_config, '--variable=includedir', 'vulkan']) if pkg_config else None
    if done and done.returncode == 0 and done.stdout.strip():
        places.insert(0, os.path.join(done.stdout.strip(), '..', 'share', 'vulkan', 'registry', 'vk.xml'))
    return next((os.path.normpath(p) for p in places if os.path.isfile(p)), None)


def missing_tools():
    """What building needs and this PC lacks: keys of PACKAGES, in their order."""
    missing = []
    cmake = shutil.which('cmake')
    done = _run([cmake, '--version']) if cmake else None
    version = re.search(r'(\d+)\.(\d+)', done.stdout) if done and done.returncode == 0 else None
    if not version or tuple(map(int, version.groups())) < CMAKE_LEAST:
        missing.append('cmake')
    if not shutil.which('ninja') and not shutil.which('make'):
        missing.append('ninja')
    pkg_config = shutil.which('pkg-config') or shutil.which('pkgconf')
    if not pkg_config:
        missing.append('pkg-config')
    if None in compilers():
        missing.append('compiler')
    for key, modules in (('openssl', ['openssl']), ('libdrm', ['libdrm', 'libdrm_amdgpu']), ('vulkan', ['vulkan'])):
        if not pkg_config:
            continue
        done = _run([pkg_config, '--exists'] + modules)
        if not done or done.returncode != 0 or (key == 'vulkan' and not vk_xml(pkg_config)):
            missing.append(key)
    return missing


def missing_text(missing, distro=None):
    """Why building cannot start, naming what is missing and the command that installs it on this distribution."""
    what = ', '.join(WHAT[m] for m in missing)
    if distro is None and image_based():
        return image_based_text(what)
    distro = family() if distro is None else distro
    if distro is None or distro < 0:
        return tr('fsr4.missing', 'Building FSR 4 needs {what}: install them with the package manager, then try again.',
                  what=what)
    names = []
    for m in missing:
        for name in PACKAGES[m][distro].split():
            if name not in names:
                names.append(name)
    return tr('fsr4.missing_command', 'Building FSR 4 needs {what}. Install them with: {command}',
              what=what, command=COMMANDS[distro] + ' ' + ' '.join(names))


# ---------------------------------------------------------------- downloading and unpacking


def _download(url, target, size, done, total, progress, name):
    """One file into `target` -> the bytes done after it (its digest is checked by the caller)."""
    shown = 0.0
    request = urllib.request.Request(url, headers={'User-Agent': 'ttt2-launcher'})
    try:
        with urllib.request.urlopen(request, timeout=60) as response, open(target + '.part', 'wb') as out:
            while True:
                chunk = response.read(1 << 16)
                if not chunk:
                    break
                out.write(chunk)
                done += len(chunk)
                if time.monotonic() - shown > 0.2:
                    shown = time.monotonic()
                    progress('progress', min(done, total), total)
    except OSError as e:
        # (a full disk ends here as well)
        kind = InputError if e.errno in (errno.ENOSPC, errno.EDQUOT) else NoDownload
        raise kind(tr('fsr4.cannot_download', 'Cannot download {name} ({why}): check the internet connection '
                      'and try again.', name=name, why=getattr(e, 'reason', None) or e))
    os.replace(target + '.part', target)
    progress('progress', min(done, total), total)
    return done


def _fetch(entry, downloads, done, total, progress, log):
    """A pinned file in the downloads folder (kept from before when it is still the pinned one) -> (path, bytes done,
    whether its own SHA-256 is the pin's)."""
    path = os.path.join(downloads, entry['sha256'][:16] + '-' + os.path.basename(entry.get('file', entry['name'])))
    if os.path.isfile(path) and sha256_file(path) == entry['sha256']:
        log('%s: already downloaded (%s)' % (entry['name'], path))
        done += entry['size']
        progress('progress', min(done, total), total)
        return path, done, True
    log('Downloading %s from %s' % (entry['name'], entry['url']))
    before = done
    done = _download(entry['url'], path, entry['size'], done, total, progress, entry['name'])
    done = before + entry['size']                       # (the bar as the lock counts it, whatever was served)
    return path, done, sha256_file(path) == entry['sha256']


def unpack(archive, target):
    """A source archive's files into `target`, its one top folder left out; only files and folders, every one inside
    that folder (anything else refuses the archive)."""
    name = os.path.basename(archive)
    try:
        with tarfile.open(archive, 'r:gz') as t:
            members = t.getmembers()
            tops = {m.name.split('/', 1)[0] for m in members}
            if len(tops) != 1:
                raise InputError('%s holds more than one top folder' % name)
            for m in members:
                parts = m.name.split('/')
                if m.name.startswith('/') or '..' in parts or '\\' in m.name or not (m.isfile() or m.isdir()):
                    raise InputError('%s holds an entry it must not (%s)' % (name, m.name))
                rest = parts[1:]
                if not rest or not rest[-1]:
                    continue
                path = os.path.join(target, *rest)
                if m.isdir():
                    os.makedirs(path, exist_ok=True)
                    continue
                os.makedirs(os.path.dirname(path), exist_ok=True)
                with t.extractfile(m) as src, open(path, 'wb') as dst:
                    shutil.copyfileobj(src, dst, 1 << 20)
                os.chmod(path, 0o755 if m.mode & 0o111 else 0o644)
    except (tarfile.TarError, EOFError, OSError) as e:
        raise InputError('%s cannot be unpacked: %s' % (name, e))


def _checked_source(entry, archive, same_bytes, target, log):
    """The source unpacked into `target`, its files checked against the lock (when the archive's own bytes are not
    the pinned ones, GitHub compressed it another way: its files must still be)."""
    unpack(archive, target)
    if not same_bytes:
        if files_digest(target) != entry['files_sha256']:
            raise InputError(tr('fsr4.not_pinned', '{name} from GitHub is not what the launcher expects (its files '
                                'differ): nothing was changed.', name=entry['name']))
        log('%s: GitHub compressed it another way; its files are the pinned ones' % entry['name'])


# ---------------------------------------------------------------- building


def _build(source, build, cc, cxx, jobs, progress, log, procs):
    """Configures and builds the library's target -> the built library's path."""
    generator = ['-G', 'Ninja'] if shutil.which('ninja') else ['-G', 'Unix Makefiles']
    configure = ['cmake', '-S', source, '-B', build] + generator + [
        '-DCMAKE_BUILD_TYPE=Release', '-DCMAKE_C_COMPILER=' + cc, '-DCMAKE_CXX_COMPILER=' + cxx,
        '-DFFXVK_PORTABLE=OFF', '-DBUILD_TESTING=OFF', '-DPython3_EXECUTABLE=' + sys.executable]
    steps = [configure, ['cmake', '--build', build, '--target', 'ffx_vk_linux', '-j', str(jobs)]]
    for i, argv in enumerate(steps):
        log('$ ' + ' '.join(argv))
        tail = []
        proc = subprocess.Popen(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors='replace')
        procs.append(proc)
        for line in proc.stdout:
            line = line.rstrip('\n')
            log(line)
            tail = (tail + [line])[-12:]
            m = re.match(r'\[(\d+)/(\d+)\]', line) or re.match(r'\[\s*(\d+)%\]', line)
            if i == 1 and m:
                done, total = (int(m.group(1)), int(m.group(2))) if m.lastindex == 2 else (int(m.group(1)), 100)
                progress('progress', done, total)
        proc.wait()
        procs.remove(proc)
        if proc.returncode != 0:
            raise InputError(tr('fsr4.build_failed', 'Building FSR 4 stopped with an error: {why}',
                                why=next((t for t in reversed(tail) if 'rror' in t), tail[-1] if tail else '?')))
    built = os.path.join(build, BRIDGE)
    if not os.path.isfile(built):
        raise InputError('the build made no %s' % BRIDGE)
    return built


def check_library(path):
    """The library loads in this process and has what the game calls (nothing of it runs: its loader is not called)."""
    try:
        library = ctypes.CDLL(os.path.abspath(path), mode=os.RTLD_NOW | os.RTLD_LOCAL)
    except OSError as e:
        raise InputError(tr('fsr4.does_not_load', 'The FSR 4 library that was built does not load: {why}', why=e))
    lacking = [name for name in EXPORTS if not hasattr(library, name)]
    if lacking:
        raise InputError('the FSR 4 library that was built lacks %s' % ', '.join(lacking))


# ---------------------------------------------------------------- Get FSR 4


@contextlib.contextmanager
def _alone(work, log):
    """One Get FSR 4 at a time: the launcher and the game can both start one -> whether another had to end first."""
    os.makedirs(work, exist_ok=True)
    try:
        import fcntl
    except ImportError:                         # (Windows, where only the tests come this far: supported())
        fcntl = None
    if fcntl is None:
        yield False
        return
    with open(os.path.join(work, 'lock'), 'w') as lock:
        waited = False
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            waited = True
            log('FSR 4 is being got already: waiting for that to end')
            fcntl.flock(lock, fcntl.LOCK_EX)
        yield waited


def get(where=None, work=None, lock=LOCK, log=print, progress=lambda *words: None, jobs=None):
    """Downloads, checks and builds the pinned library, and puts it with AMD's files into `where` (default: folder()),
    replacing what was there -> bridge.ini's values. While another process does the same, waits for it and takes what
    it made."""
    why = supported()
    if why:
        raise InputError(why)
    missing = missing_tools()
    if missing:
        raise MissingTools(missing_text(missing))
    where = os.path.abspath(where or folder())
    work = os.path.abspath(work or work_root())
    with _alone(work, log) as waited:
        there = installed(where, lock) if waited else None
        if there and there.get('lock') == lock_id(lock):
            log('FSR 4 is ready in %s' % where)
            return there
        return _get(where, work, lock, log, progress, jobs)


def _get(where, work, lock, log, progress, jobs):
    cc, cxx = compilers()
    pins = load(lock)
    downloads = os.path.join(work, 'downloads')
    os.makedirs(downloads, exist_ok=True)
    os.makedirs(os.path.dirname(where), exist_ok=True)
    total = sum(s['size'] for s in pins['sources']) + sum(e['size'] for e in pins['amd'])
    log('FSR 4 for Linux: ffx-vk-linux %s (MIT) built with %s, and AMD\'s FidelityFX SDK %s files: %.1f MB, into %s'
        % (pins['sources'][0]['commit'][:12], os.path.basename(cxx), pins['sdk'], total / 1e6, where))
    scratch = tempfile.mkdtemp(prefix='build-', dir=work)
    staged = tempfile.mkdtemp(prefix='.fsr4-', dir=os.path.dirname(where))
    os.chmod(staged, 0o755)
    procs = []
    try:
        progress('step', 'download', tr('fsr4.downloading', 'Downloading ffx-vk-linux and AMD\'s FSR 4 files'))
        done, fetched = 0, []
        for entry in pins['sources'] + pins['amd']:
            path, done, same = _fetch(entry, downloads, done, total, progress, log)
            fetched.append((entry, path, same))
        for entry, path, same in fetched[len(pins['sources']):]:
            if not same or os.path.getsize(path) != entry['size']:
                raise InputError(tr('fsr4.amd_not_pinned', '{name} is not the file of AMD\'s FidelityFX SDK {sdk} the '
                                    'launcher expects: nothing was changed.', name=entry['name'], sdk=pins['sdk']))

        progress('step', 'unpack', tr('fsr4.unpacking', 'Unpacking and checking the sources'))
        source = os.path.join(scratch, 'source')
        for entry, path, same in fetched[:len(pins['sources'])]:
            into = entry.get('into')
            target = os.path.join(scratch, 'parts', entry['name']) if entry.get('take') else \
                os.path.join(source, *into.split('/')) if into else source
            if into and os.path.isdir(target):
                shutil.rmtree(target)              # (the empty submodule folder the main archive has)
            _checked_source(entry, path, same, target, log)
            for name in entry.get('take', []):
                os.makedirs(os.path.dirname(os.path.join(source, name)), exist_ok=True)
                shutil.copyfile(os.path.join(target, name), os.path.join(source, name))
                log('%s: %s taken from %s' % (pins['sources'][0]['name'], name, entry['name']))

        progress('step', 'build', tr('fsr4.building', 'Building ffx-vk-linux with {compiler}',
                                     compiler=os.path.basename(cxx)))
        built = _build(source, os.path.join(scratch, 'build'), cc, cxx, jobs or max(1, os.cpu_count() or 1),
                       progress, log, procs)

        progress('step', 'install', tr('fsr4.installing', 'Checking it and putting the files in place'))
        check_library(built)
        shutil.copyfile(built, os.path.join(staged, BRIDGE))
        os.chmod(os.path.join(staged, BRIDGE), 0o755)
        shutil.copyfile(os.path.join(source, 'LICENSE'), os.path.join(staged, BRIDGE_LICENCE))
        for entry, path, _ in fetched[len(pins['sources']):]:
            shutil.copyfile(path, os.path.join(staged, entry.get('as', entry['name'])))
        bridge_sha = sha256_file(os.path.join(staged, BRIDGE))
        sources = ' '.join('%s@%s' % (s['name'], s['commit']) for s in pins['sources'])
        with open(os.path.join(staged, RECORD), 'w', encoding='utf-8') as f:
            f.write('# FSR 4 for Linux, put here by the launcher (tools/characters/ttt2char/fsr4.py). The game loads '
                    'bridge only when its SHA-256 is this one.\n'
                    'bridge = %s\nbridge_sha256 = %s\nsources = %s\nsdk = %s\nlock = %s\ncompiler = %s\n'
                    % (BRIDGE, bridge_sha, sources, pins['sdk'], lock_id(lock), os.path.basename(cxx)))
        with signals.deferred():               # (never without a folder in place once one was there)
            old = None
            if os.path.lexists(where):
                old = os.path.join(scratch, 'old')
                os.rename(where, old)
            os.rename(staged, where)
        log('FSR 4 is ready in %s (library SHA-256 %s)' % (where, bridge_sha))
        return installed(where, lock)
    finally:
        for proc in procs:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
        shutil.rmtree(scratch, ignore_errors=True)
        shutil.rmtree(staged, ignore_errors=True)
