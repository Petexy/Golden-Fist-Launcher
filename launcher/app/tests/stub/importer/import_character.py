#!/usr/bin/env python3
"""Stub of tools/characters/import_character.py for the launcher's tests: the progress lines only. With
$TTT2_STUB_STATE (a JSON file) it also notes what it added or removed there, and the look a fighter with a 3DS look was
made with (the real one's rule: --3ds gives it unless --look tekken3), which the stub launcher.py status then says;
each run's arguments go on a line of $TTT2_STUB_STATE.log."""
import json
import os
import sys
import time


def main():
    args = sys.argv[1:]
    remove = bool(args) and args[0] == "--remove"
    # (The names: neither an option nor an option's value, as --outfits none or --tekken3 <path>.)
    valued = ("--outfits", "--game", "--tekken3", "--3ds", "--look", "--build-dir", "--config", "--cancel-file")
    rest = args[1:] if remove else args
    names = [a for i, a in enumerate(rest) if not a.startswith("--") and (i == 0 or rest[i - 1] not in valued)]
    names = names[: next((i for i, a in enumerate(names) if "/" in a), len(names))]
    option = lambda name: args[args.index(name) + 1] if name in args[:-1] else None
    look = "3ds" if option("--3ds") and option("--look") != "tekken3" else "tekken3"
    for i, name in enumerate(names):
        print("@step fighter %s %d %d" % (name, i + 1, len(names)), flush=True)
        time.sleep(float(os.environ.get("TTT2_STUB_STEP_SECONDS", "0.05")))
    print("@step shared", flush=True)
    state_file = os.environ.get("TTT2_STUB_STATE", "")
    state = {}
    if state_file and os.path.exists(state_file):
        with open(state_file, encoding="utf-8") as f:
            state = json.load(f)
    for name in names:
        print("@%s %s" % ("removed" if remove else "added", name), flush=True)
        state[name] = {"installed": not remove, "look": None if remove else look}
    if state_file:
        with open(state_file, "w", encoding="utf-8") as f:
            json.dump(state, f)
        with open(state_file + ".log", "a", encoding="utf-8") as f:   # (each run's arguments, one line each)
            f.write(" ".join(args) + "\n")
    print("@done", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
