"""Gamepad profiles (gamepad.ini) and a small SDL3 poller used by Settings."""
from pathlib import Path
import ctypes
import os
import re

INPUTS = [
    ('dpad_up', 'D-pad Up', 'button:dpup'), ('dpad_down', 'D-pad Down', 'button:dpdown'),
    ('dpad_left', 'D-pad Left', 'button:dpleft'), ('dpad_right', 'D-pad Right', 'button:dpright'),
    ('face_top', 'Face Top (X)', 'button:y'), ('face_bottom', 'Face Bottom (B)', 'button:a'),
    ('face_left', 'Face Left (Y)', 'button:x'), ('face_right', 'Face Right (A)', 'button:b'),
    ('l', 'L', 'button:leftshoulder'), ('r', 'R', 'button:rightshoulder'),
    ('zl', 'ZL', 'trigger:lefttrigger'), ('zr', 'ZR', 'trigger:righttrigger'),
    ('stick_up', 'Left Stick Up', 'axis:lefty-'), ('stick_down', 'Left Stick Down', 'axis:lefty+'),
    ('stick_left', 'Left Stick Left', 'axis:leftx-'), ('stick_right', 'Left Stick Right', 'axis:leftx+'),
    ('plus', 'Plus (+)', 'button:start'), ('minus', 'Minus (Select)', 'button:back'),
    ('home', 'Home', 'button:guide'), ('stick_left_click', 'Left Stick Click', 'button:leftstick'),
    ('stick_right_click', 'Right Stick Click', 'button:rightstick'),
    ('right_stick_up', 'Right Stick Up', 'axis:righty-'), ('right_stick_down', 'Right Stick Down', 'axis:righty+'),
    ('right_stick_left', 'Right Stick Left', 'axis:rightx-'), ('right_stick_right', 'Right Stick Right', 'axis:rightx+'),
]
AXES = [('left_x', 'Left Stick X', 'leftx'), ('left_y', 'Left Stick Y', 'lefty'),
        ('right_x', 'Right Stick X', 'rightx'), ('right_y', 'Right Stick Y', 'righty')]
BUTTON_NAMES = ['a', 'b', 'x', 'y', 'back', 'guide', 'start', 'leftstick', 'rightstick',
                'leftshoulder', 'rightshoulder', 'dpup', 'dpdown', 'dpleft', 'dpright', 'misc1', 'paddle1',
                'paddle2', 'paddle3', 'paddle4', 'touchpad', 'misc2', 'misc3', 'misc4', 'misc5', 'misc6']
AXIS_NAMES = ['leftx', 'lefty', 'rightx', 'righty', 'lefttrigger', 'righttrigger']
MAX_FILE = 64 * 1024


def defaults():
    return {'buttons': [row[2] for row in INPUTS], 'axes': [row[2] for row in AXES],
            'trigger_threshold': .5}


def copy_profile(profile):
    return {**profile, 'buttons': profile['buttons'][:], 'axes': profile['axes'][:]}


def reset_profile(profile):
    profile.clear()
    profile.update(defaults())
    return profile


def unbind(profile, input_id):
    """Clear one virtual input; clearing an analog axis also clears its stick direction inputs."""
    axis_ids = [row[0] for row in AXES]
    input_ids = [row[0] for row in INPUTS]
    if input_id in axis_ids:
        index = axis_ids.index(input_id)
        profile['axes'][index] = 'unbound'
        direction_groups = (('stick_left', 'stick_right'), ('stick_up', 'stick_down'),
                            ('right_stick_left', 'right_stick_right'), ('right_stick_up', 'right_stick_down'))
        pair = direction_groups[index]
        for input_name in pair:
            profile['buttons'][input_ids.index(input_name)] = 'unbound'
        return
    if input_id in input_ids:
        profile['buttons'][input_ids.index(input_id)] = 'unbound'


def legacy_input(key):
    aliases = {'a': 'face_right', 'b': 'face_bottom', 'x': 'face_top', 'y': 'face_left',
               'l3': 'stick_left_click', 'r3': 'stick_right_click',
               'left_stick_up': 'stick_up', 'left_stick_down': 'stick_down',
               'left_stick_left': 'stick_left', 'left_stick_right': 'stick_right'}
    return aliases.get(key, key)


def legacy_source(value):
    if value == 'unbound': return value
    aliases = {'left_trigger': 'trigger:lefttrigger', 'right_trigger': 'trigger:righttrigger',
               'left_shoulder': 'button:leftshoulder', 'right_shoulder': 'button:rightshoulder',
               'south': 'button:a', 'east': 'button:b', 'west': 'button:x', 'north': 'button:y',
               'left_stick_click': 'button:leftstick', 'right_stick_click': 'button:rightstick',
               'dpad_up': 'button:dpup', 'dpad_down': 'button:dpdown',
               'dpad_left': 'button:dpleft', 'dpad_right': 'button:dpright',
               'start': 'button:start', 'back': 'button:back', 'guide': 'button:guide'}
    if value in aliases: return aliases[value]
    match = re.fullmatch(r'(left_x|left_y|right_x|right_y)_(left|right|up|down)', value)
    if match:
        axis = match.group(1).replace('_', '')
        sign = '-' if match.group(2) in ('left', 'up') else '+'
        return 'axis:' + axis + sign
    return value if value.startswith(('button:', 'axis:', 'trigger:')) else 'button:' + value


def parse(text):
    config = {'default': defaults(), 'profiles': {}, 'warnings': []}
    current = config['default']
    input_ids = {row[0]: i for i, row in enumerate(INPUTS)}
    axis_ids = {row[0]: i for i, row in enumerate(AXES)}
    if text.startswith('\ufeff'): text = text[1:]
    for line_no, raw in enumerate(text.splitlines(), 1):
        line = raw.split('#', 1)[0].strip()
        if not line: continue
        if line.startswith('[') and line.endswith(']'):
            section = line[1:-1].strip().lower()
            if section == 'default': current = config['default']
            else:
                section = section.removeprefix('guid:')
                if not re.fullmatch(r'[0-9a-f]{1,64}', section):
                    config['warnings'].append('line %d: invalid profile id' % line_no)
                    current = config['default']
                else: current = config['profiles'].setdefault(section, copy_profile(config['default']))
            continue
        key, sep, value = line.partition('=')
        key, value = key.strip().lower(), value.strip().lower()
        if not sep:
            config['warnings'].append('line %d: expected name = value' % line_no); continue
        if key in ('right_stick_up', 'right_stick_down', 'right_stick_left', 'right_stick_right'):
            source = legacy_source(value)
            if source == 'unbound' or source.startswith(('button:', 'axis:', 'trigger:')):
                current['buttons'][input_ids[key]] = source
            else: config['warnings'].append('line %d: invalid source for %s' % (line_no, key))
            continue
        key = legacy_input(key)
        if key in input_ids:
            value = legacy_source(value)
            kind, _, name = value.partition(':')
            valid = (value == 'unbound' or (kind == 'button' and name in BUTTON_NAMES) or
                     (kind == 'trigger' and name in AXIS_NAMES) or
                     (kind == 'axis' and len(name) > 1 and name[-1] in '+-' and name[:-1] in AXIS_NAMES))
            if valid: current['buttons'][input_ids[key]] = value
            else: config['warnings'].append('line %d: invalid source for %s' % (line_no, key))
        elif key in axis_ids:
            if value == 'unbound' or value in AXIS_NAMES: current['axes'][axis_ids[key]] = value
            else: config['warnings'].append('line %d: invalid axis for %s' % (line_no, key))
        elif key in ('left_deadzone', 'right_deadzone'):
            continue
        elif key == 'trigger_threshold':
            try: number = float(value)
            except ValueError: number = -1
            if 0 <= number <= 1: current[key] = number
            else: config['warnings'].append('line %d: value must be from 0 to 1' % line_no)
        else: config['warnings'].append('line %d: unknown setting %s' % (line_no, key))
    return config


def serialize(config):
    out = ['# Written by Ultimate Launcher. Profiles are keyed by SDL gamepad GUID.']
    def write(section, profile):
        out.extend(['', '[%s]' % section])
        out.extend('%-18s = %s' % (row[0], profile['buttons'][i]) for i, row in enumerate(INPUTS))
        out.extend('%-18s = %s' % (row[0], profile['axes'][i]) for i, row in enumerate(AXES))
        out.append('%-18s = %.3f' % ('trigger_threshold', profile['trigger_threshold']))
    write('default', config['default'])
    for guid in sorted(config['profiles']): write('guid:' + guid, config['profiles'][guid])
    return '\n'.join(out) + '\n'


class SDLGamepads:
    """Poll SDL3's standardized gamepad controls from the installed game's SDL3.dll."""
    def __init__(self, library):
        self.library = library
        self.dll_dir = os.add_dll_directory(str(Path(library).parent)) if hasattr(os, 'add_dll_directory') else None
        self.sdl = ctypes.CDLL(str(library))
        self._bind('SDL_Init', ctypes.c_bool, [ctypes.c_uint32])
        self._bind('SDL_GetGamepads', ctypes.POINTER(ctypes.c_int32), [ctypes.POINTER(ctypes.c_int)])
        self._bind('SDL_free', None, [ctypes.c_void_p])
        self._bind('SDL_GetGamepadNameForID', ctypes.c_char_p, [ctypes.c_int32])
        class Guid(ctypes.Structure): _fields_ = [('data', ctypes.c_uint8 * 16)]
        self.Guid = Guid
        self._bind('SDL_GetGamepadGUIDForID', Guid, [ctypes.c_int32])
        self._bind('SDL_GUIDToString', None, [Guid, ctypes.c_char_p, ctypes.c_int])
        self._bind('SDL_OpenGamepad', ctypes.c_void_p, [ctypes.c_int32])
        self._bind('SDL_CloseGamepad', None, [ctypes.c_void_p])
        self._bind('SDL_GetGamepadButton', ctypes.c_bool, [ctypes.c_void_p, ctypes.c_int])
        self._bind('SDL_GetGamepadAxis', ctypes.c_int16, [ctypes.c_void_p, ctypes.c_int])
        self._bind('SDL_PumpEvents', None, [])
        self.open_pads = {}
        if not self.sdl.SDL_Init(0x00002000 | 0x00004000): raise OSError('SDL could not initialize gamepad input')

    def _bind(self, name, result, args):
        fn = getattr(self.sdl, name); fn.restype = result; fn.argtypes = args
        setattr(self, name, fn)

    def devices(self):
        self.SDL_PumpEvents()
        count = ctypes.c_int()
        ids = self.SDL_GetGamepads(ctypes.byref(count))
        result = []
        try:
            for i in range(count.value):
                instance = ids[i]
                name = (self.SDL_GetGamepadNameForID(instance) or b'Gamepad').decode('utf-8', 'replace')
                guid = ctypes.create_string_buffer(33)
                self.SDL_GUIDToString(self.SDL_GetGamepadGUIDForID(instance), guid, len(guid))
                result.append((instance, guid.value.decode('ascii').lower(), name))
        finally:
            if ids: self.SDL_free(ids)
        present = {item[0] for item in result}
        for instance in set(self.open_pads) - present:
            self.SDL_CloseGamepad(self.open_pads.pop(instance))
        return result

    def sample(self, instance):
        self.SDL_PumpEvents()
        pad = self.open_pads.get(instance)
        if not pad:
            pad = self.SDL_OpenGamepad(instance)
            if pad: self.open_pads[instance] = pad
        if not pad: return set(), {}
        buttons = {name for i, name in enumerate(BUTTON_NAMES) if self.SDL_GetGamepadButton(pad, i)}
        axes = {name: self.SDL_GetGamepadAxis(pad, i) / 32767.0 for i, name in enumerate(AXIS_NAMES)}
        return buttons, axes
