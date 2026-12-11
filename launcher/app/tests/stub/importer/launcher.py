#!/usr/bin/env python3
"""Stub of tools/characters/launcher.py for the launcher's tests: answers from $TTT2_STUB_CASE (a golden case). With
$TTT2_STUB_STATE (what the stub import_character.py made or removed), status says those fighters as it left them, and a
fighter with a 3DS look ("look_update" in the case) gets its look and look_update as the real one's: his pack's look
against the look wanted (--look tekken3, else the 3DS look when --3ds is given and the case finds that image); with
$TTT2_STUB_STATE, a status asked without --3ds finds no 3DS image (none chosen). $TTT2_STUB_REEXPORT (names, with commas):
their update needs a game that cannot be used here. `file FILE` says what a stand-in file of fighters holds (the stub
import_character.py's, JSON: "fighters", and for tests "older": names an older version made, "cannot": a name's why,
"error": the file cannot be used at all)."""
import json
import os
import sys


def of_file(path, status):
    """What the real `launcher.py file` says, of a stand-in file."""
    answer = {"path": path, "error": None, "kind": None, "size": 0, "launcher": "0.10.0", "date": "2026-12-11",
              "free": 10 ** 11, "shared_room": 2 * 10 ** 8, "fighters": []}
    try:
        with open(path, encoding="utf-8") as f:
            told = json.load(f)
    except (OSError, ValueError) as e:
        return dict(answer, error="This is not a file of fighters: %s" % type(e).__name__, kind="not_ours")
    if told.get("error"):
        return dict(answer, error=told["error"], kind="damaged")
    here = {f["name"]: f for f in status.get("fighters", [])}
    for name in told["fighters"]:
        known = here.get(name, {})
        installed = bool(known.get("installed"))
        why = told.get("cannot", {}).get(name)
        older = name in told.get("older", [])
        answer["fighters"].append({
            "name": name, "display": known.get("display", name), "code": known.get("code", name[:3]), "size": 50 * 10 ** 6,
            "outfits": False, "can": not why, "kind": "place" if why else None, "why": why, "older": older,
            "without_subtitles": False, "stand_in": False, "installed": installed,
            "same": installed and not older, "better": not why and not installed})
    answer["size"] = 50 * 10 ** 6 * len(answer["fighters"])
    return answer


def main():
    what = sys.argv[1] if len(sys.argv) > 1 else ""
    case_file = os.environ.get("TTT2_STUB_CASE", "")
    case = {}
    if case_file:
        with open(case_file, encoding="utf-8") as f:
            case = json.load(f)
    if what == "status" and isinstance(case.get("status_fail"), str):
        print("Traceback (most recent call last):", file=sys.stderr)
        print(case["status_fail"], file=sys.stderr)
        return 1
    answer = case.get("status" if what == "file" else what)
    if answer is None:
        print(json.dumps({"error": "not in the fixture"}))
        return 1 if what == "main" else 0
    state_file = os.environ.get("TTT2_STUB_STATE", "")
    args = sys.argv[2:]
    option = lambda name: args[args.index(name) + 1] if name in args[:-1] else None
    # (Stateful, the 3DS image as the launcher gives it: none without --3ds, as the real one says once it is forgotten.)
    if what == "status" and state_file and answer.get("look3ds") and not option("--3ds"):
        answer["look3ds"] = dict(answer["look3ds"], found=False, path=None, kind="none",
                                 error="No 3DS game image chosen")
    if what in ("status", "file") and state_file and os.path.exists(state_file):
        with open(state_file, encoding="utf-8") as f:
            state = json.load(f)
        found = (answer.get("look3ds") or {}).get("found")
        wanted = "tekken3" if option("--look") == "tekken3" or not option("--3ds") else "3ds" if found else None
        for fighter in answer.get("fighters", []):
            made = state.get(fighter.get("name"))
            if made is None:
                continue
            fighter["installed"] = made["installed"]
            fighter["update"] = fighter["outdated"] = fighter["newer"] = False
            if "look_update" in fighter:
                fighter["look"] = made["look"]
                fighter["look_update"] = bool(made["installed"] and wanted and made["look"] != wanted)
                fighter["update"] = fighter["look_update"]
    if what in ("status", "file"):
        elsewhere = os.environ.get("TTT2_STUB_REEXPORT", "").split(",")
        for fighter in answer.get("fighters", []):
            fighter["reexport"] = bool(fighter["installed"]) and fighter["name"] in elsewhere
            fighter["game_here"] = fighter["name"] not in elsewhere
            if fighter["reexport"]:
                fighter["update"] = False
            fighter.setdefault("export", bool(fighter["installed"]))
            fighter.setdefault("export_error", None)
    if what == "file":
        answer = of_file(sys.argv[2], answer)
    print(json.dumps(answer))
    return 0


if __name__ == "__main__":
    sys.exit(main())
