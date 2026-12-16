#!/usr/bin/env python3
"""Writes the tables the C++ file import (launcher/fighters/, for the launcher where there is no Python: Android) takes
from the importer's Python, so that both say the same:

    launcher/fighters/generated/definitions.inc   each fighter's definition as an import from a file needs it
                                                  (ttt2char/characters: code, names, donor, game, revision, ART), and
                                                  what launcher.py status says of them on a device without their games
                                                  (the Steam DLC that has them, their outfits, a Tekken 8 moveset of
                                                  their own, the 3DS game of another look)
    launcher/fighters/generated/languages.inc     the languages an import reads subtitles in (source.py)
    launcher/fighters/generated/unicode.inc       the Unicode properties the importer's checks and texts use, as this
                                                  Python's unicodedata has them (str.isprintable, str.isspace, the
                                                  categories Cc Cf Co Cs, combining marks, NFKD without them)

    python3 tools/characters/cpp_tables.py            write them
    python3 tools/characters/cpp_tables.py --check    exit 1 when they are not what this writes (tests/test_cpp_tables.py)

Nothing of any game is in them: the definitions are this repository's own (names of the games' objects, numbers we
measured), the Unicode tables the Unicode Character Database's.
"""
import argparse
import os
import sys
import unicodedata

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..', '..'))
OUT = os.path.join(ROOT, 'launcher', 'fighters', 'generated')
HEAD = '// Written by tools/characters/cpp_tables.py from %s: do not edit (run it again).\n'


def _c(text):
    """A C++ string literal of `text` (UTF-8, escaped)."""
    out = []
    for b in text.encode('utf-8'):
        ch = chr(b)
        if ch in '"\\':
            out.append('\\' + ch)
        elif 32 <= b < 127:
            out.append(ch)
        else:
            out.append('\\%03o' % b)
    return '"%s"' % ''.join(out)


def _num(v):
    return repr(float(v))


def definitions():
    sys.path.insert(0, HERE)
    from ttt2char import pack
    from ttt2char.characters import CHARACTERS, definition, game_of
    from ttt2char.tekken7 import autodump
    from ttt2char.tekken8 import autodump as dump8
    lines = [HEAD % 'ttt2char/characters', '// {name, code, NAME, SHORT_NAME, donor, game, revision, bust, body, select, '
             'name picture, sex, joined name call, Steam DLC app (0: none), outfits, own Tekken 8 moveset, 3DS look\'s '
             'game}\n']
    for name in CHARACTERS:
        d = definition(name)
        art = d.ART

        def picture(kind):
            if kind not in art:
                return '{"", 0.0, 0.0, 0.0}'
            path, (x, y, c) = art[kind]
            return '{%s, %s, %s, %s}' % (_c(path), _num(x), _num(y), _num(c))
        short = getattr(d, 'SHORT_NAME', d.NAME.split()[0].upper())
        game = game_of(d)
        # (launcher.py status: 'dlc', 'outfits', importer.converts_tekken8, 'look')
        dlc = (dump8.DLC.get(d.TEKKEN8_ID) if game == 'tekken8' else None if game == 'tekken3'
               else autodump.DLC.get(d.TEKKEN7_ID))
        look = getattr(d, 'LOOK_3DS', None)
        lines.append('{%s, %s, %s, %s, %s, %s, %d, %s, %s, %s, %s, %s, %s, %d, %d, %s, %s},\n' % (
            _c(name), _c(d.CODE), _c(d.NAME), _c(short), _c(d.DONOR), _c(game), pack.revision(d),
            picture('bust'), picture('body'), picture('select'), _c(art['name']), _c(d.SEX),
            'true' if getattr(d, 'NAME_CALL_JOIN', None) else 'false', dlc or 0, len(getattr(d, 'PRESETS', ())),
            'true' if getattr(d, 'MOVESET_SOURCE', None) == 'tekken8' else 'false',
            'nullptr' if not look else _c(look.get('game') or '')))
    return ''.join(lines)


def languages():
    sys.path.insert(0, HERE)
    from ttt2char import source
    return (HEAD % 'ttt2char/source.py' +
            '// source.SUBTITLE_LANGUAGES, and Tekken7Source.OWN_LANGUAGES (ours: made without the game)\n'
            'inline constexpr const char* kSubtitleLanguages[] = {%s};\n'
            'inline constexpr const char* kTekken7OwnLanguages[] = {%s};\n'
            % (', '.join(map(_c, source.SUBTITLE_LANGUAGES)), ', '.join(map(_c, source.Tekken7Source.OWN_LANGUAGES))))


def _ranges(test, top=0x110000):
    out, start = [], None
    for cp in range(top + 1):
        on = cp < top and test(cp)
        if on and start is None:
            start = cp
        elif not on and start is not None:
            out.append((start, cp - 1))
            start = None
    return out


def _range_table(name, ranges):
    body = ''.join('{0x%X, 0x%X},%s' % (a, b, '\n' if i % 6 == 5 else ' ') for i, (a, b) in enumerate(ranges))
    return 'inline constexpr CodeRange %s[] = {\n%s\n};\n' % (name, body.rstrip())


def unicode_tables():
    # (surrogates: Python's str holds them, unicodedata gives them Cs)
    out = [HEAD % ('unicodedata %s' % unicodedata.unidata_version)]
    out.append('inline constexpr const char kUnicodeVersion[] = "%s";\n' % unicodedata.unidata_version)
    out.append(_range_table('kNotPrintable', _ranges(lambda cp: not chr(cp).isprintable())))
    out.append(_range_table('kSpace', _ranges(lambda cp: chr(cp).isspace())))
    out.append(_range_table('kControlFormatPrivateSurrogate',
                            _ranges(lambda cp: unicodedata.category(chr(cp)) in ('Cc', 'Cf', 'Co', 'Cs'), 0x10000)))
    out.append(_range_table('kCombining', _ranges(lambda cp: unicodedata.combining(chr(cp)) != 0)))
    # NFKD without combining marks, of the BMP's characters where it is another text (Hangul syllables are
    # decomposed by their rule: unicode.cpp)
    plain = []
    for cp in range(0x10000):
        ch = chr(cp)
        if 0xAC00 <= cp <= 0xD7A3 or unicodedata.category(ch) == 'Cs':
            continue
        p = ''.join(c for c in unicodedata.normalize('NFKD', ch) if not unicodedata.combining(c))
        if p != ch:
            plain.append((cp, p))
    rows = []
    for i, (cp, p) in enumerate(plain):
        rows.append('{0x%X, %s},%s' % (cp, _c(p), '\n' if i % 4 == 3 else ' '))
    out.append('struct PlainForm {\n    char32_t code;\n    const char* plain;\n};\n'
               'inline constexpr PlainForm kPlainForms[] = {\n%s\n};\n' % ''.join(rows).rstrip())
    return ''.join(out)


FILES = {'definitions.inc': definitions, 'languages.inc': languages, 'unicode.inc': unicode_tables}


def main():
    parser = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    parser.add_argument('--check', action='store_true', help='only check that they are up to date')
    args = parser.parse_args()
    stale = []
    for name, make in FILES.items():
        path = os.path.join(OUT, name)
        text = make()
        try:
            with open(path, encoding='utf-8') as f:
                same = f.read() == text
        except OSError:
            same = False
        if same:
            continue
        if args.check:
            stale.append(name)
            continue
        os.makedirs(OUT, exist_ok=True)
        with open(path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
        print('wrote %s' % path)
    if stale:
        sys.exit('not up to date (run tools/characters/cpp_tables.py): %s' % ', '.join(stale))


if __name__ == '__main__':
    main()
