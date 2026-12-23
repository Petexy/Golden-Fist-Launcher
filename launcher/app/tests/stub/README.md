Stand-ins for the launcher's programs in its tests (never the real ones: the real importer can start Tekken
hidden through Steam, the real builder takes 16 GB and an hour):

- importer/launcher.py answers `status`, `owned` and `main` from a case of launcher/model/tests/golden
  ($TTT2_STUB_CASE, its "status", "owned" and "main" objects as the real script prints them);
- importer/import_character.py prints the progress lines of adding or removing characters ($TTT2_STUB_STEP_SECONDS
  apart, default 0.05) in the real one's order, a fighter's step with its parts ("@progress 2 6 pictures"); it takes
  the real one's options (--tekken3, --3ds, --look ...); $TTT2_STUB_IMPORT_FAIL=<text> makes it fail at once with
  "@error <text>" (exit 1), as the real one does when it cannot read the installed game;
- with $TTT2_STUB_STATE (a JSON file), import_character.py notes there whom it added or removed and the look a fighter
  with a 3DS look got (--3ds unless --look tekken3), and launcher.py's status says them so, with that fighter's
  look_update against the look wanted (--look, --3ds) as the real one does; each run's arguments, a failed one's too,
  go on a line of $TTT2_STUB_STATE.log;
- fighters in a file: import_character.py --export FILE (or a folder) writes a small JSON file instead of the packs,
  with the real one's progress lines and "@folder"; --import FILE takes one; launcher.py file FILE says what is in it.
  A test writes such a file by hand: {"fighters": [names], "older": [names], "cannot": {name: why}}, or {"error": why}
  for one that cannot be used at all;
- $TTT2_STUB_REEXPORT=<name>,<name>: launcher.py's status says these added fighters need a new export (their game
  cannot be used on this computer);
- kit/bin/ttt2-build prints the builder's steps (@step / @progress) for `install GAME FOLDER` and `update FOLDER`,
  $TTT2_STUB_STEP_SECONDS apart (default 0.05), and makes an install the launcher finds: the folder's marker, its
  build record, the user's install record and a game program (a script writing $TTT2_STUB_MARKER when started);
  $TTT2_STUB_FAIL=<step> stops it there with an error, signal:<step> kills it there (SIGKILL: code 137);
  $TTT2_STUB_PIDFILE gets its process id, $TTT2_STUB_ENV_FILE its environment;
- kit/VERSION is the kit version the stub builder records.
- importer/get_fsr4.py prints Get FSR 4's progress lines and leaves what the real one does in the data folder's fsr4
  (empty stand-ins and bridge.ini naming importer/ttt2char/fsr4.lock.json's SHA-256); $TTT2_STUB_FSR4_FAIL=<text>
  makes it fail with "@error <text>".
- importer/get_dlss5.py prints Get Neural Rendering's progress lines and leaves stand-ins of its files in the data folder's dlss5;
  $TTT2_STUB_DLSS5_FAIL=<text> makes it fail with "@error <text>", $TTT2_STUB_DLSS5_SECONDS makes its build last,
  $TTT2_STUB_DLSS5_LOG gets each run's arguments. A test's stub game answers --dlss5-check with $TTT2_STUB_DLSS5.
