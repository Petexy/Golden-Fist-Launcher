#!/usr/bin/env python3
"""Stub of tools/characters/import_character.py for the launcher's tests: the progress lines only, in the real one's
order: an add's fighters (each said added after it), then what they share (with how far it is); a remove's shared
step first, then the packs going; --only-shared that step alone, then the fighters named said added."""
import os
import sys
import time


def main():
    args = sys.argv[1:]
    remove = bool(args) and args[0] == "--remove"
    only_shared = "--only-shared" in args
    # (The names: neither an option nor an option's value, as --outfits none or --tekken3 <path>.)
    valued = ("--outfits", "--game", "--tekken3", "--3ds", "--build-dir", "--config", "--cancel-file")
    rest = args[1:] if remove else args
    names = [a for i, a in enumerate(rest) if not a.startswith("--") and (i == 0 or rest[i - 1] not in valued)]
    names = names[: next((i for i, a in enumerate(names) if "/" in a), len(names))]
    pause = float(os.environ.get("TTT2_STUB_STEP_SECONDS", "0.05"))

    def shared():
        print("@step shared", flush=True)
        for k in range(1, 4):
            time.sleep(pause / 3)
            print("@progress %d 3" % k, flush=True)
    if remove:
        shared()
        for name in names:
            print("@removed %s" % name, flush=True)
    elif only_shared:
        shared()
        for name in names:
            print("@added %s" % name, flush=True)
    else:
        for i, name in enumerate(names):
            print("@step fighter %s %d %d" % (name, i + 1, len(names)), flush=True)
            time.sleep(pause)
            print("@added %s" % name, flush=True)
        shared()
    print("@done", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
