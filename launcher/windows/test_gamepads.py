"""The Windows settings model for gamepad.ini and its SDL input tokens."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).parent))
import gamepads


class Gamepads(unittest.TestCase):
    def test_virtual_controller_coverage_and_defaults(self):
        self.assertEqual(len(gamepads.INPUTS), 25)
        self.assertEqual(len(gamepads.AXES), 4)
        self.assertEqual(gamepads.defaults()['buttons'][4:8],
                         ['button:y', 'button:a', 'button:x', 'button:b'])
        self.assertEqual(gamepads.defaults()['buttons'][19:21], ['button:leftstick', 'button:rightstick'])

    def test_profile_copy_does_not_change_default(self):
        profile = gamepads.defaults()
        custom = gamepads.copy_profile(profile)
        custom['buttons'][0] = 'button:a'
        self.assertEqual(profile['buttons'][0], 'button:dpup')

    def test_profiles_parse_and_roundtrip(self):
        text = gamepads.serialize({'default': gamepads.defaults(), 'profiles': {
            '03000000abcd': {**gamepads.defaults(), 'buttons': gamepads.defaults()['buttons'][:8] +
                             ['button:y'] + gamepads.defaults()['buttons'][9:]}}})
        parsed = gamepads.parse(text)
        self.assertEqual(parsed['profiles']['03000000abcd']['buttons'][8], 'button:y')
        self.assertNotIn('left_deadzone', text)
        self.assertNotIn('right_deadzone', text)
        self.assertEqual(gamepads.parse(gamepads.serialize(parsed))['profiles'], parsed['profiles'])

    def test_invalid_values_keep_defaults(self):
        parsed = gamepads.parse('[guid:1234]\nl = button:not-a-button\nleft_deadzone = 1.5\nbogus = a\n')
        profile = parsed['profiles']['1234']
        self.assertEqual(profile['buttons'][8], 'button:leftshoulder')
        self.assertNotIn('left_deadzone', profile)
        self.assertEqual(len(parsed['warnings']), 2)

    def test_unbound_values_persist_and_defaults_restore_them(self):
        profile = gamepads.defaults()
        gamepads.unbind(profile, 'face_right')
        gamepads.unbind(profile, 'left_x')
        self.assertEqual(profile['buttons'][7], 'unbound')
        self.assertEqual(profile['axes'][0], 'unbound')
        self.assertEqual(profile['buttons'][14:16], ['unbound', 'unbound'])
        config = {'default': gamepads.defaults(), 'profiles': {'03000000abcd': profile}}
        saved = gamepads.parse(gamepads.serialize(config))['profiles']['03000000abcd']
        self.assertEqual(saved['buttons'][7], 'unbound')
        self.assertEqual(saved['axes'][0], 'unbound')
        restored = gamepads.reset_profile(saved)
        self.assertEqual(restored, gamepads.defaults())
        self.assertEqual(restored['buttons'][4:8],
                         ['button:y', 'button:a', 'button:x', 'button:b'])
        self.assertNotIn('unbound', restored['buttons'] + restored['axes'])

    def test_custom_face_source_is_not_translated_again(self):
        parsed = gamepads.parse('[guid:03000000abcd]\nface_left = button:b\n')
        custom = parsed['profiles']['03000000abcd']
        self.assertEqual(custom['buttons'][4:8],
                         ['button:y', 'button:a', 'button:b', 'button:b'])
        self.assertEqual(gamepads.parse(gamepads.serialize(parsed))['profiles']['03000000abcd']
                         ['buttons'][6], 'button:b')

    def test_existing_gamepad_ini_layout_is_migrated(self):
        parsed = gamepads.parse('a = south\nl = left_shoulder\nzl = left_trigger\n'
                                'left_stick_left = left_stick_click\nright_stick_left = right_stick_click\n'
                                'right_x = rightx\n')
        profile = parsed['default']
        self.assertEqual(profile['buttons'][7], 'button:a')
        self.assertEqual(profile['buttons'][8], 'button:leftshoulder')
        self.assertEqual(profile['buttons'][10], 'trigger:lefttrigger')
        self.assertEqual(profile['buttons'][14], 'button:leftstick')
        self.assertEqual(profile['buttons'][23], 'button:rightstick')
        self.assertEqual(profile['axes'][2], 'rightx')


if __name__ == '__main__': unittest.main()
