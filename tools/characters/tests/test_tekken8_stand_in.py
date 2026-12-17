"""A Tekken 8 fighter imported without its own saved moveset (none saved, and Tekken 8 cannot run to save it: after
each Tekken 8 update, until the helper knows the new build) fights with its stand-in's moves (importer.with_stand_in),
and its import needs nothing of the saves. Clive's and Angel Jin's wings (convert/prefabs8.py A WING) are moved by clips
of the fighter's own saved animation bank: imported on the stand-in, the model step asked for that bank and the import
died (a KeyError); now a stand-in makes no summoned model at all (its donor's moves summon none: prefabs8.made), and a
model on the body's rig without its bank is refused with a message. Its definition's PREFABS stay whole: they bake its
weapons' materials too (emptied, Clive's Phoenix blades lost their bake and the import died again), and they say which
of the costume's meshes are a prefab's (Angel Jin's wings are his costume's ex0: emptied, they came back on his body,
spread 3 m wide). Every Tekken 8 definition is checked, so a new one with such models is too. No game files needed; with TTT2_TEST_GAME (an installed Tekken Tag
Tournament 2) and TTT2_TEST_TEKKEN8 (Tekken 8's folder), every Tekken 8 fighter is also imported whole on its stand-in
from them (StandInImports: minutes each; TTT2_TEST_STAND_INS names a few).

    python3 tools/characters/tests/test_tekken8_stand_in.py
"""
import contextlib
import os
import sys
import tempfile
import unittest
from unittest import mock

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..')
sys.path.insert(0, HERE)

from ttt2char import InputError, importer   # noqa: E402
from ttt2char.characters import CHARACTERS, definition   # noqa: E402
from ttt2char.convert import prefabs8   # noqa: E402


def tekken8_fighters():
    """The fighters whose own Tekken 8 moveset is converted (the ones a missing save puts on their stand-in)."""
    return [name for name in CHARACTERS if importer.converts_tekken8(definition(name))]


def unreadable():
    """A Tekken 8 store that fails as soon as anything is read from it."""
    return mock.NonCallableMock(spec=[])


class Stop(Exception):
    """Raised by the model step stand-in below: the import goes no further than the model."""


class StandInNeedsNoSaves(unittest.TestCase):
    def test_the_fighters_with_models_on_the_body_s_rig_are_among_them(self):
        names = tekken8_fighters()
        self.assertIn('clive', names)
        self.assertTrue([m for m in prefabs8.models(definition('clive')) if m.get('body_clips')])

    def test_a_stand_in_has_no_summoned_models_and_none_of_their_weapons(self):
        for name in tekken8_fighters():
            d = definition(name)
            s = importer.with_stand_in(d)
            with self.subTest(name):
                self.assertTrue(importer.stand_in(s) and s.WITHOUT_OWN_MOVESET)
                self.assertEqual((prefabs8.made(s), prefabs8.vertices(s), prefabs8.bone_count(s)), ([], 0, 0))
                self.assertEqual(prefabs8.made(d), prefabs8.models(d))
                # (PREFABS as they are: its summons' materials, and which meshes are a prefab's)
                self.assertEqual((prefabs8.spec(s), prefabs8.models(s)), (prefabs8.spec(d), prefabs8.models(d)))
                self.assertEqual(list(getattr(s, 'WEAPONS', [])),
                                 [w for w in getattr(d, 'WEAPONS', []) if not w.get('prefab')])
                self.assertEqual(prefabs8.spring_numbers(s, {'opt': list(range(500, 1000))}), [])

    def test_a_stand_in_s_weapons_are_baked_as_the_fighter_s(self):
        d = definition('clive')                 # (his Phoenix blades: a weapon on a summons' base material)
        s = importer.with_stand_in(d)
        for base in prefabs8.spec(d)['bases']:
            with self.subTest(base):
                self.assertTrue(prefabs8.bakes(s, {'base': base + '_any'}))
        self.assertTrue(any('pya' in w.get('mesh', '') for w in s.WEAPONS))

    def test_a_stand_in_s_costume_leaves_a_prefab_s_mesh_out_as_the_fighter_s_does(self):
        from ttt2char.convert import model
        if not hasattr(model, 'drawn_elsewhere'):
            self.skipTest('no costume part is a prefab\'s mesh in this version (model.drawn_elsewhere)')
        for name in tekken8_fighters():
            d = definition(name)
            parts = [('ex%d' % n, m['mesh']) for n, m in enumerate(prefabs8.models(d))] + [('bdf', '/a/body')]
            with self.subTest(name):
                self.assertEqual(model.drawn_elsewhere(importer.with_stand_in(d), parts, []),
                                 model.drawn_elsewhere(d, parts, []))
                self.assertEqual(model.drawn_elsewhere(d, parts, []), {tag for tag, _ in parts[:-1]})

    def test_the_definition_itself_keeps_them(self):
        d = definition('clive')
        before = (prefabs8.models(d), list(d.WEAPONS))
        importer.with_stand_in(d)
        self.assertEqual((prefabs8.models(d), list(d.WEAPONS)), before)
        self.assertTrue(any(w.get('prefab') for w in d.WEAPONS))

    def test_the_model_step_s_prefab_calls_read_nothing_for_a_stand_in(self):
        for name in tekken8_fighters():
            s = importer.with_stand_in(definition(name))
            weapons = list(getattr(s, 'WEAPONS', []))
            with self.subTest(name):
                self.assertEqual(prefabs8.rigs(unreadable(), s), [])
                self.assertEqual(prefabs8.placed(unreadable(), s, weapons), weapons)
                with mock.patch.object(prefabs8.bone, 'world_matrices', return_value=[]):
                    self.assertEqual(prefabs8.model(mock.Mock(store=unreadable()), s, 'skeleton'), ('skeleton', [], []))

    def test_a_model_on_the_body_s_rig_without_its_bank_is_refused_before_any_model_is_made(self):
        for name in tekken8_fighters():
            d = definition(name)
            if not any(m.get('body_clips') for m in prefabs8.models(d)):
                continue
            with self.subTest(name), \
                    mock.patch.object(prefabs8, 'Rig', side_effect=AssertionError('a model was made')), \
                    mock.patch.object(prefabs8, 'HandRig', side_effect=AssertionError('a model was made')), \
                    mock.patch.object(prefabs8, 'BodyRig', side_effect=AssertionError('a model was made')):
                with self.assertRaises(InputError) as caught:
                    prefabs8.rigs(unreadable(), d)
                self.assertIn(d.NAME, str(caught.exception))
                self.assertIn('saved', str(caught.exception))


class RunWithoutSaves(unittest.TestCase):
    """importer.run for every Tekken 8 fighter whose moveset is not saved, up to its model step: it warns, and the model
    step gets the stand-in, with no summoned model."""

    @contextlib.contextmanager
    def until_the_model(self, name):
        """importer.run(name) with no saved moveset, stopped at its model step -> (the definition the model step got,
        the log's lines)."""
        archives = mock.Mock()
        archives.has.return_value = True
        src = mock.Mock(game='tekken8', NAME='Tekken 8', store=unreadable())
        got = []

        def convert(source, archives_, d, *rest, **options):
            got.append(d)
            raise Stop
        with tempfile.TemporaryDirectory() as out, \
                mock.patch.object(importer, 'tekken8_folder', return_value='/games/TEKKEN 8'), \
                mock.patch.object(importer, 'ttt2_folder', return_value='/games/ttt2'), \
                mock.patch.object(importer, '_archives', return_value=archives), \
                mock.patch.object(importer, '_rpx', return_value='rpx'), \
                mock.patch.object(importer, 'find_movesets', side_effect=AssertionError('no Tekken 7 movesets')), \
                mock.patch.object(importer, 'tekken8_moveset', return_value=(None, 'not saved')), \
                mock.patch.object(importer.sources, 'open_tekken8', return_value=src), \
                mock.patch.object(importer.prefabs8, 'use_bank', side_effect=AssertionError('no bank to use')), \
                mock.patch.object(importer.model, 'convert', side_effect=convert):
            lines = []
            with self.assertRaises(Stop):
                importer.run(name, None, '/no/saves', 'g', out, log=lines.append, make_shared=False, tekken8='t8',
                             outfits=False)
            yield got[0], lines

    def test_every_fighter_reaches_its_model_step_on_its_stand_in(self):
        for name in tekken8_fighters():
            with self.subTest(name), self.until_the_model(name) as (d, lines):
                self.assertTrue(d.WITHOUT_OWN_MOVESET)
                self.assertEqual((d.DONOR, d.DONOR_ROW), definition(name).STAND_IN)
                self.assertEqual((prefabs8.made(d), prefabs8.models(d)), ([], prefabs8.models(definition(name))))
                self.assertFalse([w for w in getattr(d, 'WEAPONS', []) if w.get('prefab')])
                self.assertTrue(any(line.startswith('WARNING: %s\'s own moveset cannot be had: not saved'
                                                    % definition(name).NAME) for line in lines))


@unittest.skipUnless(os.environ.get('TTT2_TEST_GAME') and os.environ.get('TTT2_TEST_TEKKEN8'),
                     'set TTT2_TEST_GAME and TTT2_TEST_TEKKEN8 to import the Tekken 8 fighters on their stand-ins')
class StandInImports(unittest.TestCase):
    """Every Tekken 8 fighter (or TTT2_TEST_STAND_INS's, space-separated) imported from the player's own games with no
    moveset saved (an empty folder): a pack on its stand-in, no traceback. Nothing is saved: importer.run never starts
    Tekken 8 (import_character.py does that, before it)."""

    def test_every_fighter_is_made_on_its_stand_in(self):
        from ttt2char import pack
        names = os.environ.get('TTT2_TEST_STAND_INS', '').split() or tekken8_fighters()
        for name in names:
            with self.subTest(name), tempfile.TemporaryDirectory() as saves, tempfile.TemporaryDirectory() as out:
                lines = []
                target = importer.run(name, None, saves, os.environ['TTT2_TEST_GAME'], out, log=lines.append,
                                      make_shared=False, tekken8=os.environ['TTT2_TEST_TEKKEN8'], outfits=False)
                ini = pack.read_ini(os.path.join(target, 'character.ini'))
                self.assertEqual((ini['code'], ini['stand_in']), (definition(name).CODE, definition(name).STAND_IN[0]))
                self.assertTrue(any('own moveset cannot be had' in line for line in lines))


if __name__ == '__main__':
    unittest.main()
