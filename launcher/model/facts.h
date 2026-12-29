#pragma once

// Everything the launcher knows, as plain data: the model's input. The
// backends fill it (Linux: launcher/core directly; Windows: `main.py --query`
// answers, which are facts only, never sentences: see WindowsState), the
// controllers keep it up to date, and the view builders (views.h) read it to
// say what the player sees. Nothing here draws, starts a process or reads a
// file.

#include "i18n.h"
#include "command.h"
#include "display.h"
#include "keymap.h"
#include "made_files.h"
#include "paths.h"
#include "release.h"
#include "status.h"
#include "system.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace launcher::model {

// Every text a player reads goes through these (i18n.h).
using i18n::tr;
using i18n::trn;


// ---------------------------------------------------------------- the OS

// The tasks the launcher runs, one at a time. Linux's and Windows' share
// what both do (kImport, kRemove, kShaders, kUpdate: the game program built
// again, Windows' "upgrade" worker); the rest exists on one OS only.
enum class TaskKind {
    kInstall,         // Linux: ttt2-build install (after the preflight)
    kUpdate,          // the game program built again (Linux ttt2-build update, Windows worker "upgrade")
    kImport,          // characters added or updated
    kRemove,          // characters removed
    kExportFile,      // added fighters written into a file, for another computer of the player's
    kFileImport,      // fighters taken from such a file
    kUninstall,       // Linux: in-process, no Cancel
    kLauncherUpdate,  // the launcher's own update (AppImage, or the Windows worker "launcher")
    kLauncherFiles,   // Windows: a test build's files from its branch (worker "files")
    kPackages,        // Linux: numpy and Pillow downloaded
    kShaders,         // the game's --precompile before Play
    kSetup,           // Windows: Set Up Game (worker "setup")
    kBuild,           // Windows: More > Build / Rebuild
    kInstallSource,   // Windows: More > Install from Wii U Source (worker "install")
    kUpdateInstalled, // Windows: More > Update Installed Game (worker "update")
    kBootstrap,       // Windows: the first start's "Getting the launcher ready"
    kFsr4,            // Linux x86-64: Settings > Display > Upscaling's Get FSR 4 (get_fsr4.py)
    kDlss5,           // Settings > Display's Get Neural Rendering (Linux get_dlss5.py, Windows worker "dlss5")
    kRemoveDlss5,     // ... its Remove Neural Rendering (remove_made(), in-process, no Cancel)
    kRemoveFsr4,      // Linux x86-64: ... its Remove FSR 4 (the same)
    kRefusal,         // no task: a refusal shown in the task panel (as a failed one)
};
const char* task_kind_name(TaskKind kind); // "install", ... (the Windows worker's name where there is one)

// What closing the window does while a task runs.
enum class ClosePolicy {
    kAskStopAndQuit, // Linux: "Stop and quit?" (an uninstall or a stopping task: the window closes once it ends)
    kRefuse,         // Windows: "Task running" (cleaning up and logging must finish), except while the new
                     // launcher opens after an update
};

// What exists on this OS: the views show only what the caps allow; the
// rules are the same on both.
struct Caps {
    bool windows = false;
    // Linux: Install… (choosers) + the preflight checks + Resume of an unfinished install + Installing.
    bool install_flow = false;
    // Windows: Set Up Game… (choosers + its confirmation), Set Up Again… in More.
    bool setup_game = false;
    bool uninstall = false;          // Linux: Uninstall… and its dialog
    bool more_menu = false;          // Windows: More (Build / Rebuild, Install from Wii U Source, ... logs)
    bool folders = false;            // Windows: Settings > Folders
    bool performance_preset = false; // Windows: Settings > Game > Performance "Use"
    bool task_log_file = false;      // Windows: the task panel's Open Log (a log file per task)
    // Linux: the Missing row (gamescope, pactl, MinGW, a C compiler, numpy/Pillow with Download and the
    // package manager's command). Windows: the worker fetches numpy/Pillow/compiler itself; nothing listed.
    bool prerequisites_listed = false;
    bool packages_download = false; // Linux: Download of numpy and Pillow (get_python_packages.py)
    bool game_error_report = false; // Linux: "The game stopped with an error (exit code N)..." (Windows: the log)
    bool game_outside = false;      // Linux: a game started outside the launcher is seen (/proc)
    bool branch_updates = false;    // Windows: a test build's files from its branch ("Newer changes are on X")
    // Fighters > "Import fighters from a file" stands first, and what Tekken 7 and 8 from Steam would need is not
    // listed as missing while neither is there (ARM64, where they are seldom there; every other way stays).
    bool file_first = false;
    // Settings > Display's Upscaling offers FSR 4 (AMD's own upscaler, from AMD's files: Windows' Set Up Game and
    // Update download them; on Linux, x86-64 only, Get FSR 4 does, with the ffx-vk-linux library that runs them there).
    // The game uses FSR 3 wherever FSR 4 cannot run.
    bool fsr4 = false;
    // Upscaling offers FSR 3: every computer (a phone's game has none).
    bool fsr3 = true;
    // Upscaling offers Snapdragon GSR 1: ARM64 Linux (handhelds) and phones. The game has it everywhere, but a PC's
    // graphics card has the time for FSR (display.ini's `upscaler = gsr1` or `gsr2` chooses it there).
    bool gsr = false;
    UpscalersOffered upscalers() const { return {gsr, fsr3, fsr4}; }
    // Linux x86-64: Upscaling's Get FSR 4 (with FSR 4 chosen): get_fsr4.py downloads AMD's files and ffx-vk-linux and
    // builds it on this PC, into the data folder's fsr4 (Facts::fsr4 says whether they are there).
    bool fsr4_get = false;
    // x86-64 Linux and Windows: Settings > Display's DLSS 5 (a Radeon RX 9000's: the game says whether this PC can,
    // Facts::dlss5_check) and Get Neural Rendering, which makes the data folder's dlss5 (Facts::dlss5).
    bool dlss5 = false;
    // There too, and on phones: Settings > Display's Ray tracing (any card or phone's chip with ray queries:
    // Dlss5Check::rays).
    bool ray_tracing = false;
    // Android: the texts say "this phone" and "graphics chip".
    bool phone = false;
    std::set<TaskKind> cancellable; // the tasks whose Cancel works
    ClosePolicy close_policy = ClosePolicy::kAskStopAndQuit;
    // The banner's note: "native Linux program" / "native Windows program".
    const char* platform_name = "Linux";

    // processor: whose launcher it is (file_first on ARM64); tests that replay recordings give it.
    static Caps linux_caps(Processor processor = kProcessor);
    static Caps windows_caps();
    static Caps phone_caps(); // the Android app's
};

// ---------------------------------------------------------------- the facts

enum class OwnedState { kUnknown, kChecking, kKnown, kFailed };

// Steam's answer to which DLC the account owns (launcher.py owned), kept
// between asks (and in Places::owned_cache between starts).
struct Owned {
    OwnedState state = OwnedState::kUnknown; // asking since Steam last started: not yet, under way, done, failed
    std::map<std::string, bool> answer;      // the last answer: this time's, or the one kept from before
    bool has_answer = false;
    std::string error;                         // why asking failed
    std::map<std::string, std::string> errors; // this time's: each game Steam could not be asked through, why
};

// One thing checked before an install (Linux): what, how it is, and the
// command that installs what is missing.
struct Check {
    bool ok = true;
    std::string title, detail, command;
};

struct Preflight {
    fs::path game, folder;
    bool running = false;
    std::vector<Check> checks;
    uint64_t generation = 0; // the request running (or answered last): Effect::generation
};

// The task that runs (or none), as far as the views need it.
struct TaskFacts {
    TaskKind kind = TaskKind::kRefusal;
    std::string title; // "Adding Kazumi Mishima"
    bool cancelled = false;
};

// The page that writes fighters into a file or takes them from one (Fighters > Export / Import), while it is open.
struct Transfer {
    bool importing = false;
    fs::path file;        // importing: the file chosen
    bool loading = false; // ... it is looked at now (launcher.py file)
    std::optional<FighterFile> contents; // ... what is in it
    std::string error;                   // ... why that cannot be told
    std::set<std::string> picked;        // the fighters ticked
};

// Windows only: what `main.py --query state` answers (facts, never
// sentences). The backend turns its JSON into this; everything the
// player reads is worded by the model.
//   {"protocol": 1, "version": "0.8.0", "files_id": "0.8.0 <40 hex>", "exe": path|null, "commit": hex|null,
//    "branch": name|null, "root", "build", "config": paths,
//    "settings": {"source","title","install","data","packs","saves","tools"},
//    "installed": folder|null, "installed_by": files id|"", "icon": path|null, "logs": path, "latest_log": path|null,
//    "display_file", "keyboard_file": paths, "play": {"argv":[...], "cwd", "env":{...}, "log"} | {"problem": code},
//    "data_problem": ""|"name" (the data folder is not named TTT2Ultimate),
//    "cannot_replace": ""|<the OS's reason, raw>}
// Ids ("0.8.0 <sha>") are given to the model as Facts::game_built / this_build in the kit's form
// ("0.8.0-<sha>"), so that the Linux rules (built_older, update ready) apply unchanged.
struct WindowsState {
    fs::path root, build, config; // the launcher's files, the build folder, launcher.json (main.py's arguments)
    std::optional<Command> play;  // how the game starts (built by Python), none when it cannot
    std::string branch;           // a test build's branch (not main), empty otherwise
    std::string commit;           // this build's commit (40 hex), empty when not known (project ZIP)
    std::map<std::string, std::string> folders; // Settings > Folders: source, title, install, data, packs, saves, tools
    std::map<std::string, std::string> folder_defaults; // each one's default (Settings > Folders' Default), "" none
    fs::path logs, latest_log;                  // <data>/logs, and its newest *.log (empty: none)
    // Why Play cannot start the game: "" (it can), "exe" (the installed game's program is missing),
    // "source" (a development build without its Wii U source).
    std::string play_problem;
    std::string data_problem;   // "" or "name": the data folder does not end in TTT2Ultimate
    std::string cannot_replace; // why the .exe's folder cannot be written to (the OS's words), "" when it can
};

// Windows only: what `--query check --action X` answers before a task
// starts, as a code and its raw values (the model says the sentence).
struct SetupProblem {
    // "" (none), "inputs" (no source or install folder), "tools_folder" (no build-windows-tools),
    // "installer_letters" (what, letters, path: letters the installer cannot be given in the ANSI code page),
    // "tools_letters" (what, letters, path: non-ASCII project/tools folder), "project_length" (path),
    // "tools_length" (path), "no_build" (Build the Windows game first), "no_install" (no complete installation),
    // "no_paths" (no source and destination), "no_fighters", "title" (no usable extracted title)
    std::string code;
    std::string what, letters, path;
};

// The launcher's own settings (launcher.ini beside display.ini): new.
struct LauncherSettings {
    bool sounds = true;         // on by default
    bool reduce_motion = false; // (the app sets it from the OS where readable, until chosen)
    int text_size = 100;        // percent (kTextSizes)
    int prompts = 0;            // the button prompts shown: an index into kPrompts (0: from the last device used)
    std::string language = "system"; // the launcher's texts: "system" (the system's, i18n::resolve) or a code of
                                     // i18n::kLanguages
    // The copies chosen for Tekken 3's characters (Fighters): the Tekken 3 disc image and the 3DS game's image for
    // Gon's other look (optional). UTF-8 paths, empty: none chosen.
    std::string tekken3_copy, look3ds_copy;
    // The look his panel's switch is set to: the 3DS game's (on by default: with its image chosen, that look, as
    // before the switch) or, false, his Tekken 3 look whatever image is chosen.
    bool look3ds_use = true;
    bool operator==(const LauncherSettings&) const = default;
};

inline constexpr int kTextSizes[] = {100, 125, 150};
inline constexpr const char* kPrompts[] = {"Automatic", "Keyboard", "Xbox", "PlayStation", "Nintendo"};

// Linux: the files Get FSR 4 puts in the data folder's fsr4 (tools/characters/ttt2char/fsr4.py): AMD's two DLLs, the
// ffx-vk-linux library built here, bridge.ini naming it. current: put there from this launcher's pins (bridge.ini's
// lock is the SHA-256 of the importer's ttt2char/fsr4.lock.json); else Get FSR 4 offers to update them.
// there: any file of it is, whole or not; work: where Get FSR 4 downloads and builds (Remove FSR 4).
struct Fsr4Files {
    fs::path folder;
    bool ready = false, current = false;
    bool there = false;
    fs::path work = {};
    bool operator==(const Fsr4Files&) const = default;
};
// What `folder` holds as Get FSR 4 leaves it, `lock` the importer's fsr4.lock.json (empty: none, never current).
Fsr4Files fsr4_files(const fs::path& folder, const fs::path& lock);

// What Get Neural Rendering puts in the data folder's dlss5 (tools/characters/ttt2char/dlss5.py): the plugin built here, the
// engine's shaders, the network's files, dlss5.json with every file's size. current: made from this launcher's pins
// and plugin sources (dlss5.json's recipe is dlss5_recipe()); else Update Neural Rendering makes it again. stopped: the game's
// marker file is there, the game ended while it was starting DLSS 5 (it leaves DLSS 5 off until the file is gone).
// there: any file of it is, whole or not; work: where Get Neural Rendering downloads and builds; cache: what the
// plugin keeps between the game's runs (Remove Neural Rendering).
struct Dlss5Files {
    fs::path folder;
    bool ready = false, current = false, stopped = false;
    bool there = false;
    fs::path work = {}, cache = {};
    bool operator==(const Dlss5Files&) const = default;
};
inline constexpr const char* kDlss5Marker = "starting.txt";
Dlss5Files dlss5_files(const fs::path& folder, const std::string& recipe);
// What Get Neural Rendering would make it from, as dlss5.py's recipe_id says it: the plugin's sources below `importer`'s source
// tree (or beside it, installed) and the importer's dlss5.lock.json. "" when they are not there. Read once per run.
std::string dlss5_recipe(const fs::path& importer);

// What the installed game says of this PC (its --dlss5-check, one line of JSON), asked when Settings opens. (Android:
// the app's GPU check answers in its place, gpu_report_answer below.)
struct Dlss5Check {
    enum class State { kNotAsked, kAsking, kNoAnswer, kKnown };
    State state = State::kNotAsked;
    bool ok = false;
    std::string reason, gpu, driver, need, folder, text; // as the game says them ("vendor", ..., "ready", ...)
    int rays = -1;         // Ray tracing: 1 this PC's card can, 0 it cannot; -1: the game does not say (an older one)
    std::string rays_lack; // ... what it lacks, as Vulkan names it
    bool operator==(const Dlss5Check&) const = default;
};
Dlss5Check parse_dlss5_check(const std::string& output);

// Android's answer to the same question: the report of the app's GPU check (files/logs/gpu-check.txt, written by
// runtime/src/android/gpu_check.cpp and GpuCheckService.java), which has a part for the phone's own driver and, where
// the game takes another (Turnip, a driver the player installed), one for that after it.
//
// As the game's line of JSON for parse_dlss5_check: rays, rays_lack and gpu for the driver the game takes. "" when the
// report does not say (an older app's, a driver that did not answer, a check that could not run).
std::string gpu_report_answer(const std::string& report);
// Whether the report is of this app on this Android (its first line is `app`, Storage.appInfo's) and of `driver`, the
// Vulkan driver chosen in Settings (android.ini's vulkan_driver). Else the check runs again.
bool gpu_report_current(const std::string& report, const std::string& app, const std::string& driver);

struct Facts {
    Caps caps = Caps::linux_caps();
    std::string launcher_version; // this launcher's ("0.8.0")

    // The pieces (Linux: find_kit/find_importer/find_python; Windows: the files folder's).
    fs::path kit, importer, python;
    bool builder = false;     // <kit>/bin/ttt2-build exists (Linux) / the build tools can be made (Windows: true)
    // Windows: what the game program needs and this PC's processor lacks (missing_cpu_features): no task that builds
    // or runs the program starts. (Linux: the preflight's check, and ttt2-build's own.)
    std::vector<std::string> processor_lacks;
    bool own_compiler = false; // the kit brings its compiler (kit_compiler: the AppImage's)
    std::string this_build;   // kit_version ("0.8.0-1cab8c68f39b"); Windows: files_id in that form
    std::string build_commit; // this build's commit, empty when not known

    // The install.
    Install install;        // state, folder, the unfinished install's .wua
    std::string game_built; // what built the installed program (built_version / installed_by), empty: unknown
    bool no_program = false; // the installed game's program is gone or empty (Linux): an update builds it again
    bool icon = false;      // <folder>/icon.png is there (the banner's)
    fs::path chosen_game;   // a .wua chosen or given (Linux: shown in the card)
    // The copies chosen for Tekken 3's characters (launcher.ini, LauncherSettings): the status asks about them, an
    // import reads them. Empty: none chosen. look3ds_use: the look switch (LauncherSettings), passed on with them.
    fs::path tekken3_copy, look3ds_copy;
    bool look3ds_use = true;
    std::optional<Preflight> preflight;
    fs::path installing;       // the folder the install that runs goes to
    bool game_running = false; // the installed program runs (started here or elsewhere)
    bool game_started_here = false;
    std::string game_error;    // why the game could not start or stopped with an error (worded by the model)
    Distro distro;             // for install hints (Linux)
    fs::path saves;            // the saves folder (Places::saves), the uninstall dialog's
    bool saves_custom = false; // ... not the default one ($TTT2_SAVE_DIR): only the game's saves in it go

    // The importer's view of the PC.
    std::optional<ImporterStatus> status;
    std::string status_error;
    bool status_loading = false;
    Owned owned;
    std::map<std::string, bool> outfits; // the outfit boxes clicked, by character
    bool dlc_expanded = false;
    std::optional<Transfer> transfer; // Fighters' Export / Import page, while it is open

    Dlss5Files dlss5;       // what Get Neural Rendering made (Environment::look)
    Dlss5Check dlss5_check; // whether this PC can run it, as the game says
    Fsr4Files fsr4; // Linux: AMD's FSR 4 files and ffx-vk-linux, as Get FSR 4 put them (Environment::look)

    std::optional<TaskFacts> task;     // the task that runs
    std::optional<MainNews> main_news; // what main (or a test build's branch) has beyond this build
    std::optional<Release> newer;      // a newer release GitHub named
    bool self_update = false;          // AppImage (Linux) / release .exe (Windows): the launcher updates itself
    // Windows: this program is built into the .exe its files came from (a release or test build's own files, not a
    // program the source ZIP's bridge built from them): an update of the files alone leaves the program as it is.
    bool program_in_exe = false;
    bool custom_releases = false;      // TTT2_LAUNCHER_RELEASES set (tests): What's New for any page
    bool custom_github = false;        // TTT2_LAUNCHER_GITHUB set (tests)

    WindowsState windows; // (Windows only)
};

#if defined(__ANDROID__)
// A chosen file as shown: Android's picker gives a content:// document, whose name its provider says (the app
// remembers it once it knows it); before that, and for a file, its file name.
std::string shown_file_name(const fs::path& file);
void remember_document_name(const std::string& uri, const std::string& name);
#endif

} // namespace launcher::model
