# Intended differences from the old launchers

What `launcher::model` shows differently from the old GTK app on purpose.
`model_test` applies I1-I19 to a GTK golden before comparing it (model_test.cpp,
`intended()`) and accepts W0-W8 between the Tk goldens' texts and the model's
Windows views (`kTkDifferences`); anything else that differs fails.

**The name**: the old launchers called themselves Ultimate Launcher. The
goldens (their texts and the release's file names) were changed to Golden Fist
Launcher with the rename of 2026-11-25, and "from an older Ultimate Launcher"
to "from an older version of the launcher": made again from the old launchers,
they differ in just that.

## Linux (compared with the GTK goldens)

- **I1 Settings is always reachable**. The old app had the
  settings button only once the game was installed; the model puts it beside
  Install and Resume too, because Settings now also has the launcher's own
  section.
- **I2 The launcher's own settings**: a section "Golden Fist
  Launcher" after Keyboard with Language (System by default: the system's when
  the launcher has it, else English), Sounds (on by default), Reduce motion and
  Text size (100 %, 125 %, 150 %).
- **I3 Play reads display.ini when it is pressed.** The old app used what
  Settings had last read, so "Prepare shaders before playing" set by hand (or
  before Settings was opened since the launcher started) was missed. The model
  reads the file at Play: the play-shaders case prepares the shaders first,
  where the old app started the game at once.
- **I4 A cancelled removal says calmly what really happened**: "Removing
  cancelled" / "Nothing was removed: every character is as it was." (no
  "@removed" line before the stop: a remove makes what the others share
  first, nearly all of its time), or which were removed ("Removed before it
  stopped: Kazumi Mishima. The others are kept.") instead of the signal ("It
  was stopped: Terminated (code 143, see Details)").
- **I5 New ids** (everything that can be activated has one): the header's
  `refresh`, the task panel's `details`, and the uninstall dialog's
  `uninstall-saves`, `uninstall-characters`, `uninstall-cancel` and
  `uninstall-confirm`. The old app's elements had no id there; the comparison
  ignores these ids where the golden has none.

- **I6 "Prepare shaders before playing" is on by default**: where the case's
  display.ini does not say, the golden's switch is on.
- **I7 Home's UPDATE** (players found the separate updates confusing): when
  anything can be brought up to date (a newer launcher that updates itself,
  the game program, characters made by an older importer), one Update
  (`update-everything`, the suggested item) does all of it in order: the
  launcher, then the game program, then the characters. Play stays as an
  ordinary item (none while the game is older than this launcher can run),
  and the game program's own Update is not offered beside it. The launcher's
  notice says "Update on Home gets it first, then brings the game program and
  the fighters up to date." in place of "Update replaces this AppImage with it
  and opens it." Its Update (`notice-update`) still updates only the launcher;
  Home draws it no button while UPDATE includes it. The comparison takes the
  model's UPDATE element as it is (units.cpp `update_all` checks its parts).
- **I8 Add All Owned for every game** (one button that adds them all): Fighters
  has `add-all-owned:all`, which adds every character that can be added now
  from the games that can be used: each game's own and the DLC characters the
  Steam account owns, in one import. The old apps had an Add All per game and
  one Add All Owned for Tekken 7's DLC only. The comparison takes the model's
  element as it is (units.cpp `add_all_everything` checks what it adds).

- **I9 A Game section in Settings** (players asked to be called by their own
  name, and for the game's other languages): first, before the display
  section (which is now called Display, as its tab), with Player name
  (`player-name`, an entry: the name the game shows instead of Player, kept in
  game.ini beside display.ini; empty, the game's own), Language (`language`,
  a list of the game's languages by their English names, kept in game.ini
  too), Transform instead of tagging (`tag-transforms`, a switch, off without
  a line of game.ini's: Jin's teams) and Input delay, moved there from the display section (the same
  switch and words, still in display.ini). display.ini's notes are said there
  too. No case has a game.ini, so the entry is empty and the language
  English.
- **I10 What the added characters share says how far it is**: while it is
  made again (an add's or update's last step, a remove's first) the task's
  line has its "x of y" before the percent ("Updating what the added
  characters share · 2 of 2 · 95%"), and a remove's bar moves through it
  (most of the bar) instead of jumping to 95 % and waiting there. An add's
  or update's bar gives it the share of the time it takes (about as long as
  0.6 of a fighter's pack): with one fighter it starts at 62 %, not 95 %.
- **I11 A cancelled add or update says what really happened**, as a cancelled
  removal does: "Adding cancelled" / "Nothing was added: every character is
  as it was." (the goldens' cancels came before any "@added" line), or which
  were made before the stop ("Made before it stopped: Kazumi Mishima. The
  others were not added."; an update's "Made again before it stopped: ...")
  instead of "The characters added before stay." (and "The characters updated
  before stay updated, the others as they were.").
- **I12 Remove is refused while the importer cannot read the installed game**,
  as Update is (removing makes what the other characters share again from
  the game): the game-unreadable case's Remove and Remove All are dimmed and
  say why. Remove also asks first ("Remove Lucky Chloe?", Keep focused and
  Escape's): the replay answers that question as the launcher's own test
  action does, so the dumps after it are the old ones.
- **I13 Tekken 3's disc image is named** where the characters' sources are:
  "Install the game first: the characters are made from it and from your
  Tekken 7, Tekken 8 or Tekken 3 disc image." (and Set up ... on Windows).
- **I14 Fighters in a file** (to have them on a computer without Tekken 7 or
  8): Import from a File (`import-file`, also while the launcher cannot tell
  what the PC has) and Export to a File (`export-file`) after Add All Owned.
  The comparison takes the model's elements as they are (units.cpp
  `fighters_in_a_file` checks what they do).

- **I15 Display's Picture** (the game's picture on a screen that is not 16:9):
  after Resolution, "Picture" with Fill the screen (display.ini's default) or
  16:9 (`picture`).
- **I16 Display's Added fighters' detail** (added fighters drawn without the
  vertices that can go within 1 mm of their shape, for phones whose graphics chip is the limit): after Extra frames,
  "Added fighters' detail" with Reduced, Standard (display.ini's default) or
  Improved, the sharper models their packs may hold (`fighter-detail`).
- **I17 Settings > Game's On-screen gamepad** (buttons drawn over the game,
  to play by touch): after Input delay, "On-screen gamepad" with Automatic,
  Always or Off (game.ini's `touch_gamepad`; without it Off on a computer,
  Automatic on Android) (`touch-gamepad`).
- **I18 Display's Deep snow** (Arctic Dream's deep snow, which the fighters
  push through): after Added fighters' detail, "Deep snow", a switch, on
  (display.ini's `deep_snow`; without it on on a computer, off on Android)
  (`deep-snow`).

- **I19 Display's Upscaling and Upscale to** (the game draws at Resolution's
  size and AMD's FSR makes the picture at a larger one): after Resolution,
  "Upscaling" with Off (display.ini's default), FSR 3 and, where the launcher
  offers it (Caps::fsr4: Windows and Linux on x86-64), FSR 4 (`upscaler`),
  its note saying what FSR 4 needs (on Linux: AMD's files through
  ffx-vk-linux, which Get FSR 4 downloads and builds; with FSR 4 chosen a
  "Get FSR 4" button row follows, `get-fsr4`: no case chooses it); then
  "Upscale to" with Automatic (the default) and only the targets at least
  Resolution's size (`upscale-to`), greyed with the reason "Upscaling is
  off." while it is off. Its note names the one display's automatic size.
- **I20 Display's Extra frames** (how the frames above the game's 60 are
  made): after Frame rate, "Extra frames" with Drawn (display.ini's default)
  or Generated (`extra-frames`), greyed with the reason "At 60 fps
  there are no extra frames." at 60 fps. Its notes say what the one chosen
  gives and costs.
- **I21 Display's Frame rate**: 60 (display.ini's default), 120, 180 or 240
  fps (`frame-rate`) in place of the "120 fps" switch (`interpolation`), which
  was on. The recording `04-frame-rate-60` is the old app's with the switch
  turned off.
- **I22 Display's Sharpening** (the upscaler's own): after Upscale to,
  "Sharpening" with Off, 25 %, 50 % (display.ini's default), 75 % and 100 %
  (`sharpness`), greyed with Upscale to's reason.
- **I23 Display's Neural Rendering** (x86-64): after Sharpening,
  "Neural Rendering (DLSS 5)", a switch,
  off (display.ini's `dlss5`), with what it needs and whose work it is
  (`dlss5`). Greyed until the installed game has said that this PC can run it
  (no case's game answers) and Get Neural Rendering has made its files (`get-dlss5`, a
  button row under it; `remove-dlss5` under that while the files are there: in
  no case, nor `remove-fsr4`, the same for Get FSR 4's).
- **I24 Display's Ray tracing** (x86-64): between Sharpening and Neural
  Rendering, "Ray tracing" with Off (display.ini's `ray_tracing`), Low and High
  (`ray-tracing`), with where it was tested. Greyed until the installed game
  has said that this PC's card can (no case's game answers).
- **I25 Display's 3D Fighters on Select** (the fighters picked on the select
  screen stand there as models): after Deep snow, "3D Fighters on Select", a
  switch, on (display.ini's `select_models`) (`select-models`).

Not seen in the goldens but also changed on purpose: every item that cannot
be used now keeps a reason (`describe.why`) instead of only being
greyed out, and nothing is said only in a tooltip (the blue side shows the
focused item's `describe` block).

## Windows (compared with the Tk goldens' texts)

The rules in `kTkDifferences` (model_test.cpp) name these:

- **W0 Tk's layout, not its words**: the "Game" title above the game card and
  the shoulder buttons' glyphs (L, R, ZL, ZR) beside their keycaps.
- **I2** as above: the launcher's own settings.
- **W1 Display defaults are the game's**: no display.ini means windowed, Auto,
  60 fps (the runtime's `display::Settings`). Tk assumed fullscreen.
- **W2 Saving errors use Linux's words**: "The display settings cannot be
  saved: <why>" and "The keys cannot be saved: <why>", where Tk said "Cannot
  save: <why>" and "Cannot save the keys: <why>".
- **W3 Task results use Linux's titles** for what both do: "Adding Kazumi
  Mishima failed" where Tk said "Could not add Kazumi Mishima"; Windows-only
  tasks (Set Up Game, Build, Install, Update installed, the launcher's files)
  keep Tk's texts.
- **W4 Folders are chosen, not typed**: each folder row has Browse
  (`folder:<key>`) and shows the folder, no text entry.
- **W5 Every sentence is the model's**: `main.py --query` answers facts
  and codes only; only a worker's `@error` lines carry Python's words.
- **W6 Linux's words where Tk's had drifted, or Tk said nothing**: the
  resolution's Automatic note, the notes on a keyboard.ini or display.ini
  that cannot be used as it is, Steam and DLC ownership ("Your Steam account
  owns 2 of them: only those can be added.", what is not known and why),
  Tekken 7 or 8 not installed, Steam needed by both games, the importer that
  cannot read the game, the outfits warning Tk added.
- **W7 Linux's rules where Tk's had drifted**: a DLC fighter the account does
  not own shows Not owned with no Add (Tk: a greyed Add); the DLC list's count
  and "2 of 3 owned"; the update offer for characters made by an older
  version also while they cannot be updated now (it says why); Tekken 8's
  stand-in moves, packs made by another version (Remove, Remove All).
- **I7** as above: Home's UPDATE, and the notice's sentence ("Update
  replaces this launcher with it and opens it." on Windows).
- **I8** as above: Add All Owned for every game.
- **I14** as above: Import from a File and Export to a File.
- **I9** as above: Settings' Game section with Player name and Language;
  the display section called Display.
- **I15** as above: Display's Picture.
- **I16** as above: Display's Added fighters' detail.
- **I17** as above: Settings > Game's On-screen gamepad.
- **I18** as above: Display's Deep snow.
- **I19** as above: Display's Upscaling (FSR 4 offered, with what it needs)
  and Upscale to.
- **I20**, **I21**, **I22** as above: Display's Extra frames, Frame rate and
  Sharpening; Performance's text says "at 60 fps".
- **I23** as above: Display's Neural Rendering (DLSS 5), with "Experimental on Windows".
- **I24** as above: Display's Ray tracing, marked Experimental.
- **I25** as above: Display's 3D Fighters on Select.
- **W8 Linux's sentence with Windows' action**: "Set up the game first: the
  characters are made from it and from your Tekken 7, Tekken 8 or Tekken 3
  disc image." (Tk: "Set up the game first: characters are made from it.").

Where the game is built differs, so Windows keeps Tk's words there: an update
of the game "builds it again on this PC from your game", its builds shown as
"0.8.0 (1cab8c6)", and no update offered for a game whose build is not
recorded (Tk's rule: many games from before the record).
