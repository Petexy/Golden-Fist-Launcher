#!/usr/bin/env python3
"""AMD's FSR 4 for the game on Linux (the launcher's Get FSR 4, Settings > Display > Upscaling): ffx-vk-linux (a
third-party MIT library that runs AMD's Windows FSR files in a Linux program) downloaded and built with this PC's
own tools, and AMD's two FidelityFX SDK 2.4.0 files with AMD's licence, every file checked against
ttt2char/fsr4.lock.json, all put into ~/.local/share/ttt2/fsr4 ($TTT2_FSR4_DIR) where the game finds them. See
ttt2char/fsr4.py.

    python3 tools/characters/get_fsr4.py [--progress] [--jobs N] [--folder DIR]

What the build needs and this PC lacks is named first, with the command that installs it, before anything is
downloaded. --progress adds lines for the launcher: @step download|unpack|build|install <text>, @progress <done>
<of>, @error <text>, @done. SIGTERM (the launcher's Cancel) stops it and nothing in the data folder is changed.
It ends with 0 when all is there, 3 when this PC lacks what the build needs, 4 when something could not be downloaded
and 1 on any other error (the game's OPTIONS tell those apart). x86-64 Linux only.
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    sys.path.insert(0, HERE)
    from ttt2char import InputError, signals, fsr4
    signals.stop_on_signals()
    parser = argparse.ArgumentParser(description="Get AMD's FSR 4 for the game on Linux (ffx-vk-linux, built here).")
    parser.add_argument('--progress', action='store_true', help='progress lines for the launcher')
    parser.add_argument('--jobs', type=int, default=None, help='compiler jobs at once (default: every processor)')
    parser.add_argument('--folder', default=None, help='where the files go (default: %s)' % fsr4.folder())
    args = parser.parse_args()

    def progress(*words):
        if args.progress:
            print('@' + ' '.join(str(w) for w in words).replace('\n', ' '), flush=True)

    def log(text):
        print(text, flush=True)

    try:
        fsr4.get(where=args.folder, log=log, progress=progress, jobs=args.jobs)
    except (InputError, OSError) as error:          # (OSError: the folders cannot be written, say)
        progress('error', error)
        print('get_fsr4: %s' % error, file=sys.stderr)
        sys.exit(3 if isinstance(error, fsr4.MissingTools) else 4 if isinstance(error, fsr4.NoDownload) else 1)
    progress('done')


if __name__ == '__main__':
    main()
