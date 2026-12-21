#!/usr/bin/env python3
"""Stub of tools/characters/get_fsr4.py for the launcher's tests: nothing downloaded or built. Its progress lines, then
what the real one leaves in $XDG_DATA_HOME/ttt2/fsr4 ($TTT2_FSR4_DIR): empty stand-ins for the library and AMD's two
DLLs, and bridge.ini with the SHA-256 of this stub's ttt2char/fsr4.lock.json (so the launcher sees them as its own).
$TTT2_STUB_FSR4_FAIL=<text> makes it fail with "@error <text>" (exit 1), as the real one does when a tool is missing."""
import hashlib
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
print("@step download Downloading ffx-vk-linux and AMD's FSR 4 files", flush=True)
print("@progress 20000000 40000000", flush=True)
fail = os.environ.get('TTT2_STUB_FSR4_FAIL')
if fail:
    print('@error ' + fail, flush=True)
    sys.exit('get_fsr4: ' + fail)
print('@step build Building ffx-vk-linux with clang++', flush=True)
print('@progress 99 99', flush=True)
folder = os.environ.get('TTT2_FSR4_DIR') or os.path.join(
    os.environ.get('XDG_DATA_HOME') or os.path.expanduser('~/.local/share'), 'ttt2', 'fsr4')
os.makedirs(folder, exist_ok=True)
for name in ('libffx_vk_linux.so', 'amd_fidelityfx_loader_vk.dll', 'amd_fidelityfx_upscaler_vk.dll'):
    open(os.path.join(folder, name), 'w').close()
with open(os.path.join(HERE, 'ttt2char', 'fsr4.lock.json'), 'rb') as f:
    lock = hashlib.sha256(f.read()).hexdigest()
with open(os.path.join(folder, 'bridge.ini'), 'w') as f:
    f.write('# the launcher tests\' stub\nbridge = libffx_vk_linux.so\nbridge_sha256 = %s\nlock = %s\n' % ('0' * 64, lock))
print('@done', flush=True)
