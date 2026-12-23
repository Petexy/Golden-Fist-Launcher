#!/usr/bin/env python3
"""Stub of tools/characters/get_dlss5.py for the launcher's tests: nothing downloaded or built. Its progress lines, then
what the real one leaves in $XDG_DATA_HOME/ttt2/dlss5 ($TTT2_DLSS5_DIR): stand-ins of a few bytes and dlss5.json with
their sizes. (No plugin sources lie beside this stub, so the launcher sees the files as an older launcher's: Update.)
$TTT2_STUB_DLSS5_FAIL=<text> makes it fail with "@error <text>" (exit 1); $TTT2_STUB_DLSS5_SECONDS: how long its build
takes; each run's arguments go on a line of $TTT2_STUB_DLSS5_LOG."""
import json
import os
import sys
import time

if os.environ.get('TTT2_STUB_DLSS5_LOG'):
    with open(os.environ['TTT2_STUB_DLSS5_LOG'], 'a') as f:
        f.write(' '.join(sys.argv[1:]) + '\n')
print('@step check Checking nvngx_dlssnr.dll', flush=True)
fail = os.environ.get('TTT2_STUB_DLSS5_FAIL')
if fail:
    print('@error ' + fail, flush=True)
    sys.exit('get_dlss5: ' + fail)
print('@step download Downloading the Neural Rendering engine for Radeon (DLSSNR-AMD)', flush=True)
print('@progress 5000000 10262583', flush=True)
print('@step build Building the Neural Rendering plugin with clang++', flush=True)
print('@progress 6 10', flush=True)
time.sleep(float(os.environ.get('TTT2_STUB_DLSS5_SECONDS') or 0))
folder = os.environ.get('TTT2_DLSS5_DIR') or os.path.join(
    os.environ.get('XDG_DATA_HOME') or os.path.expanduser('~/.local/share'), 'ttt2', 'dlss5')
files = []
for name in ('libttt2_nr.so', 'root/dlssnr-amd/shaders/shader-constants.txt', 'model/CC_SILVER_AARDWOLD.bin'):
    os.makedirs(os.path.dirname(os.path.join(folder, name)), exist_ok=True)
    with open(os.path.join(folder, name), 'w') as f:
        f.write('stub')
    files.append({'path': name, 'size': 4, 'sha256': '0' * 64})
with open(os.path.join(folder, 'dlss5.json'), 'w') as f:
    json.dump({'format': 1, 'interface': 5, 'recipe': 'stub', 'files': files}, f)
print('@done', flush=True)
