"""Tekken 8's Wwise banks and media (tekken8/wwise.py) and a fighter's voice clips (tekken8/voice.py), on made-up
banks and media in a made-up installation's pak file (no game files needed).

    python3 -m unittest discover tools/characters/tests
"""
import os
import shutil
import struct
import sys
import tempfile
import types
import unittest
from unittest import mock

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))

import test_tekken8_synth as synth                    # noqa: E402
from test_tekken8_convert import Source8              # noqa: E402
from test_tekken8_import_moveset import nus3          # noqa: E402
from ttt2char import InputError                       # noqa: E402
from ttt2char.convert import idmaps as M, namecall, voice as convert_voice     # noqa: E402
from ttt2char.tekken8 import cityhash, store, voice, wwise, zen     # noqa: E402
from ttt2char.ttt2 import dsp, nus3bank               # noqa: E402

NULL = synth.NULL
ACTOR_MIXER = 0x090251B4                    # a parent outside the bank (its id appears in the sounds' bodies)
BUS = 0x5C49D3C5


# ---------------------------------------------------------------------------------------------------- builders
def wem(samples, rate=48000, tag=0xFFFE):
    """A WEM: int16 [channels, n] as 16-bit PCM in Wwise's RIFF layout (fmt with its extension, hash, junk, data)."""
    a = np.asarray(samples, np.int16)
    channels = a.shape[0]
    fmt = struct.pack('<HHIIHH', tag, channels, rate, rate * 2 * channels, 2 * channels, 16)
    fmt += struct.pack('<HHI', 6, 16, 0x4101 if channels == 1 else 0x3)
    data = a.T.astype('<i2').tobytes()
    body = b'WAVE'
    for tag_, chunk in ((b'fmt ', fmt), (b'hash', bytes(16)), (b'junk', bytes(3)), (b'data', data)):
        body += tag_ + struct.pack('<I', len(chunk)) + chunk + bytes(len(chunk) & 1)
    return b'RIFF' + struct.pack('<I', len(body)) + body


def sound(media, size=0):
    """A sound object's body: PCM codec, stream type 0, media id and size, then node parameters naming a bus and
    the actor-mixer parent (ids of objects not in the bank)."""
    return (struct.pack('<IBIIB', wwise.PCM_PLUGIN, 0, media, size, 0) + bytes(5) + struct.pack('<II', BUS, ACTOR_MIXER)
            + b'\x00\x01\x00' + struct.pack('<f', -1.5) + bytes(8))


def layer(children):
    return bytes(9) + struct.pack('<f', 6.0) + bytes(6) + struct.pack('<I', len(children)) + \
        b''.join(struct.pack('<I', c) for c in children) + bytes(4)


def action(target, kind=0x0403):
    return struct.pack('<HI', kind, target) + b'\x00' + struct.pack('<II', 4, 0x1234)


def event(actions, u8=True):
    head = struct.pack('<B', len(actions)) if u8 else struct.pack('<I', len(actions))
    return head + b''.join(struct.pack('<I', a) for a in actions)


def bank(name, objects, version=145):
    """A one-event bank: BKHD (version, the event's id) and HIRC [(type, id, body)]."""
    bkhd = struct.pack('<II', version, wwise.fnv(name)) + bytes(16)
    hirc = struct.pack('<I', len(objects)) + b''.join(struct.pack('<BII', kind, len(body) + 4, oid) + body
                                                      for kind, oid, body in objects)
    return b'BKHD' + struct.pack('<I', len(bkhd)) + bkhd + b'HIRC' + struct.pack('<I', len(hirc)) + hirc


def simple_bank(name, media):
    """An event playing one sound of each medium in `media` (one Play action per sound)."""
    objects, actions = [], []
    for k, m in enumerate(media):
        sid, aid = 0x100 + k, 0x200 + k
        objects += [(2, sid, sound(m)), (3, aid, action(sid))]
        actions.append(aid)
    return bank(name, objects + [(4, wwise.fnv(name), event(actions))])


def layered_bank(name, media):
    """An event playing a layer container of the media's sounds (an intro or win line with its foley)."""
    sids = [0x300 + k for k in range(len(media))]
    objects = [(2, s, sound(m)) for s, m in zip(sids, media)]
    objects += [(7, ACTOR_MIXER, struct.pack('<I', 0x500)), (9, 0x400, layer(sids)), (3, 0x401, action(0x400)),
                (4, wwise.fnv(name), event([0x401]))]
    return bank(name, objects)


def tone(value, n=40, channels=1):
    return np.full((channels, n), value, np.int16)


# ---------------------------------------------------------------------------------------------------- tests
class Banks(unittest.TestCase):
    def test_fnv(self):
        self.assertEqual(wwise.fnv('Play_ZBR_Attack_S_001'), wwise.fnv('play_zbr_attack_s_001'))
        h = 2166136261
        for c in b'ab':
            h = ((h * 16777619) & 0xFFFFFFFF) ^ c
        self.assertEqual(wwise.fnv('AB'), h)

    def test_event_media(self):
        b = wwise.Bank(simple_bank('Play_A', [11, 12]))
        self.assertEqual((b.version, b.bank_id), (145, wwise.fnv('Play_A')))
        self.assertTrue(b.has_event('play_a'))
        self.assertFalse(b.has_event('Play_B'))
        self.assertEqual(b.event_media('Play_A'), [11, 12])
        self.assertEqual(b.sound(0x100)[:3], (wwise.PCM_PLUGIN, 0, 11))
        with self.assertRaises(KeyError):
            b.event_media('Play_B')

    def test_layer_container(self):
        # a layer container's children are found by id in its body; the bus and parent ids in the sounds are not
        # objects of the bank (the actor-mixer is, but it is no sound or container)
        self.assertEqual(wwise.Bank(layered_bank('Play_W', [21, 22])).event_media('Play_W'), [21, 22])

    def test_action_count_widths(self):
        # version 145 counts an event's actions in a u8, Tekken 7's 118 in a u32: the body's size tells
        objects = [(2, 1, sound(5)), (3, 2, action(1)), (3, 3, action(1, kind=0x0102))]      # 0x01xx: Stop
        for u8 in (True, False):
            b = wwise.Bank(bank('E', objects + [(4, wwise.fnv('E'), event([2, 3], u8))], 145 if u8 else 118))
            self.assertEqual(b.actions('E'), [2, 3])
            self.assertEqual(b.event_media('E'), [5])                  # (the Stop action plays nothing)
        bad = wwise.Bank(bank('E', [(4, wwise.fnv('E'), b'\x02\x00\x00')]))
        with self.assertRaises(ValueError):
            bad.actions('E')

    def test_not_a_bank(self):
        with self.assertRaises(ValueError):
            wwise.Bank(b'RIFF....')


class Media(unittest.TestCase):
    def test_decode(self):
        a = np.array([[1, -2, 30000, -32768, 5], [7, 8, -9, 10, 32767]], np.int16)
        rate, out = wwise.decode_wem(wem(a, 36000))
        self.assertEqual(rate, 36000)
        self.assertEqual(out.dtype, np.int16)
        np.testing.assert_array_equal(out, a)
        self.assertEqual(wwise.wem_format(wem(a[:1], 32000)), (0xFFFE, 1, 32000, 16))
        _, mono = wwise.decode_wem(wem(a[:1, :3], tag=1))              # plain WAVE_FORMAT_PCM too
        np.testing.assert_array_equal(mono, a[:1, :3])

    def test_refused(self):
        with self.assertRaises(ValueError):
            wwise.decode_wem(wem(tone(1), tag=0xFFFF))                 # Wwise Vorbis
        with self.assertRaises(ValueError):
            wwise.decode_wem(b'RIFX' + bytes(40))


class Clips(unittest.TestCase):
    """A made-up fighter 'tst' in a made-up installation: its events' banks and media in a pak file."""

    EVENTS = {                                                         # event: (media id, sample value)
        'Play_TST_Attack_S_002': (2, 102), 'Play_TST_Attack_S_001': (1, 101), 'Play_TST_Attack_S_010': (10, 110),
        'Play_TST_Attack_M_001': (31, 201), 'Play_TST_Attack_L_001': (41, 301), 'Play_TST_Attack_SP_001': (51, 401),
        'Play_TST_Damage_S_001': (61, 501), 'Play_TST_Damage_S_002': (62, 502), 'Play_TST_Damage_L_001': (71, 601),
        'Play_TST_Damage_KO_001': (81, 701), 'Play_TST_Damage_Stun_001': (91, 801),
        'Play_TST_Attack_Line_001': (92, 802), 'Play_tst_win_00_vr00': (93, 803), 'Play_syvo_name_TST': (94, 804),
        'Play_TST_Attack_M_002': (95, 805), 'Play_TSTX_Attack_S_001': (96, 806)}

    # a name another fighter says: 0.2 s of a 220 Hz tone at 48 kHz (no sample of it 0)
    WORD = np.round(8000 * np.sin(2 * np.pi * 220 * (np.arange(9600) + 0.5) / 48000)).astype(np.int16)

    @classmethod
    def setUpClass(cls):
        cls.dir = tempfile.mkdtemp()
        game = os.path.join(cls.dir, 'TEKKEN 8')
        paks = os.path.join(game, 'Polaris', 'Content', 'Paks')
        os.makedirs(paks)
        engine = cityhash.script_object_id('/Script/Engine')
        synth.write_container(os.path.join(paks, 'global'), [
            (0, zen.CHUNK_SCRIPT_OBJECTS, 0, synth.script_objects([('/Script/Engine', engine, NULL)]))], [])
        files = {}
        for name, (media, value) in cls.EVENTS.items():
            files['Polaris/Content/WwiseAudio/Event/%s.bnk' % name] = simple_bank(name, [media])
            files['Polaris/Content/WwiseAudio/Media/%d.wem' % media] = wem(tone(value), 48000)
        # M_002's medium is not PCM (left out, noted); intros and wins: a stereo foley layered with the mono voice
        files['Polaris/Content/WwiseAudio/Media/95.wem'] = wem(tone(805), tag=0xFFFF)
        for name, (foley, line), value in (('Play_tst_sta_00', (111, 112), 901), ('Play_tst_win_00', (113, 114), 902),
                                           ('Play_tst_win_01', (115, 116), 903)):
            files['Polaris/Content/WwiseAudio/Event/%s.bnk' % name] = layered_bank(name, [foley, line])
            files['Polaris/Content/WwiseAudio/Media/%d.wem' % foley] = wem(tone(-1, 80, 2))
            files['Polaris/Content/WwiseAudio/Media/%d.wem' % line] = wem(tone(value, 60), 32000)
        # win_01's line padded with a second of silence on both sides (as Tekken 8 pads them to its scenes)
        files['Polaris/Content/WwiseAudio/Media/116.wem'] = wem(np.pad(tone(903, 60), ((0, 0), (32000, 32000))), 32000)
        # a shout's silence is left as it is
        files['Polaris/Content/WwiseAudio/Media/41.wem'] = wem(np.pad(tone(301), ((0, 0), (4800, 4800))), 48000)
        # another fighter's lines naming one: "..., <pause> Name." (the name alone after its last pause) and a line
        # that runs on into the name (a 0.1 s pause only)
        for name, media, pause in (('Play_oth_sta_00', 120, 0.4), ('Play_oth_sta_01', 121, 0.1)):
            line = np.concatenate([np.full(4800, 700), np.zeros(int(pause * 48000)), cls.WORD, np.zeros(9600)])
            files['Polaris/Content/WwiseAudio/Event/%s.bnk' % name] = simple_bank(name, [media])
            files['Polaris/Content/WwiseAudio/Media/%d.wem' % media] = wem(line[None], 48000)
        # the select animation's line: said 0.5 s into its medium (frame 30 of the animation), with a second behind it
        files['Polaris/Content/WwiseAudio/Event/Play_VO_tst_cha_select02.bnk'] = simple_bank(
            'Play_VO_tst_cha_select02', [130])
        files['Polaris/Content/WwiseAudio/Media/130.wem'] = wem(np.pad(tone(950, 9600), ((0, 0), (24000, 48000))))
        synth.write_pak(os.path.join(paks, 'pakchunk0-Windows.pak'), files)
        cls.store = store.Store(game)
        cls.clips = voice.Clips(cls.store, 'tst')

    @classmethod
    def tearDownClass(cls):
        cls.store.close()
        shutil.rmtree(cls.dir)

    def values(self, clips):
        return [int(a[0, np.flatnonzero(a[0])[0]]) for _, _, a in clips]

    def test_kinds(self):
        k = self.clips.kinds
        self.assertEqual(sorted(k), sorted([('atk', 's'), ('atk', 'm'), ('atk', 'l'), ('org', None), ('dmg', 's'),
                                            ('dmg', 'l'), ('ko', None), ('intro', None), ('win', None),
                                            ('name', None)]))
        self.assertEqual(self.values(k[('atk', 's')]), [101, 102, 110])          # in number order, gaps and all
        self.assertEqual([n for n, _, _ in k[('atk', 's')]], ['Play_TST_Attack_S_001', 'Play_TST_Attack_S_002',
                                                              'Play_TST_Attack_S_010'])
        self.assertEqual(self.values(k[('atk', 'm')]), [201])                    # M_002's codec: not read
        self.assertEqual(self.clips.skipped[0][0], 'Play_TST_Attack_M_002')
        self.assertEqual(self.values(k[('ko', None)]), [701])                    # (not a damage voice)
        self.assertEqual(self.values(k[('win', None)]), [902, 903])              # (not the variant _vr00)
        self.assertEqual(self.values(k[('name', None)]), [804])

    def test_layered_voice(self):
        # an intro's event plays a stereo foley and the mono voice line together: the clip is the voice line
        name, rate, a = self.clips.kinds[('intro', None)][0]
        self.assertEqual((name, rate, a.shape), ('Play_tst_sta_00', 32000, (1, 60)))
        self.assertEqual(int(a[0, 0]), 901)

    def test_trimmed_lines(self):
        # intro and win lines keep LINE_MARGINS of their silence (0.4 s before, 0.25 s after at 32 kHz); shouts all
        _, rate, a = self.clips.kinds[('win', None)][1]
        self.assertEqual(a.shape, (1, 12800 + 60 + 8000))
        self.assertEqual((int(a[0, 12799]), int(a[0, 12800]), int(a[0, 12859]), int(a[0, 12860])), (0, 903, 903, 0))
        self.assertEqual(self.clips.kinds[('atk', 'l')][0][2].shape, (1, 4800 + 40 + 4800))
        self.assertEqual(self.clips.kinds[('intro', None)][0][2].shape, (1, 60))       # nothing to cut
        quiet = np.zeros((2, 100), np.int16)
        self.assertIs(voice.trim(quiet, 32000), quiet)
        loud = np.zeros((2, 1000), np.int16)
        loud[1, 500] = voice.SILENT + 1                                 # either channel's sound counts
        np.testing.assert_array_equal(voice.trim(loud, 100, (0.02, 0.03)), loud[:, 498:504])

    def test_order_and_fallback(self):
        c = self.clips
        self.assertEqual(self.values(c.kiai()), [101, 102, 110, 201, 301, 401])      # short, medium, long, special
        self.assertEqual(self.values(c.damage('sml')), [501, 502, 601])
        counter = {}
        # no medium damage voice in Tekken 8: a medium one is a short one, in turn
        self.assertEqual([int(c.pick(('dmg', 'm'), counter)[2][0, 0]) for _ in range(3)], [501, 502, 501])
        self.assertEqual(int(c.pick(('win', None), counter)[2][0, 0]), 902)
        self.assertIsNone(c.pick(('nothing', None), {}))

    def test_name_said_by_another(self):
        # a fighter the announcer never calls (no Play_syvo_name_TSTX): the name another fighter says alone at the end
        # of a line, at the select bank's rate, turned up by the gain asked for
        clips = voice.Clips(self.store, 'tstx', ('Play_oth_sta_00', 6.0))
        name, rate, a = clips.kinds[('name', None)][0]
        self.assertEqual((name, rate, a.shape[0], a.dtype), ('Play_oth_sta_00', namecall.RATE, 1, np.int16))
        self.assertEqual(a.shape[1], round(len(self.WORD) * namecall.RATE / 48000))
        self.assertAlmostEqual(20 * np.log10(np.abs(a[0, 400:-400]).max() / np.abs(self.WORD).max()), 6.0, delta=0.1)
        # the announcer's own call wins; a missing line or one with no pause before the name gives none (noted)
        self.assertEqual(self.values(voice.Clips(self.store, 'tst', ('Play_oth_sta_00', 6.0)).kinds[('name', None)]),
                         [804])
        for line in ('Play_oth_sta_01', 'Play_oth_sta_09'):
            clips = voice.Clips(self.store, 'tstx', (line, 6.0))
            self.assertNotIn(('name', None), clips.kinds)
            self.assertIn(line, [n for n, _ in clips.skipped])
        self.assertNotIn(('name', None), voice.Clips(self.store, 'tstx').kinds)

    def test_select_line(self):
        # the line of the select animation: whole frames of the silence before it cut off (0.05 s of it stay), the
        # frame it starts at moved on by them (27 frames of 800 samples: on the 28th), 0.25 s kept behind it
        name, rate, a = self.clips.select.clip
        self.assertEqual((name, rate, a.shape), ('Play_VO_tst_cha_select02', 48000, (1, 2400 + 9600 + 12000)))
        self.assertEqual(self.clips.select.frame, 1 + 27)
        self.assertEqual((int(a[0, 2399]), int(a[0, 2400]), int(a[0, 11999]), int(a[0, 12000])), (0, 950, 950, 0))
        self.assertNotIn(name, [c[0] for clips in self.clips.kinds.values() for c in clips])     # (no kind's)
        # (this installation has no sequence that plays it: from the start, and noted)
        self.assertIn(voice.SELECT_SEQUENCE % 'tst', [n for n, _ in self.clips.skipped])
        with mock.patch.object(voice, 'select_start', return_value=0.5):
            self.assertEqual(voice.Clips(self.store, 'tst').select.frame, 1 + 30 + 27)
        with mock.patch.object(voice, 'select_start', return_value=None):           # (nothing plays it)
            self.assertIsNone(voice.Clips(self.store, 'tst').select)
        self.assertIsNone(voice.Clips(self.store, 'tstx').select)                   # (no such event)

    def test_from_frame(self):
        a = np.zeros((1, 6000), np.int16)
        a[0, 2000:3000] = 500                                           # at 6 kHz: from 1/3 s (frame 20) to 1/2 s
        out, frames = voice.from_frame(a, 6000, (0.1, 0.05))
        self.assertEqual((frames, out.shape), (14, (1, 1600 + 300)))
        self.assertEqual((int(out[0, 599]), int(out[0, 600])), (0, 500))
        out, frames = voice.from_frame(a[:, 1900:], 6000, (0.1, 0.05))  # (less silence than the margin: all stays)
        self.assertEqual((frames, out.shape), (0, (1, 1100 + 300)))
        quiet = np.zeros((1, 100), np.int16)
        self.assertEqual((voice.from_frame(quiet, 6000)[1], voice.from_frame(quiet, 6000)[0].shape), (0, (1, 100)))

    def test_no_voice(self):
        with self.assertRaises(InputError):
            voice.Clips(self.store, 'abc')

    def test_no_sound_data(self):
        # without its sound data asset the moves' voices are not known (no sound ids; noted)
        self.assertEqual(self.clips.sound_ids, {})
        self.assertIn(voice.SOUND_DATA % ('TST', 'TST'), [n for n, _ in self.clips.skipped])

    SOUND_IDS = {100: 'Play_TST_Attack_Line_001', 101: 'Play_TST_Attack_S_002', 102: 'Play_TST_Damage_Stun_001',
                 103: 'Play_TST_Other_001', 104: 'Play_TST_Attack_Line_009'}

    def moveset(self):
        """A Tekken 8 moveset: alias slot 0 its round-start move (its story scene's line, sound id 103), slot 1 its
        stance, whose cancel leads to an attack saying 100 and 101 (and a sound effect, bank 15), which goes on to a
        move playing a Stun voice (bank 17, kind 8), a Yell by a low chance (kind 10, 35 %) and a line against one
        fighter only (104)."""
        k = Source8(refs=[(0, 'own')] * 4)
        always, versus = k.req((0, 0)), k.req((505, 35))
        story = k.props((5, 0x87f0, 16, always, 103))
        attack = k.props((2, 0x87f0, 16, always, 100), (9, 0x87f0, 16, always, 101), (12, 0x87f0, 15, always, 4096))
        after = k.props((3, 0x87f0, 17, always, 8), (4, 0x87f0, 17, always, 10), (5, 0x87f0, 16, versus, 104))
        for row, chance in zip(k.tables['extra_move_properties'][after:], (100, 35)):
            row['value2'] = chance
        k.tables['cancels'] += [dict(direction=0x20, button=1, req=always, move_id=2),
                                dict(direction=M.LIST_END, button=0, req=None, move_id=0)]
        moves = ((story, None, 0), (None, 0, 1), (attack, None, 3), (after, None, 1))     # (props, cancel, transition)
        for i, (xp, cancel, transition) in enumerate(moves):
            k.tables['moves'][i].update(extraprops=xp, begin_props=None, end_props=None, cancel=cancel,
                                        transition=transition, hit_condition=None)
        k.aliases = [0] + [1] * 55
        return k

    def test_move_lines(self):
        # the voices the moves play by sound id: the lines of no kind (Attack_Line_001; the Stun voices bank 17
        # plays) become shouts after hers; the round-start move's story line and the line against one fighter not
        k = self.moveset()
        self.assertEqual(voice.played(k), [(16, 100), (16, 101), (17, 8)])
        c = voice.Clips(self.store, 'tst')
        c.sound_ids = dict(self.SOUND_IDS)
        c.add_lines(k)
        self.assertEqual([n for n, _, _ in c.kinds[voice.LINE]],
                         ['Play_TST_Attack_Line_001', 'Play_TST_Damage_Stun_001'])
        self.assertEqual(self.values(c.kiai()), [101, 102, 110, 201, 301, 401, 802, 801])
        # the banks' numbering (two shouts and three damage voices of the donor's): shout n is kiai's n-th, damage
        # voice n the n-th from the end of hers (long, short); a kind's voices, those of its clips
        vlist = [(0x21, 10), (0x21, 11), (0x44, 12), (0x48, 13), (0x48, 14), (0x90, 15)]
        values = convert_voice.voice_values(c, vlist)
        self.assertEqual(values['Play_TST_Attack_Line_001'], 0x02000006)
        self.assertEqual([values['Play_TST_Damage_%s' % n] for n in ('L_001', 'S_002', 'S_001')],
                         [0x03000000, 0x03000001, 0x03000002])
        voices = c.move_voices(values)
        self.assertEqual({key: voices[key] for key in voices if key[0] == 16},
                         {(16, 100): [0x02000006], (16, 101): [0x02000001], (16, 102): [0x02000007]})
        self.assertEqual(voices[(17, 0)], [0x02000000, 0x02000001, 0x02000002])        # the short shouts
        self.assertEqual(voices[(17, 3)], [0x03000002, 0x03000001])                    # the short damage voices
        self.assertEqual(voices[(17, 8)], [0x02000007])
        self.assertNotIn((17, 5), voices)                                              # (KO screams: no number)


class SelectStart(unittest.TestCase):
    """When the decision's sequence of the select screen says the line: its Wwise section's place in the sequence."""

    @staticmethod
    def section(event, tick):
        return 'MovieSceneAkAudioEventSection', {'Event': '/Game/Sound/X/%s.%s' % (event, event), 'SectionRange': {
            'LowerBound': {'Type': 1, 'Value': {'Value': tick}}}}

    def start(self, *exports, skipped=None):
        scene = 'MovieScene', {'TickResolution': {'Numerator': 24000}, 'PlaybackRange': {
            'LowerBound': {'Type': 1, 'Value': {'Value': 400}}}}
        exports = [types.SimpleNamespace(class_name=n, props=p) for n, p in exports + (scene, ('Other', None))]
        files = mock.Mock()
        files.find.return_value = ['x/tst_chs_00_AnimDecision.uasset']
        files.package.return_value = types.SimpleNamespace(exports=exports)
        with mock.patch.object(voice.uprops, 'read', side_effect=lambda pkg, e: (e.props, 0)):
            out = voice.select_start(files, 'tst', 'Play_VO_tst_cha_select02', skipped)
        files.find.assert_called_once_with(voice.SELECT_SEQUENCE % 'tst')
        return out

    def test_place(self):
        effects = self.section('Play_SE_tst_cha_select02', 400)
        self.assertEqual(self.start(effects, self.section('Play_VO_TST_cha_select02', 12400)), 0.5)
        self.assertEqual(self.start(effects, self.section('Play_VO_tst_cha_select02', 400)), 0.0)
        self.assertIsNone(self.start(effects))                          # (it plays no such line)

    def test_not_read(self):
        skipped = []
        self.assertEqual(self.start(('MovieSceneAkAudioEventSection', {'Event': 'Play_VO_tst_cha_select02'}),
                                    skipped=skipped), 0.0)
        self.assertEqual([n for n, _ in skipped], ['x/tst_chs_00_AnimDecision.uasset'])


class SelectTone(unittest.TestCase):
    """The select animation's line in the fighter's bank (convert/voice.build): one more shout, the last tone of all."""

    RATE = 48000

    def clips(self, select=None):
        c = voice.Clips.__new__(voice.Clips)
        c.kinds = {('atk', 's'): [('S1', 32000, tone(4000, 3200)), ('S2', 32000, tone(4100, 3200))],
                   voice.LINE: [('L1', 32000, tone(8000, 4800))], ('win', None): [('W', 32000, tone(700, 320))],
                   ('intro', None): [('I', 32000, tone(600, 320))]}
        c.select = select
        return c

    def line(self, level):
        a = np.round(level * np.sin(2 * np.pi * 300 * np.arange(9600) / self.RATE)).astype(np.int16)
        return voice.SelectLine(('Play_VO_tst_cha_select02', self.RATE, a[None]), 28)

    def build(self, clips, said=None):
        idsp = dsp.idsp([np.full(3200, 1000, np.int16)], 32000)
        chr_bank = nus3bank.Bank(nus3([('x_atck_s01', idsp, None), ('x_org_05', idsp, None), ('itm_x_00', idsp, None)]))
        chr_bank.set_mix(1, 4.0, 20.0)
        donor = {'se_Chr': chr_bank.write(), 'se_Dwi': nus3([('w_t2_1p', idsp, None)]),
                 'rm_Dst': nus3([('s_t2_1p', idsp, None)])}
        out, lines, _, extra, effects, _ = convert_voice.build(
            clips, donor, 'abc', [(0x21, 0), (0x20, 1)], 3, [('E', 32000, tone(500, 1600))], True, said)
        return nus3bank.Bank(out['se_Chr_abc.nus3bank']), extra, effects, lines

    def test_the_poses_lines_by_tone(self):
        said = {}
        self.build(self.clips(self.line(4000)), said)
        self.assertEqual(said, {('se_Dwi', 0): 'W', ('rm_Dst', 0): 'I'})
        clips = self.clips()
        del clips.kinds[('win', None)]                                  # (a silent win quote is no line)
        said = {}
        self.build(clips, said)
        self.assertEqual(said, {('rm_Dst', 0): 'I'})

    def test_appended_last(self):
        plain, extra, effects, _ = self.build(self.clips())
        b, extra2, effects2, lines = self.build(self.clips(self.line(4000)))
        self.assertEqual((extra, effects), ([3], [4]))
        self.assertEqual((extra2, effects2), ([3, 5, 6], [4]))          # behind the effects: no tone moves
        self.assertEqual(len(b.tones), len(plain.tones) + 2)
        for i in range(len(plain.tones)):
            self.assertEqual((b.name(i), b.format(i), b.audio[i], b.mix(i)),
                             (plain.name(i), plain.format(i), plain.audio[i], plain.mix(i)))
        self.assertIn('the line of its select animation appended', lines[-1])
        # its own rate and samples (as far as the codec keeps them), a copy of the donor's last shout
        self.assertEqual((b.name(5), b.format(5)), ('x_org_CS', (self.RATE, 1, 9600)))
        self.assertEqual((b.format(6), b.audio[6], b.mix(6)), (b.format(5), b.audio[5], b.mix(5)))      # (the right side's)
        rate, channels = dsp.read_idsp(b.audio[5])
        said = self.line(4000).clip[2][0].astype(float)
        self.assertEqual(rate, self.RATE)
        self.assertLess(np.abs(channels[0][:9600] - said).max(), 60)
        # the move's shouts: the donor's two, the line of his moves, this one; at its frame
        vlist = [(0x21, 0), (0x20, 1)]
        self.assertEqual(convert_voice.select_voice(self.clips(self.line(4000)), vlist, extra2), (0x02000003, 28))
        self.assertIsNone(convert_voice.select_voice(self.clips(), vlist, extra))
        self.assertIsNone(convert_voice.select_voice(object(), vlist, extra))       # (another game's fighter)

    def test_as_loud_as_his_lines(self):
        # his moves' line: a level of 8000; a sine of peak 4000 lies 9 dB below: its tone's volume makes up for it
        b, extra, _, _ = self.build(self.clips(self.line(4000)))
        volume, pitch = b.mix(extra[-1])
        self.assertAlmostEqual(volume, 4.0 + 20 * np.log10(8000 / (4000 / 2 ** 0.5)), 1)
        self.assertEqual(pitch, 20.0)
        b, extra, _, _ = self.build(self.clips(self.line(8000)))
        self.assertAlmostEqual(b.mix(extra[-1])[0], 4.0 + 20 * np.log10(2 ** 0.5), 1)
        b, extra, _, _ = self.build(self.clips(self.line(100)))         # (no tone gets louder than that)
        self.assertAlmostEqual(b.mix(extra[-1])[0], convert_voice.LOUDEST, 3)
        clips = self.clips(self.line(4000))                             # a quiet voice: loud enough to be heard there
        clips.kinds[voice.LINE] = [('L1', 32000, tone(1000, 4800))]
        b, extra, _, _ = self.build(clips)
        own = 20 * np.log10(4000 / 2 ** 0.5 / 32768)
        self.assertAlmostEqual(b.mix(extra[-1])[0], 4.0 + convert_voice.HEARD - own, 1)
        clips.kinds = {k: v for k, v in clips.kinds.items() if k != voice.LINE}      # no such lines: his shouts
        b, extra, _, _ = self.build(clips)
        shouts = 20 * np.log10(4050 / 32768)
        self.assertAlmostEqual(b.mix(extra[-1])[0], 4.0 + max(convert_voice.HEARD, shouts) - own, 1)

    def test_loudness(self):
        quiet, loud = np.zeros((1, 4800), np.int16), tone(3277, 4800)
        self.assertAlmostEqual(convert_voice.loudness(loud, 48000), -20.0, 1)
        self.assertAlmostEqual(convert_voice.loudness(np.concatenate([quiet, loud, quiet], 1), 48000), -20.0, 1)
        self.assertIsNone(convert_voice.loudness(quiet, 48000))


if __name__ == '__main__':
    unittest.main()
