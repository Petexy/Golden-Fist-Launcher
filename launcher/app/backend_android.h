#pragma once

// What the launcher asks of Android (the app's main activity, android/java/.../LauncherActivity.java, runs this
// launcher as its shared object libttt2launcher.so): the app's folders, the game the player chose through the
// system's document picker (a content:// URI the app keeps a grant for), the install as the device builds it (in
// the app's ":build" process: BuildService, ttt2-build from the native library folder with the kit from the
// app's assets), Play (the game's activity in its ":game" process), the GPU check (":check") and sharing a log.
// The Java side is glue only; each call is a method of the running LauncherActivity (JNI).
//
// Differences from Linux's launcher, and why (also in android/README.md):
// - files: an app reads shared storage only through the system's document picker (scoped storage, Android 11+), so
//   the .wua and a file of fighters are always chosen there, never in the launcher's own browser, and are kept as
//   document URIs (content://...), read through an open file;
// - the install has no folder to choose: the game program is the app's own files/game/libttt2.so, the game's data
//   is read from the .wua where it is;
// - the build runs in a process of the app's own with a notification (Android stops an app's work in the
//   background otherwise), so a build goes on while the launcher is closed and is followed again when it opens;
// - Tekken 7/8 (games on a PC), Python's importer and the launcher's own updates (the APK is updated) are not here:
//   fighters come from a file another computer exported, imported by the launcher's C++ importer (launcher/fighters),
//   which also removes them and makes what they share again, from the .wua where it is. What is in a file and the
//   state of the packs (launcher.py's `file` and `status`) are asked in the launcher's process; an import, a removal
//   and what they share made again run in the app's ":fighters" process (FightersService: a foreground service like
//   the build's, which goes on while the screen is off; a process of its own, so that Android ending it for memory
//   ends only it), and the launcher follows its log.

#include "backend.h"
#include "paths.h"

#include <optional>
#include <string>
#include <vector>

namespace launcher::app::android {

// The app's folders, as the activity gives them (environment variables it sets before the launcher starts).
struct AppPlaces {
    fs::path files;   // Context.getFilesDir()
    fs::path game;    // files/game: the game program (libttt2.so) and its .ttt2-build record
    fs::path program; // files/game/libttt2.so
    fs::path logs;    // files/logs: game.log, build.log, gpu-check.txt
    fs::path work;    // files/build: ttt2-build's --work (kept for --resume; not the cache, which Android may clear)
    fs::path kit;     // files/kit: the kit, unpacked from the app's assets by the build's process
    fs::path tools;   // the app's native library folder: libttt2-build.so, libcafe-recomp.so, libclang-ld-lld.so
    std::string abi;  // the device's first ABI (arm64-v8a, x86_64)
    std::string app_version;
    std::string app_info; // Storage.appInfo: the app, the phone, its Android (the GPU check's report starts with it)
    fs::path build_log() const { return logs / "build.log"; }
    fs::path build_status() const { return logs / "build.status"; }
    fs::path game_log() const { return logs / "game.log"; }
    fs::path game_left() const { return logs / "game-left"; }
    fs::path gpu_report() const { return logs / "gpu-check.txt"; }
    fs::path fighters_log() const { return logs / "fighters.log"; }
    fs::path fighters_status() const { return logs / "fighters.status"; }
    fs::path shaders_log() const { return logs / "shaders.log"; }
    fs::path shaders_status() const { return logs / "shaders.status"; }
    fs::path settings() const; // files/home/config/ttt2/android.ini (the app's own settings: the Vulkan driver)
};
const AppPlaces& app_places();

// A document the system's picker gave: its name and size as its provider says (none when it cannot be read).
struct Document {
    std::string name;
    uint64_t size = 0;
};
std::optional<Document> describe(const std::string& uri);
bool is_document(const fs::path& path); // content://...
// The player's choice kept: a grant that lasts (the build and the game open it later, from other processes), and,
// for "game", the game's activity told which one to open.
bool keep_document(const std::string& uri, const std::string& what);

// The checks before an install on this device (as the PC's run_checks: the game, the space, the kit and its tools).
std::vector<model::Check> install_checks(const fs::path& game);

// The GPU check: run in the app's ":check" process (a driver's crash ends only it); its report when written.
void start_gpu_check();
std::string gpu_report(double* written = nullptr);
// Looked at once a second: runs the check again when its report is from another version of the app (or of Android), or
// of another choice of Vulkan driver than Settings has now (once; a check that wrote nothing is not run again and
// again). kDriver: the choice changed; kReport: there is a new report (the model asks again: ask_card_again).
enum class GpuCheckNews { kNone, kReport, kDriver };
GpuCheckNews follow_gpu_check();
// The game's last log, through the system's share sheet.
bool share_file(const fs::path& file, std::string* error);
// The app goes to the background (Back on the launcher's first screen: what Android's back does in any app).
void leave_app();
// The first graphics settings: once the GPU check has named the GPU, while `display_file` (display.ini) does not exist
// yet, it is written with Low, Medium or High for that GPU (gpu_tier, with_graphics). True when it was (looked at
// once a second at most, never again once the file exists).
bool first_graphics(const fs::path& display_file);
// The Vulkan driver the game takes ("auto": Turnip where it runs, else the phone's own; "system": the phone's own;
// "custom:ID": a driver the player installed, files/drivers/ID).
std::string vulkan_driver();
void set_vulkan_driver(const std::string& choice);

// A Vulkan driver the player installed and the app's check passed (files/drivers/ID/driver.txt, written by
// android/.../DriverStore.java): what its package says, and what the check found.
struct InstalledDriver {
    std::string id, name, description, author, version, vendor, driver_version, library, file;
    std::string device, vulkan, driver; // as the check found them: the device, its Vulkan, the driver's name and info
    uint64_t installed = 0;             // when (ms since 1970)
};
std::vector<InstalledDriver> installed_drivers();
// A driver package (.zip) or library (.so) the system's picker gave (`uri`, named `name`): copied into the app and
// checked in the ":check" process, in the background (the Install row follows it). False (and why) when it cannot
// start.
bool install_driver(const std::string& uri, const std::string& name, std::string* error);
// Looked at once a second: a message for the player (a driver installed or refused, a custom driver that did not
// start and the game took Automatic). True when there is one. A custom driver's is kept while a task runs
// (`task_running`: Play's shaders) or the game does: the game would come up over it.
bool notice(std::string* title, std::string* text, bool* bad, bool task_running);

// Settings > Launcher's rows of the phone's (after the model's): the Vulkan driver (a choice: Automatic, the phone's
// own, each driver installed), Install a driver... (the system's picker: App opens it for "android:driver-install"),
// one Remove row per driver installed, the GPU check (its report's main lines on the blue side; Enter runs it
// again), sharing that report and the game's last log.
void add_settings_rows(model::SettingsView& view);
// Accept (delta 0) or Left/Right on one of them ("android:..."): an error to show, or "".
std::string settings_action(const std::string& id, int delta);

model::Facts start_facts(const Places& places, const fs::path& chosen_game, std::string* banner);

class AndroidEnvironment final : public model::Environment {
public:
    void look(model::Facts& facts) override;
    bool game_runs(const model::Facts& facts) override;
    std::optional<fs::path> install_target(const fs::path& chosen, std::string* why) override;
    void write_started_record(const fs::path& folder, const fs::path& game) override;
    bool started(const fs::path& folder) override;
    void forget_started_record() override;
    std::string log_end(const fs::path& log) override;
    bool exists(const fs::path& path) override;
    fs::path build_work() override { return app_places().work; }
};

// The commands of Linux's launcher where they apply; the install, Play and the fighters' are the app's own
// ("android:..." commands, run by AndroidStarter).
struct AndroidCommands final : model::LinuxCommands {
    std::optional<model::Command> status(const model::Facts& facts) override;
    std::optional<model::Command> owned(const model::Facts&) override { return std::nullopt; }     // (no Steam)
    std::optional<model::Command> main_news(const model::Facts&) override { return std::nullopt; } // (no Python)
    model::Command import(const model::Facts& facts, const std::vector<std::string>& names, const std::string& outfits,
                          bool only_shared) override;
    model::Command remove(const model::Facts& facts, const std::vector<std::string>& names) override;
    model::Command install(const model::Facts& facts, const fs::path& game, const fs::path& folder) override;
    model::Command update(const model::Facts& facts) override;
    model::Command shaders(const model::Facts& facts) override;
    std::optional<model::Command> play(const model::Facts& facts) override;
    std::optional<model::Command> dlss5_check(const model::Facts& facts) override;
    std::optional<model::Command> file(const model::Facts& facts, const fs::path& path) override;
    std::optional<model::Command> import_file(const model::Facts& facts, const std::vector<std::string>& names,
                                              const fs::path& file) override;
    std::optional<model::Command> export_file(const model::Facts&, const std::vector<std::string>&,
                                              const fs::path&) override {
        return std::nullopt;
    }
};

// Runs the app's own commands: "android:build GAME_URI fresh|resume" (the build's process, followed through its
// log), "android:play" (the game's activity, followed until its process ends), "android:status [GAME_URI]" and
// "android:fighters-file FILE_URI" (the C++ importer's answers, in this process), "android:fighters FILE_URI GAME_URI
// ARGS..." (the importer in the fighters' process, followed through its log), "android:shaders" (the game program's
// --precompile in the shaders' process, followed through its log), "android:gpu-answer" (what the GPU check says of the
// game's driver, once its report is there); anything else by `other` (core's programs).
class AndroidStarter final : public model::Starter {
public:
    AndroidStarter(model::Starter& other, Post post) : other_(other), post_(std::move(post)) {}
    std::unique_ptr<model::Job> start(const model::Command& command, model::JobEvents events,
                                      std::string* error) override;

private:
    model::Starter& other_;
    Post post_;
};

} // namespace launcher::app::android
