#!/usr/bin/env python3
"""Neural Rendering (DLSS 5) for the game on RDNA 4, the AMD Radeon RX 9000 series (the launcher's Get Neural Rendering,
Settings > Display): the source of DLSSNR-AMD (a community project, MIT; not AMD's or NVIDIA's) downloaded and built with this PC's own tools, and the network's files
made by its own extractor from the player's nvngx_dlssnr.dll, all put into ~/.local/share/ttt2/dlss5 ($TTT2_DLSS5_DIR)
where the game finds them. Everything downloaded is checked against ttt2char/dlss5.lock.json. See ttt2char/dlss5.py.

    python3 tools/characters/get_dlss5.py --dll nvngx_dlssnr.dll [--progress] [--jobs N] [--folder DIR]
    python3 tools/characters/get_dlss5.py              # again, with the network's files that are there

--progress adds lines for the launcher: @step check|download|unpack|build|install|prepare <text>, @progress <done> <of>, @error
<text>, @done. SIGTERM (the launcher's Cancel) stops it and nothing in the data folder is changed. On Windows the
launcher runs it as a worker of its own (launcher/windows/setup_game.py get_dlss5), with the game's build tools.
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def main():
    sys.path.insert(0, HERE)
    from ttt2char import InputError, signals, dlss5
    signals.stop_on_signals()
    parser = argparse.ArgumentParser(description='Get Neural Rendering for the game on RDNA 4, the AMD Radeon RX 9000 series (DLSSNR-AMD, built here).')
    parser.add_argument('--dll', default=None, help='your nvngx_dlssnr.dll, version 310.9.16 or 310.8.0')
    parser.add_argument('--progress', action='store_true', help='progress lines for the launcher')
    parser.add_argument('--jobs', type=int, default=None, help='compiler jobs at once (default: every processor)')
    parser.add_argument('--folder', default=None, help='where the files go (default: %s)' % dlss5.folder())
    parser.add_argument('--game', default=None, help="the installed game's program: gets the graphics driver ready")
    parser.add_argument('--test-models', default=None, help=argparse.SUPPRESS)
    args = parser.parse_args()

    def progress(*words):
        if args.progress:
            print('@' + ' '.join(str(w) for w in words).replace('\n', ' '), flush=True)

    def log(text):
        print(text, flush=True)

    try:
        if os.name == 'nt':
            raise InputError('on Windows, use Get Neural Rendering in the launcher')
        kit = dlss5.linux_kit(args.jobs) if dlss5.supported() is None else None
        dlss5.get(args.dll, args.folder, kit=kit, log=log, progress=progress, test_models=args.test_models,
                  game=args.game)
    except (InputError, OSError) as error:
        progress('error', error)
        sys.exit('get_dlss5: %s' % error)
    progress('done')


if __name__ == '__main__':
    main()
