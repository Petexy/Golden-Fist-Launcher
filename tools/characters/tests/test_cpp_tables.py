"""The C++ file import's tables (launcher/fighters/generated/) are what tools/characters/cpp_tables.py writes from the
definitions and this Python's unicodedata now: a fighter added or changed without writing them again fails here."""
import os
import subprocess
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, '..', 'cpp_tables.py')


class CppTablesTest(unittest.TestCase):
    def test_definitions_current(self):
        sys.path.insert(0, os.path.join(HERE, '..'))
        import cpp_tables
        with open(os.path.join(cpp_tables.OUT, 'definitions.inc'), encoding='utf-8') as f:
            self.assertEqual(f.read(), cpp_tables.definitions(),
                             'run tools/characters/cpp_tables.py: launcher/fighters/generated/definitions.inc is old')

    def test_languages_current(self):
        sys.path.insert(0, os.path.join(HERE, '..'))
        import cpp_tables
        with open(os.path.join(cpp_tables.OUT, 'languages.inc'), encoding='utf-8') as f:
            self.assertEqual(f.read(), cpp_tables.languages(),
                             'run tools/characters/cpp_tables.py: launcher/fighters/generated/languages.inc is old')

    def test_unicode_tables_read(self):
        # (another Python's Unicode version writes other tables: only their form is checked here)
        sys.path.insert(0, os.path.join(HERE, '..'))
        import cpp_tables
        with open(os.path.join(cpp_tables.OUT, 'unicode.inc'), encoding='utf-8') as f:
            text = f.read()
        for name in ('kNotPrintable', 'kSpace', 'kControlFormatPrivateSurrogate', 'kCombining', 'kPlainForms'):
            self.assertIn('inline constexpr', text)
            self.assertIn(name, text)


if __name__ == '__main__':
    unittest.main()
