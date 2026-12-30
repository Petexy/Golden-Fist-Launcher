"""A Tekken 8 fighter's voice clips by kind, for convert/voice.py (which puts them into the donor's TTT2 banks).

Every regular fighter's voice follows one naming (the code in upper case, the intros' and wins' in lower case):
    Play_<CODE>_Attack_S_001 .., _M_001 .., _L_001 ..   shouts, short, medium and long          ('atk', s/m/l)
    Play_<CODE>_Attack_SP_001 ..                        special shouts                          ('org', None)
    Play_<CODE>_Damage_S_001 .., _L_001 ..              damage voices (there is no medium one)  ('dmg', s/l)
    Play_<CODE>_Damage_KO_001 ..                        KO screams                              ('ko', None)
    Play_<code>_sta_00 ..                               intro lines                             ('intro', None)
    Play_<code>_win_00 ..                               win quotes                              ('win', None)
    Play_syvo_name_<CODE>                               the announcer calling the fighter       ('name', None)
(the fighter's own SDA_BankChara<CODE> maps the animations' keys <code>_s00 / <code>_w00 to the intro and win
events by these numbers; variants such as Play_<code>_win_00_vr00 are left out, as are the spoken move lines
Attack_Line_*, Charge, Yell, RageArt, Laugh and the Stun/Wall/Choke/Faint damage voices). Most fighters have 9, 6
and 4 shouts of the sizes, 4 special ones, 10 short and 5 long damage voices, 3 KO screams, 3 intros and 3 wins;
King, Kuma, Panda, Azazel and knk fewer (5, 4, 2 shouts, 2 special ones, 6 or 7 short and 3 or 5 long damage voices;
Azazel no intro, win or name call). Numbers can have gaps; each kind is in number order. A fighter the announcer never
calls can have his name as another fighter says it alone at the end of a line instead (the definition's
NAME_CALL_LINE: Azazel's from Claudio's intro line against him; convert/namecall.py).
Each event is a bank of tekken8/wwise.py; an intro's or win pose's plays a layer container: the voice line (mono)
with its foley (stereo): the clip is the mono medium (the voice), else the event's first. Intro and win lines are
padded with digital silence to the timing of Tekken 8's own scenes; they play on the donor's animations here, so the
padding is cut down (trim).

Tekken 8's moves name their voice by sound id, not by number (Tekken 7's shout n): a sound property (0x87f0 player,
0x87f1, 0x87f2 opponent: the bank in `value`, the number in `value3`) of bank 16 (VOICE_BANK) plays the event the
fighter's sound data asset (SDA_BankChara<CODE>, a PolarisSoundDataAsset) lists with that SoundID in its
SoundDataVoiceTone (Reina's 13393 Play_ZBR_Attack_M_002, her Wind God Fist's; 13342 Play_ZBR_Attack_Line_001, her
Electric Wind God Fist's; ids are unique across fighters: some story moves play another fighter's); bank 17
(CATEGORY_BANK) plays one of a kind (CATEGORIES; `value2` the chance in percent: the shared moves' way, a wake-up
kick's short shout half the time). Bank 2 (Tekken 7's shout n) is left only in the SE_KIAI_n test moves and two throw
escapes. Her moves also say lines of other kinds (Attack_Line_*, Charge, Laugh, Other_*, ...): add_lines makes the
ones the moves of a moveset play clips of their own ('line'), shouts after hers; move_voices gives the converter the
TTT2 voice of each.

A fighter picked on Tekken 8's character select screen says a line too, Play_VO_<code>_cha_select02 (one medium, mono,
in the language of the others). It is no sound of the animation asset (<code>_cha_select02 has no notifies): the
sequence of the decision, <code>_chs_00_AnimDecision (the left side; _01_ the right one, alike), plays the animation and
has a Wwise track with a section for the line and one for the sound effects (Play_SE_<code>_cha_select02), all of them
from its first tick on. The line's delay is silence at the start of its medium (Reina's 0.46 s, Clive's 2.07 s): cut
off, and the frame moved on by as much (SelectLine; the title's sound memory is small, and on its select screen a voice
waits for the announcer).

Written for this project from the files themselves (no third-party code).
"""
import collections
import re
import struct

import numpy as np

from .. import InputError
from . import uprops, wwise, zen

# (pattern of an event name with the fighter's code in it, its kind); a size letter is group 1 when the kind has one
KINDS = [(r'Play_%(code)s_Attack_([SML])_(\d+)', 'atk'),
         (r'Play_%(code)s_Attack_SP_(\d+)', 'org'),
         (r'Play_%(code)s_Damage_([SML])_(\d+)', 'dmg'),
         (r'Play_%(code)s_Damage_KO_(\d+)', 'ko'),
         (r'Play_%(code)s_sta_(\d+)', 'intro'),
         (r'Play_%(code)s_win_(\d+)', 'win')]
EVENTS = 'Polaris/Content/WwiseAudio/Event/Play_%s_'      # where a fighter's event banks are (a name prefix)
NAME_CALL = 'Play_syvo_name_%s'
# Intro and win lines come padded to their scenes (Reina's: 0.4 to 2.2 s of silence before the line, 0.2 to 1.8 s
# after; zeros): cut to these margins (seconds before, after). TTT2's own lines start 0.4 s in or later (Heihachi's),
# and a win line fills several of the donor's win tones: its padding would make the banks far bigger than the
# donor's (the title's sound memory is sized for its own).
TRIMMED = ('intro', 'win')
LINE_MARGINS = (0.4, 0.25)
SILENT = 16                         # samples no louder than this are silence (of 32767; the padding is 0)
# The moves' voices (see above): the sound properties, their banks, the sound data asset (its SoundDataVoiceTone:
# [{SoundID, AudioEvent (the event's object path), ...}]) and the kinds bank 17 plays one of by number: a kind of
# clips, or the name of a line's kind. Read off the moves that play them (Reina's use these numbers only): 0 the
# wake-up kicks' (where TTT2's play shout 0), 3 a thrown or downed fighter's (TTT2's damage voice 0), 6 with a wall
# hit's sound, 8 with another fighter's Stun line, 10 a jump's, 11 a parried attack's or a throw escape's; 1, 2, 4
# and 5 by their places among these (1 and 2 in her own attacks, 4 a downed fighter hit's, 5 a fall's)
SOUND_PROPERTIES = (0x87f0, 0x87f1, 0x87f2)
VOICE_BANK, CATEGORY_BANK = 16, 17
SOUND_DATA = 'Polaris/Content/Sound/Character/%s/SDA_BankChara%s'
CATEGORIES = {0: ('atk', 's'), 1: ('atk', 'm'), 2: ('atk', 'l'), 3: ('dmg', 's'), 4: ('dmg', 'l'), 5: ('ko', None),
              6: 'Damage_Wall', 8: 'Damage_Stun', 10: 'Yell', 11: 'Surprise'}
LINE = ('line', None)               # the kind of the other lines moves say (add_lines)
UNSAID = ('RageArt',)               # line kinds only Rage Arts say (not converted: the definitions' drop_moves)
LIST_END = 1100                     # a begin or end property list's last row
ROUND_START = 0                     # the alias slot of the round-start move
# The line of the select animation (see above): its event, the sequence that plays it (the * a folder: the DLC
# fighters' are in polaris01/ and on), the silence kept around it (seconds) and the animation's frames a second
SELECT_EVENT = 'Play_VO_%s_cha_select02'
SELECT_SEQUENCE = 'Polaris/Content/cinematics/chara_select/*/%s_chs_00_AnimDecision.uasset'
SELECT_MARGINS = (0.05, 0.25)
SELECT_RATE = 60

# clip: (event name, rate, int16 [1, samples]); frame: the animation's frame it starts at (its first is 1)
SelectLine = collections.namedtuple('SelectLine', 'clip frame')


class Clips:
    """The Tekken 8 fighter's clips by kind: {(category, size): [(event name, rate, int16 [channels, samples])]}
    (the interface of convert.voice.Clips). store: store.Store; code: the fighter's Tekken 8 code ('zbr')."""

    # convert/voice.py stores a clip given to several tones once (they share it): a donor's win quote tones are
    # more than the fighter has lines (Jun's 7 tones of her own, Reina's 3 lines of 6 s), so her lines would fill
    # se_Dwi several times over: 2070 KB at the lowest rate, 24 kHz, against the 1972 KB (Jun's 1933 + 2 %) build()
    # keeps a bank within (the title's sound memory is sized for its own banks); stored once, 48 kHz fits
    STORED_ONCE = True

    def __init__(self, store, code, name_line=None, poses_from=None, voices_from=()):
        self.events = wwise.Events(store)
        self.kinds = {}
        self.skipped = []                  # (event name, why) of events found whose audio could not be read
        self.cut = {}                      # clip name: the seconds trim() took off its start (faces.py)
        found = {}

        def scan(of, kinds):
            rules = [(re.compile(r'^%s$' % (pattern % {'code': re.escape(of)}), re.I), kind)
                     for pattern, kind in KINDS if kind in kinds]
            got = {}
            for path in store.find(EVENTS % of):
                name = path.rsplit('/', 1)[-1]
                if not name.lower().endswith('.bnk'):
                    continue
                name = name[:-4]
                for rx, kind in rules:
                    m = rx.match(name)
                    if m:
                        size = m.group(1).lower() if kind in ('atk', 'dmg') else None
                        got.setdefault((kind, size), []).append((int(m.groups()[-1]), name))
                        break
            return got
        found.update(scan(code, {kind for _, kind in KINDS}))
        # a fighter with no intro or win lines of his own says another's (the definition's VOICE_POSES: Angel Jin
        # plays Devil Jin's intros and win poses, swl_s00 .., and says their lines, Play_swl_sta_00 ..)
        if poses_from:
            for kind, names in scan(poses_from, TRIMMED).items():
                found.setdefault(kind, names)
        for kind, names in sorted(found.items(), key=lambda kv: (kv[0][0], kv[0][1] or '')):
            clips = [c for c in (self.clip(n, kind[0]) for _, n in sorted(names)) if c is not None]
            if clips:
                self.kinds[kind] = clips
        name = self.events.name(NAME_CALL % code.upper())
        clip = self.clip(name) if name else None
        if clip is None and name_line:
            clip = self.said_name(*name_line)
        if clip is not None:
            self.kinds[('name', None)] = [clip]
        if not self.kinds:
            raise InputError('Tekken 8 has no voice of the fighter %s (no Wwise events %s*.bnk): verify the '
                             'integrity of Tekken 8\'s files in Steam' % (code, EVENTS % code))
        self.code = code
        self.sound_ids = sound_data(store, code, self.skipped)     # SoundID -> event name: the moves' voices
        # the sound ids his moves play from other fighters' sound data (the definition's VOICE_FROM: a merged
        # moveset's base fighter's moves, tekken8/merge.py; Angel Jin's Devil Jin moves play Devil Jin's and story
        # Devil Jin's): each his own event of that name where he has one (Play_SWL_Attack_M_002 -> Play_XXA_Attack_M_002:
        # his own voice, his banks' clips), else the other's event (a line of its own: add_lines)
        self.sound_ids = borrowed_ids(code, self.sound_ids,
                                      [(other, sound_data(store, other, self.skipped)) for other in voices_from],
                                      self.events.name)
        self.select = self.select_line()                           # (no kind: only the select animation says it)

    def select_line(self):
        """The SelectLine of the fighter's select animation in Tekken 8, or None when he has none."""
        name = self.events.name(SELECT_EVENT % self.code)
        start = select_start(self.events.store, self.code, name, self.skipped) if name else None
        clip = self.clip(name) if start is not None else None
        if clip is None:
            return None
        _, rate, audio = clip
        audio, frames = from_frame(audio, rate)
        return SelectLine((name, rate, audio), 1 + int(round(start * SELECT_RATE)) + frames)

    def clip(self, name, kind=None):
        """Event `name`'s clip (name, rate, int16 [channels, samples]): its mono medium (a voice line played with
        its stereo foley), else its first, trimmed when its kind is an intro's or a win's; None (noted in .skipped)
        when there is none it can read."""
        try:
            media = self.events.media(name)
            wems = [(m, self.events.wem(m)) for m in media]
            if not wems:
                raise KeyError('no sound')
            picked = next((w for m, w in wems if wwise.wem_format(w)[1] == 1), wems[0][1])
            rate, audio = wwise.decode_wem(picked)
        except (KeyError, ValueError) as error:
            self.skipped.append((name, str(error)))
            return None
        if kind in TRIMMED:
            start, end = sounding(audio, rate)
            self.cut[name], audio = start / rate, audio[:, start:end]
        return name, rate, audio

    def said_name(self, event, gain_db):
        """The name call of a fighter the announcer never calls: the last word of line `event` (said alone after
        its last pause: namecall.last_word) turned up by gain_db (to TTT2's calls' loudness: namecall.called) at the
        select bank's rate -> (event name, rate, int16 [1, samples]); None (noted in .skipped) when the line is
        missing or has no word alone at its end."""
        from ..convert import namecall
        name = self.events.name(event)
        clip = self.clip(name) if name else None
        if clip is None:
            self.skipped.append((event, 'no such line for the name call'))
            return None
        _, rate, audio = clip
        word = namecall.last_word(audio[0], rate)
        if word is None:
            self.skipped.append((name, 'no word alone at its end for the name call'))
            return None
        return name, namecall.RATE, namecall.called(word, rate, gain_db)[None]

    def kiai(self):
        """The shouts in the order a move numbers them (shout n is the n-th; taken as Tekken 7's: short, medium,
        long, then the special ones), then the other lines the moves say (add_lines)."""
        return [c for size in 'sml' for c in self.kinds.get(('atk', size), [])] + self.kinds.get(('org', None), []) + \
            self.kinds.get(LINE, [])

    def add_lines(self, k):
        """The lines the moves of Tekken 8 moveset k say (played: its moves' voices, through the sound data asset)
        that are no clip of a kind here (Attack_Line_*, Charge, Laugh, Other_*, a kind bank 17 plays such as Yell)
        become clips of their own (LINE), in the order the moves first say them: shouts after the fighter's own
        (kiai). Its Rage Art's lines are left out (UNSAID)."""
        have = {c[0].lower() for clips in self.kinds.values() for c in clips}
        unsaid = re.compile(r'^Play_%s_(%s)_' % (re.escape(self.code), '|'.join(UNSAID)), re.I)
        names = []
        for bank, n in played(k):
            if bank == VOICE_BANK:
                events = [self.sound_ids.get(n)]
            elif isinstance(CATEGORIES.get(n), str):
                events = self.events_of(CATEGORIES[n])
            else:
                continue
            for event in events:
                if event and event.lower() not in have and not unsaid.match(event):
                    have.add(event.lower())
                    names.append(event)
        clips = [c for c in (self.clip(self.events.name(n) or n) for n in names) if c is not None]
        if clips:
            self.kinds[LINE] = self.kinds.get(LINE, []) + clips

    def events_of(self, kind):
        """The fighter's voice events of a line's kind ('Yell': Play_ZBR_Yell_001 ..), in name order."""
        rx = re.compile(r'^Play_%s_%s_\d+$' % (re.escape(self.code), kind), re.I)
        return sorted((e for e in self.sound_ids.values() if rx.match(e)), key=str.lower)

    def move_voices(self, values):
        """{(bank, number): [TTT2 voice values]}: what the converter plays for Tekken 8's voices (moveset.Converter
        .voices8). Bank 16 (VOICE_BANK): a sound id's event's voice; bank 17 (CATEGORY_BANK): the voices of a kind's
        clips (the converter takes them in turn). values: {clip name: TTT2 voice value} (convert.voice.voice_values:
        how the banks it builds play each clip)."""
        low = {name.lower(): v for name, v in values.items()}
        out = {}
        for sid, event in self.sound_ids.items():
            if event.lower() in low:
                out[(VOICE_BANK, sid)] = [low[event.lower()]]
        for n, kind in sorted(CATEGORIES.items()):
            if isinstance(kind, str):
                names = [e.lower() for e in self.events_of(kind)]
            else:
                names = [c[0].lower() for c in self.kinds.get(kind, [])]
            voices = [low[e] for e in names if e in low]
            if voices:
                out[(CATEGORY_BANK, n)] = voices
        return out

    def damage(self, sizes):
        """The damage voices of the sizes, in that order of preference."""
        return [c for size in sizes for c in self.kinds.get(('dmg', size), [])]

    def pick(self, kind, counter):
        """The next clip of a kind (round robin), falling back to the nearest size (Tekken 8 has no medium damage
        voice: a medium one is a short one)."""
        cat, size = kind
        order = [size] + [s for s in ('m', 's', 'l', None) if s != size] if cat in ('atk', 'dmg') else [size]
        for s in order:
            lst = self.kinds.get((cat, s))
            if lst:
                k = counter.get((cat, s), 0)
                counter[(cat, s)] = k + 1
                return lst[k % len(lst)]
        return None


def sounding(audio, rate, margins=LINE_MARGINS):
    """The samples (first, past the last) of int16 [channels, samples] without the silence before and after its sound
    beyond `margins` (seconds before, after); all silent: all of them."""
    loud = np.nonzero(np.abs(audio.astype(np.int32)).max(0) > SILENT)[0]
    if not len(loud):
        return 0, audio.shape[1]
    return (max(0, int(loud[0]) - int(round(margins[0] * rate))),
            min(audio.shape[1], int(loud[-1]) + 1 + int(round(margins[1] * rate))))


def trim(audio, rate, margins=LINE_MARGINS):
    """The part of int16 [channels, samples] that sounding() says; all silent: as it is."""
    start, end = sounding(audio, rate, margins)
    return audio[:, start:end] if (start, end) != (0, audio.shape[1]) else audio


def from_frame(audio, rate, margins=SELECT_MARGINS):
    """(audio, frames): a clip without the silence before and after its sound beyond the margins, as trim, but whole
    frames of the animation cut off before it: so many that what is left starts on a frame."""
    loud = np.nonzero(np.abs(audio.astype(np.int32)).max(0) > SILENT)[0]
    frames = max(0, int((loud[0] / rate - margins[0]) * SELECT_RATE + 1e-6)) if len(loud) else 0
    start = int(round(frames * rate / SELECT_RATE))
    return trim(audio[:, start:], rate, (audio.shape[1] / rate, margins[1])), frames


def select_start(store, code, event, skipped=None):
    """The time (s) in the fighter's select animation at which Tekken 8 starts `event`: where the section of the
    decision's sequence that plays it begins (the animation begins with the sequence). None when the sequence does not
    play it; 0 (noted in `skipped`) when it cannot be read: all the known ones play it from the start."""
    path = next(iter(store.find(SELECT_SEQUENCE % code)), SELECT_SEQUENCE % code)
    try:
        pkg = store.package(path)
        scene, starts = None, []
        for export in pkg.exports:
            if export.class_name == 'MovieScene':
                scene = uprops.read(pkg, export)[0]
            elif export.class_name == 'MovieSceneAkAudioEventSection':
                props = uprops.read(pkg, export)[0]
                if (props.get('Event') or '').rsplit('.', 1)[-1].lower() == event.lower():
                    starts.append(props['SectionRange']['LowerBound']['Value']['Value'])
        if not starts:
            return None
        rate = scene['TickResolution']
        first = scene['PlaybackRange']['LowerBound']['Value']['Value']
        return max(0, min(starts) - first) * rate.get('Denominator', 1) / rate['Numerator']
    except (KeyError, TypeError, ValueError, NotImplementedError, OSError, struct.error, zen.ParseError) as error:
        if skipped is not None:
            skipped.append((path, str(error) or 'not read'))
        return 0.0


def borrowed_ids(code, ids, others, has_event):
    """The fighter's {SoundID: event} with other fighters' sound data (others: [(their code, their {SoundID: event})])
    after his own: each of theirs his own event of the same name where he has one (has_event(name): the game has
    it), else theirs; his own ids stay his."""
    out = dict(ids)
    for other, theirs in others:
        mine = re.compile(r'^Play_%s_' % re.escape(other), re.I)
        for sid, event in theirs.items():
            own = mine.sub('Play_%s_' % code.upper(), event)
            out.setdefault(sid, own if own != event and has_event(own) else event)
    return out


def sound_data(store, code, skipped=None):
    """{SoundID: event name} of the fighter's sound data asset's SoundDataVoiceTone (the voices its moves play by
    sound id); {} (noted in `skipped`) when the installation has none it can read."""
    path = SOUND_DATA % (code.upper(), code.upper())
    try:
        pkg = store.package(path)
        props, _ = uprops.read(pkg, pkg.main_export())
    except (KeyError, ValueError, OSError, struct.error, zen.ParseError) as error:
        if skipped is not None:
            skipped.append((path, str(error) or 'not read'))
        return {}
    out = {}
    for tone in props.get('SoundDataVoiceTone') or []:
        event = tone.get('AudioEvent')
        if tone.get('SoundID') is not None and event:
            out[tone['SoundID']] = event.rsplit('.', 1)[-1]          # ('/Game/Sound/.../Play_X.Play_X')
    return out


def reached(k):
    """The moves of Tekken 8 moveset k in the order it reaches them from its alias slots through cancels, group cancels,
    transitions and the reactions of its hits; not from its round-start move (alias slot 0: TTT2 plays the donor's),
    the only way to its story scenes."""
    from ..convert import idmaps as M
    from ..movesets import REACTION_MOVE_FIELDS
    moves = k.tables['moves']
    seen, groups = {k.resolve_alias(0x8000 + ROUND_START)}, {}
    todo = collections.deque(k.resolve_alias(0x8000 + s) for s in range(len(k.aliases)) if s != ROUND_START)
    while todo:
        i = todo.popleft()
        if i is None or not 0 <= i < len(moves) or i in seen:
            continue
        seen.add(i)
        yield i
        mv = moves[i]
        todo.append(k.resolve_alias(mv['transition']) if mv.get('transition') is not None else None)
        for field in ('cancel', 'cancel2', 'cancel3', 'cancel4'):
            for c in M.cancels(k, mv.get(field)):
                if c['direction'] == M.GROUP:
                    if c['move_id'] not in groups:
                        groups[c['move_id']] = M.cancels(k, c['move_id'], 'group_cancels', M.GROUP_END)
                    todo += [k.resolve_alias(g['move_id']) for g in groups[c['move_id']]
                             if g['direction'] != M.GROUP_END]
                elif c['direction'] != M.LIST_END:
                    todo.append(k.resolve_alias(c['move_id']))
        for _, _, r in M.hitconds(k, mv.get('hit_condition')):
            if r is not None and r < len(k.tables['reactions']):
                todo += [k.resolve_alias(k.tables['reactions'][r][f]) for f in REACTION_MOVE_FIELDS
                         if k.tables['reactions'][r].get(f) is not None]


def property_rows(k, mv):
    """Move mv's rows of its extra, begin and end property lists."""
    rows = []
    for table, field, end in (('extra_move_properties', 'extraprops', lambda x: x['id'] == 0 and x['frame'] == 0),
                              ('move_begin_props', 'begin_props', lambda x: x['id'] == LIST_END),
                              ('move_end_props', 'end_props', lambda x: x['id'] == LIST_END)):
        if mv.get(field) is not None:
            rows += [x for _, x in k.iter_list(table, mv[field], end)]
    return rows


def played(k):
    """The voices [(bank, number)] the moves of Tekken 8 moveset k play (its sound properties of banks VOICE_BANK
    and CATEGORY_BANK), each once, in the order of the moves it reaches (reached). A line said against one fighter only
    (moveset.VERSUS8) or a kind's by a low chance (CHANCE8) is not: the converter leaves them out."""
    from ..convert import idmaps as M
    from ..convert.moveset import CHANCE8, VERSUS8
    out = []
    for i in reached(k):
        for x in property_rows(k, k.tables['moves'][i]):
            voice = (x['value'] & 0xFF, x.get('value3', 0) & 0xFFFFFF)
            if x['id'] not in SOUND_PROPERTIES or voice[0] not in (VOICE_BANK, CATEGORY_BANK) or voice in out:
                continue
            if x.get('req') and [c for c, _ in M.reqs(k, x['req'])] == [VERSUS8[0]] or \
                    voice[0] == CATEGORY_BANK and x.get('value2', 0) < CHANCE8:
                continue
            out.append(voice)
    return out


# the intro and win moves that play these lines (<code>_s00, <code>_w00: the fighter's SDA_BankChara<CODE> pairs
# their animations' keys with the events by these numbers)
POSE_EVENT = re.compile(r'^Play_([A-Za-z0-9]+)_(sta|win)_(\d+)$')


def pose_move(event):
    """The intro or win move ('zbr_s00', 'zbr_w01') whose line an event plays ('Play_zbr_sta_00', 'Play_zbr_win_01'),
    or None."""
    m = POSE_EVENT.match(event)
    if m is None:
        return None
    return '%s_%s%02d' % (m.group(1).lower(), 's' if m.group(2) == 'sta' else 'w', int(m.group(3)))
