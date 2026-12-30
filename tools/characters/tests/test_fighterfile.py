"""Unit tests of the file that takes fighters from one computer to another (ttt2char/fighterfile.py, import_character.py
--export and --import, launcher.py file): what goes in comes out, every file that is not whole or not safe is refused
before anything is written, where a fighter goes (its place, a newer one here, a version not known here), and a stop at
any moment or a full disk leaves no half pack and the packs that were there as they were. And what the launcher is told
of fighters whose game cannot be used on a computer ("reexport"). Made-up packs only; no game files needed.

    python3 -m unittest test_fighterfile        (in tools/characters/tests)
"""
import contextlib
import errno
import hashlib
import importlib.util
import io
import json
import os
import platform
import signal
import stat
import struct
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile
from unittest import mock

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sys.path.insert(0, HERE)

import launcher                                                             # noqa: E402
from ttt2char import InputError, fighterfile, pack, signals, source         # noqa: E402
from ttt2char.characters import definition                                  # noqa: E402
from ttt2char.tekken7 import autodump                                       # noqa: E402

spec = importlib.util.spec_from_file_location('import_character', os.path.join(HERE, 'import_character.py'))
import_character = importlib.util.module_from_spec(spec)
spec.loader.exec_module(import_character)


def made_pack(folder, name, place, fill=b'', revision=None, **more):
    """Fighter `name`'s pack in characters folder `folder` as an import writes it (its files' contents made up)."""
    d = definition(name)
    files = {end: (d.CODE + end).encode() + fill for end in pack.FILES}
    files.update({'art/portrait_l.nut': b'picture' + fill, 'alo/texture/flame.nut': bytes(range(256)) * 8,
                  'parts/model/hat.nud': b'', 'colours.json': b'{}'})
    files.update({pack.SOURCE + '/' + pack.source_name(p): b'png' + fill for p in pack.source_pictures(d)})
    path = pack.write(folder, d, files, place, subtitle_languages=source.SUBTITLE_LANGUAGES, **more)
    if revision is not None:
        ini = os.path.join(path, 'character.ini')
        with open(ini, encoding='utf-8') as f:
            text = f.read()
        with open(ini, 'w', encoding='utf-8') as f:
            f.write(text.replace('revision = %d\n' % pack.revision(d), 'revision = %d\n' % revision))
    return path


def contents(folder):
    """{file below `folder`: its bytes}."""
    out = {}
    for top, folders, names in os.walk(folder):
        for name in names + [f for f in folders if not os.listdir(os.path.join(top, f))]:
            path = os.path.join(top, name)
            rel = os.path.relpath(path, folder).replace(os.sep, '/')
            if os.path.isdir(path):
                out[rel + '/'] = None
                continue
            with open(path, 'rb') as f:
                out[rel] = f.read()
    return out


def run_main(args):
    """import_character.main(args) -> (exit code, its output's lines)."""
    out, code = io.StringIO(), 0
    with mock.patch.object(sys, 'argv', ['import_character.py'] + args), contextlib.redirect_stdout(out), \
            contextlib.redirect_stderr(io.StringIO()), mock.patch.object(signals, 'stop_on_signals'):
        try:
            import_character.main()
        except SystemExit as e:
            code = 1 if isinstance(e.code, str) else e.code or 0
    return code, out.getvalue().splitlines()


class Folders(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.home = folder.name
        self.a, self.b = os.path.join(self.home, 'a'), os.path.join(self.home, 'b')     # (two computers' packs)
        self.file = os.path.join(self.home, 'my.fighters')
        patch = mock.patch.object(pack, 'output_folder', side_effect=lambda out: os.path.abspath(out))
        patch.start()
        self.addCleanup(patch.stop)

    def export(self, *names, folder=None):
        fighterfile.export(folder or self.a, names, self.file, '1.2.3', log=lambda text: None)
        return self.file

    def put(self, names=None, folder=None, tick=lambda done, total: None):
        """The file's fighters put into folder b -> {code: why refused}."""
        folder = folder or self.b
        with fighterfile.open_file(self.file) as file:
            groups, refused = fighterfile.plan(file, folder, names)
            for group in groups:
                fighterfile.put(file, folder, group, tick)
        return {code: kind for code, (kind, _) in refused.items()}


class RoundTrip(Folders):
    def test_what_goes_in_comes_out(self):
        made_pack(self.a, 'kazumi', 0)
        made_pack(self.a, 'chloe', 5, b'2', outfits=('abc', 'abd'))
        made_pack(self.a, 'gon', 23, look='3ds')
        self.export('kazumi', 'chloe', 'gon')
        self.assertEqual(sorted(os.listdir(self.home)), ['a', 'my.fighters'])           # (no .part left)
        with fighterfile.open_file(self.file) as file:
            self.assertEqual(file.launcher, '1.2.3')
            self.assertEqual([(f['name'], f['code'], f['display'], f['place'], f['outfits'], f['look'])
                              for f in file.fighters],
                             [('kazumi', 'kzm', 'Kazumi Mishima', 0, 0, None),
                              ('chloe', 'dnc', 'Lucky Chloe', 5, 2, None), ('gon', 'gon', 'Gon', 23, 0, '3ds')])
        self.assertEqual(self.put(), {})
        self.assertEqual(contents(self.a), contents(self.b))
        self.assertEqual(pack.places_of(pack.installed(self.b)), {'kzm': 0, 'dnc': 5, 'gon': 23})
        self.assertEqual(self.put(), {})                                                # (again: the same)
        self.assertEqual(contents(self.a), contents(self.b))

    def test_improved_models_go_along(self):
        path = made_pack(self.a, 'kazumi', 0)
        self.export('kazumi')
        with zipfile.ZipFile(self.file) as z:
            self.assertEqual(json.loads(z.read('manifest.json'))['version'], 1)         # (an older launcher takes it)
        names = ('kzm.nud', 'kzm.nut', 'parts/model/900.nud', 'parts/texture/900.nut')
        for name in names:
            file = os.path.join(path, pack.IMPROVED, *name.split('/'))
            os.makedirs(os.path.dirname(file), exist_ok=True)
            with open(file, 'w') as f:
                f.write('sharper ' + name if name.endswith('.nut') else '')            # (empty: the plain one again)
        self.export('kazumi')
        with zipfile.ZipFile(self.file) as z:
            self.assertEqual(json.loads(z.read('manifest.json'))['version'], 2)         # (one told to update first)
        self.assertEqual(self.put(), {})
        self.assertEqual(contents(self.a), contents(self.b))
        self.assertEqual(contents(self.b)['kzm/improved/parts/texture/900.nut'], b'sharper parts/texture/900.nut')
        self.assertEqual(contents(self.b)['kzm/improved/parts/model/900.nud'], b'')
        self.assertTrue(pack.has_improved(os.path.join(self.b, 'kzm'), 'kzm'))

    def test_only_the_fighters_asked_for(self):
        made_pack(self.a, 'kazumi', 0)
        made_pack(self.a, 'chloe', 1)
        self.export('kazumi', 'chloe')
        self.put(['chloe'])
        self.assertEqual(os.listdir(self.b), ['dnc'])

    def test_an_earlier_pack_goes_whole(self):
        made_pack(self.b, 'kazumi', 3, b'old')
        with open(os.path.join(self.b, 'kzm', 'kzm.mop'), 'wb') as f:
            f.write(b'gone')
        made_pack(self.a, 'kazumi', 0)
        self.export('kazumi')
        self.put()
        self.assertEqual(contents(self.a), contents(self.b))

    def test_a_folder_gets_a_new_name_each_time(self):
        first = fighterfile.target_file(self.home)
        self.assertTrue(first.endswith('.fighters'))
        open(first, 'w').close()
        self.assertNotEqual(fighterfile.target_file(self.home), first)
        self.assertEqual(fighterfile.target_file(self.file), self.file)

    def test_what_is_no_pack_file_stays_out(self):
        path = made_pack(self.a, 'kazumi', 0)
        for name in ('.directory', 'a b.txt', 'keys/00000001.bin'):
            os.makedirs(os.path.dirname(os.path.join(path, name)), exist_ok=True)
            open(os.path.join(path, name), 'w').close()
        self.export('kazumi')
        with fighterfile.open_file(self.file) as file:
            self.assertFalse({'.directory', 'a b.txt', 'keys/00000001.bin'} & set(file.fighters[0]['files']))
            self.assertIn('kzm.nud', file.fighters[0]['files'])

    def test_never_over_another_file(self):
        made_pack(self.a, 'kazumi', 0)
        with open(self.file, 'w') as f:
            f.write('a letter')
        with self.assertRaisesRegex(InputError, 'there already'):
            self.export('kazumi')
        with open(self.file) as f:
            self.assertEqual(f.read(), 'a letter')
        os.remove(self.file)
        self.export('kazumi')
        self.export('kazumi')                                           # (an earlier export of ours is replaced)


class NotExported(Folders):
    def test_what_a_file_cannot_hold(self):
        made_pack(self.a, 'kazumi', 0)
        old = made_pack(self.a, 'chloe', 1)
        os.remove(os.path.join(old, pack.SOURCE, os.listdir(os.path.join(old, pack.SOURCE))[0]))     # (no copy)
        for code, line in (('elz', 'format = 0'), ('mut', 'format = %d' % (pack.PACK_FORMAT + 1))):
            os.makedirs(os.path.join(self.a, code))
            with open(os.path.join(self.a, code, 'character.ini'), 'w') as f:
                f.write('%s\ncode = %s\ndonor = jun\n' % (line, code))
        can, cannot = fighterfile.exportable(self.a)
        self.assertEqual(set(can), {'kazumi'})
        self.assertEqual({definition(name).CODE: 'older' if 'older' in why else 'newer' if 'newer' in why else why
                          for name, why in cannot.items()}, {'dnc': 'older', 'elz': 'older', 'mut': 'newer'})

    def test_says_what_to_update_first(self):
        made_pack(self.a, 'kazumi', 0, revision=1)
        made_pack(self.a, 'chloe', 1, without_subtitles=True)
        made_pack(self.a, 'claudio', 2)
        code, lines = run_main(['--export', self.file, '--all', '--out', self.a, '--progress'])
        self.assertEqual(code, 0, lines)
        warned = [line for line in lines if line.startswith('WARNING')]
        self.assertEqual(len(warned), 2)
        self.assertIn('Kazumi', warned[0])
        self.assertIn('older version', warned[0])
        self.assertIn('subtitles', warned[1])
        self.assertIn('@done', lines)


class Hostile(Folders):
    """Every file that is not what --export writes is refused, and nothing is written."""

    def setUp(self):
        super().setUp()
        made_pack(self.a, 'kazumi', 0)
        made_pack(self.a, 'chloe', 1)
        self.export('kazumi', 'chloe')
        with zipfile.ZipFile(self.file) as z:
            self.members = {n: z.read(n) for n in z.namelist()}
        self.manifest = json.loads(self.members.pop('manifest.json'))

    def rewrite(self, change=lambda manifest, members: None, infos=None, after=lambda z: None):
        """The file written anew with changes: change(manifest, members) edits them, infos {member: ZipInfo}."""
        manifest, members = json.loads(json.dumps(self.manifest)), dict(self.members)
        change(manifest, members)
        with zipfile.ZipFile(self.file, 'w', zipfile.ZIP_DEFLATED) as z:
            for name, data in members.items():
                z.writestr((infos or {}).get(name, name), data)
            after(z)
            z.writestr('manifest.json', json.dumps(manifest))

    def refused(self, kind='bad'):
        with self.assertRaises(fighterfile.Refused) as caught:
            with fighterfile.open_file(self.file):
                pass
        self.assertEqual(caught.exception.kind, kind, caught.exception)
        code, lines = run_main(['--import', self.file, '--all', '--game', self.home, '--out', self.b, '--progress',
                                '--no-shared'])
        self.assertEqual(code, 1)
        self.assertTrue(any(line.startswith('@error ') for line in lines), lines)
        self.assertFalse(os.path.exists(self.b), 'something was written')
        answer = fighterfile.describe(self.file, self.b)
        self.assertEqual(answer['kind'], kind)
        self.assertTrue(answer['error'])
        return str(caught.exception)

    def test_the_file_as_written_again_is_taken(self):
        self.rewrite()
        self.assertEqual(self.put(), {})

    def test_names_that_leave_the_pack(self):
        names = ('../x', '/etc/x', 'a/../../x', 'a\\b', '..', '.', 'a//b', 'a/', 'C:x', 'x\n', '.hidden', 'a/b/c/d', 'improved/a/b/c/d',
                 'con', 'nul.txt', 'art/COM1.nut', 'keys/00000001.bin', 'KEYS/1.bin', 'shared/x', 'x.', 'a b', 'x' * 130,
                 'é')
        for name in names:
            with self.subTest(name=name):
                def change(manifest, members, name=name):
                    manifest['fighters'][0]['files'][name] = [3, hashlib.sha256(b'xxx').hexdigest()]
                    members['packs/kzm/' + name] = b'xxx'
                self.rewrite(change)
                self.refused()

    def test_names_that_clash(self):
        def add(*names):
            def change(manifest, members):
                for name in names:
                    manifest['fighters'][0]['files'][name] = [3, hashlib.sha256(b'xxx').hexdigest()]
                    members['packs/kzm/' + name] = b'xxx'
            return change
        for names in (('ART/PORTRAIT_L.nut',), ('art',), ('Alo',)):
            with self.subTest(names=names):
                self.rewrite(add(*names))
                self.refused()

    def test_a_member_twice(self):
        with warnings.catch_warnings():
            warnings.simplefilter('ignore')                                 # (zipfile's: the same name again)
            self.rewrite(after=lambda z: z.writestr('packs/kzm/kzm.nud', b'other'))
        self.refused()

    def test_links_and_folders(self):
        link = zipfile.ZipInfo('packs/kzm/kzm.nud')
        link.external_attr = (stat.S_IFLNK | 0o777) << 16
        self.rewrite(infos={'packs/kzm/kzm.nud': link})
        self.refused()
        self.rewrite(after=lambda z: z.writestr('packs/', b''))
        self.refused()

    def test_files_the_list_does_not_name_or_does_not_have(self):
        self.rewrite(lambda manifest, members: members.update({'packs/kzm/more.nud': b'x'}))
        self.refused()
        self.rewrite(lambda manifest, members: members.update({'autorun.inf': b'x'}))
        self.refused()
        self.rewrite(lambda manifest, members: members.pop('packs/kzm/kzm.nud'))
        self.refused()

    def test_other_lengths_than_said(self):
        def change(manifest, members):
            members['packs/kzm/kzm.nud'] += b'!'
        self.rewrite(change)
        self.refused()

    def test_codes_places_and_versions(self):
        def of(key, value, index=0):
            return lambda manifest, members: manifest['fighters'][index].__setitem__(key, value)
        for change in (of('code', '../'), of('code', 'KZM'), of('code', 'con'), of('code', None), of('place', -1),
                       of('place', 128), of('place', True), of('place', '0'), of('place', 0, 1), of('code', 'kzm', 1),
                       of('revision', 'x'), of('format', 7), of('donor', ''), of('files', []), of('files', {}),
                       of('place', 3), of('revision', 1), of('donor', 'abc'),        # (not what character.ini says)
                       lambda m, _: m.update(fighters=[]), lambda m, _: m.update(fighters=None),
                       lambda m, _: m.update(version='1'), lambda m, _: m.update(version=0.5),
                       lambda m, _: m.pop('pack_format'), lambda m, _: m.update(fighters=[7])):
            self.rewrite(change)
            self.refused()

    def test_a_pack_without_what_the_game_needs(self):
        def change(manifest, members):
            manifest['fighters'][0]['files'].pop('kzm.moveset')
            members.pop('packs/kzm/kzm.moveset')
        self.rewrite(change)
        self.assertIn('kzm.moveset', self.refused())

    def test_too_much(self):
        def long(manifest, members):
            manifest['fighters'][0]['files']['kzm.nud'][0] = fighterfile.MAX_FILE + 1
        self.rewrite(long)
        self.refused()
        with mock.patch.object(fighterfile, 'MAX_PACK', 1000):
            self.rewrite()
            self.refused()
        with mock.patch.object(fighterfile, 'MAX_FILES', 5):
            self.refused()
        with mock.patch.object(fighterfile, 'MAX_MANIFEST', 100):
            self.refused()
        with mock.patch.object(fighterfile, 'MAX_DIRECTORY', 100):
            self.refused()

    def test_more_data_than_the_directory_says(self):
        """A member whose data is longer than both lists say: no more than that is read, and it is refused."""
        def change(manifest, members):
            members['packs/kzm/kzm.nud'] = b'0' * (4 << 20)
        self.rewrite(change)
        with open(self.file, 'rb') as f:
            data = bytearray(f.read())
        at = data.rfind(b'packs/kzm/kzm.nud') - 46                          # (its entry of the central directory)
        self.assertEqual(data[at:at + 4], b'PK\1\2')
        struct.pack_into('<L', data, at + 24, len(self.members['packs/kzm/kzm.nud']))
        with open(self.file, 'wb') as f:
            f.write(data)
        with self.assertRaises(fighterfile.Refused) as caught:
            self.put()
        self.assertEqual(caught.exception.kind, 'bad')
        self.assertEqual(os.listdir(self.b), [])

    def test_no_file_of_ours(self):
        for data in (b'', b'x' * 5000, b'Rar!\x1a\x07' + b'0' * 100):
            with open(self.file, 'wb') as f:
                f.write(data)
            self.refused('not_ours')
        with zipfile.ZipFile(self.file, 'w') as z:
            z.writestr('readme.txt', 'x')
        self.refused('not_ours')
        with zipfile.ZipFile(self.file, 'w') as z:
            z.writestr('manifest.json', '{"kind": "something else"}')
        self.refused('not_ours')
        for text in ('{', '[' * 100000, '\udcff'.encode('utf-8', 'surrogateescape')):
            with zipfile.ZipFile(self.file, 'w') as z:
                z.writestr('manifest.json', text)
            self.refused('bad')
        os.remove(self.file)
        self.refused('missing')

    def test_cut_off_anywhere(self):
        with open(self.file, 'rb') as f:
            whole = f.read()
        for size in (10, 500, len(whole) // 2, len(whole) - 3):
            with open(self.file, 'wb') as f:
                f.write(whole[:size])
            self.refused()

    def test_one_byte_changed_anywhere(self):
        """Nothing of a damaged file goes in: it is refused as it is opened, or no pack it damages is put in place."""
        with open(self.file, 'rb') as f:
            whole = f.read()
        for at in range(0, len(whole), max(1, len(whole) // 60)):
            data = bytearray(whole)
            data[at] ^= 0x55
            with open(self.file, 'wb') as f:
                f.write(data)
            with self.subTest(at=at), tempfile.TemporaryDirectory() as b:
                with contextlib.suppress(fighterfile.Refused):
                    self.put(folder=b)
                for code in os.listdir(b):
                    self.assertEqual(contents(os.path.join(b, code)), contents(os.path.join(self.a, code)))

    def test_its_end_record_changed(self):
        # The end record says where the list of files starts; changed, a
        # member's place can come out before the file's start (an OSError
        # from the seek, not a refusal) or past its end. Every byte of it,
        # on every system (the sampled test above hit it only on Windows).
        with open(self.file, 'rb') as f:
            whole = f.read()
        for at in range(len(whole) - 22, len(whole)):
            for change in (0x55, 0xFF, 0x80):
                data = bytearray(whole)
                data[at] ^= change
                with open(self.file, 'wb') as f:
                    f.write(data)
                with self.subTest(at=at, change=change), tempfile.TemporaryDirectory() as b:
                    with contextlib.suppress(fighterfile.Refused):
                        self.put(folder=b)
                    for code in os.listdir(b):
                        self.assertEqual(contents(os.path.join(b, code)), contents(os.path.join(self.a, code)))

    def test_a_newer_and_an_older_file(self):
        self.rewrite(lambda m, _: m.update(version=fighterfile.VERSION + 1))
        self.assertIn('update the launcher on this computer', self.refused('newer'))
        self.rewrite(lambda m, _: m.update(pack_format=pack.PACK_FORMAT + 1, fighters='something new'))
        self.refused('newer')
        self.rewrite(lambda m, _: m.update(pack_format=pack.PACK_FORMAT - 1))
        self.assertIn('export them again', self.refused('older').replace('\n', ' '))


class Where(Folders):
    def test_a_place_another_fighter_has(self):
        made_pack(self.a, 'kazumi', 0)
        made_pack(self.a, 'chloe', 1)
        made_pack(self.b, 'gon', 0)
        before = contents(os.path.join(self.b, 'gon'))
        self.export('kazumi', 'chloe')
        code, lines = run_main(['--import', self.file, '--all', '--game', self.home, '--out', self.b, '--progress',
                                '--no-shared'])
        self.assertEqual(code, 0, lines)
        [said] = [line for line in lines if line.startswith('@skipped ')]
        self.assertEqual(said, '@skipped kazumi Gon has the place that the files of Kazumi Mishima are made for. Remove '
                               'Gon, import Kazumi Mishima, then add Gon again.')
        self.assertIn('@added chloe', lines)
        self.assertEqual(sorted(os.listdir(self.b)), ['dnc', 'gon'])
        self.assertEqual(contents(os.path.join(self.b, 'gon')), before)
        code, lines = run_main(['--import', self.file, 'kazumi', '--game', self.home, '--out', self.b, '--progress',
                                '--no-shared'])
        self.assertEqual(code, 1)                                           # (none left to import)
        self.assertTrue([line for line in lines if line.startswith('@error Gon has the place')], lines)

    def test_fighters_that_change_places(self):
        """Both computers have all three in other places: they go in at once, none left without its place."""
        for folder, places in ((self.a, (0, 1, 2)), (self.b, (1, 2, 0))):
            for name, place in zip(('kazumi', 'chloe', 'gon'), places):
                made_pack(folder, name, place, folder[-1:].encode())
        self.export('kazumi', 'chloe', 'gon')
        with fighterfile.open_file(self.file) as file:
            groups, refused = fighterfile.plan(file, self.b)
            self.assertEqual([[f['code'] for f in g] for g in groups], [['kzm', 'dnc', 'gon']])
            self.assertEqual(refused, {})
            _, refused = fighterfile.plan(file, self.b, ['kazumi'])         # (alone: Gon keeps the place)
            self.assertEqual({code: kind for code, (kind, _) in refused.items()}, {'kzm': 'place'})
            _, refused = fighterfile.plan(file, self.b, ['kazumi', 'gon'])  # (Gon's is Chloe's: neither can go)
            self.assertEqual({code: kind for code, (kind, _) in refused.items()}, {'kzm': 'place', 'gon': 'place'})
        self.put()
        self.assertEqual(contents(self.a), contents(self.b))

    def test_a_swap_that_fails_puts_every_pack_back(self):
        for folder, places in ((self.a, (0, 1)), (self.b, (1, 0))):
            for name, place in zip(('kazumi', 'chloe'), places):
                made_pack(folder, name, place, folder[-1:].encode())
        self.export('kazumi', 'chloe')
        before, real, calls = contents(self.b), os.replace, []

        def replace(a, b):
            calls.append((a, b))
            if len(calls) == 4:                                             # (the second new pack)
                raise PermissionError(errno.EACCES, 'in use')
            real(a, b)
        with mock.patch.object(pack.os, 'replace', replace), self.assertRaises(PermissionError):
            self.put()
        self.assertEqual(contents(self.b), before)

    def test_a_newer_one_here_stays(self):
        made_pack(self.a, 'kazumi', 0, b'old', revision=3)
        made_pack(self.b, 'kazumi', 0, b'new')
        before = contents(self.b)
        self.export('kazumi')
        self.assertEqual(self.put(), {'kzm': 'newer_here'})
        with open(os.path.join(self.b, 'kzm', 'character.ini'), 'w') as f:  # (of a newer importer's format)
            f.write('format = %d\ncode = kzm\ndonor = jun\n' % (pack.PACK_FORMAT + 1))
        self.assertEqual(self.put(), {'kzm': 'newer_here'})
        self.assertNotEqual(before, {})

    def test_an_older_one_is_taken_and_said(self):
        made_pack(self.a, 'kazumi', 0, revision=3)
        self.export('kazumi')
        code, lines = run_main(['--import', self.file, '--all', '--game', self.home, '--out', self.b, '--progress',
                                '--no-shared'])
        self.assertEqual(code, 0, lines)
        [warning] = [line for line in lines if line.startswith('WARNING')]
        self.assertIn('export it again', warning)
        answer = fighterfile.describe(self.file, self.b)
        self.assertTrue(answer['fighters'][0]['older'])
        self.assertTrue(answer['fighters'][0]['same'])
        self.assertFalse(answer['fighters'][0]['better'])

    def test_a_version_or_a_fighter_not_known_here(self):
        made_pack(self.a, 'kazumi', 0)
        made_pack(self.a, 'chloe', 1)
        self.export('kazumi', 'chloe')
        with mock.patch.object(pack, 'REVISION', pack.REVISION - 1):
            self.assertEqual(self.put(), {'kzm': 'launcher_older', 'dnc': 'launcher_older'})
        with mock.patch.object(fighterfile, 'known', return_value={'dnc': 'chloe'}):
            answer = fighterfile.describe(self.file, self.b)
            self.assertEqual([(f['name'], f['display'], f['can']) for f in answer['fighters']],
                             [('kzm', 'Kazumi Mishima', False), ('chloe', 'Lucky Chloe', True)])
            self.assertIn('update Golden Fist Launcher', answer['fighters'][0]['why'])
            self.assertEqual(self.put(), {'kzm': 'launcher_older'})
        self.assertEqual(os.listdir(self.b), ['dnc'])

    def test_what_the_launcher_is_told(self):
        made_pack(self.a, 'kazumi', 0)
        made_pack(self.a, 'chloe', 1)
        made_pack(self.b, 'chloe', 1, b'other')
        self.export('kazumi', 'chloe')
        with mock.patch.dict(os.environ, HOME=self.home, TTT2_CHARACTERS=self.b):
            r = subprocess.run([sys.executable, os.path.join(HERE, 'launcher.py'), 'file', self.file],
                               capture_output=True, text=True, timeout=60)
        answer = json.loads(r.stdout)
        self.assertIsNone(answer['error'])
        self.assertEqual(answer['size'], os.path.getsize(self.file))
        self.assertEqual([(f['name'], f['can'], f['installed'], f['same'], f['older']) for f in answer['fighters']],
                         [('kazumi', True, False, False, False), ('chloe', True, True, False, False)])
        # (the pack here is as new as the file's: the launcher does not tick it by itself)
        self.assertEqual([f['better'] for f in answer['fighters']], [True, False])
        self.assertEqual(answer['fighters'][0]['size'], sum(len(v) for v in contents(
            os.path.join(self.a, 'kzm')).values()))


    def test_a_better_pack_than_the_one_here(self):
        made_pack(self.a, 'kazumi', 0)
        self.export('kazumi')
        for here, better in (({'revision': 3}, True), ({'without_subtitles': True}, True), ({}, False)):
            made_pack(self.b, 'kazumi', 0, b'other', **here)
            self.assertEqual([f['better'] for f in fighterfile.describe(self.file, self.b)['fighters']], [better], here)


class Stopped(Folders):
    """A stop (SystemExit, KeyboardInterrupt: ttt2char/signals.py) at each moment."""

    def test_an_export(self):
        made_pack(self.a, 'kazumi', 0)
        made_pack(self.a, 'chloe', 1)
        count = [0]

        def step(*words):
            count[0] += 1
        fighterfile.export(self.a, ['kazumi', 'chloe'], self.file, step=step)
        with open(self.file, 'rb') as f:
            before = f.read()
        self.assertGreater(count[0], 10)
        for error in (SystemExit, KeyboardInterrupt):
            for at in range(1, count[0] + 1):
                left = [at]

                def stop(*words):
                    left[0] -= 1
                    if not left[0]:
                        raise error
                with self.assertRaises(error):
                    fighterfile.export(self.a, ['kazumi', 'chloe'], self.file, step=stop, log=lambda text: None)
                self.assertEqual(sorted(os.listdir(self.home)), ['a', 'my.fighters'])
                with open(self.file, 'rb') as f:
                    self.assertEqual(f.read(), before)                      # (the earlier file as it was)

    def test_a_stop_while_a_packed_file_closes(self):
        # The stop lands in the zip's own code as a file in it closes (a
        # cancel at the end of a file): still a stop, never an error about
        # the archive left half written, and no part file left.
        made_pack(self.a, 'kazumi', 0)
        real, stops = zipfile._ZipWriteFile.close, [1]

        def close(member):
            if stops[0]:
                stops[0] -= 1
                signals._handler(signal.SIGTERM if hasattr(signal, 'SIGTERM') else signal.SIGINT, None)
            real(member)
        self.addCleanup(signals._state.update, dict(signals._state))
        with warnings.catch_warnings(), contextlib.redirect_stderr(io.StringIO()):
            warnings.simplefilter('ignore')
            with mock.patch.object(zipfile._ZipWriteFile, 'close', close), self.assertRaises(SystemExit):
                self.export('kazumi')
        self.assertEqual(sorted(os.listdir(self.home)), ['a'])

    def test_an_import(self):
        made_pack(self.a, 'kazumi', 0, b'new')
        made_pack(self.b, 'kazumi', 0, b'old')
        self.export('kazumi')
        before, count = contents(self.b), [0]

        def counted(done, total):
            count[0] += 1
        with tempfile.TemporaryDirectory() as c:
            self.put(folder=c, tick=counted)
        self.assertGreater(count[0], 5)
        for at in range(1, count[0] + 1):
            left = [at]

            def stop(done, total):
                left[0] -= 1
                if not left[0]:
                    raise KeyboardInterrupt
            with self.assertRaises(KeyboardInterrupt):
                self.put(tick=stop)
            self.assertEqual(contents(self.b), before)
            self.assertEqual(os.listdir(self.b), ['kzm'])

    def test_fighters_already_in_place_stay(self):
        made_pack(self.a, 'kazumi', 0)
        made_pack(self.a, 'chloe', 1)
        self.export('kazumi', 'chloe')
        real, calls = fighterfile.put, []

        def put(*args):
            calls.append(args)
            if len(calls) == 2:
                raise SystemExit(143)
            real(*args)
        with mock.patch.object(fighterfile, 'put', put):
            code, lines = run_main(['--import', self.file, '--all', '--game', self.home, '--out', self.b, '--progress',
                                    '--no-shared'])
        self.assertEqual(code, 143)
        self.assertEqual(os.listdir(self.b), ['kzm'])
        self.assertNotIn('@done', lines)
        self.assertEqual(pack.unshared(self.b), {'kzm'})                    # (the launcher's Finish makes shared/)

    def test_a_signal_waits_for_the_swap(self):
        made_pack(self.a, 'kazumi', 0, b'new')
        made_pack(self.b, 'kazumi', 0, b'old')
        self.export('kazumi')
        self.addCleanup(signals._state.update, dict(signals._state))
        real = os.replace

        def replace(a, b):
            if '.old' in b or '.part' in a:
                signals._handler(signal.SIGTERM if hasattr(signal, 'SIGTERM') else signal.SIGINT, None)
            real(a, b)
        with mock.patch.object(pack.os, 'replace', replace), self.assertRaises(SystemExit):
            self.put()
        self.assertEqual(contents(self.b), contents(self.a))                # (swapped whole, then stopped)

    @unittest.skipIf(os.name == 'nt', 'no SIGTERM to a program')
    def test_the_launchers_cancel(self):
        path = made_pack(self.a, 'kazumi', 0)
        for n in range(40):
            with open(os.path.join(path, 'parts', 'model', 'big%d.nud' % n), 'wb') as f:
                f.write(os.urandom(1 << 20))
        env = dict(os.environ, HOME=self.home)
        script = [sys.executable, os.path.join(HERE, 'import_character.py')]
        for args, left in ((['--export', self.file, '--all', '--out', self.a], ['a']),
                           (['--import', self.file, '--all', '--out', self.b, '--game', self.home, '--no-shared'],
                            ['a', 'b', 'my.fighters'])):
            if args[0] == '--import':
                fighterfile.export(self.a, ['kazumi'], self.file)
            with subprocess.Popen(script + args + ['--progress'], env=env, stdout=subprocess.PIPE, text=True) as p:
                for line in p.stdout:
                    if line.startswith('@progress'):
                        p.send_signal(signal.SIGTERM)
                        break
                p.stdout.read()
                self.assertEqual(p.wait(timeout=60), 128 + signal.SIGTERM)
            self.assertEqual(sorted(os.listdir(self.home)), left)
        self.assertEqual(os.listdir(self.b), [])


class NoRoom(Folders):
    def test_said_before_anything_is_written(self):
        made_pack(self.a, 'kazumi', 0)
        self.export('kazumi')
        with mock.patch.object(fighterfile, 'free_space', return_value=1000):
            code, lines = run_main(['--import', self.file, '--all', '--game', self.home, '--out', self.b, '--progress',
                                    '--no-shared'])
            self.assertEqual(code, 1)
            self.assertTrue([line for line in lines if line.startswith('@error ') and 'free space' in line], lines)
            self.assertFalse(os.path.exists(self.b))
            made_pack(self.a, 'chloe', 1)
            with open(os.path.join(self.a, 'dnc', 'parts', 'model', 'big.nud'), 'wb') as f:
                f.write(os.urandom(1 << 20))
            with self.assertRaisesRegex(InputError, 'free space'):
                fighterfile.export(self.a, ['chloe'], os.path.join(self.home, 'other.fighters'))
        self.assertEqual(sorted(os.listdir(self.home)), ['a', 'my.fighters'])

    def full_after(self, writes):
        """open() whose files are full after so many writes."""
        real, left = open, [writes]

        def opened(path, mode='r', *args, **kwargs):
            f = real(path, mode, *args, **kwargs)
            if 'r' in mode:
                return f
            write = f.write

            class Full:
                def __getattr__(self, name):
                    return getattr(f, name)

                def __enter__(self):
                    return self

                def __exit__(self, *error):
                    f.close()

                def write(self, data):
                    left[0] -= 1
                    if left[0] < 0:
                        raise OSError(errno.ENOSPC, 'No space left on device')
                    return write(data)
            return Full()
        return mock.patch.object(fighterfile, 'open', opened, create=True)

    def test_a_disk_that_fills_up(self):
        made_pack(self.a, 'kazumi', 0, b'new')
        made_pack(self.b, 'kazumi', 0, b'old')
        before = contents(self.b)
        for writes in (0, 1, 10, 25):
            with self.full_after(writes), self.assertRaisesRegex(InputError, 'no room left'):
                self.export('kazumi')
            self.assertEqual(sorted(os.listdir(self.home)), ['a', 'b'])
        self.export('kazumi')
        for writes in (0, 1, 5):
            with self.full_after(writes), self.assertRaisesRegex(InputError, 'no room left'):
                self.put()
            self.assertEqual(contents(self.b), before)
            self.assertEqual(os.listdir(self.b), ['kzm'])


class Commands(Folders):
    def test_one_at_a_time_and_what_each_needs(self):
        for args in (['--export', self.file], ['--import', self.file, '--all'], ['kazumi'],
                     ['--export', self.file, '--import', self.file, '--all', '--game', 'x'],
                     ['--export', self.file, '--remove', '--all', '--game', 'x']):
            code, _ = run_main(args)
            self.assertEqual(code, 2, args)

    def test_neither_needs_numpy_and_an_export_no_game(self):
        """Export, and a file's check: standard library only. (An import asks for numpy and Pillow before it writes
        anything, when it makes what the packs share.)"""
        made_pack(self.a, 'kazumi', 0)
        for module in ('numpy', 'PIL'):
            os.makedirs(os.path.join(self.home, 'fake'), exist_ok=True)
            with open(os.path.join(self.home, 'fake', module + '.py'), 'w') as f:
                f.write('raise ImportError("none here")\n')
        env = dict({k: v for k, v in os.environ.items() if not k.startswith(('TTT2_', 'XDG_'))}, HOME=self.home,
                   PYTHONPATH=os.path.join(self.home, 'fake'), TTT2_CHARACTERS=self.a)

        def run(script, *args):
            return subprocess.run([sys.executable, os.path.join(HERE, script), *args], env=env, capture_output=True,
                                  text=True, timeout=60)
        r = run('import_character.py', '--export', self.file, '--all', '--progress')
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual([line.split()[0] for line in r.stdout.splitlines() if line.startswith('@')
                          and not line.startswith('@progress')], ['@step', '@added', '@step', '@folder', '@done'])
        self.assertIn('@folder %s' % self.file, r.stdout.splitlines())
        self.assertIn('@progress', r.stdout)
        self.assertIsNone(json.loads(run('launcher.py', 'file', self.file).stdout)['error'])
        env['TTT2_CHARACTERS'] = self.b
        r = run('import_character.py', '--import', self.file, '--all', '--progress', '--game', self.home)
        self.assertEqual(r.returncode, 1)
        self.assertIn('@error needs the Python packages numpy, Pillow', r.stdout)
        self.assertFalse(os.path.exists(self.b))

    def test_the_parts_the_launcher_has_words_for(self):
        """Each fighter's @progress names its part as launcher/core/protocol.cpp knows it (test_fighter_phases.py)."""
        made_pack(self.a, 'kazumi', 0)
        for part, command in (('packing', ['--export', self.file, '--all', '--out', self.a]),
                              ('unpacking', ['--import', self.file, '--all', '--game', self.home, '--out', self.b,
                                             '--no-shared'])):
            code, lines = run_main(command + ['--progress'])
            self.assertEqual(code, 0, lines)
            progress = [line.split() for line in lines if line.startswith('@progress')]
            self.assertTrue(progress)
            self.assertEqual({tuple(words[3:]) for words in progress}, {(part,)})

    def test_shared_is_made_once_at_the_end(self):
        """What the packs share, made as an add makes it, after every fighter; a game folder that is none is said
        before anything is written."""
        from ttt2char import importer
        made_pack(self.a, 'kazumi', 0)
        made_pack(self.a, 'chloe', 1)
        self.export('kazumi', 'chloe')
        args = ['--import', self.file, '--all', '--game', os.path.join(self.home, 'tag2'), '--out', self.b, '--progress']
        with mock.patch.object(import_character, 'needs_packages'):
            code, lines = run_main(args)
            self.assertEqual(code, 1)
            self.assertTrue([line for line in lines if line.startswith('@error') and 'no installed' in line], lines)
            self.assertFalse(os.path.exists(self.b))
            with mock.patch.object(importer, 'ttt2_folder'), mock.patch.object(importer, 'make_shared') as make:
                code, lines = run_main(args)
        self.assertEqual(code, 0, lines)
        self.assertEqual(make.call_count, 1)
        self.assertEqual([line for line in lines if line.startswith('@') and not line.startswith('@progress')],
                         ['@step fighter kazumi 1 2', '@added kazumi', '@step fighter chloe 2 2', '@added chloe',
                          '@step shared', '@done'])

    def test_a_fighter_not_in_the_file(self):
        made_pack(self.a, 'kazumi', 0)
        self.export('kazumi')
        code, lines = run_main(['--import', self.file, 'gon', 'kazumi', '--game', self.home, '--out', self.b,
                                '--progress', '--no-shared'])
        self.assertEqual(code, 0)
        self.assertIn('@skipped gon it is not in the file', lines)


ALL = {'found': True, 'path': '/games/TEKKEN', 'error': None, 'readable': True, 'run_error': None, 'unpack_error': None}
NONE = dict(ALL, found=False, path=None, error='not installed', readable=False)


class ReExport(unittest.TestCase):
    """launcher.py status: an update whose game cannot be used here is "reexport", never an update to offer."""

    def status(self, tekken7, tekken8, packs, **more):
        with mock.patch.dict(os.environ, HOME=packs, TTT2_CHARACTERS=packs), \
                mock.patch.object(launcher, 'tekken7', side_effect=lambda: dict(tekken7)), \
                mock.patch.object(launcher, 'tekken8', side_effect=lambda: dict(tekken8)), \
                mock.patch.object(autodump, 'FILES', os.path.join(packs, 'none')):
            fighters = launcher.status(None, os.path.join(packs, 'none'), os.path.join(packs, 'none'), **more)['fighters']
        return {f['name']: f for f in fighters if f['installed']}

    def made(self, d):
        for k, name in enumerate(('kazumi', 'reina', 'gon', 'claudio')):
            made_pack(d, name, k, revision=1 if name != 'claudio' else None, **({'look': '3ds'} if name == 'gon' else {}))
        os.makedirs(os.path.join(d, 'elz'))
        with open(os.path.join(d, 'elz', 'character.ini'), 'w') as f:       # (an older format: not loaded)
            f.write('format = 0\ncode = elz\ndonor = jun\nslot = 9\n')
        os.makedirs(os.path.join(d, pack.SHARED))
        with open(os.path.join(d, pack.SHARED, pack.MADE_FOR), 'wb') as f:
            f.write(pack.made_for([(k, p['code'], p['path']) for k, p in pack.loaded(pack.installed(d))]))

    def test_no_game_here(self):
        with tempfile.TemporaryDirectory() as d:
            self.made(d)
            told = self.status(NONE, NONE, d)
            self.assertEqual({n: (f['reexport'], f['update'], f['update_pack'], f['export']) for n, f in told.items()},
                             {'kazumi': (True, False, False, True), 'reina': (True, False, False, True),
                              'gon': (True, False, False, True), 'claudio': (False, False, False, True),
                              'eliza': (True, False, False, False)})
            self.assertFalse(told['gon']['look_update'])                    # (no Tekken 3 copy: no other look)
            self.assertIn('older', told['eliza']['export_error'])

    def test_the_games_here(self):
        with tempfile.TemporaryDirectory() as d:
            self.made(d)
            told = self.status(ALL, ALL, d)
            self.assertEqual({n: (f['reexport'], f['update']) for n, f in told.items()},
                             {'kazumi': (False, True), 'reina': (False, True), 'gon': (True, False),
                              'claudio': (False, False), 'eliza': (False, False)})
            # (a Tekken 3 copy chosen here that has moved: asked for again, as ever)
            told = self.status(ALL, ALL, d, tekken3_path=os.path.join(d, 'moved.cue'))
            self.assertEqual((told['gon']['reexport'], told['gon']['update']), (False, True))

    def test_tekken8_that_this_processor_cannot_unpack(self):
        with tempfile.TemporaryDirectory() as d:
            self.made(d)
            told = self.status(ALL, dict(ALL, unpack_error='no'), d)
            self.assertEqual({n for n, f in told.items() if f['reexport']}, {'reina', 'gon'})
            self.assertTrue(told['kazumi']['update'])
            self.assertEqual({n: f['game_here'] for n, f in told.items()},
                             {'kazumi': True, 'reina': False, 'gon': False, 'claudio': True, 'eliza': True})


@unittest.skipIf(os.name == 'nt', 'what Windows\' Python runs as counts there')
class Processor(unittest.TestCase):
    def test_tekken8_says_it_in_plain_words(self):
        from ttt2char.tekken8 import translated
        for machine, word in (('aarch64', 'ARM64'), ('riscv64', 'riscv64')):
            with mock.patch.object(platform, 'machine', return_value=machine), \
                    mock.patch.object(translated, 'available', return_value=False) as available:
                self.assertIn('x86-64 code, and this %s computer has no translator' % word, source.tekken8_unpack_error())
                available.return_value = True
                self.assertIsNone(source.tekken8_unpack_error())
        with mock.patch.object(platform, 'machine', return_value='x86_64'):
            self.assertIsNone(source.tekken8_unpack_error())

    def test_no_compiler_is_asked(self):
        from ttt2char import native
        from ttt2char.tekken8 import store, translated
        with tempfile.TemporaryDirectory() as d, mock.patch.object(platform, 'machine', return_value='aarch64'), \
                mock.patch.object(translated, 'available', return_value=False), \
                mock.patch.object(store.Oodle, '_instance', None), mock.patch.object(native, 'build') as build:
            exe = os.path.join(d, 'game.exe')
            open(exe, 'w').close()
            with self.assertRaisesRegex(InputError, 'import the file here'):
                store.Oodle.get(exe)
            build.assert_not_called()


class OneOfSeveral(unittest.TestCase):
    """One fighter that cannot be had does not stop the others of a run."""

    def add(self, names, **more):
        from ttt2char import importer
        args = mock.Mock(all=False, tekken7='/games/TEKKEN 7', tekken8='/games/TEKKEN 8', tekken3=None, look3ds=None,
                         look=None, movesets='/none', tekken8_movesets=None, files='/none', game='/game', out=None,
                         no_shared=False, outfits=set())
        out = io.StringIO()
        added = []

        def run(name, *a, **k):
            added.append(name)
            return '/packs/' + name
        with contextlib.redirect_stdout(out), mock.patch.object(importer, 'run', run), \
                mock.patch.object(importer, 'make_shared'), mock.patch.object(importer, 'tekken8_folder', lambda p: p), \
                mock.patch.object(importer, 'tekken7_paks', return_value='/paks'), \
                mock.patch('ttt2char.tekken7.pak.Paks'), \
                mock.patch.object(importer, 'saved_movesets', return_value=set(range(100))), \
                mock.patch.object(autodump, 'unsaved_files', return_value=[]), \
                mock.patch('ttt2char.tekken7.subtitles.all_saved', return_value=True), \
                mock.patch.object(import_character, 'tekken8_ready', return_value={}), \
                mock.patch.object(import_character, 'shared_games', side_effect=lambda f, a, b, p, **k: (a, b)), \
                mock.patch.object(pack, 'output_folder', return_value='/packs'), \
                mock.patch.object(pack, 'recover'), mock.patch.object(pack, 'read_ini', return_value={}), \
                mock.patch.object(pack, 'installed', return_value=[]), contextlib.ExitStack() as stack:
            for patch in more.get('patches', ()):
                stack.enter_context(patch)
            import_character.add(args, list(names), import_character.Progress(True))
        return added, [line for line in out.getvalue().splitlines() if line.startswith('@skipped')]

    def test_steam_cannot_be_asked(self):
        why = autodump.DumpError('Steam is not running')
        asked = mock.patch.object(autodump, 'unowned', side_effect=why)
        added, skipped = self.add(['kazumi', 'eliza'], patches=[asked])             # (Eliza is a DLC)
        self.assertEqual((added, skipped), (['kazumi'], ['@skipped eliza Steam is not running']))
        with self.assertRaises(SystemExit) as caught:                               # (alone: why)
            self.add(['eliza'], patches=[mock.patch.object(autodump, 'unowned', side_effect=why)])
        self.assertIn('Steam is not running', str(caught.exception.code))

    @unittest.skipIf(os.name == 'nt', 'what Windows\' Python runs as counts there')
    def test_tekken8_on_another_processor(self):
        def arm(translator):                # (whether this computer has one is not what is tested)
            return [mock.patch.object(platform, 'machine', return_value='aarch64'),
                    mock.patch('ttt2char.tekken8.translated.available', return_value=translator)]
        added, skipped = self.add(['kazumi', 'reina'], patches=arm(False))
        self.assertEqual(added, ['kazumi'])
        self.assertEqual(len(skipped), 1)
        self.assertIn('@skipped reina Tekken 8\'s files are unpacked by its own x86-64 code', skipped[0])
        with self.assertRaises(SystemExit):
            self.add(['reina'], patches=arm(False))
        added, skipped = self.add(['kazumi', 'reina'], patches=arm(True))           # (it runs the code there)
        self.assertEqual((added, skipped), (['kazumi', 'reina'], []))


if __name__ == '__main__':
    unittest.main()
