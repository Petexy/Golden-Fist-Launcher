// model_test's unit tests of the controllers (no goldens): keys,
// display.ini, the task runner, the refresh rules, closing while a task runs,
// the AppImage's update, activate(id).

#include "units.h"

#include "builders.h"
#include "check.h"
#include "fakes.h"
#include "replay.h"
#include "preflight.h"
#include "rules.h"
#include "self_update.h"
#include "settings.h"
#include "sha256.h"
#include "status.h"

#include "host/game_settings.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>

namespace launcher::model::testing {

namespace {

constexpr int kK = 14, kL = 15, kQ = 20, kF11 = 68, kCtrl = 224, kShift = 225;

std::string read(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

// ---------------------------------------------------------------- keys

void keys() {
    current = "keys";
    const int bottom = input_index("face_bottom"), right = input_index("face_right");
    MemoryKeys store;
    KeyCapture k(store);
    k.load();
    CHECK_EQ(k.keymap().key(bottom), kK);
    CHECK_EQ(k.keymap().key(right), kL);
    double now = 100;

    // A key taken: saved at once.
    k.pick(bottom, Device::kKeyboard, now);
    CHECK_EQ(k.picking(), bottom);
    CHECK(k.key_down(kQ, false, now));
    k.key_up(kQ, now);
    CHECK(k.taken().ok);
    CHECK_EQ(k.taken().text, std::string("Bottom button is Q"));
    CHECK_EQ(store.saves, 1);
    CHECK_EQ(k.picking(), -1);

    // The key of another input: swapped, said on that row for 3 s.
    k.pick(bottom, Device::kKeyboard, now);
    k.key_down(kL, false, now);
    k.key_up(kL, now);
    CHECK_EQ(k.taken().text, std::string("Bottom button is L, swapped with Right button"));
    CHECK_EQ(k.keymap().key(right), kQ);
    CHECK(k.row_notes().count(right) && k.row_notes().at(right).tone == Tone::kOk);
    k.tick(now + KeyCapture::kSwappedSeconds - 0.1);
    CHECK(k.row_notes().count(right));
    k.tick(now + KeyCapture::kSwappedSeconds + 0.1);
    CHECK(!k.row_notes().count(right));

    // A reserved key: refused on the row (4 s), still choosing.
    k.pick(bottom, Device::kKeyboard, now);
    k.key_down(kF11, false, now);
    k.key_up(kF11, now);
    CHECK(!k.taken().ok);
    CHECK_EQ(k.taken().text, std::string("F11 toggles full screen"));
    CHECK_EQ(k.picking(), bottom);
    CHECK(k.row_notes().count(bottom) && k.row_notes().at(bottom).tone == Tone::kError);
    // Esc stops (and the refusal goes with it).
    k.key_down(kEscape, false, now);
    k.key_up(kEscape, now);
    CHECK_EQ(k.picking(), -1);
    CHECK_EQ(k.taken().text, std::string("cancelled with Esc"));
    CHECK(!k.row_notes().count(bottom));

    // A modifier alone: taken when let go.
    k.pick(bottom, Device::kKeyboard, now);
    CHECK(k.key_down(kShift, false, now));
    CHECK_EQ(k.picking(), bottom);
    k.key_up(kShift, now);
    CHECK_EQ(k.picking(), -1);
    CHECK_EQ(k.keymap().key(bottom), kShift);

    // A shortcut (Ctrl+Q) stops choosing, and the key goes on.
    k.pick(bottom, Device::kKeyboard, now);
    CHECK(k.key_down(kCtrl, false, now));
    CHECK(!k.key_down(kQ, false, now));
    CHECK_EQ(k.picking(), -1);
    CHECK_EQ(k.keymap().key(bottom), kShift);
    k.key_up(kQ, now);
    k.key_up(kCtrl, now);
    CHECK_EQ(k.keymap().key(bottom), kShift);

    // A held key's repeats are not taken; nor a key let go that was pressed before choosing started.
    k.key_down(kK, false, now); // (the keycap clicked with K held)
    k.pick(bottom, Device::kKeyboard, now);
    CHECK(k.key_down(kK, true, now));
    CHECK_EQ(k.picking(), bottom);
    k.key_up(kK, now);
    CHECK_EQ(k.picking(), bottom);
    k.key_down(kShift, false, now - 1); // (Shift held before ...)
    k.stop();
    k.pick(bottom, Device::kKeyboard, now);
    k.key_up(kShift, now); // (... let go after: not taken)
    CHECK_EQ(k.picking(), bottom);

    // A again on the same keycap stops.
    k.pick(bottom, Device::kPad, now);
    CHECK_EQ(k.picking(), -1);

    // Started from the pad: the keyboard is ignored 250 ms.
    k.pick(bottom, Device::kPad, now);
    k.key_down(kK, false, now + 0.1);
    k.key_up(kK, now + 0.1);
    CHECK_EQ(k.picking(), bottom);
    k.key_down(kK, false, now + KeyCapture::kIgnoreAfterPad + 0.01);
    k.key_up(kK, now + 0.3);
    CHECK_EQ(k.picking(), -1);
    CHECK_EQ(k.keymap().key(bottom), kK);

    // Without a key being chosen nothing is used (navigation).
    CHECK(!k.key_down(kQ, false, now));
    k.key_up(kQ, now);

    // Saving fails: the error, and the keys stay as the game has them.
    store.fail = "Permission denied";
    k.pick(bottom, Device::kKeyboard, now);
    k.key_down(kQ, false, now);
    k.key_up(kQ, now);
    CHECK(!k.taken().ok);
    CHECK_EQ(k.error(), std::string("The keys cannot be saved: Permission denied"));
    CHECK_EQ(k.keymap().key(bottom), kK);
    store.fail.clear();

    // Restore Defaults: saved, the rows that changed flash.
    k.pick(right, Device::kKeyboard, now);
    k.key_down(kShift, false, now);
    k.key_up(kShift, now);
    CHECK(k.restorable());
    k.restore(now);
    CHECK(k.keymap().is_default());
    CHECK(k.error().empty());
    CHECK(k.row_notes().count(right) && k.row_notes().at(right).flash);
    k.tick(now + KeyCapture::kRestoredSeconds + 0.1);
    CHECK(k.row_notes().empty());
    CHECK(!k.restorable());

    // keyboard.ini with two inputs on one key: said when Settings opens.
    store.text = "face_bottom = 14\nface_right = 14\n";
    k.load();
    CHECK(!k.note().empty());
    CHECK(k.restorable());

    // XKB keycodes of the old test actions (bind:<input>:<keycode>).
    CHECK_EQ(usage_of_xkb(9), kEscape);
    CHECK_EQ(usage_of_xkb(45), kK);
    CHECK_EQ(usage_of_xkb(50), kShift);
    CHECK_EQ(usage_of_xkb(3), 0);
}

// ---------------------------------------------------------------- display.ini

void display(const fs::path& scratch) {
    current = "display";
    std::error_code ec;
    fs::remove_all(scratch, ec);
    fs::create_directories(scratch, ec);
    const fs::path file = scratch / "display.ini";
    DisplayController d(file);
    d.load();
    // (No file: the game's defaults, no note.)
    CHECK(d.note().empty());
    CHECK(!d.settings().fullscreen);
    CHECK(d.settings().frame_rate == 60);
    CHECK(d.set("fullscreen", 1));
    CHECK(d.settings().fullscreen);
    CHECK(read(file).find("fullscreen = yes") != std::string::npos);
    const int k1080 = static_cast<int>(std::find(std::begin(display::kResolutions), std::end(display::kResolutions),
                                                 display::Resolution::k1080) -
                                       std::begin(display::kResolutions));
    CHECK(d.set("resolution", k1080));
    CHECK(d.settings().resolution == display::Resolution::k1080);
    CHECK(!d.set("volume", 1));
    CHECK(d.performance());
    CHECK(d.settings().resolution == display::Resolution::k720);
    CHECK(d.settings().frame_rate == 60);
    CHECK(d.set("frame-rate", 3) && !d.set("frame-rate", 4) && !d.set("interpolation", 1));
    CHECK(d.settings().frame_rate == 240);
    CHECK(read(file).find("frame_rate = 240") != std::string::npos);
    CHECK(read(file).find("interpolation = yes") != std::string::npos); // (what a version before 0.11.0 reads)
    CHECK(d.performance() && d.settings().frame_rate == 60);
    CHECK(read(file).find("interpolation = no") != std::string::npos);
    CHECK(d.set_sharpness(75) && read(file).find("sharpness = 75") != std::string::npos);
    // Upscaling: saved by value; a Resolution raised past the target moves the target up in the same save (said once).
    CHECK(d.set_upscaler(display::Upscaler::kFsr3));
    CHECK(read(file).find("upscaler = fsr3") != std::string::npos);
    CHECK(d.set_upscale_to(display::Resolution::k1080));
    CHECK(read(file).find("upscale_to = 1920x1080") != std::string::npos);
    CHECK(!d.moved());
    const auto index_of = [](display::Resolution r) {
        return static_cast<int>(std::find(std::begin(display::kResolutions), std::end(display::kResolutions), r) -
                                std::begin(display::kResolutions));
    };
    CHECK(d.set("resolution", index_of(display::Resolution::k360)));
    CHECK(d.settings().upscale_to == display::Resolution::k1080 && !d.moved());
    CHECK(d.set("resolution", index_of(display::Resolution::k1440)));
    CHECK(d.settings().upscale_to == display::Resolution::k1440);
    CHECK(d.moved() && *d.moved() == display::Resolution::k1440);
    CHECK(read(file).find("upscale_to = 2560x1440") != std::string::npos);
    CHECK(d.set("fullscreen", 0));
    CHECK(!d.moved());
    CHECK(d.set("resolution", index_of(display::Resolution::kAuto)));
    CHECK(d.settings().upscale_to == display::Resolution::k1440 && !d.moved());
    CHECK(d.set_upscale_to(display::Resolution::kAuto));
    CHECK(d.set("resolution", index_of(display::Resolution::k2880)));
    CHECK(d.settings().upscale_to == display::Resolution::kAuto && !d.moved()); // (Automatic never moves)
    CHECK_EQ(display_summary(d.settings()),
             std::string("display.ini: fullscreen no, resolution 5120x2880, frame rate 60, input delay no, "
                         "shaders in the background no, shaders prepared yes, picture fill, fighters' detail standard, "
                         "deep snow yes, 3D fighters on select yes, upscaler fsr3, upscale to auto, sharpness 75, extra frames drawn, "
                         "Neural Rendering off, ray tracing off"));
    CHECK(d.set("extra-frames", 1) && !d.set("extra-frames", 2));
    CHECK(d.settings().extra_frames == display::ExtraFrames::kFsr);
    CHECK(read(file).find("extra_frames = fsr") != std::string::npos);
    CHECK(d.set("extra-frames", 0));
    CHECK(d.set_upscaler(display::Upscaler::kOff));
    // What Play reads is the file's, when it is read.
    CHECK(d.settings().precompile_shaders);  // (on by default)
    std::ofstream(file) << "precompile_shaders = no\n";
    CHECK(!d.read().precompile_shaders);
    CHECK(d.settings().precompile_shaders);

    // The game's own Options save the file while Settings is open: only the setting chosen here changes in it.
    std::ofstream(file) << "resolution = 2560x1440\nray_tracing = high\ninput_delay = yes\n";
    CHECK(d.settings().resolution == display::Resolution::k2880); // (shown before)
    CHECK(d.set("deep-snow", 0));
    CHECK(d.settings().resolution == display::Resolution::k1440 && !d.settings().deep_snow);
    CHECK(d.settings().ray_tracing == display::RayTracing::kHigh && d.settings().input_delay);
    CHECK(display::load(file).settings == d.settings());
    std::ofstream(file) << "resolution = 1920x1080\nupscaler = fsr3\n";
    CHECK(d.set_sharpness(25) && d.settings().resolution == display::Resolution::k1080);
    CHECK(d.settings().upscaler == display::Upscaler::kFsr3 && d.settings().ray_tracing == display::RayTracing::kOff);
    std::ofstream(file) << "frame_rate = 120\nsharpness = 100\n";
    CHECK(d.set_upscaler(display::Upscaler::kFsr4) && d.settings().frame_rate == 120 && d.settings().sharpness == 100);
    std::ofstream(file) << "fullscreen = yes\nupscaler = fsr4\n";
    CHECK(d.set_upscale_to(display::Resolution::k1440) && d.settings().fullscreen);
    CHECK(d.settings().upscaler == display::Upscaler::kFsr4);
    std::ofstream(file) << "deep_snow = no\n";
    CHECK(d.performance() && !d.settings().deep_snow && !d.settings().fullscreen);
    // What is chosen here and saved there already: nothing is written.
    std::ofstream(file) << "# mine\nfullscreen = yes\n";
    CHECK(d.set("fullscreen", 1) && d.settings().fullscreen && read(file) == "# mine\nfullscreen = yes\n");
    // Its values are shown within a second; asked more often, the file is not read again.
    CHECK(!d.look(100));
    std::ofstream(file) << "picture = 16:9\n";
    CHECK(!d.look(100.5) && d.settings().fullscreen);
    CHECK(d.look(100 + DisplayController::kLookSeconds));
    CHECK(d.settings().picture == display::Picture::k16x9 && !d.settings().fullscreen);
    CHECK(!d.look(110));

    // Saving fails (display.ini is a folder): the error, and the controls show what the game reads.
    fs::remove(file, ec);
    fs::create_directories(file / "x", ec);
    d.load();
    CHECK(d.note().starts_with("display.ini cannot be read ("));
    CHECK(d.note().ends_with("): the game uses its defaults. Changing a setting here writes it anew."));
    const display::Settings before = d.settings();
    CHECK(!d.set("fullscreen", !before.fullscreen));
    CHECK(d.error().starts_with("The display settings cannot be saved: "));
    CHECK(d.settings() == before);
    CHECK(!d.look(200) && d.settings() == before && !d.note().empty());
    // A file that can be read again: what it says, and no note.
    fs::remove_all(file, ec);
    std::ofstream(file) << "frame_rate = 180\n";
    CHECK(d.look(210) && d.settings().frame_rate == 180 && d.note().empty());
    // One that cannot is written anew from what is shown (as the note says).
    std::ofstream(file) << std::string(70 * 1024, '#');
    d.load();
    CHECK(d.note().starts_with("display.ini cannot be read ("));
    CHECK(d.set("fullscreen", 1) && d.note().empty());
    CHECK(display::load(file).error.empty() && display::load(file).settings.fullscreen);
}

// ---------------------------------------------------------------- the task runner

struct Ended {
    int count = 0;
    TaskResult last;
};

void task_runner() {
    current = "task runner";
    FakeStarter starter;
    TaskRunner t(starter, Caps::linux_caps());
    t.set_names({{"kazumi", "Kazumi Mishima"}});
    Ended ended;
    t.on_end = [&](const TaskResult& r) {
        ++ended.count;
        ended.last = r;
    };
    const auto import = [](std::string title) {
        TaskSpec s;
        s.kind = TaskKind::kImport;
        s.title = std::move(title);
        s.command.argv = {"python3", "import_character.py", "kazumi"};
        s.subject = "Kazumi Mishima";
        s.names = {"kazumi"};
        return s;
    };
    double now = 10;
    starter.set_script(
        [](Run& r) { r.lines = {{"@step fighter kazumi 1 1", false}, {"@added kazumi", false}, {"@done", false}}; });
    CHECK(t.start(import("Adding Kazumi Mishima"), now));
    CHECK(t.running());
    CHECK(t.cancellable());
    CHECK_EQ(t.view().title, std::string("Adding Kazumi Mishima"));
    CHECK_EQ(t.view().button.label, std::string("Cancel"));
    starter.pump();
    t.tick(now);
    CHECK(!t.running());
    CHECK_EQ(ended.count, 1);
    CHECK(ended.last.ok);
    CHECK_EQ(ended.last.title, std::string("Added Kazumi Mishima"));
    CHECK_EQ(t.view().button.label, std::string("Close"));
    // A success hides after 12 s ...
    t.tick(now + TaskRunner::kShownSeconds - 0.5);
    CHECK(t.shown());
    t.tick(now + TaskRunner::kShownSeconds + 0.5);
    CHECK(!t.shown());

    // ... but not while Details is open.
    now = 100;
    CHECK(t.start(import("Adding Kazumi Mishima"), now));
    t.set_details(true);
    starter.pump();
    t.tick(now + 30);
    CHECK(t.shown());
    t.set_details(false);

    // A failure stays, with the last @error.
    now = 200;
    starter.set_script([](Run& r) {
        r.lines = {{"@error The pack could not be written", false}};
        r.code = 1;
    });
    CHECK(t.start(import("Adding Kazumi Mishima"), now));
    starter.pump();
    t.tick(now + 60);
    CHECK(t.shown());
    CHECK(!ended.last.ok);
    CHECK_EQ(ended.last.title, std::string("Adding Kazumi Mishima failed"));
    CHECK_EQ(ended.last.detail, std::string("The pack could not be written"));
    CHECK(t.view().failed);

    // Cancel: "Stopping…" until it ended, then the calm result.
    now = 300;
    starter.set_script([](Run& r) {
        r.lines = {{"@step fighter kazumi 1 1", false}};
        r.held = true;
    });
    CHECK(t.start(import("Adding Kazumi Mishima"), now));
    starter.pump();
    t.cancel();
    CHECK(t.running());
    CHECK_EQ(t.view().button.label, std::string("Stopping…"));
    CHECK(!t.view().button.enabled);
    starter.pump();
    t.tick(now);
    CHECK(!t.running());
    CHECK(ended.last.cancelled);
    CHECK_EQ(ended.last.title, std::string("Adding cancelled"));
    CHECK_EQ(ended.last.detail, std::string("Nothing was added: every character is as it was."));
    // (Two to add, the first made before the stop: which, and that the other was not added; an update stopped once all
    // were made again: all of them.)
    t.set_names({{"kazumi", "Kazumi Mishima"}, {"josie", "Josie Rizal"}});
    for (const bool update : {false, true}) {
        now = update ? 330 : 320;
        starter.set_script([update](Run& r) {
            r.lines = {{"@step fighter kazumi 1 2", false}, {"@added kazumi", false}};
            if (update) r.lines.push_back({"@step shared", false});
            else r.lines.push_back({"@step fighter josie 2 2", false});
            r.held = true;
        });
        TaskSpec two = import(update ? "Updating Kazumi Mishima" : "Adding 2 characters");
        two.update = update;
        if (!update) two.names = {"kazumi", "josie"};
        CHECK(t.start(two, now));
        starter.pump();
        t.cancel();
        starter.pump();
        t.tick(now);
        CHECK(!t.running() && ended.last.cancelled);
        CHECK_EQ(ended.last.title, std::string(update ? "Updating cancelled" : "Adding cancelled"));
        CHECK_EQ(ended.last.detail, std::string(update ? "Made again before it stopped: Kazumi Mishima."
                                                       : "Made before it stopped: Kazumi Mishima. The others were not "
                                                         "added."));
    }
    t.set_names({{"kazumi", "Kazumi Mishima"}});

    // What all added characters share, made again after them: the step, how far it is and the bar moving; never a
    // finished part standing still.
    now = 350;
    starter.set_script([](Run& r) {
        r.lines = {{"@step fighter kazumi 1 1", false}, {"@added kazumi", false}, {"@step shared", false},
                   {"@progress 12 24", false}};
        r.held = true;
    });
    CHECK(t.start(import("Adding Kazumi Mishima"), now));
    starter.pump();
    // (One fighter: 1 / 1.6 of the bar, what they share the rest: about 0.6 of a fighter's time.)
    CHECK_EQ(t.view().detail, std::string("Updating what the added characters share · 12 of 24 · 81%"));
    CHECK(std::fabs(t.view().fraction - (0.625 + 0.375 / 2)) < 1e-9);
    t.cancel();
    starter.pump();
    t.tick(now);
    CHECK(!t.running());
    // (A remove's: first, most of the bar.)
    now = 370;
    starter.set_script([](Run& r) {
        r.lines = {{"@step shared", false}, {"@progress 6 24", false}};
        r.held = true;
    });
    TaskSpec remove = import("Removing Kazumi Mishima");
    remove.kind = TaskKind::kRemove;
    CHECK(t.start(remove, now));
    starter.pump();
    CHECK_EQ(t.view().detail, std::string("Updating what the added characters share · 6 of 24 · 23%"));
    t.cancel();
    starter.pump();
    t.tick(now);
    CHECK(!t.running());

    // A character's part as their panel says it (fighter_task). A remove: never removed, done or green before their
    // "@removed" line, though what the others share is made first (nearly all of it).
    now = 375;
    starter.set_script([](Run& r) {
        r.lines = {{"@step shared", false}, {"@progress 6 24", false}};
        r.held = true;
    });
    CHECK(t.start(remove, now));
    starter.pump();
    {
        const FighterTaskView v = fighter_task(t, "kazumi");
        CHECK(v.in && v.removing && v.state == 1 && !v.finished);
        CHECK_EQ(v.verb, std::string("Removing"));
        CHECK(std::fabs(v.fraction - 0.25) < 1e-9);
        CHECK_EQ(v.line, std::string("6 of 24 · Updating what the added characters share"));
        CHECK(v.sentence.find("then their pack goes") != std::string::npos);
        CHECK(!fighter_task(t, "chloe").in);
    }
    // (Cancelled there: nothing was removed, and it says so.)
    t.cancel();
    starter.pump();
    t.tick(now);
    CHECK(ended.last.cancelled);
    CHECK_EQ(ended.last.title, std::string("Removing cancelled"));
    CHECK_EQ(ended.last.detail, std::string("Nothing was removed: every character is as it was."));
    // (Once their pack is gone: done, and a stop after it says who went.)
    starter.set_script([](Run& r) {
        r.lines = {{"@step shared", false}, {"@progress 24 24", false}, {"@removed kazumi", false}};
        r.held = true;
    });
    TaskSpec two = remove;
    two.names = {"kazumi", "chloe"};
    two.subject = "2 characters";
    CHECK(t.start(two, now));
    starter.pump();
    {
        const FighterTaskView v = fighter_task(t, "kazumi");
        CHECK(v.state == 2 && v.finished && v.fraction == 1);
        CHECK_EQ(v.line, std::string("Done · 1 of 2"));
        const FighterTaskView c = fighter_task(t, "chloe");
        CHECK(c.state == 1 && !c.finished);
    }
    t.cancel();
    starter.pump();
    t.tick(now);
    CHECK_EQ(ended.last.detail, std::string("Removed before it stopped: Kazumi Mishima. The others are kept."));
    starter.set_script([](Run& r) {
        r.lines = {{"@step shared", false}, {"@removed kazumi", false}};
        r.held = true;
    });
    CHECK(t.start(remove, now));
    starter.pump();
    t.cancel();
    starter.pump();
    t.tick(now);
    CHECK_EQ(ended.last.detail, std::string("Removed before it stopped: Kazumi Mishima."));

    // An add of three: the second's own step moves with its parts; the first, made, follows the whole task (never a
    // still "Done · 1 of 3"); the third waits. An update's fighters say Updating.
    now = 380;
    t.set_names({{"kazumi", "Kazumi Mishima"}, {"chloe", "Lucky Chloe"}, {"gon", "Gon"}});
    starter.set_script([](Run& r) {
        r.lines = {{"@step fighter kazumi 1 3", false}, {"@progress 820 820 writing", false}, {"@added kazumi", false},
                   {"@step fighter chloe 2 3", false}, {"@progress 410 820 voice", false}};
        r.held = true;
    });
    TaskSpec three = import("Adding 3 characters");
    three.names = {"kazumi", "chloe", "gon"};
    three.updating = {"chloe"};
    CHECK(t.start(three, now));
    starter.pump();
    {
        const double share = 3 / 3.6;
        const double whole = share / 3 + share / 3 * 0.5;
        CHECK(std::fabs(t.view().fraction - whole) < 1e-9);
        CHECK_EQ(t.view().detail, std::string("Updating Lucky Chloe · 2 of 3 · Voice · 41%"));
        const FighterTaskView first = fighter_task(t, "kazumi");
        CHECK(first.state == 2 && !first.finished && std::fabs(first.fraction - whole) < 1e-9);
        CHECK_EQ(first.line, std::string("Pack made · now 2 of 3"));
        CHECK(first.sentence.find("Once the others' are too") != std::string::npos);
        CHECK_EQ(first.verb, std::string("Adding"));
        const FighterTaskView second = fighter_task(t, "chloe");
        CHECK(second.state == 1 && std::fabs(second.fraction - 0.5) < 1e-9);
        CHECK_EQ(second.line, std::string("Now · 2 of 3 · Voice"));
        CHECK_EQ(second.verb, std::string("Updating"));
        const FighterTaskView third = fighter_task(t, "gon");
        CHECK(third.state == 0 && third.fraction == 0);
        CHECK_EQ(third.line, std::string("Waiting · 3 of 3"));
    }
    t.cancel();
    starter.pump();
    t.tick(now);
    // (Their own step before its first part: at its start, not a bar that moves on its own.)
    starter.set_script([](Run& r) {
        r.lines = {{"@step fighter kazumi 1 1", false}};
        r.held = true;
    });
    CHECK(t.start(import("Adding Kazumi Mishima"), now));
    starter.pump();
    {
        const FighterTaskView v = fighter_task(t, "kazumi");
        CHECK(v.state == 1 && v.fraction == 0);
        CHECK_EQ(v.line, std::string("Now · 1 of 1"));
        CHECK_EQ(v.sentence, std::string("Their pack is being made now."));
    }
    t.cancel();
    starter.pump();
    t.tick(now);
    t.set_names({{"kazumi", "Kazumi Mishima"}});

    // A program that cannot start: said in the panel.
    starter.fail = "No such file or directory";
    CHECK(!t.start(import("Adding Kazumi Mishima"), 400));
    CHECK(!t.running());
    CHECK(t.view().failed);
    CHECK(t.view().detail.find("No such file or directory") != std::string::npos);

    // A refusal with nothing running: shown as a failed task, ended as one.
    const int before = ended.count;
    t.refuse("Cannot add characters", "Tekken 7 is not installed.", 500);
    CHECK(t.shown());
    CHECK_EQ(t.view().title, std::string("Cannot add characters"));
    CHECK_EQ(t.view().detail, std::string("Tekken 7 is not installed."));
    CHECK_EQ(ended.count, before + 1);
    CHECK(ended.last.kind == TaskKind::kRefusal);

    // Signals and codes, as the old app said them.
    CHECK_EQ(stopped_why(Caps::linux_caps(), 2), std::string("It stopped with code 2 (see Details)"));
    CHECK(stopped_why(Caps::linux_caps(), 137).starts_with("It was stopped: Killed (code 137"));
}

// ---------------------------------------------------------------- the AppImage's update

std::string release_json(const std::string& version, const std::string& digest = {},
                         const std::string& name = "Golden_Fist_Launcher-x86_64.AppImage") {
    return "{\"tag_name\": \"v" + version + "\", \"html_url\": \"https://example.com/v" + version +
           "\", \"assets\": [{\"name\": \"" + name + "\", \"state\": \"uploaded\", "
           "\"size\": 1000, \"browser_download_url\": \"https://example.com/U.AppImage\"" +
           (digest.empty() ? "" : ", \"digest\": \"sha256:" + digest + "\"") + "}]}";
}

struct UpdateRig {
    FakeStarter starter;
    FakeFiles files;
    TaskRunner runner{starter, Caps::linux_caps()};
    SelfUpdate update;
    std::string answer = release_json("0.9.0");
    std::string says = "Golden Fist Launcher 0.9.0"; // what the new one's --version prints
    bool version_hangs = false;
    std::vector<Command> opened;
    explicit UpdateRig(Processor processor = Processor::x86_64)
        : update(runner, starter, files,
                 SelfUpdate::Config{fs::path("/home/player/Golden_Fist_Launcher-x86_64.AppImage"), "0.8.0",
                                    "https://api.example.com/latest", false, "ttt2-launcher/0.8.0", 42, processor}) {
        starter.set_script([this](Run& r) {
            const auto& argv = r.command.argv;
            const auto has = [&](const std::string& a) { return std::find(argv.begin(), argv.end(), a) != argv.end(); };
            if (has("--version")) {
                if (version_hangs)
                    r.held = true;
                else
                    r.lines = {{says, false}};
            } else if (argv.size() > 4 && argv[0] == "/bin/sh" &&
                       argv[4] == "/home/player/Golden_Fist_Launcher-x86_64.AppImage") {
                opened.push_back(r.command);
                r.held = true;
            } else if (has("Accept: application/vnd.github+json")) {
                r.lines = {{answer, false}};
            }
        });
    }
};

void self_update() {
    current = "self-update";
    {
        UpdateRig rig;
        ReleaseAnswer seen;
        rig.update.on_release = [&](const ReleaseAnswer& a) { seen = a; };
        CHECK(!rig.update.start(1));
        CHECK(rig.runner.running());
        CHECK_EQ(rig.runner.view().title, std::string("Updating the launcher"));
        rig.starter.pump();
        CHECK(seen.release && seen.release->version == "0.9.0");
        CHECK(!rig.runner.running());
        CHECK(rig.runner.last().ok);
        CHECK_EQ(rig.runner.last().title, std::string("Updated to 0.9.0"));
        CHECK(rig.update.opened());
        CHECK(rig.opened.size() == 1 && rig.opened[0].env.at(kReplacesVariable) == "42");
        CHECK(rig.opened.size() == 1 && rig.opened[0].mode == Command::Mode::kDetached); // (it outlives this one)
        // (This version kept before the new one is put in its place; the new one opened through the way back.)
        CHECK((rig.files.steps == std::vector<std::string>{"keep", "replace"}));
        CHECK(rig.opened.size() == 1 &&
              rig.opened[0].argv == open_with_rollback("/home/player/Golden_Fist_Launcher-x86_64.AppImage", "0.9.0"));
        CHECK(rig.opened.size() == 1 && rig.opened[0].argv[5] ==
                                            "/home/player/.Golden_Fist_Launcher-x86_64.AppImage.previous");
    }
    for (const bool for_arm64 : {true, false}) {
        // An ARM64 launcher updates to ARM64's AppImage only.
        UpdateRig rig(Processor::aarch64);
        if (for_arm64) rig.answer = release_json("0.9.0", {}, "Golden_Fist_Launcher-aarch64.AppImage");
        CHECK(!rig.update.start(1));
        rig.starter.pump();
        CHECK_EQ(rig.runner.last().ok, for_arm64);
        CHECK_EQ(rig.opened.size(), size_t(for_arm64 ? 1 : 0));
        if (!for_arm64) CHECK_EQ(rig.runner.last().detail, std::string("Version 0.9.0 has no AppImage to download."));
    }
    {
        UpdateRig rig;
        rig.answer = release_json("0.8.0");
        rig.update.start(1);
        rig.starter.pump();
        CHECK(rig.runner.last().ok);
        CHECK_EQ(rig.runner.last().title, std::string("The launcher is up to date"));
        CHECK_EQ(rig.runner.last().detail, std::string("Version 0.8.0 is the newest."));
        CHECK(!rig.update.opened());
    }
    {
        UpdateRig rig;
        rig.answer = release_json("0.9.0", std::string(64, 'f'));
        rig.update.start(1);
        rig.starter.pump();
        CHECK(!rig.runner.last().ok);
        CHECK_EQ(rig.runner.last().detail,
                 std::string("The download of version 0.9.0 is damaged: its SHA-256 is not GitHub's."));
        CHECK(!rig.files.removed.empty());
        CHECK(rig.opened.empty());
    }
    {
        // Too little room beside the AppImage: said before the download, which is not started.
        UpdateRig rig;
        rig.files.room = 10;
        rig.update.start(1);
        rig.starter.pump();
        CHECK(!rig.runner.last().ok);
        CHECK_EQ(rig.runner.last().detail,
                 std::string("/home/player needs 1 MB of free space for this: make room and try again."));
        CHECK(rig.files.steps.empty() && rig.opened.empty());
    }
    {
        UpdateRig rig;
        rig.says = "Golden Fist Launcher 0.8.5";
        rig.update.start(1);
        rig.starter.pump();
        CHECK_EQ(rig.runner.last().detail, std::string("The AppImage released as version 0.9.0 is version 0.8.5."));
    }
    {
        UpdateRig rig;
        rig.version_hangs = true;
        rig.update.start(1);
        rig.starter.pump();
        CHECK(rig.runner.running());
        rig.update.tick(1 + SelfUpdate::kVersionSeconds + 1);
        rig.starter.pump();
        CHECK(!rig.runner.running());
        CHECK_EQ(rig.runner.last().detail,
                 std::string("Version 0.9.0 does not start: it did not answer within 60 seconds."));
    }
    {
        UpdateRig rig;
        rig.files.cannot = "Read-only file system";
        const auto refused = rig.update.start(1);
        CHECK(refused && refused->why.find("cannot be written to (Read-only file system)") != std::string::npos);
        CHECK(!rig.runner.running());
    }
    {
        UpdateRig rig;
        rig.files.downloader = false;
        const auto refused = rig.update.start(1);
        CHECK(refused && refused->why.starts_with("Downloading needs curl or wget: install curl"));
    }
    {
        // (No copy kept: told in the log, the update goes on.)
        UpdateRig rig;
        rig.files.keep_error = "No space left on device";
        rig.update.start(1);
        rig.starter.pump();
        CHECK(rig.runner.last().ok && rig.opened.size() == 1);
        const auto& log = rig.runner.log();
        CHECK(std::find(log.begin(), log.end(),
                        "No copy of this version is kept to go back to (No space left on device).") != log.end());
    }
    {
        // (It cannot be replaced: the copy kept goes too.)
        UpdateRig rig;
        rig.files.replace_error = "Read-only file system";
        rig.update.start(1);
        rig.starter.pump();
        CHECK(!rig.runner.last().ok && rig.opened.empty());
        CHECK(std::find(rig.files.removed.begin(), rig.files.removed.end(),
                        fs::path("/home/player/.Golden_Fist_Launcher-x86_64.AppImage.previous")) !=
              rig.files.removed.end());
    }
    {
        UpdateRig rig;
        rig.update.start(1);
        rig.runner.cancel();
        rig.starter.pump();
        CHECK(!rig.runner.running());
        CHECK(rig.runner.last().cancelled);
        CHECK_EQ(rig.runner.last().title, std::string("Update cancelled"));
        CHECK(rig.opened.empty());
    }
    {
        // A test build's newer changes: Update gets its files, never its .exe's program.
        Facts f;
        f.caps = Caps::windows_caps();
        f.self_update = true;
        f.launcher_version = "0.9.0";
        f.windows.branch = "dev-test";
        f.windows.commit = std::string(40, 'a');
        f.main_news = MainNews{};
        f.main_news->ahead = 2;
        f.main_news->changes = {"Faster"};
        NoticeView n = notice_view(f);
        CHECK(n.shown && n.title == "Newer changes are on dev-test");
        CHECK(n.detail.ends_with(". Update gets them.") && n.detail.find("without a new .exe") == std::string::npos);
        f.program_in_exe = true;
        n = notice_view(f);
        CHECK(n.detail.ends_with("Update gets them; changes to the launcher program itself need a new test build."));
    }
}

// ---------------------------------------------------------------- preflight (before an install, Linux)

struct FakeProbe final : Probe {
    bool game = true;
    std::vector<std::string> missing;
    bool compiler = true, own = false;
    uint64_t free = 100'000'000'000, work_system = 1;
    bool exists(const fs::path&) override { return game; }
    std::vector<std::string> missing_cpu_features() override { return missing; }
    std::optional<Compiler> find_compiler(std::string* why) override {
        if (own) return Compiler{"/kit/toolchain/bin/clang++", "Clang 21.1.8", true};
        if (compiler) return Compiler{"/usr/bin/clang++", "clang++ 21.1.6"};
        if (why) *why = "no C++ compiler was found";
        return std::nullopt;
    }
    Distro distro() override { return Distro{"arch", "Arch Linux", "", {"arch"}, false}; }
    std::optional<uint64_t> free_space(const fs::path&) override { return free; }
    uint64_t file_system(const fs::path& folder) override { return folder.filename() == "build" ? work_system : 1; }
    uint64_t size_of(const fs::path&) override { return 0; }
};

// What the importer is told of the kit's parts: only those there (ARM64's kit has oodle_helper, not oodle.so).
void importer_parts() {
    const fs::path kit = "/kit";
    const auto names = [&](std::initializer_list<const char*> there) {
        std::string out;
        for (const auto& [name, value] : importer_environment(kit, "/usr/bin/python3", [&](const fs::path& p) {
                 return std::any_of(there.begin(), there.end(), [&](const char* file) { return p == kit / file; });
             })) {
            if (name.starts_with("TTT2_")) out += name + "=" + fs::path(value).filename().string() + " ";
        }
        return out;
    };
    CHECK_EQ(names({"t7helper.exe", "t8helper.exe", "native/decimate.so"}),
             std::string("TTT2_NATIVE_DECIMATE=decimate.so TTT2_T7HELPER=t7helper.exe TTT2_T8HELPER=t8helper.exe "));
    CHECK_EQ(names({"native/decimate.so", "native/oodle.so"}),
             std::string("TTT2_NATIVE_DECIMATE=decimate.so TTT2_NATIVE_OODLE=oodle.so "));
    CHECK_EQ(names({"native/decimate.so", "native/oodle_helper"}),
             std::string("TTT2_NATIVE_DECIMATE=decimate.so TTT2_NATIVE_OODLE_HELPER=oodle_helper "));

    // An AppImage's tools beside its kit: its gamescope is named, and its Python (no other) gets none of the player's
    // Python settings.
    const auto with = [](const fs::path& python, bool tools) {
        return importer_environment("/usr/lib/ttt2/kit", python, [&](const fs::path& p) {
            return tools && p == "/usr/lib/ttt2/tools/gamescope";
        });
    };
    auto env = with("/usr/lib/ttt2/python/bin/python3", true);
    CHECK_EQ(env["TTT2_GAMESCOPE"], std::string("/usr/lib/ttt2/tools/gamescope"));
    CHECK(env.count("PYTHONPATH") && env.count("PYTHONHOME") && env["PYTHONNOUSERSITE"] == "1");
    CHECK_EQ(env["PYTHONPATH"] + env["PYTHONHOME"], std::string());
    env = with("/usr/bin/python3", false);
    CHECK(!env.count("TTT2_GAMESCOPE") && !env.count("PYTHONPATH") && !env.count("PYTHONNOUSERSITE"));
}

void preflight() {
    current = "preflight";
    const fs::path game = "/home/player/TTT2.wua", folder = "/home/player/Games/Tekken Tag Tournament 2",
                   work = "/home/player/.cache/ttt2/build";
    FakeProbe probe;
    auto checks = run_checks(game, folder, work, probe, Processor::aarch64);
    CHECK_EQ(checks[1].detail, std::string("Has what the game program is built for (64-bit ARM)"));
    checks = run_checks(game, folder, work, probe, Processor::x86_64);
    CHECK_EQ(checks.size(), size_t(4));
    CHECK(failed_check(checks).empty());
    CHECK_EQ(checks[1].detail, std::string("Has what the game program is built for (x86-64-v3)"));
    CHECK_EQ(checks[0].detail, std::string("TTT2.wua"));
    CHECK_EQ(checks[2].detail, std::string("clang++ 21.1.6 (/usr/bin/clang++)"));
    CHECK(checks[3].detail.ends_with("needed (the game, and building its program)"));
    probe.own = true;
    checks = run_checks(game, folder, work, probe, Processor::x86_64);
    CHECK_EQ(checks[2].detail, std::string("Comes with the launcher (Clang 21.1.8)"));
    probe.own = false;

    probe.game = false;
    probe.missing = {"avx2", "bmi2", "fma"};
    probe.compiler = false;
    probe.free = 1'000'000'000;
    probe.work_system = 2;
    checks = run_checks(game, folder, work, probe, Processor::x86_64);
    CHECK_EQ(checks.size(), size_t(5));
    CHECK_EQ(failed_check(checks), std::string("Game: /home/player/TTT2.wua does not exist"));
    CHECK(checks[1].detail.starts_with("Lacks avx2, bmi2, fma: the game program needs an x86-64-v3 processor"));
    CHECK_EQ(checks[2].detail,
             std::string("No C++ compiler was found. The game program is compiled on this PC: install "
                         "Clang with"));
    CHECK_EQ(checks[2].command, std::string("sudo pacman -S --needed clang"));
    CHECK(checks[3].detail.ends_with("needed (the game): make room on that disk, or choose a folder on another"));
    CHECK_EQ(checks[4].title, std::string("Free space for building"));

    CHECK(processor_refusal({}).empty());
    CHECK_EQ(processor_refusal({"AVX2"}),
             std::string("Processor: Lacks AVX2: the game program needs an x86-64-v3 processor (Intel Haswell, AMD "
                         "Excavator or newer). If this PC has one, a virtual machine or a setting hides what it can do."));
    CHECK(processor_refusal({"AVX2", "BMI1", "BMI2", "F16C", "FMA", "LZCNT", "MOVBE"})
              .starts_with("Processor: Lacks AVX2, BMI1, BMI2, F16C, FMA, LZCNT and more: the game program needs"));

    const std::string stopped = stopped_text(139, "one\ntwo\nSegmentation fault\n", "/home/player/game.log", true);
    CHECK(stopped.starts_with("The game stopped with an error (exit code 139). Its last lines:\n"));
    CHECK(stopped.ends_with("\nAll it wrote is in /home/player/game.log."));
    // (A phone that made the game no swapchain; one made after another was refused is a picture.)
    const std::string refused = "ttt2: GPU: refused (VkResult -1000000000): a swapchain 1080x2400\n";
    const std::string none = "ttt2: GPU: no swapchain could be made\n", made = "ttt2: GPU: swapchain 2400x1080\n";
    CHECK(stopped_text(1, refused + none, "/game.log", true).starts_with("The game showed no picture: "));
    CHECK(stopped_text(1, refused + made, "/game.log", true).starts_with("The game stopped with an error (exit code 1)."));
}

// ---------------------------------------------------------------- the model, from golden cases' fixtures

json::Value fixture(const fs::path& golden, const std::string& name) {
    return json::parse(read(golden / name / "case.json")).value_or(json::Value());
}

int count_started(const FakeStarter& s, const std::string& what) {
    return static_cast<int>(std::count_if(s.started.begin(), s.started.end(), [&](const Command& c) {
        return std::find(c.argv.begin(), c.argv.end(), what) != c.argv.end();
    }));
}

// ---------------------------------------------------------------- game.ini: the player's name

void game_settings(const fs::path& golden, const fs::path& scratch) {
    current = "game.ini";
    std::error_code ec;
    fs::remove_all(scratch, ec);
    fs::create_directories(scratch, ec);
    const fs::path file = scratch / "game.ini";
    GameController g(file);
    g.load();
    // (No file: no name, no note.)
    CHECK(g.note().empty());
    CHECK(g.settings().player_name.empty());
    CHECK(g.set_name("  Mira  "));
    CHECK_EQ(g.settings().player_name, std::string("Mira"));
    CHECK(read(file).ends_with("\nplayer_name = Mira\n"));
    CHECK_EQ(game_summary(g.settings()), std::string("game.ini: player name Mira"));
    // Other lines kept.
    std::ofstream(file) << "volume = 3\nplayer_name = X\n# mine\n";
    g.load();
    CHECK_EQ(g.settings().player_name, std::string("X"));
    CHECK(g.set_name("Y"));
    CHECK_EQ(read(file), std::string("volume = 3\nplayer_name = Y\n# mine\n"));
    CHECK(g.set_name(""));
    CHECK_EQ(read(file), std::string("volume = 3\n# mine\n"));
    CHECK_EQ(game_summary(g.settings()), std::string("game.ini: no player name"));
    CHECK(g.shown().empty());
    // A name written by hand that the game shows differently: what it shows is shown, and said.
    std::ofstream(file) << "player_name = Jos\xC3\xA9\n";
    g.load();
    CHECK_EQ(g.shown(), std::string("Jos?"));
    CHECK_EQ(g.note(), std::string("game.ini's player name \u201CJos\xC3\xA9\u201D shows in the game as \u201CJos?\u201D. "
                                   "Saving a name here replaces it."));
    std::ofstream(file) << "player_name = ABCDEFGHIJKLMNOPQRST\n";
    g.load();
    CHECK_EQ(g.shown(), std::string("ABCDEFGHIJKLMNOP"));
    CHECK(!g.note().empty());
    // One the launcher would not type but the game shows as it is: no note.
    std::ofstream(file) << "player_name = A#B\n";
    g.load();
    CHECK_EQ(g.shown(), std::string("A#B"));
    CHECK(g.note().empty());
    CHECK(g.set_name("Jose"));
    CHECK_EQ(g.shown(), std::string("Jose"));
    CHECK(g.note().empty());
    // Cannot be read, cannot be saved (a folder): said, the name as the file has it.
    fs::remove(file, ec);
    fs::create_directories(file / "x", ec);
    g.load();
    CHECK_EQ(g.note(), std::string("game.ini cannot be read (it is not a file): the game shows its own name (Player in "
                                   "English) and its texts in English. Saving a name or choosing a language here "
                                   "writes it anew."));
    CHECK(g.shown().empty());
    CHECK_EQ(g.language(), std::string("en"));
    CHECK(!g.set_name("Mira"));
    CHECK(g.error().starts_with("The player name cannot be saved: "));
    CHECK(g.settings().player_name.empty());
    CHECK(!g.set_language("fr"));
    CHECK(g.error().starts_with("The language cannot be saved: "));
    CHECK_EQ(g.language(), std::string("en"));
    fs::remove_all(file, ec);

    current = "game.ini: the language";
    g.load();
    // (No file: English, no note.)
    CHECK_EQ(g.language(), std::string("en"));
    CHECK(g.language_note().empty());
    CHECK_EQ(language_summary(g.settings()), std::string("game.ini: no language"));
    CHECK(g.set_language("fr"));
    CHECK_EQ(g.language(), std::string("fr"));
    CHECK(read(file).ends_with("\nlanguage = fr\n"));
    CHECK_EQ(language_summary(g.settings()), std::string("game.ini: language fr"));
    // English is written as it is chosen.
    CHECK(g.set_language("en"));
    CHECK(read(file).ends_with("\nlanguage = en\n"));
    CHECK_EQ(g.language(), std::string("en"));
    // A code the game does not have is not written.
    CHECK(!g.set_language("xx"));
    CHECK_EQ(g.error(), std::string("The language cannot be saved: the game has no language \u201Cxx\u201D."));
    CHECK(read(file).ends_with("\nlanguage = en\n"));
    // Any case, as the game reads it; the name's lines kept.
    std::ofstream(file) << "player_name = Mira\nlanguage = DE # mine\n";
    g.load();
    CHECK_EQ(g.language(), std::string("de"));
    CHECK(g.language_note().empty());
    CHECK(g.set_language("it"));
    CHECK_EQ(read(file), std::string("player_name = Mira\nlanguage = it\n"));
    CHECK_EQ(g.shown(), std::string("Mira"));
    // One the game does not have: English shown, and said until one is chosen.
    std::ofstream(file) << "language = xx\nplayer_name = A\n";
    g.load();
    CHECK_EQ(g.language(), std::string("en"));
    CHECK_EQ(g.language_note(), std::string("game.ini's language \u201Cxx\u201D is not one the game has: the game "
                                            "shows English. Choosing one here replaces it."));
    CHECK(g.note().empty());
    CHECK(g.set_name("B")); // (the language line stays: so does its note)
    CHECK(!g.language_note().empty());
    CHECK(g.set_language("es"));
    CHECK(g.language_note().empty());
    CHECK_EQ(read(file), std::string("language = es\nplayer_name = B\n"));
    // A file that cannot be read (too large) is written anew with the language: its note goes.
    std::ofstream(file) << std::string(70 * 1024, '#');
    g.load();
    CHECK(g.note().starts_with("game.ini cannot be read ("));
    CHECK(g.set_language("ru"));
    CHECK(g.note().empty());
    CHECK_EQ(g.language(), std::string("ru"));
    CHECK(game_ini::load(file).settings.language == "ru");

    current = "game.ini: the transformation";
    std::ofstream(file) << "language = fr\n";
    g.load();
    CHECK(!g.tag_transforms());
    CHECK_EQ(tag_transforms_summary(g.settings()), std::string("game.ini: no tag_transforms"));
    CHECK(g.set_tag_transforms(true) && g.tag_transforms());
    CHECK_EQ(read(file), std::string("language = fr\ntag_transforms = yes\n"));
    CHECK_EQ(tag_transforms_summary(g.settings()), std::string("game.ini: tag_transforms yes"));
    CHECK_EQ(g.language(), std::string("fr"));
    g.load();
    CHECK(g.tag_transforms());
    CHECK(g.set_tag_transforms(false) && !g.tag_transforms());
    CHECK_EQ(read(file), std::string("language = fr\ntag_transforms = no\n"));
    // As the game reads it: another spelling, and what is neither.
    std::ofstream(file) << "tag_transforms = ON\n";
    g.load();
    CHECK(g.tag_transforms());
    std::ofstream(file) << "tag_transforms = maybe\n";
    g.load();
    CHECK(!g.tag_transforms());
    // One that cannot be read (too large) is written anew with it.
    std::ofstream(file) << std::string(70 * 1024, '#') << "\n";
    g.load();
    CHECK(!g.note().empty() && !g.tag_transforms());
    CHECK(g.set_tag_transforms(true) && g.note().empty());
    CHECK(game_ini::load(file).settings.tag_transforms == "yes");
    fs::remove(file, ec);

    current = "game.ini: the on-screen gamepad";
    std::ofstream(file) << "language = fr\n";
    g.load();
    CHECK_EQ(g.touch_gamepad(), kTouchGamepadDefault); // (none: the system's)
    CHECK_EQ(touch_gamepad_summary(g.settings()), std::string("game.ini: no touch_gamepad"));
    CHECK(g.set_touch_gamepad(kTouchAlways) && g.touch_gamepad() == kTouchAlways);
    CHECK_EQ(read(file), std::string("language = fr\ntouch_gamepad = always\n"));
    CHECK(g.set_touch_gamepad(kTouchAuto));
    CHECK_EQ(read(file), std::string("language = fr\ntouch_gamepad = auto\n"));
    CHECK_EQ(touch_gamepad_summary(g.settings()), std::string("game.ini: touch_gamepad auto"));
    CHECK(!g.set_touch_gamepad(3));
    // As the game reads it: any case; what is none of them is the system's default.
    std::ofstream(file) << "touch_gamepad = OFF\n";
    g.load();
    CHECK_EQ(g.touch_gamepad(), int{kTouchOff});
    std::ofstream(file) << "touch_gamepad = sometimes\n";
    g.load();
    CHECK_EQ(g.touch_gamepad(), kTouchGamepadDefault);
    fs::remove(file, ec);

    current = "typing a name";
    NameEditor e;
    CHECK(!e.editing());
    e.begin("", 0);
    CHECK(e.editing());
    CHECK(e.shifted()); // (an empty name starts with a capital)
    e.key('m', 0);
    CHECK_EQ(e.draft(), std::string("M"));
    CHECK(!e.shifted());
    e.key('i', 0);
    e.type("ra", 0);
    CHECK_EQ(e.draft(), std::string("Mira"));
    CHECK_EQ(e.caret(), size_t{4});
    e.left();
    e.left();
    e.type("x", 0);
    CHECK_EQ(e.draft(), std::string("Mixra"));
    e.backspace();
    CHECK_EQ(e.draft(), std::string("Mira"));
    CHECK_EQ(e.caret(), size_t{2});
    e.erase_next();
    CHECK_EQ(e.draft(), std::string("Mia"));
    e.home();
    CHECK_EQ(e.caret(), size_t{0});
    e.backspace(); // (nothing before the caret)
    CHECK_EQ(e.draft(), std::string("Mia"));
    e.end();
    e.erase_next(); // (nothing after it)
    CHECK_EQ(e.draft(), std::string("Mia"));
    e.shift();
    e.key('q', 0);
    e.key('q', 0); // (Shift for one letter)
    CHECK_EQ(e.draft(), std::string("MiaQq"));
    e.key('-', 0);
    CHECK_EQ(e.draft(), std::string("MiaQq-"));
    // What a name cannot have is not taken, and said for a moment.
    e.type("\xC3\xA9#\n", 10);
    CHECK_EQ(e.draft(), std::string("MiaQq-"));
    CHECK_EQ(e.refusal(), std::string("A control character cannot be in a name."));
    e.type("#", 10);
    CHECK_EQ(e.refusal(), std::string("\u201C#\u201D cannot be in a name."));
    e.tick(10 + NameEditor::kRefusalSeconds - .1);
    CHECK(!e.refusal().empty());
    CHECK(e.next_tick() < 1e17);
    e.tick(10 + NameEditor::kRefusalSeconds);
    CHECK(e.refusal().empty());
    CHECK(e.next_tick() > 1e17);
    // 16 characters at most (a paste cut there).
    e.type("abcdefghijklmnopqrst", 20);
    CHECK_EQ(e.draft(), std::string("MiaQq-abcdefghij"));
    CHECK_EQ(e.refusal(), std::string("A name has 16 characters at most."));
    e.clear();
    CHECK(e.draft().empty());
    CHECK(e.shifted());
    // A name from the file the game cannot show: deleted whole characters at a time.
    e.begin("Jos\xC3\xA9", 30);
    CHECK(e.refusal().empty());
    e.backspace();
    CHECK_EQ(e.draft(), std::string("Jos"));
    e.stop();
    CHECK(!e.editing());

    current = "Settings > Game";
    const json::Value installed = fixture(golden, "installed");
    replay(installed, Caps::linux_caps(), scratch / "m", {0, [&](Harness& h) {
        const fs::path game_ini = scratch / "m/game.ini";
        h.model.activate("settings", h.now);
        View v = h.model.view();
        CHECK(v.settings.has_value());
        if (!v.settings) return;
        CHECK_EQ(v.settings->game_title, std::string("Game"));
        CHECK_EQ(v.settings->display_title, std::string("Display"));
        std::vector<std::string> game, display;
        for (const SettingRow& r : v.settings->game) game.push_back(r.control.id);
        for (const SettingRow& r : v.settings->display) display.push_back(r.control.id);
        CHECK((game ==
               std::vector<std::string>{"player-name", "language", "tag-transforms", "input-delay", "touch-gamepad"}));
        // The on-screen gamepad: Automatic, Always, Off; none in game.ini: the system's (Off on a computer).
        const Action& touch = v.settings->game.back().control;
        CHECK(touch.kind == ActionKind::kChoice);
        CHECK((touch.choices == std::vector<std::string>{"Automatic", "Always", "Off"}));
        CHECK_EQ(touch.chosen, kTouchGamepadDefault);
        h.model.activate("touch-gamepad", h.now); // (the next one)
        CHECK(read(game_ini).ends_with("\ntouch_gamepad = " +
                                       std::string(kTouchGamepadValues[(kTouchGamepadDefault + 1) % 3]) + "\n"));
        h.model.choose("touch-gamepad", kTouchAlways, h.now);
        CHECK(read(game_ini).ends_with("\ntouch_gamepad = always\n"));
        CHECK_EQ(h.model.view().settings->game.back().control.describe.state, std::string("Always"));
        h.model.choose("touch-gamepad", 7, h.now);
        CHECK_EQ(h.model.said(), std::string("no such choice 7"));
        h.model.choose("touch-gamepad", kTouchOff, h.now);
        CHECK(read(game_ini).ends_with("\ntouch_gamepad = off\n"));
        v = h.model.view();
        CHECK(std::find(display.begin(), display.end(), "input-delay") == display.end());
        CHECK(std::find(display.begin(), display.end(), "fullscreen") != display.end());
        CHECK(v.settings->game[0].control.kind == ActionKind::kEntry);
        CHECK(v.settings->game[0].control.label.empty());
        CHECK_EQ(v.settings->game[0].control.describe.state, std::string("Player (the game's own)"));
        CHECK_EQ(v.settings->game[0].control.placeholder, std::string("Player"));
        CHECK(!v.settings->name_edit);
        // The language: the game's, each by its own name, English chosen while game.ini has none.
        const Action& lang = v.settings->game[1].control;
        CHECK(lang.kind == ActionKind::kChoice);
        CHECK_EQ(lang.choices.size(), std::size(cafe::host::game::kLanguages));
        for (size_t i = 0; i < lang.choices.size() && i < std::size(cafe::host::game::kLanguages); ++i)
            CHECK_EQ(lang.choices[i], std::string(i18n::find_language(cafe::host::game::kLanguages[i].code)->name));
        CHECK_EQ(lang.choices[0], std::string("English"));
        CHECK_EQ(lang.chosen, 0);
        CHECK_EQ(lang.describe.state, std::string("English"));
        CHECK(!lang.describe.explain.empty());
        // Activated: the next one; chosen: that one; written each time.
        h.model.activate("language", h.now);
        CHECK(read(game_ini).ends_with("\nlanguage = fr\n"));
        v = h.model.view();
        CHECK_EQ(v.settings->game[1].control.chosen, 1);
        CHECK_EQ(v.settings->game[1].control.describe.state, std::string("Français"));
        // (The empty name: the game's own in that language.)
        CHECK_EQ(v.settings->game[0].control.describe.state, std::string("Joueur (the game's own)"));
        CHECK_EQ(v.settings->game[0].control.placeholder, std::string("Joueur"));
        h.model.choose("language", 5, h.now);
        CHECK(read(game_ini).ends_with("\nlanguage = ru\n"));
        v = h.model.view();
        CHECK_EQ(v.settings->game[1].control.describe.state, std::string("Русский"));
        // (Russian's word is Cyrillic, which the launcher's font has not.)
        CHECK_EQ(v.settings->game[0].control.describe.state, std::string("The game's own (Player in English)"));
        CHECK_EQ(v.settings->game[0].control.placeholder, std::string("Game's own"));
        // Polish (the port's own, over English): its word is ours, in letters the font has.
        h.model.choose("language", 6, h.now);
        CHECK(read(game_ini).ends_with("\nlanguage = pl\n"));
        v = h.model.view();
        CHECK_EQ(v.settings->game[1].control.describe.state, std::string("Polski"));
        CHECK_EQ(v.settings->game[0].control.describe.state, std::string("Gracz (the game's own)"));
        CHECK_EQ(v.settings->game[0].control.placeholder, std::string("Gracz"));
        h.model.choose("language", 5, h.now);
        h.model.choose("language", 99, h.now);
        CHECK_EQ(h.model.said(), std::string("no language 99"));
        CHECK(read(game_ini).ends_with("\nlanguage = ru\n"));
        h.model.choose("language", 0, h.now);
        CHECK(read(game_ini).ends_with("\nlanguage = en\n"));
        CHECK(read(game_ini).find("language = fr") == std::string::npos); // (one line of it)
        v = h.model.view();
        CHECK_EQ(v.settings->game[0].control.describe.state, std::string("Player (the game's own)"));
        // One the game does not have, by hand: English shown, said on the page.
        std::ofstream(game_ini) << "language = Klingon\n";
        h.model.activate("settings", h.now);
        v = h.model.view();
        CHECK_EQ(v.settings->game[1].control.chosen, 0);
        CHECK(!v.settings->game_notes.empty() &&
              v.settings->game_notes[0].text.starts_with("game.ini's language \u201CKlingon\u201D is not one"));
        h.model.activate("language", h.now);
        CHECK_EQ(read(game_ini), std::string("language = fr\n"));
        CHECK(h.model.view().settings->game_notes.empty());
        std::ofstream(game_ini) << "";
        h.model.activate("settings", h.now);
        // The transformation: off at first, written as yes or no, the language kept; what the file has shown.
        h.model.choose("language", 1, h.now);
        CHECK(!h.model.view().settings->game[2].control.checked);
        h.model.activate("tag-transforms", h.now);
        CHECK(read(game_ini).ends_with("\nlanguage = fr\ntag_transforms = yes\n"));
        v = h.model.view();
        CHECK(v.settings->game[2].control.checked);
        CHECK_EQ(v.settings->game[2].control.describe.state, std::string("On"));
        h.model.activate("settings", h.now);
        CHECK(h.model.view().settings->game[2].control.checked);
        h.model.activate("tag-transforms", h.now);
        CHECK(read(game_ini).ends_with("\nlanguage = fr\ntag_transforms = no\n"));
        CHECK(!h.model.view().settings->game[2].control.checked);
        std::ofstream(game_ini) << "";
        h.model.activate("settings", h.now);
        // Input delay, now in Game: still display.ini's.
        h.model.activate("input-delay", h.now);
        CHECK(read(scratch / "m/display.ini").find("input_delay = yes") != std::string::npos);
        // Display's Deep snow and 3D Fighters on Select: on on a computer, written as no and yes again.
        for (const auto& [id, name] : {std::pair<std::string, std::string>{"deep-snow", "deep_snow"},
                                       std::pair<std::string, std::string>{"select-models", "select_models"}}) {
            const auto switch_row = [&, id = id] {
                const SettingsView sv = *h.model.view().settings;
                const auto r = std::find_if(sv.display.begin(), sv.display.end(),
                                            [&](const SettingRow& row) { return row.control.id == id; });
                return r == sv.display.end() ? std::optional<SettingRow>() : std::optional<SettingRow>(*r);
            };
            CHECK(switch_row() && switch_row()->control.checked);
            h.model.activate(id, h.now);
            CHECK(read(scratch / "m/display.ini").find("\n" + name + " = no  # ") != std::string::npos);
            CHECK(switch_row() && !switch_row()->control.checked);
            h.model.activate(id, h.now);
            CHECK(read(scratch / "m/display.ini").find("\n" + name + " = yes  # ") != std::string::npos);
        }
        // The name's keys do nothing while no name is typed.
        h.model.activate("name:done", h.now);
        CHECK_EQ(h.model.said(), std::string("no name is being typed"));
        // Typed and kept.
        h.model.activate("player-name", h.now);
        v = h.model.view();
        CHECK(v.settings->name_edit.has_value());
        if (!v.settings->name_edit) return;
        const NameEditView& ed = *v.settings->name_edit;
        CHECK_EQ(ed.placeholder, std::string("Player"));
        CHECK_EQ(ed.count, std::string("0/16"));
        CHECK(ed.shifted);
        CHECK_EQ(ed.keys.size(), size_t{5});
        std::set<std::string> ids;
        for (const auto& row : ed.keys) {
            int spans = 0;
            for (const NameKey& k : row) {
                spans += k.span;
                CHECK(ids.insert(k.key.id).second);
                CHECK(!k.key.describe.title.empty());
            }
            CHECK_EQ(spans, 10);
        }
        CHECK(ids.count("name-key:q") && ids.count("name:shift") && ids.count("name:backspace") &&
              ids.count("name:space") && ids.count("name:cancel") && ids.count("name:done"));
        CHECK_EQ(ed.keys[1][0].key.label, std::string("Q")); // (shifted)
        h.model.activate("name-key:m", h.now);
        h.model.type_name("ira", h.now);
        h.model.activate("name:space", h.now);
        h.model.activate("name-key:q", h.now);
        v = h.model.view();
        CHECK_EQ(v.settings->name_edit->draft, std::string("Mira q"));
        CHECK_EQ(v.settings->name_edit->count, std::string("6/16"));
        CHECK_EQ(v.settings->name_edit->keys[1][0].key.label, std::string("q"));
        h.model.activate("name:backspace", h.now);
        h.model.activate("name:shift", h.now);
        h.model.activate("name-key:q", h.now);
        h.model.activate("name:done", h.now);
        CHECK_EQ(h.model.said(), std::string("game.ini: player name Mira Q"));
        CHECK(read(game_ini).ends_with("player_name = Mira Q\n"));
        v = h.model.view();
        CHECK(!v.settings->name_edit);
        CHECK_EQ(v.settings->game[0].control.label, std::string("Mira Q"));
        // Cancelled: the file as it was.
        h.model.activate("player-name", h.now);
        h.model.activate("name:clear", h.now);
        h.model.type_name("Zed", h.now);
        h.model.activate("name:cancel", h.now);
        CHECK_EQ(h.model.said(), std::string("kept: game.ini: player name Mira Q"));
        CHECK(read(game_ini).ends_with("player_name = Mira Q\n"));
        // A name that cannot be kept stays typed, with why.
        h.model.activate("player-name", h.now);
        CHECK_EQ(h.model.view().settings->name_edit->draft, std::string("Mira Q"));
        h.model.activate("name:home", h.now);
        h.model.activate("name:delete", h.now);
        h.model.activate("name:end", h.now);
        h.model.activate("name:left", h.now);
        h.model.activate("name:right", h.now);
        h.model.type_name("!", h.now);
        CHECK_EQ(h.model.view().settings->name_edit->draft, std::string("ira Q!"));
        // Empty (spaces only): the game's own name, the key left out.
        h.model.activate("name:clear", h.now);
        h.model.type_name("   ", h.now);
        h.model.activate("name:done", h.now);
        CHECK_EQ(h.model.said(), std::string("game.ini: no player name"));
        CHECK(read(game_ini).find("player_name =") == std::string::npos);
        CHECK(game_ini::parse(read(game_ini)).player_name.empty());
        // Back leaves it; Settings opened again reads the file again.
        h.model.activate("player-name", h.now);
        h.model.activate("back", h.now);
        CHECK(!h.model.name().editing());
        std::ofstream(game_ini) << "player_name = Hand Made\n";
        h.model.activate("settings", h.now);
        CHECK_EQ(h.model.view().settings->game[0].control.label, std::string("Hand Made"));
        // A refusal goes after a moment.
        h.model.activate("player-name", h.now);
        h.model.type_name("\xC3\xA9", h.now);
        CHECK(!h.model.view().settings->name_edit->refusal.empty());
        h.now += NameEditor::kRefusalSeconds + .1;
        h.model.tick(h.now);
        CHECK(h.model.view().settings->name_edit->refusal.empty());
    }});

    current = "Settings > Game before the install (Linux: none)";
    replay(fixture(golden, "not-installed"), Caps::linux_caps(), scratch / "n", {0, [&](Harness& h) {
        h.model.activate("settings", h.now);
        CHECK(h.model.view().settings->game.empty());
        h.model.activate("player-name", h.now);
        CHECK_EQ(h.model.said(), std::string("no player name to type"));
        CHECK(!h.model.name().editing());
        h.model.activate("language", h.now);
        CHECK_EQ(h.model.said(), std::string("no language to choose"));
        CHECK(!fs::exists(scratch / "n/game.ini"));
    }});

    current = "Settings > Game, Windows' data folder misnamed";
    replay(installed, Caps::windows_caps(), scratch / "w", {0, [&](Harness& h) {
        h.model.mutable_facts().windows.data_problem = "name";
        h.model.activate("settings", h.now);
        const View v = h.model.view();
        CHECK(!v.settings->game.empty());
        for (const SettingRow& r : v.settings->game) CHECK(!r.control.enabled && !r.control.describe.why.empty());
        CHECK(!v.settings->game_notes.empty() && v.settings->game_notes[0].tone == Tone::kError);
        h.model.activate("player-name", h.now);
        CHECK(h.model.said().starts_with("The data folder must end in TTT2Ultimate"));
        CHECK(!h.model.name().editing());
        h.model.choose("language", 2, h.now);
        CHECK(h.model.said().starts_with("The data folder must end in TTT2Ultimate"));
    }});
}

void model_rules(const fs::path& golden, const fs::path& scratch) {
    const json::Value installed = fixture(golden, "installed");

    current = "refresh coalescing";
    replay(installed, Caps::linux_caps(), scratch / "a", {0, [](Harness& h) {
                                                              const int before = count_started(h.starter, "status");
                                                              CHECK_EQ(before, 1);
                                                              // Asked three times while the first answer is coming:
                                                              // once more after it, not three times.
                                                              h.model.activate("refresh", h.now);
                                                              h.model.activate("refresh", h.now);
                                                              h.model.activate("refresh", h.now);
                                                              CHECK(h.model.facts().status_loading);
                                                              h.settle();
                                                              CHECK_EQ(count_started(h.starter, "status"), before + 2);
                                                              CHECK(!h.model.facts().status_loading);
                                                              // Back in the window: looked at again after 5 s, not
                                                              // before.
                                                              h.now += 1;
                                                              h.model.activated(h.now);
                                                              h.settle();
                                                              CHECK_EQ(count_started(h.starter, "status"), before + 2);
                                                              h.now += LauncherModel::kStatusSeconds + 1;
                                                              h.model.activated(h.now);
                                                              h.settle();
                                                              CHECK_EQ(count_started(h.starter, "status"), before + 3);
                                                              // GitHub (main's news) again only after hours.
                                                              const int main = count_started(h.starter, "main");
                                                              h.now += LauncherModel::kReleaseSeconds + 1;
                                                              h.model.activated(h.now);
                                                              h.settle();
                                                              CHECK_EQ(count_started(h.starter, "main"), main + 1);
                                                          }});

    current = "ownership asked";
    replay(installed, Caps::linux_caps(), scratch / "a", {0, [](Harness& h) {
                                                              CHECK_EQ(count_started(h.starter, "owned"), 1);
                                                              CHECK(h.model.facts().owned.state == OwnedState::kKnown);
        // Kept for when Steam is closed next time (cache/ttt2/dlc-owned.json, written by the app).
        const auto saved = std::find_if(h.effects.begin(), h.effects.end(),
                                        [](const Effect& e) { return e.kind == Effect::Kind::kSaveOwned; });
        CHECK(saved != h.effects.end() && saved->text.starts_with("{\"owned\": {"));
                                                              // Not again on a refresh once known.
                                                              h.model.activate("refresh", h.now);
                                                              h.settle();
                                                              CHECK_EQ(count_started(h.starter, "owned"), 1);
                                                          }});
    current = "ownership not asked without Steam";
    replay(fixture(golden, "steam-closed"), Caps::linux_caps(), scratch / "a",
           {0, [](Harness& h) {
                CHECK_EQ(count_started(h.starter, "owned"), 0);
                // Add All with none addable now while some are not added: their reason, never "all are added".
                int seen = 0;
                for (const GameGroup& g : h.model.view().characters.games)
                    for (const Action& a : g.head)
                        if (a.id == "add-all:tekken8") {
                            ++seen;
                            CHECK(!a.enabled);
                            CHECK_EQ(a.why, std::string("Start Steam: Tekken 8 needs it to save their moves"));
                        }
                CHECK_EQ(seen, 1);
            }});
    current = "ownership asked again after it failed";
    replay(fixture(golden, "owned-failed"), Caps::linux_caps(), scratch / "a",
           {0, [](Harness& h) {
                CHECK_EQ(count_started(h.starter, "owned"), 1);
                h.model.activate("refresh", h.now);
                h.settle();
                CHECK_EQ(count_started(h.starter, "owned"), 2);
            }});

    current = "Play reads display.ini when pressed";
    replay(installed, Caps::linux_caps(), scratch / "b", {0, [&](Harness& h) {
                                                              std::ofstream(scratch / "b/display.ini")
                                                                  << "precompile_shaders = yes\n";
                                                              h.model.activate("play", h.now);
                                                              CHECK(h.model.task().running());
                                                              CHECK(h.model.task().spec().kind == TaskKind::kShaders);
                                                              CHECK(count_started(h.starter, "--precompile") == 1);
                                                              h.settle();
                                                              CHECK(h.model.facts().game_started_here);
                                                          }});
    current = "Play without the shaders when display.ini says no";
    replay(installed, Caps::linux_caps(), scratch / "b2", {0, [&](Harness& h) {
                                                               std::ofstream(scratch / "b2/display.ini")
                                                                   << "precompile_shaders = no\n";
                                                               h.model.activate("play", h.now);
                                                               CHECK(count_started(h.starter, "--precompile") == 0);
                                                               CHECK(h.model.facts().game_started_here);
                                                           }});
    current = "Play prepares the shaders when display.ini does not say (on by default)";
    replay(installed, Caps::linux_caps(), scratch / "b3", {0, [&](Harness& h) {
                                                               fs::remove(scratch / "b3/display.ini");
                                                               h.model.activate("play", h.now);
                                                               CHECK(h.model.task().spec().kind == TaskKind::kShaders);
                                                               CHECK(count_started(h.starter, "--precompile") == 1);
                                                               h.settle();
                                                               CHECK(h.model.facts().game_started_here);
                                                           }});

    current = "close while a task runs (Linux)";
    replay(fixture(golden, "add-ok"), Caps::linux_caps(), scratch / "c",
           {0, [](Harness& h) {
                h.starter.set_script([](Run& r) {
                    r.lines = {{"@step fighter kazumi 1 1", false}};
                    r.held = true;
                });
                h.model.activate("fighter:kazumi", h.now);
                CHECK(h.model.task().running());
                CHECK(h.model.request_close(h.now).empty());
                CHECK(h.model.view().dialog && h.model.view().dialog->id == "stop-and-quit");
                // Keep running: nothing stops.
                h.model.activate("keep-running", h.now);
                CHECK(!h.model.view().dialog);
                CHECK(h.model.task().running());
                h.model.request_close(h.now);
                h.model.activate("stop-and-quit", h.now);
                h.settle();
                CHECK(!h.model.task().running());
                CHECK(std::any_of(h.effects.begin(), h.effects.end(),
                                  [](const Effect& e) { return e.kind == Effect::Kind::kQuit; }));
            }});
    current = "the task ends while Stop and quit? asks";
    replay(fixture(golden, "add-ok"), Caps::linux_caps(), scratch / "c",
           {0, [](Harness& h) {
                h.model.activate("fighter:kazumi", h.now);
                CHECK(h.model.task().running());
                CHECK(h.model.request_close(h.now).empty());
                CHECK(h.model.view().dialog && h.model.view().dialog->id == "stop-and-quit");
                // (It ends with the question open: the question goes, nothing quits; the next Quit closes at once.)
                h.settle();
                CHECK(!h.model.task().running() && h.model.task().last().ok);
                CHECK(!h.model.view().dialog);
                CHECK(std::none_of(h.effects.begin(), h.effects.end(),
                                   [](const Effect& e) { return e.kind == Effect::Kind::kQuit; }));
                const auto e = h.model.request_close(h.now);
                CHECK(e.size() == 1 && e[0].kind == Effect::Kind::kQuit);
            }});
    current = "close while a task runs (Windows)";
    replay(fixture(golden, "add-ok"), Caps::windows_caps(), scratch / "c",
           {0, [](Harness& h) {
                h.starter.set_script([](Run& r) { r.held = true; });
                h.model.activate("fighter:kazumi", h.now);
                CHECK(h.model.task().running());
                CHECK(h.model.request_close(h.now).empty());
                CHECK(h.model.view().dialog && h.model.view().dialog->id != "stop-and-quit");
                CHECK(h.model.task().running());
            }});
    current = "close with nothing running";
    replay(installed, Caps::linux_caps(), scratch / "c", {0, [](Harness& h) {
                                                              const auto e = h.model.request_close(h.now);
                                                              CHECK(e.size() == 1 && e[0].kind == Effect::Kind::kQuit);
                                                          }});

    current = "the uninstall dialog's ids";
    replay(installed, Caps::linux_caps(), scratch / "d",
           {0, [](Harness& h) {
                h.model.activate("uninstall", h.now);
                auto d = h.model.view().dialog;
                CHECK(d && d->id == "uninstall");
                h.model.activate("uninstall-saves", h.now);
                h.model.activate("uninstall-characters", h.now);
                const auto all = actions_of(h.model.view());
                int on = 0;
                for (const Action& a : all)
                    on += (a.id == "uninstall-saves" || a.id == "uninstall-characters") && a.checked;
                CHECK_EQ(on, 2);
                const auto e = h.model.activate("uninstall-confirm", h.now);
                CHECK(e.size() == 1 && e[0].kind == Effect::Kind::kUninstall);
            }});

    current = "a refused add says why";
    replay(fixture(golden, "older-game"), Caps::linux_caps(), scratch / "e",
           {0, [](Harness& h) {
                h.model.activate("fighter:kazumi", h.now);
                CHECK(!h.model.task().running());
                CHECK_EQ(h.model.task().view().title, std::string("Cannot add characters"));
            }});

    current = "install flow";
    replay(fixture(golden, "not-installed"), Caps::linux_caps(), scratch / "h",
           {0, [](Harness& h) {
                auto e = h.model.activate("install", h.now);
                CHECK(e.size() == 1 && e[0].kind == Effect::Kind::kChooseGame);
                e = h.model.chosen_game("/home/player/TTT2.wua", h.now);
                CHECK(e.size() == 1 && e[0].kind == Effect::Kind::kChooseFolder);
                e = h.model.chosen_folder("/home/player/Games", h.now);
                CHECK(e.size() == 1 && e[0].kind == Effect::Kind::kRunPreflight);
                CHECK(h.model.facts().preflight && h.model.facts().preflight->running);
                CHECK(h.model.view().game.state == GameState::kChecking);
                // A check failed: said, shown, and nothing starts.
                h.model.preflight_done({{false, "Game", "/home/player/TTT2.wua does not exist", {}}}, h.now,
                                       e[0].generation);
                CHECK_EQ(h.model.said(), std::string("Game: /home/player/TTT2.wua does not exist"));
                CHECK(!h.model.task().running());
                bool again = false;
                for (const Action& a : actions_of(h.model.view())) again = again || a.id == "check-again";
                CHECK(again);
                // All pass: the install starts (its started record first, for Resume).
                e = h.model.activate("check-again", h.now);
                CHECK(e.size() == 1 && e[0].kind == Effect::Kind::kRunPreflight);
                h.model.preflight_done({{true, "Game", "TTT2.wua", {}}}, h.now, e[0].generation);
                CHECK(h.model.task().running());
                CHECK(h.model.task().spec().kind == TaskKind::kInstall);
                CHECK_EQ(h.env.records.size(), size_t(1));
                const auto& argv = h.model.task().spec().command.argv;
                CHECK(argv.size() == 4 && argv[1] == "install" && argv[2] == "/home/player/TTT2.wua");
            }});
    // A stopped install says what Home then offers: Resume once the folder's started record is there (ttt2 --install
    // began copying: the record stays), nothing kept before that (the program was still being built: it goes).
    for (const bool begun : {false, true}) {
        current = begun ? "a stopped install that began copying says Resume" : "a stopped install says nothing is kept";
        const json::Value none = fixture(golden, "not-installed");
        replay(none, Caps::linux_caps(), scratch / "h",
               {0, [&none, begun](Harness& h) {
                    h.starter.set_script([&none](Run& r) {
                        fixture_answer(none, r);
                        if (r.command.argv.size() > 1 && r.command.argv[1] == "install") r.held = true;
                    });
                    h.model.chosen_game("/home/player/TTT2.wua", h.now);
                    const auto e = h.model.chosen_folder("/home/player/Games", h.now);
                    h.model.preflight_done({{true, "Game", "TTT2.wua", {}}}, h.now, e[0].generation);
                    CHECK(h.model.task().running() && h.model.task().spec().kind == TaskKind::kInstall);
                    h.env.started_flag = begun;
                    const int forgot = h.env.forgot;
                    h.model.task().cancel();
                    h.settle();
                    CHECK(!h.model.task().running());
                    const TaskResult& r = h.model.task().last();
                    CHECK(r.kind == TaskKind::kInstall && r.cancelled && !r.ok);
                    CHECK_EQ(r.title, std::string("Install cancelled"));
                    CHECK_EQ(r.detail, std::string(begun ? "Resume it any time: the game's files copied so far are kept."
                                                         : "It stopped before copying the game: nothing was installed."));
                    CHECK_EQ(h.env.forgot - forgot, begun ? 0 : 1);
                }});
    }

    // An answer goes with its request only.
    current = "a preflight's answer for another folder is dropped";
    replay(fixture(golden, "not-installed"), Caps::linux_caps(), scratch / "h",
           {0, [](Harness& h) {
                h.model.chosen_game("/home/player/TTT2.wua", h.now);
                const auto a = h.model.chosen_folder("/home/player/A", h.now);
                const auto b = h.model.chosen_folder("/home/player/B", h.now);
                CHECK(a.size() == 1 && b.size() == 1 && a[0].generation != b[0].generation);
                // A's checks pass after B was chosen: nothing starts, B is still being checked.
                h.model.preflight_done({{true, "Free space", "A has room", {}}}, h.now, a[0].generation);
                CHECK(!h.model.task().running());
                CHECK(h.model.facts().preflight && h.model.facts().preflight->running &&
                      h.model.facts().preflight->folder == fs::path("/home/player/B/Tekken Tag Tournament 2"));
                // B's: the install goes into B.
                h.model.preflight_done({{true, "Free space", "B has room", {}}}, h.now, b[0].generation);
                CHECK(h.model.task().running());
                const auto& argv = h.model.task().spec().command.argv;
                CHECK(argv.size() == 4 && argv[3] == "/home/player/B/Tekken Tag Tournament 2");
            }});
    current = "a preflight checked again: the earlier answer is dropped";
    replay(fixture(golden, "not-installed"), Caps::linux_caps(), scratch / "h",
           {0, [](Harness& h) {
                h.model.chosen_game("/home/player/TTT2.wua", h.now);
                const auto first = h.model.chosen_folder("/home/player/Games", h.now);
                const auto again = h.model.activate("check-again", h.now);
                CHECK(again.size() == 1 && again[0].generation != first[0].generation);
                h.model.preflight_done({{false, "Free space", "full", {}}}, h.now, first[0].generation);
                CHECK(h.model.facts().preflight && h.model.facts().preflight->running);
                CHECK(h.model.facts().preflight->checks.empty());
                h.model.preflight_done({{true, "Free space", "room", {}}}, h.now, again[0].generation);
                CHECK(h.model.task().running());
                // (An answer that comes twice starts nothing more.)
                h.model.preflight_done({{true, "Free space", "room", {}}}, h.now, again[0].generation);
                CHECK_EQ(count_started(h.starter, "install"), 1);
            }});
    current = "a preflight passing while a task runs starts no install";
    replay(fixture(golden, "not-installed"), Caps::linux_caps(), scratch / "h",
           {0, [](Harness& h) {
                h.model.chosen_game("/home/player/TTT2.wua", h.now);
                const auto e = h.model.chosen_folder("/home/player/Games", h.now);
                TaskSpec other;
                other.kind = TaskKind::kUpdate;
                other.title = "Another task";
                other.command.argv = {"sleep", "100"};
                h.model.task().start(std::move(other), h.now);
                CHECK(h.model.task().running());
                h.model.preflight_done({{true, "Game", "TTT2.wua", {}}}, h.now, e[0].generation);
                CHECK(h.model.task().spec().title == "Another task");
                CHECK_EQ(count_started(h.starter, "install"), 0);
                CHECK_EQ(h.model.said(), std::string("Wait for it to end, then install."));
                // The checks stay, Check Again starts it later.
                CHECK(h.model.facts().preflight && !h.model.facts().preflight->running);
            }});

    // A game started elsewhere is watched until it ends (every kGameWatchSeconds, cheaply).
    current = "a game started elsewhere is watched";
    replay(installed, Caps::linux_caps(), scratch / "a",
           {0, [](Harness& h) {
                CHECK(!h.model.facts().game_running);
                CHECK(h.model.next_tick(h.now) > 1e17);
                h.env.running_outside = true;
                h.model.activate("refresh", h.now);
                h.settle();
                CHECK(h.model.facts().game_running && !h.model.facts().game_started_here);
                CHECK_EQ(h.model.view().game.pill.text, std::string("Running"));
                h.model.tick(h.now);
                const int looks = h.env.game_looks;
                CHECK(looks >= 1);
                CHECK(h.model.next_tick(h.now) <= h.now + LauncherModel::kGameWatchSeconds + 1e-9);
                // It ends: seen within kGameWatchSeconds, without a refresh.
                h.env.running_outside = false;
                h.now += 1;
                h.model.tick(h.now);
                CHECK(h.model.facts().game_running);
                CHECK_EQ(h.env.game_looks, looks);
                h.now += LauncherModel::kGameWatchSeconds;
                h.model.tick(h.now);
                CHECK(!h.model.facts().game_running);
                CHECK_EQ(h.env.game_looks, looks + 1);
                CHECK_EQ(h.model.view().game.pill.text, std::string("Installed"));
                // Nothing to watch now: no more looks.
                h.now += 10;
                h.model.tick(h.now);
                CHECK_EQ(h.env.game_looks, looks + 1);
                CHECK(h.model.next_tick(h.now) > 1e17);
            }});
    current = "display.ini changed by the game while Settings is open";
    replay(installed, Caps::linux_caps(), scratch / "a",
           {0, [](Harness& h) {
                const fs::path file = h.model.display().file();
                h.model.activate("settings", h.now);
                h.model.tick(h.now);
                std::error_code ec;
                fs::create_directories(file.parent_path(), ec);
                std::ofstream(file) << "fullscreen = yes\nfps = 1\n";
                h.now += DisplayController::kLookSeconds;
                h.model.tick(h.now);
                CHECK(h.model.display().settings().fullscreen);
                // (Elsewhere nobody looks: it is read when Settings opens.)
                h.model.activate("back", h.now);
                std::ofstream(file) << "fullscreen = no\n";
                h.now += 10;
                h.model.tick(h.now);
                CHECK(h.model.display().settings().fullscreen);
                h.model.activate("settings", h.now);
                CHECK(!h.model.display().settings().fullscreen);
            }});
    current = "a game started here is not looked for";
    replay(installed, Caps::linux_caps(), scratch / "a",
           {0, [](Harness& h) {
                h.model.activate("play", h.now);
                h.settle();  // (the shaders first: on by default)
                CHECK(h.model.facts().game_running && h.model.facts().game_started_here);
                const int looks = h.env.game_looks;
                h.now += 10;
                h.model.tick(h.now);
                CHECK_EQ(h.env.game_looks, looks);
                CHECK(h.model.next_tick(h.now) > 1e17);
            }});

    current = "Windows' commands";
    {
        Facts f;
        f.caps = Caps::windows_caps();
        f.python = "/w/python/python.exe";
        f.windows.root = "/w/files";
        f.windows.build = "/w/files/build-windows-tools";
        f.windows.config = "/w/files/local/windows-launcher.json";
        f.windows.logs = "/w/TTT2Ultimate/logs";
        WindowsCommands w;
        w.stamp = [] { return std::string("20261124-140501-123456"); };
        const Command import = w.import(f, {"kazumi", "geese"}, "geese");
        const std::vector<std::string> expected = {"/w/python/python.exe",
                                                   "-u",
                                                   "/w/files/launcher/windows/main.py",
                                                   "--build-dir",
                                                   "/w/files/build-windows-tools",
                                                   "--config",
                                                   "/w/files/local/windows-launcher.json",
                                                   "--worker",
                                                   "import",
                                                   "--cancel-file",
                                                   "/w/TTT2Ultimate/logs/import-20261124-140501-123456.cancel",
                                                   "--outfits",
                                                   "geese",
                                                   "kazumi",
                                                   "geese"};
        CHECK(import.argv == expected);
        CHECK_EQ(import.log_file.string(), std::string("/w/TTT2Ultimate/logs/import-20261124-140501-123456.log"));
        CHECK_EQ(import.cwd.string(), std::string("/w/files"));
        const auto status = w.status(f);
        CHECK(status && status->argv.size() == 9 && status->argv[7] == "--query" && status->argv[8] == "status");
        CHECK(!w.main_news(f)); // (no commit known: a project ZIP)
        CHECK(w.worker(f, TaskKind::kSetup)->argv[8] == "setup");
        CHECK(w.worker(f, TaskKind::kUpdate)->argv[8] == "upgrade");
        CHECK(w.worker(f, TaskKind::kUpdateInstalled)->argv[8] == "update");
        CHECK(!w.worker(f, TaskKind::kUninstall));
        CHECK(w.remove(f, {"kazumi"}).argv.back() == "kazumi");
        // The new launcher's other questions (launcher/windows/query.py).
        CHECK(!w.release(f)); // (no release .exe: nothing to update)
        f.self_update = true;
        CHECK(w.release(f) && w.release(f)->argv.back() == "release" && w.release(f)->argv[7] == "--query");
        const Command check = w.check(f, "import", {"kazumi", "geese"});
        const std::vector<std::string> check_tail = {"--query", "check", "--action", "import", "kazumi", "geese"};
        CHECK(std::vector<std::string>(check.argv.end() - 6, check.argv.end()) == check_tail);
        CHECK(check.input.empty() && check.mode == Command::Mode::kTask);
        const Command save = w.save_settings(f, {{"data", "C:\\Users\\Jos\xc3\xa9\\TTT2Ultimate"}, {"packs", "a\"b"}});
        CHECK_EQ(save.argv.back(), std::string("save-settings"));
        CHECK_EQ(save.input, std::string("{\"data\": \"C:\\\\Users\\\\Jos\\u00e9\\\\TTT2Ultimate\", \"packs\": \"a\\\"b\"}"));
        CHECK_EQ(json::quote("\xf0\x9f\x8e\xae\x01\xff"), std::string("\"\\ud83c\\udfae\\u0001\\ufffd\""));
        // How each runs (core/subprocess.h): the update workers never in a job nor killed, the rest tasks.
        CHECK(import.mode == Command::Mode::kTask && status->mode == Command::Mode::kTask);
        CHECK(w.worker(f, TaskKind::kLauncherUpdate)->mode == Command::Mode::kSelfUpdate);
        CHECK(w.worker(f, TaskKind::kLauncherFiles)->mode == Command::Mode::kSelfUpdate);
        CHECK(w.worker(f, TaskKind::kSetup)->mode == Command::Mode::kTask);
        // (A test build's files update: told when the program is the .exe's, which only opens newer files:
        // self_update.py then refuses changes to the program.)
        CHECK(!w.worker(f, TaskKind::kLauncherFiles)->env.count("TTT2_LAUNCHER_PROGRAM_IN_EXE"));
        f.program_in_exe = true;
        CHECK_EQ(w.worker(f, TaskKind::kLauncherFiles)->env.at("TTT2_LAUNCHER_PROGRAM_IN_EXE"), std::string("1"));
        CHECK(!w.worker(f, TaskKind::kLauncherUpdate)->env.count("TTT2_LAUNCHER_PROGRAM_IN_EXE"));
        f.program_in_exe = false;
        Facts linux_facts;
        linux_facts.install.folder = "/games/ttt2";
        LinuxCommands l;
        CHECK(l.play(linux_facts)->mode == Command::Mode::kDetached); // (the game outlives the launcher)
    }
    replay(fixture(golden, "add-ok"), Caps::windows_caps(), scratch / "i",
           {0, [](Harness& h) {
                h.model.activate("fighter:kazumi", h.now);
                CHECK(h.model.task().running());
                CHECK(!h.model.task().spec().command.cancel_file.empty());
                h.settle();
                CHECK(h.model.task().last().ok);
                CHECK_EQ(h.model.task().last().title, std::string("Added Kazumi Mishima"));
                // Linux-only items are not there to activate.
                h.model.activate("get-packages", h.now);
                CHECK_EQ(h.model.said(), std::string("no get-packages to activate"));
                h.model.activate("uninstall", h.now);
                CHECK(!h.model.view().dialog);
            }});

    current = "unknown ids";
    replay(installed, Caps::linux_caps(), scratch / "f", {0, [](Harness& h) {
                                                              h.model.activate("no-such-thing", h.now);
                                                              CHECK_EQ(h.model.said(),
                                                                       std::string("no no-such-thing to activate"));
                                                          }});
}

int activated = 0;

// Every focusable item of every case's first view does something: activated in a fresh replay, it is
// never "no <id> to activate".
void every_id(const fs::path& golden, const fs::path& scratch, const Caps& caps) {
    for (const auto& entry : fs::directory_iterator(golden)) {
        if (!fs::exists(entry.path() / "case.json")) continue;
        const std::string name = entry.path().filename().string();
        current = std::string("every id ") + caps.platform_name + " " + name;
        const json::Value c = fixture(golden, name);
        const CaseRun first = replay(c, caps, scratch / "g", {0, {}});
        std::vector<std::string> ids;
        for (const Action& a : first.actions.at("00-start")) {
            if (!a.id.empty()) ids.push_back(a.id);
        }
        // Settings' too (the same page in every case but for the game's state and the files: in three; its
        // switches write files, slow on a disk).
        if (name == "installed" || name == "not-installed" || name == "settings-files") {
            replay(c, caps, scratch / "g",
                   {0, [&](Harness& h) {
                        h.model.activate("settings", h.now);
                        for (const Action& a : actions_of(h.model.view())) {
                            if (!a.id.empty() && std::find(ids.begin(), ids.end(), a.id) == ids.end())
                                ids.push_back(a.id);
                        }
                    }});
        }
        for (const std::string& id : ids) {
            const bool settings =
                std::find_if(first.actions.at("00-start").begin(), first.actions.at("00-start").end(),
                             [&](const Action& a) { return a.id == id; }) == first.actions.at("00-start").end();
            replay(c, caps, scratch / "g",
                   {0, [&](Harness& h) {
                        if (settings) h.model.activate("settings", h.now);
                        h.model.activate(id, h.now);
                        ++activated;
                        if (h.model.said().starts_with("no ") && h.model.said().ends_with(" to activate")) {
                            fail(__FILE__, __LINE__, id + ": " + h.model.said());
                        }
                    }});
        }
    }
}

} // namespace

// Windows: Set Up Game's folders saved and every task checked (main.py --query save-settings / check) before it
// starts, each refusal in the player's words; the launcher's own update cannot be cancelled once it is replacing.
void windows_before(const fs::path& scratch) {
    current = "Windows: saved and checked before a task";
    Facts f;
    f.caps = Caps::windows_caps();
    f.python = "/w/python/python.exe";
    f.windows.root = "/w/files";
    f.windows.build = "/w/files/build-windows-tools";
    f.windows.config = "/w/files/local/windows-launcher.json";
    f.windows.logs = "/w/TTT2Ultimate/logs";
    f.windows.folders = {{"source", ""}, {"install", ""}, {"data", "/w/TTT2Ultimate"}};
    FakeEnvironment env;
    std::vector<std::string> queries; // (each program's --query or --worker word)
    std::string check_code, save_code;
    FakeStarter starter([&](Run& r) {
        const auto& a = r.command.argv;
        for (size_t i = 0; i + 1 < a.size(); ++i)
            if (a[i] == "--query" || a[i] == "--worker") queries.push_back(a[i + 1]);
        r.lines = {{"Some line a module printed first", false}, {"answer", false}};
    });
    WindowsCommands commands;
    commands.stamp = [] { return std::string("20261124-190000-1"); };
    fs::create_directories(scratch);
    KeyFile keys(scratch / "keyboard.ini");
    LauncherModel::Parts parts{commands, starter, env, keys, nullptr, {}, {}, us_key_label, {}, {}};
    parts.read_save = [&](const std::string& out, std::string*) -> std::optional<SetupProblem> {
        if (out.find("answer") == std::string::npos) return std::nullopt;
        return SetupProblem{save_code, save_code.empty() ? "" : "data", "", ""};
    };
    parts.read_check = [&](const std::string& out, std::string*) -> std::optional<SetupProblem> {
        if (out.find("answer") == std::string::npos) return std::nullopt;
        return SetupProblem{check_code, "", "", ""};
    };
    LauncherModel model(f, parts);
    double now = 100;
    const auto settle = [&] {
        for (int i = 0; i < 50; ++i) {
            starter.pump();
            model.tick(now += 0.05);
        }
    };
    settle();
    queries.clear();

    // Set Up Game: the folders chosen, confirmed: saved, checked, then the worker.
    model.chosen_game("/w/Downloads/TTT2.wua", now);
    model.chosen_folder("/w/Games/TTT2", now);
    CHECK(model.view().dialog && model.view().dialog->id == "setup");
    check_code = "installer_letters";
    model.activate("setup-confirm", now);
    settle();
    CHECK(queries.size() == 2 && queries[0] == "save-settings" && queries[1] == "check");
    CHECK(!model.task().running());
    CHECK_EQ(model.task().view().title, std::string("Setting up the game: not started"));
    CHECK(!model.task().view().detail.empty());

    check_code.clear();
    queries.clear();
    model.activate("setup-confirm", now); // (the dialog is gone: nothing)
    model.chosen_folder("/w/Games/TTT2", now);
    model.activate("setup-confirm", now);
    settle();
    // (then the status asked again: what the task changed)
    CHECK(queries.size() >= 3 && queries[0] == "save-settings" && queries[1] == "check" && queries[2] == "setup");
    CHECK_EQ(model.task().view().title, std::string("The game is set up"));

    // A refused save says which folder, in words.
    save_code = "data_name";
    queries.clear();
    model.chosen_folder("/w/Games/TTT2", now);
    model.activate("setup-confirm", now);
    settle();
    CHECK(queries.size() == 1 && queries[0] == "save-settings");
    CHECK_EQ(model.task().view().title, std::string("Setting up the game: not started"));

    // A processor the game is not built for: refused before the archive is asked for and before anything starts,
    // whatever builds or runs the game program; what does neither goes on.
    current = "Windows: a processor without x86-64-v3";
    save_code.clear();
    {
        Facts old = f;
        old.processor_lacks = {"AVX2", "BMI1", "BMI2", "F16C", "FMA", "LZCNT", "MOVBE"};
        old.builder = true;
        old.install.state = InstallState::kInstalled;
        old.install.folder = "/w/Games/TTT2";
        LauncherModel on_old(old, parts);
        const auto refused = [&](const std::string& title) {
            for (int i = 0; i < 50; ++i) {
                starter.pump();
                on_old.tick(now += 0.05);
            }
            CHECK(queries.empty());
            CHECK(!on_old.task().running());
            CHECK_EQ(on_old.task().view().title, title);
            CHECK(on_old.task().view().detail.find("Lacks AVX2, BMI1, BMI2") != std::string::npos);
        };
        queries.clear();
        for (const char* id : {"setup", "more:setup-again"}) {
            CHECK(on_old.activate(id, now).empty()); // (no archive to choose)
            refused("Setting up the game: not started");
        }
        on_old.chosen_game("/w/Downloads/TTT2.wua", now); // (opened with the launcher)
        on_old.chosen_folder("/w/Games/TTT2", now);
        on_old.activate("setup-confirm", now);
        refused("Setting up the game: not started");
        on_old.activate("more:build", now);
        refused("Building the game: not started");
        on_old.activate("more:install", now);
        refused("Installing the game: not started");
        on_old.activate("more:update", now);
        refused("Updating the installed game: not started");
        on_old.activate("update", now);
        refused("Updating the game program: not started");
        on_old.activate("update-launcher", now);
        for (int i = 0; i < 50; ++i) {
            starter.pump();
            on_old.tick(now += 0.05);
        }
        CHECK(!queries.empty() && queries[0] == "launcher");
    }

    current = "Windows: every check's sentence";
    for (const char* code : {"inputs", "tools_folder", "installer_letters", "tools_letters", "project_length",
                             "tools_length", "no_build", "no_install", "no_paths", "no_fighters", "title"}) {
        const std::string text = setup_problem_text({code, "install", "é", "C:/Games/é"});
        CHECK(!text.empty() && text.back() == '.' && text.find(code) == std::string::npos);
    }
    CHECK(setup_problem_text({"installer_letters", "install", "é", "C:/Games/é"}).find("é") != std::string::npos);
    for (const char* code : {"data_name", "relative"}) {
        const std::string text = save_problem_text({code, "data", "", ""});
        CHECK(!text.empty() && text.back() == '.' && text.find(code) == std::string::npos);
    }

    current = "Windows: no Cancel once the new launcher is put in place";
    FakeStarter held;
    held.set_script([](Run& r) {
        r.lines = {{"@step update Downloading the new launcher", false}, {"@step update Putting it in place", false}};
        r.held = true;
    });
    TaskRunner t(held, Caps::windows_caps());
    TaskSpec spec;
    spec.kind = TaskKind::kLauncherUpdate;
    spec.title = "Updating the launcher";
    spec.command.argv = {"python.exe", "main.py", "--worker", "launcher"};
    CHECK(t.start(spec, now));
    held.pump();
    t.tick(now);
    CHECK(!t.cancellable());
    CHECK(t.view().button.label.empty());
}

// ---------------------------------------------------------------- Home's UPDATE (the launcher, the game, the fighters)

const Action* action_in(const View& v, const std::string& id) {
    for (const Action& a : v.game.actions)
        if (a.id == id) return &a;
    return nullptr;
}

bool has_arg(const Command& c, const std::string& a) {
    return std::find(c.argv.begin(), c.argv.end(), a) != c.argv.end();
}
bool is_build(const Command& c) { return !c.argv.empty() && fs::path(c.argv[0]).filename() == "ttt2-build"; }
bool is_import(const Command& c) {
    return std::any_of(c.argv.begin(), c.argv.end(),
                       [](const std::string& a) { return fs::path(a).filename() == "import_character.py"; });
}
int count_runs(const FakeStarter& s, const std::function<bool(const Command&)>& which) {
    return static_cast<int>(std::count_if(s.started.begin(), s.started.end(), which));
}

void update_all(const fs::path& golden, const fs::path& scratch) {
    // -- the plan, each combination
    current = "update plan: the fighters alone";
    const json::Value installed = fixture(golden, "installed");
    replay(installed, Caps::linux_caps(), scratch / "p1", {0, [](Harness& h) {
        const UpdatePlan p = update_plan(h.model.facts());
        CHECK(!p.launcher && !p.game && p.fighters == std::vector<std::string>{"josie"} && p.later.empty());
        const View v = h.model.view();
        const Action* all = action_in(v, "update-everything");
        const Action* play = action_in(v, "play");
        CHECK(all && all->primary && all->enabled && all->label == "Update");
        CHECK(play && !play->primary && play->enabled); // (an ordinary entry)
        CHECK(!action_in(v, "update"));                  // (nothing of the game's own to update)
        CHECK(v.game.update.size() == 1 && v.game.update[0].kind == "fighters");
        CHECK_EQ(v.game.update[0].text,
                 display_name(h.model.facts(), "josie") + " gets the newest pack, made from your own Tekken 7.");
        CHECK_EQ(all->describe.explain, std::string("One part to bring up to date:"));
    }});
    // The game's program is gone: the game is built again, its record says this launcher's or not.
    replay(installed, Caps::linux_caps(), scratch / "p1-gone", {0, [](Harness& h) {
        Facts f = h.model.facts();
        CHECK(!f.no_program && !update_ready(f));
        f.no_program = true;
        CHECK(update_ready(f) && update_plan(f).game && older_game(f).empty());
        f.install.state = InstallState::kNone;
        CHECK(!update_ready(f));
    }});
    current = "update plan: the game program and the fighters";
    replay(fixture(golden, "update-ready"), Caps::linux_caps(), scratch / "p2", {0, [](Harness& h) {
        const UpdatePlan p = update_plan(h.model.facts());
        CHECK(!p.launcher && p.game && p.game_for == "0.8.0" && p.fighters.size() == 1);
        const View v = h.model.view();
        CHECK(!action_in(v, "update")); // (UPDATE does the game's: no second Update competes)
        CHECK(action_in(v, "play") && !action_in(v, "play")->primary);
        CHECK(v.game.update.size() == 2 && v.game.update[0].kind == "game" && v.game.update[1].kind == "fighters");
        CHECK(v.game.update.size() == 2 && v.game.update[0].text == "Built again for 0.8.0, from the game in its "
                                                                     "folder: a few minutes. Saves and settings stay.");
        CHECK_EQ(action_in(v, "update-everything")->describe.explain,
                 std::string("2 parts, brought up to date one after another:"));
    }});
    current = "update plan: the launcher, the game program and the fighters";
    replay(fixture(golden, "newer-release"), Caps::linux_caps(), scratch / "p3", {0, [](Harness& h) {
        const UpdatePlan p = update_plan(h.model.facts());
        CHECK(p.launcher && p.launcher_from == "0.8.0" && p.launcher_to == "0.9.0");
        CHECK(p.game && p.game_for == "0.9.0"); // (the new launcher builds it again for itself)
        const View v = h.model.view();
        CHECK(v.game.update.size() == 3 && v.game.update[0].title == "Golden Fist Launcher 0.8.0 → 0.9.0");
        CHECK(v.game.update.size() == 3 &&
              v.game.update[0].text == "Downloads 0.9.0 in place of this AppImage, which then restarts by itself and "
                                       "goes on.");
        CHECK(v.game.update.size() == 3 && v.game.update[1].text.starts_with("Built again by the new launcher, "));
        // (The notice's Update is the launcher's alone: Home's says it does all, and the app shows only that one.)
        CHECK(v.notice.shown && v.notice.whole);
        CHECK(v.notice.detail.ends_with("Update on Home gets it first, then brings the game program and the fighters "
                                        "up to date."));
    }});
    current = "update plan: an older game (no Play)";
    replay(fixture(golden, "older-game"), Caps::linux_caps(), scratch / "p4", {0, [](Harness& h) {
        const UpdatePlan p = update_plan(h.model.facts());
        // (Its fighters wait for the game no more: the game's part comes first.)
        CHECK(p.game && p.fighters.size() == 1 && p.later.empty());
        const View v = h.model.view();
        CHECK(!action_in(v, "play") && !action_in(v, "update"));
        CHECK(action_in(v, "update-everything") && action_in(v, "update-everything")->primary);
    }});
    current = "update plan: fighters partly left for later";
    replay(installed, Caps::linux_caps(), scratch / "p5", {0, [](Harness& h) {
        Facts f = h.model.facts();
        f.status->steam_running = false;
        f.status->heihachi_saved = true;
        std::string dlc_name;
        for (Fighter& x : f.status->fighters) {
            if (x.name == "josie") x.moveset_saved = true; // (saved before: no Steam needed)
            if (x.dlc != 0 && !x.of(kTekken8) && dlc_name.empty() && owns(f, x) == true) {
                x.installed = x.update = true;
                x.outdated = x.newer = false;
                dlc_name = x.name;
            }
        }
        CHECK(!dlc_name.empty());
        const UpdatePlan p = update_plan(f);
        CHECK(p.fighters == std::vector<std::string>{"josie"});
        CHECK(p.later.size() == 1 && p.later[0].first == display_name(f, dlc_name) &&
              p.later[0].second == "Start Steam: it checks that you own their DLC");
        const auto parts = update_parts(f, p);
        CHECK(parts.size() == 2 && parts[1].kind == "later" && parts[1].title == "Left for later" &&
              parts[1].text == display_name(f, dlc_name) + " (Start Steam: it checks that you own their DLC).");
        // (Only fighters that cannot be done: nothing for UPDATE, Play is suggested again.)
        for (Fighter& x : f.status->fighters)
            if (x.name == "josie") x.moveset_saved = false;
        CHECK(update_plan(f).empty() && update_plan(f).later.size() == 2);
        // (Steam runs, but which DLC is owned is not known: that is why, not Steam. Not owned: not listed.)
        f.status->steam_running = true;
        for (Fighter& x : f.status->fighters)
            if (x.name == "josie") x.update = false;
        const std::string dlc = [&] {
            for (const Fighter& x : f.status->fighters)
                if (display_name(f, x.name) == p.later[0].first) return x.name;
            return std::string();
        }();
        f.owned.answer.erase(dlc);
        f.owned.errors.clear();
        f.owned.state = OwnedState::kKnown;
        CHECK(update_plan(f).fighters.empty() && update_plan(f).later.size() == 1 &&
              update_plan(f).later[0].second == "Which Tekken 7 DLC you own is not known yet");
        f.owned.errors["tekken7"] = "the helper failed";
        CHECK(update_plan(f).later.size() == 1 &&
              update_plan(f).later[0].second ==
                  "Steam could not be asked through Tekken 7 (the helper failed): Refresh asks it again");
        f.owned.answer[dlc] = false;
        CHECK(update_plan(f).fighters.empty() && update_plan(f).later.empty());
        f.owned.answer[dlc] = true;
        CHECK(update_plan(f).fighters == std::vector<std::string>{dlc} && update_plan(f).later.empty());
    }});
    current = "update plan: nothing pending";
    replay(fixture(golden, "appimage-current"), Caps::linux_caps(), scratch / "p6", {0, [](Harness& h) {
        Facts f = h.model.facts();
        for (Fighter& x : f.status->fighters) x.update = false;
        CHECK(update_plan(f).empty());
    }});

    // -- the chain
    const json::Value ready = fixture(golden, "update-ready");
    current = "update chain: the game program, then the fighters";
    replay(ready, Caps::linux_caps(), scratch / "c1", {0, [&](Harness& h) {
        bool hold = true;
        h.starter.set_script([&](Run& r) {
            fixture_answer(ready, r);
            if (is_build(r.command) && hold) r.held = true;
        });
        h.model.activate("update-everything", h.now);
        CHECK(h.model.task().running() && h.model.task().spec().kind == TaskKind::kUpdate);
        CHECK(h.model.in_update() && h.model.update_goes_on());
        TaskView::Chain ch = h.model.view().task.chain;
        CHECK(ch.at == 1 && ch.count == 2 && ch.part == "The game program" && ch.next.size() == 1 &&
              ch.next[0].kind == "fighters" && !ch.done && !ch.waiting);
        hold = false;
        h.starter.set_script([&](Run& r) { fixture_answer(ready, r); });
        // (The held build ends.)
        h.model.task().cancel();
        h.settle();
        CHECK(!h.model.task().running());
        ch = h.model.view().task.chain;
        CHECK(ch.stopped && ch.at == 1 && !ch.done);
        CHECK_EQ(count_runs(h.starter, is_import), 0); // (a stopped part: the next never starts)
        // Try Again: from the part that stopped.
        h.model.activate("task", h.now); // (Close, as the app does first)
        h.model.activate("update-resume", h.now);
        h.settle();
        ch = h.model.view().task.chain;
        CHECK(ch.done && ch.count == 2 && !h.model.update_goes_on());
        CHECK_EQ(ch.summary, "Updated: the game program and " + display_name(h.model.facts(), "josie"));
        CHECK_EQ(count_runs(h.starter, is_build), 2);
        CHECK_EQ(count_runs(h.starter, is_import), 1);
        CHECK_EQ(h.model.updates_done(), 1); // (one sound for the whole update)
        CHECK(h.model.task().last().ok);
    }});
    current = "update chain: a failed part, Try Again goes on from it";
    replay(ready, Caps::linux_caps(), scratch / "c2", {0, [&](Harness& h) {
        int imports = 0;
        h.starter.set_script([&](Run& r) {
            fixture_answer(ready, r);
            if (is_import(r.command) && imports++ == 0) {
                r.lines = {{"@error Tekken 7 did not answer", false}};
                r.code = 1;
            }
        });
        h.model.activate("update-everything", h.now);
        h.settle();
        TaskView::Chain ch = h.model.view().task.chain;
        CHECK(ch.stopped && ch.at == 2 && ch.count == 2 && ch.part == "Fighters" && !ch.done);
        CHECK(!h.model.task().last().ok && !h.model.update_goes_on());
        CHECK_EQ(h.model.updates_done(), 0);
        h.model.activate("task", h.now);
        h.model.activate("update-resume", h.now);
        h.settle();
        ch = h.model.view().task.chain;
        CHECK(ch.done && ch.at == 2 && ch.count == 2);
        CHECK_EQ(count_runs(h.starter, is_build), 1); // (the game's part done stays done)
        CHECK_EQ(count_runs(h.starter, is_import), 2);
        CHECK_EQ(h.model.updates_done(), 1);
    }});
    current = "update chain: Cancel between two parts";
    replay(ready, Caps::linux_caps(), scratch / "c3", {0, [&](Harness& h) {
        h.model.activate("update-everything", h.now);
        // (The build's lines and end, without the tick that starts the next part.)
        h.starter.pump();
        CHECK(!h.model.task().running());
        CHECK(h.model.view().task.chain.waiting && h.model.in_update());
        h.model.activate("task", h.now);
        h.settle();
        const TaskView::Chain ch = h.model.view().task.chain;
        CHECK(ch.stopped && ch.at == 2 && !ch.waiting);
        CHECK_EQ(count_runs(h.starter, is_import), 0);
        // A new UPDATE starts from its first part again.
        h.model.activate("task", h.now);
        h.model.activate("update-everything", h.now);
        CHECK(h.model.view().task.chain.at == 1);
    }});
    current = "update chain: another task between, the result is not the update's";
    replay(installed, Caps::linux_caps(), scratch / "c4", {0, [&](Harness& h) {
        h.model.activate("update-everything", h.now);
        h.settle();
        CHECK(h.model.view().task.chain.done && h.model.view().task.chain.count == 1);
        h.model.activate("task", h.now);
        h.model.activate("get-packages", h.now);
        h.settle();
        CHECK_EQ(h.model.view().task.chain.count, 0);
    }});

    // -- the launcher's part (Linux: the AppImage) and the hand-over
    const json::Value newer = fixture(golden, "newer-release");
    const auto appimage_script = [&](std::vector<Command>& opened) {
        return [&](Run& r) {
            if (has_arg(r.command, "--version")) {
                r.lines = {{"Golden Fist Launcher 0.9.0", false}};
            } else if (r.command.argv.size() > 4 && r.command.argv[0] == "/bin/sh") {
                opened.push_back(r.command);
                r.held = true;
            } else {
                fixture_answer(newer, r);
            }
        };
    };
    current = "update chain: the launcher's part hands over to the new launcher";
    replay(newer, Caps::linux_caps(), scratch / "c5", {0, [&](Harness& h) {
        std::vector<Command> opened;
        h.starter.set_script(appimage_script(opened));
        h.model.activate("update-everything", h.now);
        CHECK(h.model.task().spec().kind == TaskKind::kLauncherUpdate);
        CHECK(h.model.view().task.chain.at == 1 && h.model.view().task.chain.count == 3);
        h.settle();
        CHECK(opened.size() == 1 && opened[0].env.count(kContinueVariable) &&
              opened[0].env.at(kContinueVariable) == "update");
        CHECK(opened.size() == 1 && opened[0].env.count(kReplacesVariable));
        CHECK(h.model.view().task.chain.handed_over && h.model.update_goes_on());
        CHECK_EQ(h.model.updates_done(), 0); // (the sound is the new launcher's, at its end)
        CHECK(std::any_of(h.effects.begin(), h.effects.end(),
                          [](const Effect& e) { return e.kind == Effect::Kind::kQuit; }));
        CHECK_EQ(count_runs(h.starter, is_build), 0); // (the new one builds it for itself)
    }});
    current = "update chain: the header's Update alone opens the new launcher without going on";
    replay(newer, Caps::linux_caps(), scratch / "c6", {0, [&](Harness& h) {
        std::vector<Command> opened;
        h.starter.set_script(appimage_script(opened));
        h.model.activate("notice-update", h.now);
        h.settle();
        CHECK(opened.size() == 1 && !opened[0].env.count(kContinueVariable));
        CHECK_EQ(h.model.view().task.chain.count, 0);
    }});
    current = "update chain: Windows' launcher part opens the new .exe to go on";
    replay(newer, Caps::windows_caps(), scratch / "c7", {0, [&](Harness& h) {
        Facts& f = h.model.mutable_facts();
        f.self_update = true;
        if (!f.newer) f.newer = Release{"0.9.0", "v0.9.0", "https://example.com/v0.9.0", "a.exe", "", 1000, ""};
        h.starter.set_script([&](Run& r) {
            fixture_answer(newer, r);
            if (has_arg(r.command, "launcher")) r.lines = {{"@launcher-updated 0.9.0", false}};
        });
        CHECK(update_plan(h.model.facts()).launcher);
        h.model.activate("update-everything", h.now);
        h.settle();
        const auto open = std::find_if(h.effects.begin(), h.effects.end(),
                                       [](const Effect& e) { return e.kind == Effect::Kind::kOpenUpdated; });
        CHECK(open != h.effects.end() && open->go_on && open->text == "0.9.0");
        CHECK(h.model.view().task.chain.handed_over);
        // (It could not be opened: the update stops here.)
        h.model.opened_updated("The file is in use", h.now);
        CHECK(h.model.view().task.chain.stopped && !h.model.view().task.chain.handed_over);
    }});

    // -- the new launcher goes on (kContinueVariable)
    current = "update continued: the rest starts by itself once the launcher has looked";
    replay(ready, Caps::linux_caps(), scratch / "k1", {0, [&](Harness& h) {
        h.starter.set_script([&](Run& r) {
            fixture_answer(ready, r);
            if (is_build(r.command)) r.held = true;
        });
        h.model.continue_update(h.now);
        h.model.tick(h.now);
        CHECK(h.model.task().running() && h.model.task().spec().kind == TaskKind::kUpdate);
        const TaskView::Chain ch = h.model.view().task.chain;
        CHECK(ch.at == 2 && ch.count == 3 && ch.part == "The game program");
        CHECK(ch.next.size() == 1 && ch.next[0].kind == "fighters");
    }});
    current = "update continued: not without the variable";
    replay(ready, Caps::linux_caps(), scratch / "k2", {0, [&](Harness& h) {
        h.now += 10;
        h.model.tick(h.now);
        CHECK(!h.model.task().running() && !h.model.in_update());
    }});
    current = "update continued: never the launcher's part again (a newer release listed)";
    replay(newer, Caps::linux_caps(), scratch / "k3", {0, [&](Harness& h) {
        std::vector<Command> opened;
        h.starter.set_script(appimage_script(opened));
        h.model.continue_update(h.now);
        h.settle();
        CHECK(opened.empty() && h.model.task().last().kind == TaskKind::kImport);
        const TaskView::Chain ch = h.model.view().task.chain;
        CHECK(ch.done && ch.count == 2);
        CHECK_EQ(ch.summary, "Updated: launcher 0.8.0 and " + display_name(h.model.facts(), "josie"));
        CHECK_EQ(h.model.updates_done(), 1);
    }});
    current = "update continued: waits while something is asked, gives up in time";
    replay(ready, Caps::linux_caps(), scratch / "k4", {0, [&](Harness& h) {
        h.model.activate("uninstall", h.now); // (a dialog open: not settled)
        h.model.continue_update(h.now);
        h.model.tick(h.now);
        CHECK(!h.model.task().running());
        h.now += LauncherModel::kContinueSeconds + 1;
        h.model.tick(h.now);
        h.model.activate("uninstall-cancel", h.now);
        h.model.tick(h.now);
        CHECK(!h.model.task().running() && !h.model.in_update());
    }});
}

// Each game's DLC characters are a group of their own (the old launcher's Tekken 8 list had them among the others).
void dlc_groups(const fs::path& golden, const fs::path& scratch) {
    current = "DLC groups";
    replay(fixture(golden, "installed"), Caps::linux_caps(), scratch, {0, [](Harness& h) {
        Facts f = h.model.facts();
        CHECK(f.status.has_value());
        const auto group = [&](const char* game) {
            for (const GameGroup& g : characters_view(f).games)
                if (g.game == game) return g;
            fail(__FILE__, __LINE__, std::string("no group of ") + game);
            return GameGroup{};
        };
        const auto has = [](const std::vector<FighterRow>& rows, const char* name) {
            return std::any_of(rows.begin(), rows.end(), [&](const FighterRow& r) { return r.name == name; });
        };
        // None of Tekken 8's is a DLC: no group.
        CHECK(group(kTekken7).dlc && !group(kTekken8).dlc);
        for (const auto& [name, display, code] :
             {std::array{"clive", "Clive Rosfield", "clv"}, std::array{"miary_zo", "Miary Zo", "mzo"}}) {
            Fighter x;
            x.name = name, x.display = display, x.code = code, x.game = kTekken8;
            x.dlc = 3145880;
            x.moveset_saved = true;
            f.status->fighters.push_back(x);
        }
        f.status->tekken8_found = true;
        f.status->tekken8_error.clear();
        f.status->steam_running = false;
        f.owned.state = OwnedState::kUnknown;
        f.owned.errors.clear();
        f.owned.has_answer = true;
        f.owned.answer["clive"] = true;
        f.owned.answer["miary_zo"] = false;
        f.task.reset();
        GameGroup g = group(kTekken8);
        CHECK(g.dlc && g.dlc->rows.size() == 2 && has(g.dlc->rows, "clive") && has(g.dlc->rows, "miary_zo"));
        CHECK(!has(g.rows, "clive") && !has(g.rows, "miary_zo") && has(g.rows, "reina"));
        CHECK_EQ(g.dlc->add_owned.id, std::string("add-all-owned:tekken8"));
        CHECK_EQ(g.dlc->expander.id, std::string("dlc:tekken8"));
        CHECK_EQ(g.dlc->pills[0].text, std::string("1 of 2 owned"));
        // (Their moves saved: added without Steam. Tekken 7's are not mixed in.)
        CHECK(owned_to_add(f, kTekken8) == std::vector<std::string>{"clive"});
        for (const std::string& name : owned_to_add(f, kTekken7)) CHECK(name != "clive");
        CHECK(g.dlc->add_owned.enabled);
        CHECK_EQ(g.dlc->notes[0].text, std::string("Your Steam account owned 1 of them last time Steam was asked. "
                                                   "Start Steam and it checks again."));
        // (Asked through its own game.)
        f.status->steam_running = true;
        f.owned.state = OwnedState::kKnown;
        f.owned.errors["tekken8"] = "the helper failed";
        CHECK(group(kTekken8).dlc->notes[0].text.find("the helper failed") != std::string::npos);
        CHECK(group(kTekken7).dlc->notes[0].text.find("the helper failed") == std::string::npos);
        f.owned.errors.clear();
        f.owned.answer.erase("clive");
        f.owned.answer.erase("miary_zo");
        f.status->tekken8_found = false;
        f.status->tekken8_error = "Tekken 8 is not installed in any Steam library";
        f.owned.state = OwnedState::kUnknown;
        g = group(kTekken8);
        CHECK_EQ(g.dlc->notes[0].text, std::string("Which DLC you own is not known: Steam is asked through Tekken 8, "
                                                   "which is not installed."));
        CHECK(!g.dlc->add_owned.enabled && !g.dlc->add_owned.describe.why.empty());
    }});
    // Add All Owned adds its game's owned ones, not the other game's.
    std::string text = read(golden / "installed" / "case.json");
    const auto insert = [&](const std::string& after, const std::string& what) {
        const size_t at = text.find(after);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) text.insert(at + after.size(), what);
    };
    insert("\"fighters\": [",
           R"({"name": "clive", "display": "Clive Rosfield", "game": "tekken8", "dlc": 3145880, "installed": false,
               "outdated": false, "newer": false, "update": false, "moveset_saved": true, "stand_in": false,
               "outfits": 0, "outfits_added": false, "needs_game": true},)");
    insert("\"owned\": {\n  \"owned\": {", "\"clive\": true,");
    const auto with_clive = json::parse(text);
    CHECK(with_clive.has_value());
    for (const char* id : {"add-all-owned", "add-all-owned:tekken8"}) {
        replay(with_clive.value_or(json::Value()), Caps::linux_caps(), scratch / "add", {0, [&](Harness& h) {
            h.settle();
            const size_t before = h.starter.started.size();
            h.model.activate(id, h.now);
            h.settle();
            std::vector<std::string> asked;
            for (size_t i = before; i < h.starter.started.size(); ++i)
                for (const std::string& arg : h.starter.started[i].argv)
                    if (arg == "clive" || arg == "geese" || arg == "noctis") asked.push_back(arg);
            const bool tekken8 = std::string_view(id).ends_with(":tekken8");
            CHECK(!asked.empty());
            for (const std::string& name : asked) CHECK((name == "clive") == tekken8);
        }});
    }
}

// A Tekken 7 fighter whose subtitles are not saved waits for Steam (Tekken 7 reads them), as one whose moves are
// not; a pack made without them is offered to update, and says why.
void subtitles_later(const fs::path& golden, const fs::path& scratch) {
    current = "subtitles not saved";
    replay(fixture(golden, "installed"), Caps::linux_caps(), scratch, {0, [](Harness& h) {
        Facts f = h.model.facts();
        CHECK(f.status.has_value());
        if (!f.status) return;
        f.task.reset();
        f.status->steam_running = false;
        f.status->heihachi_saved = true;
        Fighter* x = nullptr;
        for (Fighter& y : f.status->fighters)
            if (y.name == "josie") x = &y;
        CHECK(x != nullptr);
        if (!x) return;
        x->moveset_saved = true;
        x->installed = x->update = x->without_subtitles = true;
        x->outdated = x->newer = false;
        CHECK(addable(f, *x));
        x->subtitles_saved = false;
        CHECK(!addable(f, *x));
        CHECK_EQ(not_addable_why(f, *x), std::string("Start Steam: Tekken 7 needs it to save their subtitles"));
        UpdatePlan p = update_plan(f);
        CHECK(std::find(p.fighters.begin(), p.fighters.end(), "josie") == p.fighters.end());
        CHECK(std::any_of(p.later.begin(), p.later.end(), [](const auto& l) {
            return l.second == "Start Steam: Tekken 7 needs it to save their subtitles";
        }));
        bool said = false;
        for (const GameGroup& g : characters_view(f).games)
            for (const FighterRow& r : g.rows)
                if (r.name == "josie" && r.pill)
                    said = r.pill->text == "Update ready" &&
                           r.pill->explain.starts_with("Their intro and win subtitles could not be saved");
        CHECK(said);
        // (In English only, not every other language: those words, and it waits for Steam all the same.)
        x->without_subtitles = false;
        x->partial_subtitles = true;
        CHECK(!addable(f, *x));
        said = false;
        for (const GameGroup& g : characters_view(f).games)
            for (const FighterRow& r : g.rows)
                if (r.name == "josie" && r.pill)
                    said = r.pill->text == "Update ready" &&
                           r.pill->explain == "Their intro and win subtitles in the game's other languages are saved "
                                              "from Tekken 7 by an update; Steam must be running.";
        CHECK(said);
        x->partial_subtitles = false;
        x->without_subtitles = true;
        f.status->steam_running = true;
        CHECK(addable(f, *x));
        p = update_plan(f);
        CHECK(std::find(p.fighters.begin(), p.fighters.end(), "josie") != p.fighters.end());
        // (Moves not saved either: those are named.)
        f.status->steam_running = false;
        x->moveset_saved = false;
        CHECK_EQ(not_addable_why(f, *x), std::string("Start Steam: Tekken 7 needs it to save their moves"));
    }});
}

// The release .exe asks its files whether a newer release is out (`main.py --query release`): when it opens, and
// again after hours away, as the AppImage asks GitHub.
void windows_release(const fs::path& golden, const fs::path& scratch) {
    const auto with = [&](const std::string& release) {
        std::string text = read(golden / "installed" / "case.json");
        const std::string after = "\"name\": \"installed\",";
        const size_t at = text.find(after);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) text.insert(at + after.size(), "\"release_exe\": true, \"release\": " + release + ",");
        const auto c = json::parse(text);
        CHECK(c.has_value());
        return c.value_or(json::Value());
    };
    current = "the release .exe: a newer release";
    replay(with(R"({"newer": {"version": "0.9.0", "tag": "v0.9.0", "page": "https://example.com/v0.9.0",
                    "asset": "Golden_Fist_Launcher-x86_64.exe", "url": "https://example.com/a.exe", "size": 1000,
                    "sha256": ""}, "none": false, "error": "", "protocol": 1})"),
           Caps::windows_caps(), scratch / "a", {0, [](Harness& h) {
               h.settle();
               CHECK_EQ(count_started(h.starter, "release"), 1);
               CHECK(h.model.facts().newer && h.model.facts().newer->version == "0.9.0");
               const View v = h.model.view();
               CHECK(v.notice.shown && v.notice.title == "Version 0.9.0 of the launcher is out");
               const UpdatePlan p = update_plan(h.model.facts());
               CHECK(p.launcher && p.launcher_to == "0.9.0");
               // (Its Update is the launcher's worker, not the test build's files.)
               h.model.activate("update-launcher", h.now);
               h.settle();
               const bool worker = std::any_of(h.starter.started.begin(), h.starter.started.end(), [](const Command& c) {
                   const auto at = std::find(c.argv.begin(), c.argv.end(), "--worker");
                   return at != c.argv.end() && at + 1 != c.argv.end() && at[1] == "launcher";
               });
               CHECK(worker);
           }});
    current = "the release .exe: none newer, asked again after hours";
    replay(with(R"({"newer": null, "none": false, "error": "", "protocol": 1})"), Caps::windows_caps(),
           scratch / "b", {0, [](Harness& h) {
               h.settle();
               CHECK(!h.model.facts().newer);
               CHECK(!h.model.view().notice.shown);
               h.now += 1;
               h.model.activated(h.now);
               h.settle();
               CHECK_EQ(count_started(h.starter, "release"), 1);
               h.now += LauncherModel::kReleaseSeconds + 1;
               h.model.activated(h.now);
               h.settle();
               CHECK_EQ(count_started(h.starter, "release"), 2);
           }});
    current = "the release .exe: GitHub not asked (quietly)";
    replay(with(R"({"error": "timed out", "protocol": 1})"), Caps::windows_caps(), scratch / "c",
           {0, [](Harness& h) {
               h.settle();
               CHECK(!h.model.facts().newer);
               CHECK(!h.model.view().notice.shown);
           }});
    current = "a project ZIP's launcher: never asked";
    replay(fixture(golden, "installed"), Caps::windows_caps(), scratch / "d", {0, [](Harness& h) {
               h.settle();
               CHECK_EQ(count_started(h.starter, "release"), 0);
           }});
}

// Fighters' Add All Owned for every game: each usable game's own and owned DLC characters, in one import.
void add_all_everything(const fs::path& golden, const fs::path& scratch) {
    current = "add all owned, every game";
    std::string text = read(golden / "installed" / "case.json");
    const auto insert = [&](const std::string& after, const std::string& what) {
        const size_t at = text.find(after);
        CHECK(at != std::string::npos);
        if (at != std::string::npos) text.insert(at + after.size(), what);
    };
    insert("\"fighters\": [",
           R"({"name": "clive", "display": "Clive Rosfield", "game": "tekken8", "dlc": 3145880, "installed": false,
               "outdated": false, "newer": false, "update": false, "moveset_saved": true, "stand_in": false,
               "outfits": 0, "outfits_added": false, "needs_game": true},)");
    insert("\"owned\": {\n  \"owned\": {", "\"clive\": true,");
    const auto with_clive = json::parse(text);
    CHECK(with_clive.has_value());
    replay(with_clive.value_or(json::Value()), Caps::linux_caps(), scratch, {0, [](Harness& h) {
        h.settle();
        const Facts& f = h.model.facts();
        std::vector<std::string> expected;
        for (const char* game : {kTekken7, kTekken8})
            for (const auto& some : {base_to_add(f, game), owned_to_add(f, game)})
                expected.insert(expected.end(), some.begin(), some.end());
        const std::vector<std::string> all = all_owned_to_add(f);
        CHECK(all == expected);
        // (Both games' own and owned DLC; a DLC the account does not own, never.)
        CHECK(std::find(all.begin(), all.end(), "clive") != all.end());
        bool tekken7_dlc = false, tekken7_own = false, unowned = false;
        for (const std::string& name : all) {
            const Fighter* x = fighter(f, name);
            CHECK(x != nullptr);
            if (!x) continue;
            tekken7_dlc = tekken7_dlc || (x->of(kTekken7) && x->dlc != 0);
            tekken7_own = tekken7_own || (x->of(kTekken7) && x->dlc == 0);
            unowned = unowned || owns(f, *x) != true;
        }
        CHECK(tekken7_dlc && tekken7_own && !unowned);
        const CharactersView v = characters_view(f);
        CHECK(v.add_all_owned && v.add_all_owned->enabled && v.add_all_owned->id == "add-all-owned:all");
        // One import of them all.
        const size_t before = h.starter.started.size();
        h.model.activate("add-all-owned:all", h.now);
        CHECK(h.model.facts().task.has_value());
        CHECK(h.starter.started.size() > before);
        if (h.starter.started.size() > before) {
            const std::vector<std::string>& argv = h.starter.started[before].argv;
            for (const std::string& name : all) CHECK(std::find(argv.begin(), argv.end(), name) != argv.end());
        }
        // (A task running: it says why.)
        const CharactersView busy = characters_view(h.model.facts());
        CHECK(busy.add_all_owned && !busy.add_all_owned->enabled && !busy.add_all_owned->describe.why.empty());
    }});
    // Tekken 8 cannot be used: Tekken 7's only. Neither: none, and why.
    replay(with_clive.value_or(json::Value()), Caps::linux_caps(), scratch / "t7", {0, [](Harness& h) {
        h.settle();
        Facts f = h.model.facts();
        f.status->tekken8_found = false;
        f.status->tekken8_error = "Tekken 8 is not installed in any Steam library";
        // (Reina's pack keeps a copy of what the packs share of her: Tekken 7's can be added without Tekken 8.)
        for (Fighter& x : f.status->fighters)
            if (x.of(kTekken8)) x.needs_game = false;
        for (const std::string& name : all_owned_to_add(f)) CHECK(fighter(f, name)->of(kTekken7));
        CHECK(!all_owned_to_add(f).empty());
        f.status->tekken7_found = false;
        f.status->tekken7_error = "Tekken 7 is not installed in any Steam library";
        CHECK(all_owned_to_add(f).empty());
        const CharactersView v = characters_view(f);
        CHECK(v.add_all_owned && !v.add_all_owned->enabled);
        CHECK_EQ(v.add_all_owned->why, std::string("Neither Tekken 7, Tekken 8 nor a Tekken 3 disc image can be used to "
                                                    "add characters now."));
        // (Nothing can be added at all: Fighters says "See why" there, never "None to add".)
        CHECK(adding_blocked(f));
        f.status->tekken7_found = true;
        f.status->tekken7_error.clear();
        CHECK(!adding_blocked(f));
        f.status->numpy = false;
        CHECK(adding_blocked(f) && !can_import(f));
    }});
}

// Tekken 3's character (Gon): read from the disc image the player chooses (nothing looks for one), with an optional
// 3DS game image for his other look; both kept in the launcher's settings and passed to the importer.
void tekken3_copies(const fs::path& golden, const fs::path& scratch) {
    current = "Tekken 3's copies";
    const auto with_gon = [&](const std::string& copies, const std::string& gon) {
        std::string text = read(golden / "installed" / "case.json");
        const auto insert = [&](const std::string& after, const std::string& what) {
            const size_t at = text.find(after);
            CHECK(at != std::string::npos);
            if (at != std::string::npos) text.insert(at + after.size(), what);
        };
        insert("\"status\": {", copies + ",");
        insert("\"fighters\": [", gon + ",");
        const auto parsed = json::parse(text);
        CHECK(parsed.has_value());
        return parsed.value_or(json::Value());
    };
    const std::string none = R"("tekken3": {"found": false, "path": null, "error": "No Tekken 3 disc image chosen",
                                            "kind": "none", "title": null},
                                "look3ds": {"found": false, "path": null, "error": "No 3DS game image chosen",
                                            "kind": "none", "title": "Gon: Baku Baku Baku Baku Adventure"})";
    const std::string gon = R"({"name": "gon", "display": "Gon", "code": "gon", "game": "tekken3", "dlc": null,
                                "installed": false, "outdated": false, "newer": false, "update": false,
                                "moveset_saved": true, "outfits": 0, "outfits_added": false, "needs_game": false,
                                "look": null, "look_update": false})";
    // None chosen: his group asks for the disc image; he cannot be added yet, and is in no Add All.
    replay(with_gon(none, gon), Caps::linux_caps(), scratch / "none", {0, [](Harness& h) {
        h.settle();
        const Facts& f = h.model.facts();
        CHECK(f.status && f.status->tekken3.kind == "none" && !f.status->tekken3.chosen() && !f.status->look3ds.found);
        const Fighter* g = fighter(f, "gon");
        CHECK(g && g->of(kTekken3) && g->looks && g->look.empty());
        if (!g) return;
        CHECK(!game_usable(f, kTekken3));
        CHECK_EQ(game_name(kTekken3), std::string("Tekken 3"));
        const auto all = all_owned_to_add(f);
        CHECK(std::find(all.begin(), all.end(), "gon") == all.end());
        const CharactersView v = characters_view(f);
        const Fact *disc = nullptr, *look = nullptr;
        for (const Fact& x : v.facts) {
            if (x.id == kTekken3) disc = &x;
            if (x.id == "look3ds") look = &x;
        }
        CHECK(disc && look);
        if (!disc || !look) return;
        CHECK_EQ(disc->lines[0].text, std::string("Not chosen"));
        CHECK(disc->lines.back().actions.size() == 1 && disc->lines.back().actions[0].id == "choose-tekken3" &&
              disc->lines.back().actions[0].label == "Choose Disc Image…");
        CHECK(look->lines[0].text.starts_with("Not chosen (optional): Gon keeps"));
        CHECK(look->lines.back().actions.size() == 1 && look->lines.back().actions[0].id == "choose-3ds");
        const GameGroup* group = nullptr;
        for (const GameGroup& x : v.games)
            if (x.game == kTekken3) group = &x;
        CHECK(group != nullptr && v.games.back().game == kTekken3);
        if (!group) return;
        CHECK_EQ(group->heading, std::string("Tekken 3's characters"));
        CHECK(group->head.empty()); // (one character: his tile adds him)
        CHECK(group->rows.size() == 1 && group->rows[0].name == "gon");
        if (group->rows.size() != 1) return;
        bool add = false, choose = false;
        for (const Action& a : group->rows[0].buttons) {
            if (a.id == "fighter:gon") add = !a.enabled && a.why == tekken3_choose();
            if (a.id == "choose-tekken3") choose = a.enabled;
        }
        CHECK(add && choose);
        // Choose: the browser for the disc image; chosen: kept, saved and asked about.
        h.model.activate("choose-tekken3", h.now);
        const std::vector<Effect> fx = h.model.activate("choose-tekken3", h.now);
        CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::kChooseCopy && fx[0].text == kTekken3);
        const size_t before = h.starter.started.size();
        const std::vector<Effect> saved = h.model.chosen_copy(kTekken3, "/games/ps1/Tekken 3 (Europe).cue", h.now);
        CHECK(saved.size() == 1 && saved[0].kind == Effect::Kind::kSaveLauncher);
        CHECK_EQ(h.model.launcher_settings().tekken3_copy, std::string("/games/ps1/Tekken 3 (Europe).cue"));
        CHECK(h.starter.started.size() == before + 1);
        if (h.starter.started.size() == before + 1) {
            const std::vector<std::string>& argv = h.starter.started[before].argv;
            const auto at = std::find(argv.begin(), argv.end(), "--tekken3");
            CHECK(std::find(argv.begin(), argv.end(), "status") != argv.end());
            CHECK(at != argv.end() && at + 1 != argv.end() && *(at + 1) == "/games/ps1/Tekken 3 (Europe).cue");
            CHECK(std::find(argv.begin(), argv.end(), "--3ds") == argv.end());
        }
        // (The same again: nothing to save.)
        CHECK(h.model.chosen_copy(kTekken3, "/games/ps1/Tekken 3 (Europe).cue", h.now).empty());
        h.settle();
    }});
    // Both found, his pack made with the Tekken 3 look: an update for his 3DS look; Add passes both copies on.
    const std::string found = R"J("tekken3": {"found": true, "path": "/games/ps1/t3.cue", "error": null, "kind": null,
                                             "title": "Tekken 3 (Europe, SCES-01237), t3.bin (raw sectors)"},
                                 "look3ds": {"found": true, "path": "/games/3ds/gon.3ds", "error": null,
                                             "kind": null, "title": "Gon: Baku Baku Baku Baku Adventure"})J";
    std::string added = gon;
    for (const auto& [from, to] : {std::pair<std::string, std::string>{"\"installed\": false", "\"installed\": true"},
                                   {"\"update\": false", "\"update\": true"},
                                   {"\"look\": null", "\"look\": \"tekken3\""},
                                   {"\"look_update\": false", "\"look_update\": true"}})
        added.replace(added.find(from), from.size(), to);
    replay(with_gon(found, added), Caps::linux_caps(), scratch / "found", {0, [](Harness& h) {
        h.settle();
        LauncherSettings s = h.model.launcher_settings();
        s.tekken3_copy = "/games/ps1/t3.cue";
        s.look3ds_copy = "/games/3ds/gon.3ds";
        h.model.set_launcher_settings(s);
        const Facts& f = h.model.facts();
        const Fighter* g = fighter(f, "gon");
        CHECK(g && g->added() && g->update && g->look == "tekken3" && g->look_update);
        if (!g) return;
        CHECK(game_usable(f, kTekken3) && addable(f, *g));
        const CharactersView v = characters_view(f);
        bool said = false, choose = false, forget = false;
        for (const GameGroup& x : v.games)
            for (const FighterRow& r : x.rows)
                if (r.name == "gon" && r.pill) {
                    said = r.pill->text == "Update ready" && r.pill->explain.starts_with("Made with their Tekken 3 look");
                    for (const Action& a : r.buttons) choose = choose || a.id == "choose-tekken3";
                }
        for (const Fact& x : v.facts)
            if (x.id == "look3ds")
                for (const Action& a : x.lines.back().actions) forget = forget || a.id == "forget-3ds";
        CHECK(said && !choose && forget);
        // (His group says why too: his look, not an older version.)
        bool noted = false;
        for (const GameGroup& x : v.games)
            if (x.game == kTekken3)
                for (const Line& l : x.notes) noted = noted || l.text.starts_with("Made with their Tekken 3 look");
        CHECK(noted);
        const UpdatePlan p = update_plan(f);
        CHECK(std::find(p.fighters.begin(), p.fighters.end(), "gon") != p.fighters.end());
        // (Home's UPDATE names his game: Tekken 3, not Tekken 7.)
        const auto fighters_part = [](const std::vector<UpdatePart>& parts) {
            for (const UpdatePart& x : parts)
                if (x.kind == "fighters") return x.text;
            return std::string();
        };
        const std::string with_josie = fighters_part(update_parts(f, p));
        CHECK(with_josie.find("Gon") != std::string::npos &&
              with_josie.ends_with(" get the newest pack, made from your own Tekken 3 and Tekken 7."));
        {
            Facts alone = f;
            for (Fighter& x : alone.status->fighters)
                if (x.name != "gon") x.update = false;
            const UpdatePlan q = update_plan(alone);
            CHECK(q.fighters == std::vector<std::string>{"gon"});
            CHECK_EQ(fighters_part(update_parts(alone, q)),
                     std::string("Gon gets the newest pack, made from your own Tekken 3."));
        }
        const size_t before = h.starter.started.size();
        h.model.activate("fighter:gon", h.now);
        CHECK(h.model.task().running() && h.model.task().spec().hidden.empty()); // (nothing runs hidden for him)
        CHECK(h.starter.started.size() == before + 1);
        if (h.starter.started.size() == before + 1) {
            const Command& c = h.starter.started[before];
            CHECK(is_import(c) && has_arg(c, "gon") && has_arg(c, "--tekken3") && has_arg(c, "/games/ps1/t3.cue") &&
                  has_arg(c, "--3ds") && has_arg(c, "/games/3ds/gon.3ds"));
        }
        h.settle();
        // Forget: kept no more, the status asked without it.
        const size_t asked = h.starter.started.size();
        const std::vector<Effect> fx = h.model.activate("forget-3ds", h.now);
        CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::kSaveLauncher);
        CHECK(h.model.launcher_settings().look3ds_copy.empty() && h.model.facts().look3ds_copy.empty());
        CHECK(h.starter.started.size() == asked + 1);
        if (h.starter.started.size() == asked + 1) {
            CHECK(!has_arg(h.starter.started[asked], "--3ds") && has_arg(h.starter.started[asked], "--tekken3"));
        }
        h.settle();
    }});
    // His look switch (his panel): Tekken 3 | 3DS, the look an import gives him now checked; choosing one keeps it
    // (launcher.ini look3ds_use) and passes it on (--look); added with the other look, he is updated to it at once.
    const auto row_of = [](const CharactersView& v) -> const FighterRow* {
        for (const GameGroup& x : v.games)
            for (const FighterRow& r : x.rows)
                if (r.name == "gon") return &r;
        return nullptr;
    };
    const auto look_of = [](const FighterRow& r, const std::string& look) -> const Action* {
        for (const Action& a : r.looks)
            if (a.id == "look:" + look) return &a;
        return nullptr;
    };
    const auto both = [](Harness& h, bool use3ds = true) {
        LauncherSettings s = h.model.launcher_settings();
        s.tekken3_copy = "/games/ps1/t3.cue";
        s.look3ds_copy = "/games/3ds/gon.3ds";
        s.look3ds_use = use3ds;
        h.model.set_launcher_settings(s);
    };
    const auto arg_after = [](const Command& c, const std::string& a) {
        const auto at = std::find(c.argv.begin(), c.argv.end(), a);
        return at != c.argv.end() && at + 1 != c.argv.end() ? *(at + 1) : std::string();
    };
    current = "Tekken 3's look switch: not added";
    replay(with_gon(found, gon), Caps::linux_caps(), scratch / "look-not-added", {0, [&](Harness& h) {
        h.settle();
        both(h);
        CHECK_EQ(wanted_look(h.model.facts()), std::string(kLook3ds));
        const CharactersView v1 = characters_view(h.model.facts());
        const FighterRow* r = row_of(v1);
        CHECK(r != nullptr);
        if (!r) return;
        const Action *t3 = look_of(*r, kTekken3), *l3 = look_of(*r, kLook3ds);
        CHECK(r->looks.size() == 2 && t3 && l3);
        if (!t3 || !l3) return;
        CHECK(t3->kind == ActionKind::kSwitch && t3->label == "Tekken 3" && !t3->checked && t3->enabled);
        CHECK(l3->kind == ActionKind::kSwitch && l3->label == "3DS" && l3->checked && l3->enabled);
        CHECK(r->look_copies.size() == 2 && r->look_copies[0].id == "choose-3ds" &&
              r->look_copies[0].label == "Change 3DS Image…" && r->look_copies[1].id == "forget-3ds");
        // Tekken 3: kept and saved, the status asked with it; he is not added: nothing else runs.
        const size_t before = h.starter.started.size();
        const std::vector<Effect> fx = h.model.activate("look:tekken3", h.now);
        CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::kSaveLauncher);
        CHECK(!h.model.launcher_settings().look3ds_use && !h.model.facts().look3ds_use);
        CHECK(!h.model.task().running());
        CHECK(h.starter.started.size() == before + 1);
        if (h.starter.started.size() == before + 1) {
            const Command& c = h.starter.started[before];
            CHECK(!is_import(c) && has_arg(c, "status") && arg_after(c, "--look") == "tekken3" &&
                  arg_after(c, "--3ds") == "/games/3ds/gon.3ds");
        }
        h.settle();
        CHECK_EQ(wanted_look(h.model.facts()), std::string(kTekken3));
        const CharactersView v7 = characters_view(h.model.facts());
        r = row_of(v7);
        CHECK(r && look_of(*r, kTekken3) && look_of(*r, kTekken3)->checked && !look_of(*r, kLook3ds)->checked);
        // (The same again: nothing to save, nothing runs.)
        const size_t again = h.starter.started.size();
        CHECK(h.model.activate("look:tekken3", h.now).empty());
        CHECK(h.starter.started.size() == again && h.model.said() == "the look is tekken3 already");
        // Add: with that look (the 3DS image still named, for the log; --look tekken3 leaves it unread).
        h.model.activate("fighter:gon", h.now);
        CHECK(h.model.task().running() && !h.model.task().spec().update);
        CHECK(h.starter.started.size() == again + 1);
        if (h.starter.started.size() == again + 1) {
            const Command& c = h.starter.started[again];
            CHECK(is_import(c) && arg_after(c, "--look") == "tekken3" && arg_after(c, "--tekken3") == "/games/ps1/t3.cue");
        }
        // While a task runs: neither look can be chosen, and says why.
        const CharactersView v8 = characters_view(h.model.facts());
        r = row_of(v8);
        CHECK(r && !r->looks.empty());
        if (r)
            for (const Action& a : r->looks)
                CHECK(!a.enabled && a.why == "Another task is running: wait for it to end, then change their look.");
        const size_t running = h.starter.started.size();
        CHECK(h.model.activate("look:3ds", h.now).empty());
        CHECK(h.starter.started.size() == running && h.model.launcher_settings().look3ds_use == false);
        h.settle();
    }});
    // Added with the 3DS look: choosing Tekken 3 updates him at once (one task, an update).
    std::string added3ds = gon;
    for (const auto& [from, to] : {std::pair<std::string, std::string>{"\"installed\": false", "\"installed\": true"},
                                   {"\"look\": null", "\"look\": \"3ds\""}})
        added3ds.replace(added3ds.find(from), from.size(), to);
    current = "Tekken 3's look switch: added with the 3DS look";
    replay(with_gon(found, added3ds), Caps::linux_caps(), scratch / "look-added", {0, [&](Harness& h) {
        h.settle();
        both(h);
        const Fighter* g = fighter(h.model.facts(), "gon");
        CHECK(g && g->added() && g->look == kLook3ds && !g->update);
        const CharactersView v2 = characters_view(h.model.facts());
        const FighterRow* r = row_of(v2);
        CHECK(r && r->pill && r->pill->text == "Added" && look_of(*r, kLook3ds) && look_of(*r, kLook3ds)->checked);
        // (His own look again: nothing runs.)
        const size_t before = h.starter.started.size();
        CHECK(h.model.activate("look:3ds", h.now).empty());
        CHECK(h.starter.started.size() == before && !h.model.task().running());
        const std::vector<Effect> fx = h.model.activate("look:tekken3", h.now);
        CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::kSaveLauncher);
        CHECK(h.model.task().running() && h.model.task().spec().update &&
              h.model.task().spec().names == std::vector<std::string>{"gon"});
        CHECK_EQ(count_runs(h.starter, is_import), 1);
        CHECK(h.starter.started.size() == before + 1);
        if (h.starter.started.size() == before + 1) {
            const Command& c = h.starter.started[before];
            CHECK(is_import(c) && has_arg(c, "gon") && arg_after(c, "--look") == "tekken3");
        }
        // (A second press while it runs: refused, no second task.)
        h.model.activate("look:3ds", h.now);
        h.model.activate("look:tekken3", h.now);
        CHECK_EQ(count_runs(h.starter, is_import), 1);
        CHECK(!h.model.launcher_settings().look3ds_use);
        h.settle();
        CHECK(!h.model.task().running());
    }});
    // Added with the 3DS look, then stopped in the last step (what they share not made for him: the user's own state
    // after a Cancel): choosing Tekken 3 makes his pack again with that look, not only what they share.
    std::string stopped3ds = added3ds;
    stopped3ds.replace(stopped3ds.find("\"update\": false"), 15, R"("update": true, "update_pack": false, "unshared": true)");
    current = "Tekken 3's look switch: 3DS look, stopped in the last step";
    replay(with_gon(found, stopped3ds), Caps::linux_caps(), scratch / "look-stopped", {0, [&](Harness& h) {
        h.settle();
        both(h);
        const Fighter* g = fighter(h.model.facts(), "gon");
        CHECK(g && g->added() && g->look == kLook3ds && g->unshared && g->only_unshared());
        const size_t before = h.starter.started.size();
        h.model.activate("look:tekken3", h.now);
        CHECK(h.model.task().running() && h.model.task().spec().update &&
              h.model.task().spec().names == std::vector<std::string>{"gon"});
        CHECK(h.starter.started.size() == before + 1);
        if (h.starter.started.size() == before + 1) {
            const Command& c = h.starter.started[before];
            CHECK(is_import(c) && has_arg(c, "gon") && !has_arg(c, "--only-shared") &&
                  arg_after(c, "--look") == "tekken3");
        }
        h.settle();
    }});
    // No 3DS image chosen: the 3DS look says to choose one first (Choose 3DS Image... beside it).
    std::string disc_only = found;
    {
        const size_t at = disc_only.find("\"look3ds\"");
        disc_only = disc_only.substr(0, at) + R"("look3ds": {"found": false, "path": null, "error": "No 3DS game image chosen",
                                                  "kind": "none", "title": "Gon: Baku Baku Baku Baku Adventure"})";
    }
    current = "Tekken 3's look switch: no 3DS image";
    replay(with_gon(disc_only, gon), Caps::linux_caps(), scratch / "look-no-image", {0, [&](Harness& h) {
        h.settle();
        LauncherSettings s = h.model.launcher_settings();
        s.tekken3_copy = "/games/ps1/t3.cue";
        h.model.set_launcher_settings(s);
        CHECK_EQ(wanted_look(h.model.facts()), std::string(kTekken3));
        const CharactersView v3 = characters_view(h.model.facts());
        const FighterRow* r = row_of(v3);
        CHECK(r && look_of(*r, kTekken3) && look_of(*r, kLook3ds));
        if (!r || !look_of(*r, kLook3ds)) return;
        CHECK(look_of(*r, kTekken3)->checked && look_of(*r, kTekken3)->enabled);
        CHECK(!look_of(*r, kLook3ds)->checked && !look_of(*r, kLook3ds)->enabled &&
              look_of(*r, kLook3ds)->why == "Choose your 3DS image first.");
        CHECK(r->look_copies.size() == 1 && r->look_copies[0].id == "choose-3ds" &&
              r->look_copies[0].label == "Choose 3DS Image…");
        const size_t before = h.starter.started.size();
        CHECK(h.model.activate("look:3ds", h.now).empty());
        CHECK(h.model.said() == "Choose your 3DS image first." && h.starter.started.size() == before);
        CHECK(h.model.launcher_settings().look3ds_use); // (not changed by a refusal)
        // (A panel's choose: the same browser as the header's.)
        const std::vector<Effect> fx = h.model.activate("choose-3ds", h.now);
        CHECK(fx.size() == 1 && fx[0].kind == Effect::Kind::kChooseCopy && fx[0].text == kLook3ds);
    }});
    // Added with the 3DS look, its image forgotten: Update ready (not updated by the Forget); Tekken 3, checked, updates.
    std::string forgotten = added3ds;
    for (const auto& [from, to] : {std::pair<std::string, std::string>{"\"update\": false", "\"update\": true"},
                                   {"\"look_update\": false", "\"look_update\": true"}})
        forgotten.replace(forgotten.find(from), from.size(), to);
    current = "Tekken 3's look switch: 3DS look, image forgotten";
    replay(with_gon(disc_only, forgotten), Caps::linux_caps(), scratch / "look-forgotten", {0, [&](Harness& h) {
        h.settle();
        LauncherSettings s = h.model.launcher_settings();
        s.tekken3_copy = "/games/ps1/t3.cue";
        h.model.set_launcher_settings(s);
        const CharactersView v4 = characters_view(h.model.facts());
        const FighterRow* r = row_of(v4);
        CHECK(r && r->pill && r->pill->text == "Update ready" &&
              r->pill->explain.starts_with("Made with their look from the 3DS game, whose image is no longer chosen"));
        CHECK(!h.model.task().running());
        CHECK(r && look_of(*r, kTekken3) && look_of(*r, kTekken3)->checked && look_of(*r, kTekken3)->enabled);
        // (Pressing the look chosen while his pack has the other one: his update, which gives it.)
        h.model.activate("look:tekken3", h.now);
        CHECK(h.model.task().running() && h.model.task().spec().update);
        CHECK(!h.model.launcher_settings().look3ds_use);
        h.settle();
    }});
    // Added with the 3DS look while Tekken 3's is chosen (an update cancelled): why it is to update says so.
    current = "Tekken 3's look switch: the Tekken 3 look chosen";
    replay(with_gon(found, forgotten), Caps::linux_caps(), scratch / "look-switched", {0, [&](Harness& h) {
        h.settle();
        both(h, false);
        const CharactersView v5 = characters_view(h.model.facts());
        const FighterRow* r = row_of(v5);
        CHECK(r && r->pill && r->pill->text == "Update ready" &&
              r->pill->explain.starts_with("Made with their look from the 3DS game, and their Tekken 3 look is chosen"));
        CHECK(r && look_of(*r, kTekken3) && look_of(*r, kTekken3)->checked && look_of(*r, kLook3ds) &&
              !look_of(*r, kLook3ds)->checked && look_of(*r, kLook3ds)->enabled);
    }});
    // The disc image cannot be read: no look switch (the panel asks for the disc image).
    current = "Tekken 3's look switch: no disc image";
    replay(with_gon(none, gon), Caps::linux_caps(), scratch / "look-no-disc", {0, [&](Harness& h) {
        h.settle();
        const CharactersView v6 = characters_view(h.model.facts());
        const FighterRow* r = row_of(v6);
        CHECK(r && r->looks.empty() && r->look_copies.empty());
    }});
    // Windows: main.py gets them for the status and an import (it passes them on), never for a removal.
    Facts w;
    w.python = "python.exe";
    w.windows.root = "C:/ttt2";
    w.tekken3_copy = "D:/ps1/t3.cue";
    WindowsCommands commands;
    const std::optional<Command> status = commands.status(w);
    CHECK(status && has_arg(*status, "--tekken3") && has_arg(*status, "D:/ps1/t3.cue") && !has_arg(*status, "--3ds"));
    CHECK(has_arg(commands.import(w, {"gon"}, ""), "--tekken3"));
    CHECK(!has_arg(commands.remove(w, {"gon"}), "--tekken3"));
    CHECK(!has_arg(*status, "--look")); // (no 3DS image: no look to pass on)
    // (... and the look switch with the 3DS image, as on Linux.)
    w.look3ds_copy = "D:/3ds/gon.3ds";
    w.look3ds_use = false;
    const std::optional<Command> status2 = commands.status(w);
    CHECK(status2 && arg_after(*status2, "--look") == "tekken3" && arg_after(*status2, "--3ds") == "D:/3ds/gon.3ds");
    CHECK(arg_after(commands.import(w, {"gon"}, ""), "--look") == "tekken3");
    CHECK(!has_arg(commands.remove(w, {"gon"}), "--look"));
    w.look3ds_use = true;
    CHECK(arg_after(commands.import(w, {"gon"}, ""), "--look") == "3ds");
}

// A character whose add or update was stopped before what all added characters share was made again: their pack is
// made, the select screen is not. "Update ready", saying so; Update only makes what they share (no game is read).
void finish_shared(const fs::path& golden, const fs::path& scratch) {
    current = "an add stopped before what they share";
    const auto with_gon = [&](const std::string& gon) {
        std::string text = read(golden / "installed" / "case.json");
        const size_t at = text.find("\"fighters\": [");
        CHECK(at != std::string::npos);
        if (at != std::string::npos) text.insert(at + 14, gon + ",");
        const auto parsed = json::parse(text);
        CHECK(parsed.has_value());
        return parsed.value_or(json::Value());
    };
    // (No Tekken 3 disc image chosen: his game cannot be read now; finishing does not need it.)
    const std::string gon = R"({"name": "gon", "display": "Gon", "code": "gon", "game": "tekken3", "dlc": null,
                                "installed": true, "outdated": false, "newer": false, "update": true,
                                "update_pack": false, "unshared": true,
                                "moveset_saved": true, "outfits": 0, "outfits_added": false, "needs_game": false,
                                "look": "tekken3", "look_update": false})";
    const json::Value finish_case = with_gon(gon);
    replay(finish_case, Caps::linux_caps(), scratch / "finish", {0, [&finish_case](Harness& h) {
        h.settle();
        const Facts& f = h.model.facts();
        const Fighter* g = fighter(f, "gon");
        CHECK(g && g->added() && g->update && g->unshared && !g->update_pack && g->only_unshared());
        if (!g) return;
        CHECK(!game_usable(f, kTekken3) && finishes_shared(f, *g) && addable(f, *g));
        const CharactersView v = characters_view(f);
        bool said = false, update = false, noted = false;
        for (const GameGroup& x : v.games) {
            for (const FighterRow& r : x.rows) {
                if (r.name != "gon") continue;
                said = r.pill && r.pill->text == "Update ready" &&
                       r.pill->explain.starts_with("Adding or updating them was stopped before the select screen");
                for (const Action& a : r.buttons) update = update || (a.id == "fighter:gon" && a.enabled);
            }
            for (const Line& l : x.notes) {
                if (!l.text.starts_with("Adding or updating Gon was stopped")) continue;
                for (const Action& a : l.actions) noted = noted || a.enabled;
            }
        }
        CHECK(said && update && noted);
        const UpdatePlan p = update_plan(f);
        CHECK(std::find(p.fighters.begin(), p.fighters.end(), "gon") != p.fighters.end() && p.later.empty());
        // (Home's UPDATE: his game is not read, what they all share is made again with him in.)
        for (const UpdatePart& x : update_parts(f, p))
            if (x.kind == "fighters")
                CHECK(x.text.ends_with(" made from your own Tekken 7. Gon was stopped in the last step of being added or "
                                       "updated: the select screen and the pictures all added characters share are made "
                                       "again with them in."));
        // (It fails the first time: the task screen's Try Again starts the same again.)
        h.starter.set_script([&finish_case](Run& r) {
            if (!is_import(r.command)) return fixture_answer(finish_case, r);
            r.lines = {{"@step shared", false}, {"@error The installed game's folder cannot be read", false}};
            r.code = 1;
        });
        const size_t before = h.starter.started.size();
        h.model.activate("fighter:gon", h.now);
        CHECK(h.model.task().running() && h.model.task().spec().update && h.model.task().spec().hidden.empty());
        CHECK(h.model.task().spec().updating == std::vector<std::string>{"gon"}); // ("Updating Gon")
        CHECK(h.starter.started.size() == before + 1);
        if (h.starter.started.size() == before + 1) {
            const Command& c = h.starter.started[before];
            CHECK(is_import(c) && has_arg(c, "gon") && has_arg(c, "--only-shared") && !has_arg(c, "--outfits"));
        }
        // Try Again: refused while it runs (it says why), then the same again.
        h.model.activate("task-again", h.now);
        CHECK(h.starter.started.size() == before + 1);
        CHECK(h.model.view().dialog && h.model.view().dialog->title == "Another task is running");
        h.model.activate("message-ok", h.now);
        h.settle();
        CHECK(!h.model.task().running() && !h.model.task().last().ok);
        h.starter.set_script([&finish_case](Run& r) { fixture_answer(finish_case, r); });
        const size_t failed = h.starter.started.size();
        h.model.activate("task-again", h.now);
        CHECK(h.model.task().running() && h.model.task().spec().kind == TaskKind::kImport &&
              h.model.task().spec().names == std::vector<std::string>{"gon"});
        CHECK(h.starter.started.size() == failed + 1);
        if (h.starter.started.size() == failed + 1)
            CHECK(is_import(h.starter.started.back()) && has_arg(h.starter.started.back(), "--only-shared"));
        h.settle();
    }});
    // Their pack to update too: a whole update, which needs their game (not usable here).
    std::string both = gon;
    both.replace(both.find("\"update_pack\": false"), 20, "\"update_pack\": true");
    replay(with_gon(both), Caps::linux_caps(), scratch / "both", {0, [](Harness& h) {
        h.settle();
        const Facts& f = h.model.facts();
        const Fighter* g = fighter(f, "gon");
        CHECK(g && g->unshared && g->update_pack && !g->only_unshared() && !finishes_shared(f, *g));
        const CharactersView v = characters_view(f);
        for (const GameGroup& x : v.games)
            for (const FighterRow& r : x.rows)
                if (r.name == "gon")
                    for (const Action& a : r.buttons)
                        if (a.id == "fighter:gon") CHECK(!a.enabled);
    }});
    // (An older importer's status, without "update_pack": "update" is the pack's.)
    std::string older = gon;
    older.replace(older.find("\"update_pack\": false, \"unshared\": true,"), 39, "");
    replay(with_gon(older), Caps::linux_caps(), scratch / "older", {0, [](Harness& h) {
        h.settle();
        const Fighter* g = fighter(h.model.facts(), "gon");
        CHECK(g && g->update && g->update_pack && !g->unshared && !g->only_unshared());
    }});
    // Windows: the worker's own action (no moves are saved for it), with the copies an import gets, no outfits.
    Facts w;
    w.python = "python.exe";
    w.windows.root = "C:/ttt2";
    w.tekken3_copy = "D:/ps1/t3.cue";
    WindowsCommands commands;
    const Command c = commands.import(w, {"gon"}, "gon", true);
    const auto worker = std::find(c.argv.begin(), c.argv.end(), "--worker");
    CHECK(worker != c.argv.end() && worker + 1 != c.argv.end() && *(worker + 1) == "shared");
    CHECK(has_arg(c, "--tekken3") && has_arg(c, "gon"));
    const auto outfits = std::find(c.argv.begin(), c.argv.end(), "--outfits");
    CHECK(outfits != c.argv.end() && outfits + 1 != c.argv.end() && *(outfits + 1) == "none");
    LinuxCommands linux_commands;
    Facts l;
    l.python = "/usr/bin/python3";
    l.importer = "/opt/importer";
    const Command lc = linux_commands.import(l, {"gon"}, "gon", true);
    CHECK(has_arg(lc, "--only-shared") && !has_arg(lc, "--outfits") && has_arg(lc, "--progress"));
}

// The Windows worker's Set Up Game, its Update and an add with the tools got first, as the task strip shows them line
// by line: a bar that moves from the first step and never goes back, the step's words and how far it is (MB, files).
void windows_worker_bar() {
    current = "windows worker bar";
    FakeStarter starter;
    TaskRunner t(starter, Caps::windows_caps());
    t.set_names({{"kazumi", "Kazumi Mishima"}});
    struct Seen {
        double fraction;
        std::string detail;
    };
    const auto run = [&](TaskKind kind, const std::string& title, std::vector<std::string> lines) {
        starter.set_script([lines](Run& r) {
            for (const std::string& l : lines) r.lines.push_back({l, false});
        });
        TaskSpec spec;
        spec.kind = kind;
        spec.title = title;
        spec.command.argv = {"python.exe", "main.py", "--worker", "setup"};
        spec.names = {"kazumi"};
        std::vector<Seen> seen;
        CHECK(t.start(spec, 600));
        starter.pump([&] {
            if (t.running()) seen.push_back({t.view().fraction, t.view().detail});
        });
        t.tick(600);
        CHECK(!t.running() && t.last().ok);
        bool rising = true;
        for (size_t i = 1; i < seen.size(); ++i) rising = rising && seen[i].fraction >= seen[i - 1].fraction - 1e-12;
        CHECK(rising);
        return seen;
    };
    const std::vector<std::string> worker = {
        "@step tools Getting the missing Windows tools ready",
        "@step tools Getting the C compiler",
        "@progress 52428800 104857600",
        "@progress 104857600 104857600",
        "@step tools Unpacking the C compiler",
        "@progress 734003200 734003200",
        "@step dependencies Preparing graphics libraries",
        "@progress 605 1210",
        "@step tools Building game preparation tools",
        "@progress 412 412",
        "@step source Checking your own Wii U game",
        "@step generate Preparing game code from your own copy",
        "@step build Building the Windows game",
        "@progress 1701 3402",
        "@progress 3402 3402",
        "@step install Installing the game",
    };
    const std::vector<Seen> setup = run(TaskKind::kSetup, "Setting up the game", worker);
    CHECK_EQ(setup.size(), worker.size());
    if (setup.size() == worker.size()) {
        CHECK(setup[0].fraction == 0);
        CHECK_EQ(setup[0].detail, std::string("Getting the missing Windows tools ready · 0%"));
        CHECK_EQ(setup[2].detail, std::string("Getting the C compiler · 52.4 of 104.9 MB · 1%"));
        CHECK_EQ(setup[7].detail, std::string("Preparing graphics libraries · 605 of 1,210 files · 12%"));
        CHECK(std::fabs(setup[8].fraction - 0.18) < 1e-9);
        CHECK_EQ(setup[13].detail, std::string("Building the Windows game · 1,701 of 3,402 files · 60%"));
        CHECK(std::fabs(setup[15].fraction - 0.88) < 1e-9);
    }
    // (The game's Update: the worker's "upgrade", the same steps.)
    const std::vector<Seen> update = run(TaskKind::kUpdate, "Updating the game", worker);
    CHECK(update.size() == worker.size() && update[0].fraction == 0 && std::fabs(update[15].fraction - 0.88) < 1e-9);
    // An add: the C compiler got first, within the first tenth of the bar; the fighter after it.
    const std::vector<Seen> add = run(TaskKind::kImport, "Adding Kazumi Mishima",
                                      {"@step tools Getting the C compiler", "@progress 52428800 104857600",
                                       "@step fighter kazumi 1 1", "@progress 410 820 voice", "@added kazumi",
                                       "@step shared", "@progress 12 24", "@done"});
    CHECK_EQ(add.size(), size_t{8});
    if (add.size() == 8) {
        CHECK_EQ(add[1].detail, std::string("Getting the C compiler · 52.4 of 104.9 MB · 2%"));
        CHECK(std::fabs(add[2].fraction - 0.1) < 1e-9);
        CHECK_EQ(add[3].detail, std::string("Adding Kazumi Mishima · Voice · 38%"));
    }
    // The C compiler got AND unpacked first (an add, a remove): its bytes in MB, the bar rising through both (run()
    // checks it never goes back) and on into the fighter's or the shared step.
    const std::vector<std::string> tools = {"@step tools Getting the C compiler", "@progress 64800000 162000000",
                                            "@progress 162000000 162000000", "@step tools Unpacking the C compiler",
                                            "@progress 207000000 690000000", "@progress 690000000 690000000"};
    std::vector<std::string> lines = tools;
    for (const char* l : {"@step fighter kazumi 1 1", "@progress 410 820 voice", "@added kazumi", "@step shared",
                          "@progress 12 24", "@done"})
        lines.push_back(l);
    const std::vector<Seen> add2 = run(TaskKind::kImport, "Adding Kazumi Mishima", lines);
    CHECK_EQ(add2.size(), lines.size());
    if (add2.size() == lines.size()) {
        CHECK_EQ(add2[1].detail.substr(0, 46), std::string("Getting the C compiler · 64.8 of 162.0 MB · "));
        CHECK_EQ(add2[4].detail.substr(0, 49), std::string("Unpacking the C compiler · 207.0 of 690.0 MB · "));
        CHECK(add2[5].fraction <= 0.1 + 1e-9 && add2[6].fraction >= add2[5].fraction);
    }
    lines = tools;
    for (const char* l : {"@step shared", "@progress 12 24", "@progress 24 24", "@removed kazumi", "@done"})
        lines.push_back(l);
    const std::vector<Seen> remove = run(TaskKind::kRemove, "Removing Kazumi Mishima", lines);
    CHECK_EQ(remove.size(), lines.size());
    if (remove.size() == lines.size()) {
        CHECK_EQ(remove[1].detail.substr(0, 46), std::string("Getting the C compiler · 64.8 of 162.0 MB · "));
        CHECK_EQ(remove[4].detail.substr(0, 49), std::string("Unpacking the C compiler · 207.0 of 690.0 MB · "));
        CHECK(remove[5].fraction <= 0.1 + 1e-9 && remove[7].fraction > remove[5].fraction);
    }
}

// Remove asks first ("Remove Josie Rizal?": Keep focused and Escape's, Remove destructive), whichever button removes
// (their Remove, their row's main button while it removes them); Keep starts nothing; Remove removes them, once. It
// says whether Add can make them again now, and why not. What refuses Update refuses Remove before any question: a task
// running, a game the importer cannot read (its Remove and Remove All dimmed with that why).
void remove_asks(const fs::path& golden, const fs::path& scratch) {
    current = "remove asks";
    const auto c = json::parse(read(golden / "installed" / "case.json"));
    CHECK(c.has_value());
    if (!c) return;
    replay(*c, Caps::linux_caps(), scratch / "installed", {0, [](Harness& h) {
        h.settle();
        const size_t before = h.starter.started.size();
        const auto removes = [&h] {
            return std::count_if(h.starter.started.begin(), h.starter.started.end(),
                                 [](const Command& c) { return has_arg(c, "--remove"); });
        };
        for (const char* id : {"remove:josie", "fighter:lucky_chloe"}) {
            h.model.activate(id, h.now);
            const std::optional<Dialog> d = h.model.view().dialog;
            CHECK(d && d->id == "remove" && d->default_id == "remove-keep" && d->cancel == "remove-keep");
            if (!d) continue;
            CHECK_EQ(d->title, std::string(std::string(id) == "remove:josie" ? "Remove Josie Rizal?" : "Remove Lucky Chloe?"));
            CHECK_EQ(d->text, std::string("Their pack is deleted: they leave the select screen. You can add them again "
                                          "later."));
            CHECK(d->buttons.size() == 2 && d->buttons[0].id == "remove-keep" && !d->buttons[0].destructive &&
                  d->buttons[1].id == "remove-confirm" && d->buttons[1].destructive);
            CHECK(!h.model.task().running() && h.starter.started.size() == before);
            h.model.activate(d->cancel, h.now); // (Escape, B, Keep)
            CHECK(!h.model.view().dialog && !h.model.task().running() && h.starter.started.size() == before);
        }
        h.model.activate("remove:josie", h.now);
        h.model.activate("remove-confirm", h.now);
        CHECK(!h.model.view().dialog && h.model.task().running() &&
              h.model.task().spec().kind == TaskKind::kRemove &&
              h.model.task().spec().names == std::vector<std::string>{"josie"});
        CHECK(h.starter.started.size() == before + 1);
        // (While it runs: refused at once, no question.)
        h.model.activate("remove:lucky_chloe", h.now);
        CHECK(h.model.view().dialog && h.model.view().dialog->id != "remove");
        h.model.activate("message-ok", h.now);
        h.settle();
        CHECK_EQ(removes(), 1L);
        // Their game gone: removed, they cannot be added again now (the question says it, and why).
        Facts gone = h.model.facts();
        gone.status->tekken7_found = false;
        const Fighter* chloe = fighter(gone, "lucky_chloe");
        CHECK(chloe != nullptr);
        if (!chloe) return;
        const Dialog d = remove_view(gone, *chloe);
        CHECK(d.text.starts_with("Their pack is deleted: they leave the select screen. They cannot be added again now. "));
        CHECK(d.lines.size() == 2 && d.lines[1].tone == Tone::kWarning && !add_back_why(gone, *chloe).empty());
        // (One fighter's pack, said so; the importer's reason ended as a sentence, in the text and on its line.)
        CHECK(!d.lines.empty() && d.lines[0].text == "Lucky Chloe: their pack, from the game.");
        CHECK(d.text.ends_with(".") && d.lines.size() == 2 && d.lines[1].text.ends_with("."));
        CHECK_EQ(full_sentence("not installed in any Steam library"), std::string("Not installed in any Steam library."));
        CHECK_EQ(full_sentence("Choose your 3DS image first."), std::string("Choose your 3DS image first."));
        CHECK_EQ(full_sentence("Is it there? "), std::string("Is it there?"));
        CHECK(add_back_why(h.model.facts(), *fighter(h.model.facts(), "lucky_chloe")).empty());
        // The importer cannot read the installed game: Remove refused as Update is, its buttons dimmed with the why.
        Facts unreadable = h.model.facts();
        unreadable.status->game_error = "the game's folder is empty";
        CHECK_EQ(remove_blocked(unreadable),
                 std::string("The importer cannot read the installed game: the game's folder is empty"));
        bool dimmed = false;
        for (const GameGroup& g : characters_view(unreadable).games)
            for (const FighterRow& r : g.rows)
                for (const Action& a : r.buttons)
                    if (a.id == "remove:josie")
                        dimmed = !a.enabled && a.why == "The importer cannot read the installed game: the game's "
                                                        "folder is empty";
        CHECK(dimmed);
    }});
    // The case where the importer cannot read the game: no question, the refusal, nothing started.
    const auto u = json::parse(read(golden / "game-unreadable" / "case.json"));
    CHECK(u.has_value());
    if (!u) return;
    replay(*u, Caps::linux_caps(), scratch / "unreadable", {0, [](Harness& h) {
        h.settle();
        const size_t before = h.starter.started.size();
        h.model.activate("fighter:lucky_chloe", h.now);
        CHECK(!h.model.view().dialog && h.starter.started.size() == before && !h.model.task().running());
        CHECK_EQ(h.model.task().view().title, std::string("Cannot remove characters"));
    }});
}

// ---------------------------------------------------------------- fighters in a file

const std::string* after_arg(const Command& c, const std::string& a) {
    const auto it = std::find(c.argv.begin(), c.argv.end(), a);
    return it == c.argv.end() || it + 1 == c.argv.end() ? nullptr : &*(it + 1);
}

std::string last_effect(const std::vector<Effect>& effects) {
    if (effects.empty()) return {};
    const Effect& e = effects.back();
    return (e.kind == Effect::Kind::kChooseCopy     ? "copy "
            : e.kind == Effect::Kind::kChooseFolder ? "folder "
                                                    : "other ") +
           e.text;
}

const TransferRow* transfer_row(const CharactersView& v, const std::string& id) {
    if (!v.transfer) return nullptr;
    for (const TransferRow& r : v.transfer->rows)
        if (r.tick.id == "transfer:" + id) return &r;
    return nullptr;
}

const FighterRow* fighter_row_of(const CharactersView& v, const std::string& name) {
    for (const GameGroup& g : v.games) {
        for (const FighterRow& r : g.rows)
            if (r.name == name) return &r;
        if (g.dlc)
            for (const FighterRow& r : g.dlc->rows)
                if (r.name == name) return &r;
    }
    return nullptr;
}

// Export and Import: the two actions, the page that ticks fighters, what each runs on both systems, cancel, failure
// and Try Again, and a PC with no Tekken 7 or 8 and no answer about itself.
void fighters_in_a_file(const fs::path& golden, const fs::path& scratch) {
    const json::Value installed = fixture(golden, "installed");
    // kazumi and josie are not here / older; chloe is here as new as the file's; noctis' place is taken.
    const std::string in_file = R"({"path": "/media/stick/my fighters.fighters", "error": null, "kind": null,
        "size": 80000000, "launcher": "0.9.1", "date": "2026-12-11", "free": 9000000000, "shared_room": 300000000,
        "fighters": [
        {"name": "kazumi", "display": "Kazumi Mishima", "code": "kzm", "size": 50000000, "outfits": true, "can": true,
         "kind": null, "why": null, "older": true, "installed": false, "same": false, "better": true},
        {"name": "lucky_chloe", "display": "Lucky Chloe", "code": "dnc", "size": 40000000, "can": true, "kind": null,
         "why": null, "older": false, "installed": true, "same": true, "better": false},
        {"name": "geese", "display": "Geese Howard", "code": "gse", "size": 60000000, "can": true, "kind": null,
         "why": null, "older": false, "installed": false, "same": false, "better": true},
        {"name": "noctis", "display": "Noctis Lucis Caelum", "code": "nct", "size": 70000000, "can": false,
         "kind": "place", "why": "Gon has the place that their files are made for.", "older": false,
         "installed": false, "same": false, "better": false}]})";
    std::string answer;                   // what launcher.py file says
    std::vector<std::string> task_lines;  // what the task says
    int code = 0;
    bool held = false;
    const auto script = [&](Run& r) {
        const bool query = after_arg(r.command, "--query") && *after_arg(r.command, "--query") == "file";
        const bool worker = after_arg(r.command, "--worker") && (*after_arg(r.command, "--worker") == "export" ||
                                                                 *after_arg(r.command, "--worker") == "import-file");
        if (has_arg(r.command, "check")) {
            r.lines = {{R"({"ok": true})", false}};
        } else if (query || (r.command.argv.size() > 2 && r.command.argv[2] == "file")) {
            r.lines = {{answer, false}};
        } else if (worker || has_arg(r.command, "--export") || has_arg(r.command, "--import")) {
            for (const std::string& l : task_lines) r.lines.push_back({l, false});
            r.code = code;
            r.held = held;
        } else {
            fixture_answer(installed, r);
        }
    };
    const auto reset = [&] {
        answer = in_file;
        task_lines.clear();
        code = 0;
        held = false;
    };

    for (const Caps& caps : {Caps::linux_caps(), Caps::windows_caps()}) {
        current = std::string("an import from a file, ") + caps.platform_name;
        reset();
        replay(installed, caps, scratch / "import", {0, [&](Harness& h) {
            h.starter.set_script(script);
            LauncherModel& m = h.model;
            for (Fighter& f : m.mutable_facts().status->fighters) f.exportable = f.installed;
            CharactersView v = m.view().characters;
            CHECK(v.import_file && v.import_file->enabled && v.export_file && v.export_file->enabled && !v.transfer);
            CHECK_EQ(last_effect(m.activate("import-file", h.now)), std::string("copy fighters"));
            CHECK(!m.view().characters.transfer); // (no file chosen yet: no page)
            CHECK(m.chosen_copy(kFightersFile, {}, h.now).empty() && !m.view().characters.transfer);
            size_t before = h.starter.started.size();
            m.chosen_copy(kFightersFile, "/media/stick/my fighters.fighters", h.now);
            v = m.view().characters;
            CHECK(v.transfer && v.transfer->loading && !v.transfer->start.enabled && m.busy());
            CHECK_EQ(v.transfer->file, std::string("my fighters.fighters"));
            CHECK(h.starter.started.size() == before + 1);
            const Command query = h.starter.started.back();
            if (caps.windows)
                CHECK(after_arg(query, "--query") && *after_arg(query, "--query") == "file" &&
                      *after_arg(query, "--file") == "/media/stick/my fighters.fighters");
            else
                CHECK(query.argv.size() == 4 && query.argv[1].ends_with("launcher.py") && query.argv[2] == "file" &&
                      query.argv[3] == "/media/stick/my fighters.fighters");
            h.settle();
            v = m.view().characters;
            CHECK(v.transfer && !v.transfer->loading && v.transfer->error.empty() && v.transfer->rows.size() == 4);
            if (!v.transfer || v.transfer->rows.size() != 4) return;
            // Ticked by itself: what is not here yet. The one here already can be ticked, the one whose place is
            // taken cannot, and says why.
            CHECK(transfer_row(v, "kazumi")->tick.checked && transfer_row(v, "geese")->tick.checked &&
                  !transfer_row(v, "lucky_chloe")->tick.checked && transfer_row(v, "lucky_chloe")->tick.enabled);
            CHECK(!transfer_row(v, "noctis")->tick.enabled && !transfer_row(v, "noctis")->tick.checked &&
                  transfer_row(v, "noctis")->tick.describe.why == "Gon has the place that their files are made for.");
            CHECK_EQ(transfer_row(v, "kazumi")->pill->text, std::string("Older version"));
            CHECK_EQ(transfer_row(v, "lucky_chloe")->pill->text, std::string("Added already"));
            CHECK(v.transfer->all && v.transfer->all->inconsistent && v.transfer->all->describe.state == "2 of 3");
            CHECK_EQ(v.transfer->start.label, std::string("Import 2 Fighters"));
            const auto says = [&](const TransferView& t, const std::string& what) {
                return std::any_of(t.lines.begin(), t.lines.end(),
                                   [&](const Line& l) { return l.text.find(what) != std::string::npos; });
            };
            CHECK(says(*v.transfer, "Exported on 2026-12-11 by Golden Fist Launcher 0.9.1."));
            CHECK(says(*v.transfer, "1 of them was made by an older version.") &&
                  says(*v.transfer, "for your own computers only") && !says(*v.transfer, "free space"));
            m.mutable_facts().transfer->contents->free = 100000000;
            CHECK(says(*m.view().characters.transfer, "They need 410 MB of free space, and 100 MB is free"));
            // All, none, one.
            m.activate("transfer-all", h.now);
            CHECK(m.view().characters.transfer->all->checked);
            m.activate("transfer-all", h.now);
            v = m.view().characters;
            CHECK(!v.transfer->all->checked && !v.transfer->all->inconsistent && !v.transfer->start.enabled);
            CHECK_EQ(v.transfer->start.why, std::string("Tick at least one fighter first."));
            m.activate("transfer:noctis", h.now); // (one that cannot: nothing)
            CHECK(!transfer_row(m.view().characters, "noctis")->tick.checked);
            m.activate("transfer:kazumi", h.now);
            m.activate("transfer:geese", h.now);
            m.activate("transfer:geese", h.now);
            m.activate("transfer:geese", h.now);
            v = m.view().characters;
            CHECK_EQ(v.transfer->start.label, std::string("Import 2 Fighters"));

            // The import itself.
            task_lines = {"@step fighter kazumi 1 2", "@progress 100 200 unpacking", "@added kazumi",
                          "@step fighter geese 2 2", "@added geese", "@step shared", "@progress 1 2", "@done"};
            before = h.starter.started.size();
            m.activate("transfer-start", h.now);
            h.settle();
            const auto run = std::find_if(h.starter.started.begin() + static_cast<long>(before),
                                          h.starter.started.end(), [&](const Command& c) {
                                              return caps.windows ? after_arg(c, "--worker") != nullptr
                                                                  : has_arg(c, "--import");
                                          });
            CHECK(run != h.starter.started.end());
            if (run == h.starter.started.end()) return;
            if (caps.windows) {
                CHECK_EQ(*after_arg(*run, "--worker"), std::string("import-file"));
                CHECK_EQ(*after_arg(*run, "--file"), std::string("/media/stick/my fighters.fighters"));
                CHECK(has_arg(*run, "--cancel-file") && run->argv[run->argv.size() - 2] == "kazumi" &&
                      run->argv.back() == "geese");
            } else {
                CHECK_EQ(*after_arg(*run, "--import"), std::string("/media/stick/my fighters.fighters"));
                CHECK(run->argv[2] == "kazumi" && run->argv[3] == "geese" && has_arg(*run, "--game") &&
                      has_arg(*run, "--progress") && !has_arg(*run, "lucky_chloe"));
            }
            CHECK(!m.view().characters.transfer); // (the page is done)
            const TaskResult& r = m.task().last();
            CHECK(r.ok && r.kind == TaskKind::kFileImport && r.file.empty());
            CHECK_EQ(r.title, std::string("Imported Kazumi Mishima and Geese Howard"));
            CHECK(r.detail.starts_with("They are on the select screen next time the game starts.") &&
                  r.detail.find("Made by an older version: Kazumi Mishima.") != std::string::npos);
        }});

        // Cancel, then Try Again for the rest; a failure's reason; a file that is none.
        current = std::string("an import from a file stopped, ") + caps.platform_name;
        reset();
        replay(installed, caps, scratch / "stopped", {0, [&](Harness& h) {
            h.starter.set_script(script);
            LauncherModel& m = h.model;
            m.chosen_copy(kFightersFile, "/f.fighters", h.now);
            h.settle();
            task_lines = {"@step fighter kazumi 1 2", "@added kazumi", "@step fighter geese 2 2"};
            held = true;
            m.activate("transfer-start", h.now);
            while (h.starter.step() && m.task().progress_state().step() != "Importing Geese Howard") {}
            for (int i = 0; i < 4; ++i) m.tick(h.now);
            h.settle();
            CHECK(m.task().running() && m.task().cancellable());
            const FighterTaskView kazumi = fighter_task(m.task(), "kazumi"), geese = fighter_task(m.task(), "geese");
            CHECK(kazumi.in && kazumi.state == 2 && kazumi.verb == "Importing" && geese.in && geese.state == 1 &&
                  geese.sentence == "Their pack is being read from the file now.");
            m.activate("task", h.now);
            h.settle();
            CHECK(m.task().last().cancelled && m.task().last().title == "Import cancelled");
            CHECK_EQ(m.task().last().detail,
                     std::string("Imported before it stopped: Kazumi Mishima. The others were not."));
            reset();
            task_lines = {"@step fighter geese 1 1", "@error There is no room left in /c: make some and try again."};
            code = 1;
            m.activate("task-again", h.now);
            h.settle();
            const auto again = std::find_if(h.starter.started.rbegin(), h.starter.started.rend(), [&](const Command& c) {
                return caps.windows ? after_arg(c, "--worker") != nullptr : has_arg(c, "--import");
            });
            CHECK(again != h.starter.started.rend() && has_arg(*again, "geese") && !has_arg(*again, "kazumi") &&
                  has_arg(*again, "/f.fighters"));
            CHECK(!m.task().last().ok && m.task().last().title == "Importing Geese Howard failed" &&
                  m.task().last().detail == "There is no room left in /c: make some and try again.");

            answer = R"({"path": "/x", "error": "x is no file of fighters.", "kind": "not_ours", "fighters": []})";
            m.chosen_copy(kFightersFile, "/x", h.now);
            h.settle();
            const CharactersView v = m.view().characters;
            CHECK(v.transfer && v.transfer->error == "X is no file of fighters." && v.transfer->rows.empty() &&
                  !v.transfer->start.enabled && v.transfer->other && v.transfer->other->enabled);
            CHECK_EQ(last_effect(m.activate("transfer-file", h.now)), std::string("copy fighters"));
            // Another file chosen while one is still looked at: only the last one's answer is taken.
            answer = in_file;
            m.chosen_copy(kFightersFile, "/one", h.now);
            m.chosen_copy(kFightersFile, "/two", h.now);
            h.settle();
            CHECK(m.view().characters.transfer->file == "two" && m.view().characters.transfer->rows.size() == 4);
            m.activate("transfer-close", h.now);
            CHECK(!m.view().characters.transfer);
            m.chosen_copy(kFightersFile, "/one", h.now);
            m.activate("transfer-close", h.now); // (closed while it is looked at: the answer opens nothing)
            h.settle();
            CHECK(!m.view().characters.transfer && !m.busy());
        }});

        current = std::string("an export to a file, ") + caps.platform_name;
        reset();
        replay(installed, caps, scratch / "export", {0, [&](Harness& h) {
            h.starter.set_script(script);
            LauncherModel& m = h.model;
            for (Fighter& f : m.mutable_facts().status->fighters) {
                f.exportable = f.installed;
                if (f.name == "noctis") {
                    f.exportable = false;
                    f.export_error = "its pack is an older format";
                }
            }
            CHECK(m.activate("export-file", h.now).empty());
            CharactersView v = m.view().characters;
            CHECK(v.transfer && !v.transfer->importing && !v.transfer->other && v.transfer->rows.size() == 4);
            if (!v.transfer || v.transfer->rows.size() != 4) return;
            CHECK(transfer_row(v, "josie")->tick.checked && transfer_row(v, "josie")->pill->text == "Older version" &&
                  transfer_row(v, "lucky_chloe")->tick.checked && !transfer_row(v, "kazumi"));
            CHECK(!transfer_row(v, "noctis")->tick.enabled &&
                  transfer_row(v, "noctis")->pill->text == "Cannot be exported" &&
                  transfer_row(v, "noctis")->tick.describe.why == "Its pack is an older format");
            CHECK_EQ(v.transfer->start.label, std::string("Export 3 Fighters"));
            const auto warned = [&] {
                const TransferView t = *m.view().characters.transfer;
                return std::any_of(t.lines.begin(), t.lines.end(), [](const Line& l) {
                    return l.text.starts_with("Update first, then export: Josie Rizal.");
                });
            };
            CHECK(warned());
            m.activate("transfer:josie", h.now);
            CHECK(!warned() && m.view().characters.transfer->start.label == "Export 2 Fighters");
            CHECK_EQ(last_effect(m.activate("transfer-start", h.now)), std::string("folder export"));
            CHECK(m.chosen_export({}, h.now).empty() && m.view().characters.transfer);
            task_lines = {"@step fighter lucky_chloe 1 2", "@added lucky_chloe", "@step fighter reina 2 2",
                          "@added reina", "@step finish", "@folder /media/stick/golden-fist-2026-12-11.fighters",
                          "@done"};
            m.chosen_export("/media/stick", h.now);
            h.settle();
            const auto run = std::find_if(h.starter.started.rbegin(), h.starter.started.rend(), [&](const Command& c) {
                return caps.windows ? after_arg(c, "--worker") != nullptr : has_arg(c, "--export");
            });
            CHECK(run != h.starter.started.rend());
            if (run == h.starter.started.rend()) return;
            if (caps.windows)
                CHECK(*after_arg(*run, "--worker") == "export" && *after_arg(*run, "--file") == "/media/stick");
            else
                CHECK(*after_arg(*run, "--export") == "/media/stick" && after_arg(*run, "--launcher-version") &&
                      run->argv[2] == "lucky_chloe" && run->argv[3] == "reina" && !has_arg(*run, "josie"));
            const TaskResult& r = m.task().last();
            CHECK(r.ok && r.file == "/media/stick/golden-fist-2026-12-11.fighters" && r.title == "Exported 2 fighters");
            CHECK(r.detail.starts_with("The file: /media/stick/golden-fist-2026-12-11.fighters.") &&
                  r.detail.find("your own computers only") != std::string::npos);
            CHECK(!m.view().characters.transfer);
            // Stopped: no file.
            m.activate("task", h.now);
            for (Fighter& f : m.mutable_facts().status->fighters) f.exportable = f.installed;
            m.activate("export-file", h.now);
            held = true;
            task_lines = {"@step fighter lucky_chloe 1 3"};
            m.activate("transfer-start", h.now);
            m.chosen_export("/media/stick", h.now);
            h.settle();
            CHECK(m.task().running());
            // (While it runs: neither can start, and both say why.)
            v = m.view().characters;
            CHECK(!v.import_file->enabled && !v.export_file->enabled && !v.import_file->describe.why.empty());
            m.activate("task", h.now);
            h.settle();
            CHECK(m.task().last().cancelled && m.task().last().title == "Export cancelled" &&
                  m.task().last().detail == "No file was made.");
        }});
    }

    // No answer about this PC, no Tekken 7 or 8 and no Steam: an import is there all the same; the game is needed,
    // and what Linux's Python lacks is said.
    current = "an import from a file without the games";
    Facts f;
    f.caps = Caps::linux_caps(Processor::x86_64);       // (an x86-64 launcher first; ARM64's file_first below)
    f.importer = "/importer";
    f.python = "/usr/bin/python3";
    f.install.state = InstallState::kInstalled;
    f.install.folder = "/g";
    f.status_error = "it broke";
    CharactersView v = characters_view(f);
    CHECK(v.early && v.import_file && v.import_file->enabled && !v.export_file);
    f.install.state = InstallState::kNone;
    CHECK(file_import_why(f).starts_with("Install the game first"));
    f.install.state = InstallState::kInstalled;
    f.status.emplace();
    f.status->numpy = f.status->pillow = true;
    f.status->tekken7_error = "Steam is not installed";
    f.status->tekken8_error = "Steam is not installed";
    f.status->fighters = {Fighter{}};
    f.status->fighters[0].name = "kazumi";
    f.status->fighters[0].display = "Kazumi Mishima";
    CHECK(file_import_why(f).empty() && !game_usable(f, kTekken7));
    CHECK_EQ(file_export_why(f), std::string("No fighter is added yet: there is nothing to export."));
    const auto missing = [&](const Facts& of) {
        std::string text;
        for (const Fact& fact : characters_view(of).facts)
            if (fact.id == "missing") text = fact.describe.state;
        return text;
    };
    CHECK(missing(f).find("gamescope") != std::string::npos); // (x86-64: what Tekken 7 would need is said)
    // The launcher's own gamescope and stand-in for pactl (an AppImage's) are nothing missing; the system's Xwayland,
    // which that gamescope needs, may be.
    Facts brought = f;
    brought.status->gamescope = "/usr/lib/ttt2/tools/gamescope";
    brought.status->pactl = "/usr/share/ttt2/characters/ttt2char/pulse.py";
    brought.status->helper = brought.status->tekken8_helper = brought.status->cc = "prebuilt";
    CHECK_EQ(missing(brought), std::string());
    brought.status->xwayland_missing = true;
    CHECK_EQ(missing(brought), std::string("Xwayland (gamescope runs Tekken 7 in it)"));
    f.caps.file_first = true;
    CHECK_EQ(missing(f), std::string());
    CHECK(characters_view(f).file_first);
    for (const Fact& fact : characters_view(f).facts)
        for (const Line& l : fact.lines) CHECK(l.tone != Tone::kError);
    f.status->numpy = false;
    CHECK(missing(f).find("numpy") != std::string::npos && !file_import_why(f).empty());
}

// Fighters whose update needs a game this PC cannot use: "New export needed" on Home, on Fighters and on their panel,
// never an update; after the launcher's update said before it, when main has newer packs.
void new_exports(const fs::path& golden, const fs::path& scratch) {
    current = "a new export needed";
    const json::Value installed = fixture(golden, "installed");
    replay(installed, Caps::linux_caps(), scratch / "r", {0, [&](Harness& h) {
        Facts f = h.model.facts();
        CHECK(!h.model.view().game.reexport && !h.model.view().characters.reexport);
        for (Fighter& x : f.status->fighters) {
            if (x.name != "josie" && x.name != "lucky_chloe") continue;
            x.reexport = true;
            x.game_here = x.update = x.update_pack = false;
            x.outfits = 4;
        }
        const GameView home = game_view(f);
        CHECK(home.reexport && home.reexport->title == "2 fighters need a new export");
        CHECK(home.reexport && home.reexport->text.starts_with("An update is ready for Lucky Chloe and Josie Rizal, ") &&
              home.reexport->text.ends_with("Until then they stay in the game as they are."));
        for (const UpdatePart& p : home.update) CHECK(p.text.find("Josie") == std::string::npos);
        CHECK(update_plan(f).fighters.empty() && update_plan(f).later.empty() && to_update(f, kTekken7).empty());
        CharactersView v = characters_view(f);
        CHECK(v.reexport == home.reexport);
        const FighterRow* josie = fighter_row_of(v, "josie");
        CHECK(josie && josie->pill && josie->pill->text == "New export needed" && josie->buttons.size() == 1 &&
              josie->buttons[0].label == "Remove" && josie->outfits && !josie->outfits->enabled);
        CHECK(josie && josie->describe.explain.find("Tekken 7, which they are made from, cannot be used on this PC") !=
                           std::string::npos);
        // One that the game leaves out: said so, and never "add them again".
        for (Fighter& x : f.status->fighters)
            if (x.name == "josie") x.outdated = true;
        v = characters_view(f);
        josie = fighter_row_of(v, "josie");
        CHECK(v.reexport && v.reexport->text.ends_with("but it leaves out Josie Rizal."));
        CHECK(josie && josie->pill->text == "New export needed" && josie->buttons.size() == 1 &&
              josie->buttons[0].id == "remove:josie");
        for (const GameGroup& g : v.games)
            for (const Line& l : g.notes) CHECK(l.text.find("add them again") == std::string::npos);
        // Imported, then stopped before what all share was made: that comes first, and can be done here.
        for (Fighter& x : f.status->fighters)
            if (x.name == "lucky_chloe") x.update = x.unshared = true;
        const CharactersView unshared = characters_view(f);
        const FighterRow* chloe = fighter_row_of(unshared, "lucky_chloe");
        CHECK(chloe && chloe->pill->text == "Update ready" && chloe->buttons.size() == 2 && chloe->buttons[1].enabled);
        // Before the launcher's update: main has a newer pack of one whose game is not here.
        Facts g = h.model.facts();
        for (Fighter& x : g.status->fighters)
            if (x.name == "lucky_chloe") x.game_here = false;
        g.self_update = true;
        g.newer = Release{};
        g.newer->version = "0.99.0";
        MainNews news;
        news.fighters = {"lucky_chloe", "josie"};
        g.main_news = news;
        const auto parts = update_parts(g, update_plan(g));
        const auto said = std::find_if(parts.begin(), parts.end(), [](const UpdatePart& p) { return p.kind == "reexport"; });
        CHECK(said != parts.end() && !said->done_by_update() &&
              said->text.starts_with("The new version may have newer packs of Lucky Chloe, whose games cannot"));
        CHECK(update_plan(g).parts() == static_cast<int>(std::count_if(parts.begin(), parts.end(), [](const UpdatePart& p) {
                  return p.done_by_update();
              })));
    }});
}

// Settings > Display's Upscaling and Upscale to: the system's upscalers (FSR 4 where Caps::fsr4: Windows and x86-64
// Linux; Snapdragon GSR 1 on ARM64 Linux and phones, which have no FSR), the targets at least Resolution's size, Upscale to greyed while upscaling is off (choosing it refused with the
// row's reason), the notes; on x86-64 Linux with FSR 4 chosen, the Get FSR 4 row under Upscaling and its task.
void upscaling(const fs::path& golden, const fs::path& scratch) {
    const json::Value installed = fixture(golden, "installed");
    enum System { kLinux, kLinuxArm, kWindows };
    for (const System system : {kLinux, kLinuxArm, kWindows}) {
        const bool windows = system == kWindows, fsr4 = system != kLinuxArm;
        current = windows ? "upscaling (Windows)" : fsr4 ? "upscaling (Linux)" : "upscaling (Linux ARM64)";
        const Caps caps = windows ? Caps::windows_caps()
                                  : Caps::linux_caps(system == kLinux ? Processor::x86_64 : Processor::aarch64);
        if (windows && !caps.fsr4) continue; // (Windows on ARM64: FSR 3 only, as ARM64 Linux)
        const std::string dir = windows ? "w" : fsr4 ? "l" : "a";
        replay(installed, caps, scratch / dir, {0, [&](Harness& h) {
            const fs::path file = scratch / dir / "display.ini";
            h.model.activate("settings", h.now);
            const auto row = [&](const std::string& id) -> SettingRow {
                const View v = h.model.view();
                for (const SettingRow& r : v.settings->display)
                    if (r.control.id == id) return r;
                return {};
            };
            const auto ids = [&] {
                std::vector<std::string> out;
                const View v = h.model.view();
                for (const SettingRow& r : v.settings->display) out.push_back(r.control.id);
                return out;
            };
            const std::vector<std::string> order = ids();
            const auto at = [&](const char* id) { return std::find(order.begin(), order.end(), id) - order.begin(); };
            CHECK(at("upscaler") == at("resolution") + 1 && at("upscale-to") == at("resolution") + 2);
            SettingRow u = row("upscaler"), t = row("upscale-to");
            CHECK_EQ(u.name, std::string("Upscaling"));
            CHECK((u.control.choices == (fsr4 ? std::vector<std::string>{"Off", "FSR 3", "FSR 4"}
                                              : std::vector<std::string>{"Off", "Snapdragon GSR 1", "Snapdragon GSR 2", "FSR 3"})));
            CHECK_EQ(u.control.chosen, 0);
            CHECK(u.control.enabled);
            CHECK_EQ(u.notes.size(), size_t{1});
            CHECK(!u.notes.empty() && u.notes[0].text.find(windows  ? "which Set Up Game and Update download"
                                                           : fsr4   ? "Get FSR 4 downloads both and builds the library"
                                                                    : "FSR 4 is offered on Windows and x86-64 Linux") !=
                                          std::string::npos);
            CHECK(!t.control.enabled);
            CHECK_EQ(t.control.why, std::string("Upscaling is off."));
            CHECK_EQ(t.control.describe.why, std::string("Upscaling is off."));
            CHECK((t.control.choices == std::vector<std::string>{"Automatic", "1280 × 720", "1920 × 1080", "2560 × 1440",
                                                                  "3840 × 2160", "5120 × 2880"}));
            // Greyed: refused with its reason, nothing written.
            h.model.choose("upscale-to", 2, h.now);
            CHECK_EQ(h.model.said(), std::string("Upscaling is off."));
            h.model.activate("upscale-to", h.now);
            CHECK_EQ(h.model.said(), std::string("Upscaling is off."));
            CHECK(h.model.display().settings().upscale_to == display::Resolution::kAuto);
            // Sharpening, right under it, is greyed with it.
            CHECK(at("sharpness") == at("upscale-to") + 1);
            CHECK(!row("sharpness").control.enabled && row("sharpness").control.why == "Upscaling is off.");
            CHECK((row("sharpness").control.choices == std::vector<std::string>{"Off", "25 %", "50 %", "75 %", "100 %"}));
            CHECK_EQ(row("sharpness").control.chosen, 2);
            h.model.choose("sharpness", 4, h.now);
            CHECK_EQ(h.model.said(), std::string("Upscaling is off."));
            CHECK(h.model.display().settings().sharpness == 50);
            // On: FSR 3 by its index, then Upscale to takes choices; the frame rate stays as it is.
            if (!fsr4) { // (ARM64 Linux: GSR 1 first, with words of its own)
                CHECK(u.about.starts_with("The game draws at Resolution's size, and the upscaler makes"));
                CHECK(t.about.starts_with("The size of the picture you see"));
                h.model.choose("upscaler", 1, h.now);
                CHECK(read(file).find("upscaler = gsr1") != std::string::npos);
                CHECK(row("upscale-to").control.enabled);
                // Sharpening is FSR's alone: greyed and refused with that reason, the saved value kept.
                CHECK(!row("sharpness").control.enabled &&
                      row("sharpness").control.why == "Only FSR has this setting.");
                h.model.choose("sharpness", 4, h.now);
                CHECK_EQ(h.model.said(), std::string("Only FSR has this setting."));
                h.model.activate("sharpness", h.now);
                CHECK_EQ(h.model.said(), std::string("Only FSR has this setting."));
                CHECK(h.model.display().settings().sharpness == 50);
            }
            h.model.choose("upscaler", fsr4 ? 1 : 3, h.now);
            CHECK(h.model.said().empty());
            CHECK(read(file).find("upscaler = fsr3") != std::string::npos);
            CHECK(row("upscale-to").control.enabled);
            h.model.choose("sharpness", 4, h.now);
            CHECK(h.model.said().empty() && read(file).find("sharpness = 100") != std::string::npos);
            h.model.activate("sharpness", h.now); // (the next: round to Off)
            CHECK_EQ(row("sharpness").control.chosen, 0);
            h.model.choose("sharpness", 5, h.now);
            CHECK_EQ(h.model.said(), std::string("no such choice 5"));
            CHECK(row("frame-rate").control.enabled);
            for (const auto& note : row("frame-rate").notes)
                CHECK(note.text.find("pscaling") == std::string::npos);
            CHECK(!row("resolution").notes.empty() &&
                  row("resolution").notes[0].text.starts_with("With upscaling, Automatic draws at half of Upscale to's"));
            // Frame rate: 60 until the player chooses more; Extra frames, right under it, greyed at 60 fps and
            // refused with its reason, its notes those of the kind chosen (Drawn's cost as a warning).
            CHECK((row("frame-rate").control.choices == std::vector<std::string>{"60 fps", "120 fps", "180 fps", "240 fps"}));
            CHECK_EQ(row("frame-rate").control.chosen, 0);
            CHECK(!row("extra-frames").control.enabled);
            h.model.choose("frame-rate", 3, h.now);
            CHECK(h.model.said().empty() && read(file).find("frame_rate = 240") != std::string::npos);
            CHECK(at("extra-frames") == at("frame-rate") + 1);
            CHECK(row("extra-frames").notes.size() == 2 && row("extra-frames").notes[0].tone == Tone::kWarning &&
                  row("extra-frames").notes[0].text.starts_with("Costs performance: "));
            CHECK((row("extra-frames").control.choices == std::vector<std::string>{"Drawn", "Generated"}));
            CHECK(row("extra-frames").control.enabled && row("extra-frames").control.chosen == 0);
            h.model.activate("extra-frames", h.now);
            CHECK(h.model.said().empty() && row("extra-frames").control.chosen == 1);
            CHECK(read(file).find("extra_frames = fsr") != std::string::npos);
            for (const auto& note : row("extra-frames").notes) CHECK(note.tone != Tone::kWarning);
            h.model.activate("frame-rate", h.now); // (the next: round to 60)
            CHECK_EQ(row("frame-rate").control.chosen, 0);
            CHECK(!row("extra-frames").control.enabled);
            CHECK_EQ(row("extra-frames").control.why, std::string("At 60 fps there are no extra frames."));
            h.model.choose("extra-frames", 0, h.now);
            CHECK_EQ(h.model.said(), std::string("At 60 fps there are no extra frames."));
            CHECK(h.model.display().settings().extra_frames == display::ExtraFrames::kFsr);
            h.model.activate("frame-rate", h.now);
            CHECK(h.model.display().settings().frame_rate == 120);
            h.model.choose("extra-frames", 0, h.now);
            CHECK(h.model.said().empty() && row("extra-frames").control.chosen == 0);
            h.model.choose("upscale-to", 2, h.now); // (1920 x 1080)
            CHECK(h.model.display().settings().upscale_to == display::Resolution::k1080);
            const SettingRow drawn = row("resolution");
            CHECK(!drawn.notes.empty());
            if (!drawn.notes.empty())
                CHECK_EQ(drawn.notes[0].text,
                         std::string("With upscaling, Automatic draws at half of Upscale to's size (960 × 540 here)."));
            // Resolution 1920 x 1080: the targets from it on; raised to 2560 x 1440, the target moves with it, said.
            const auto index_of = [](display::Resolution r) {
                return static_cast<int>(std::find(std::begin(display::kResolutions), std::end(display::kResolutions), r) -
                                        std::begin(display::kResolutions));
            };
            h.model.choose("resolution", index_of(display::Resolution::k1080), h.now);
            CHECK((row("upscale-to").control.choices ==
                   std::vector<std::string>{"Automatic", "1920 × 1080", "2560 × 1440", "3840 × 2160", "5120 × 2880"}));
            CHECK(row("upscale-to").control.chosen == 1);
            h.model.choose("resolution", index_of(display::Resolution::k1440), h.now);
            CHECK(h.model.display().settings().upscale_to == display::Resolution::k1440);
            const std::string moved = "Upscale to moved up to 2560 × 1440: it is never below Resolution.";
            CHECK(!row("resolution").notes.empty() && row("resolution").notes.back().text == moved);
            CHECK(!row("upscale-to").notes.empty() && row("upscale-to").notes.back().text == moved);
            // Accept takes the next choice, round to the first.
            h.model.activate("upscale-to", h.now);
            CHECK(h.model.display().settings().upscale_to == display::Resolution::k2160);
            CHECK(row("upscale-to").notes.empty() || row("upscale-to").notes.back().text != moved);
            h.model.activate("upscale-to", h.now);
            h.model.activate("upscale-to", h.now);
            CHECK(h.model.display().settings().upscale_to == display::Resolution::kAuto);
            // FSR 4 where it is offered; written by hand elsewhere, it is shown as it is.
            CHECK(at("get-fsr4") == static_cast<long>(order.size())); // (no Get FSR 4 without FSR 4 chosen)
            h.model.activate("upscaler", h.now);
            CHECK(h.model.display().settings().upscaler == (fsr4 ? display::Upscaler::kFsr4 : display::Upscaler::kOff));
            if (!fsr4) {
                std::ofstream(file) << "upscaler = fsr4\n";
                h.model.activate("back", h.now);
                h.model.activate("settings", h.now);
                CHECK((row("upscaler").control.choices ==
                       std::vector<std::string>{"Off", "Snapdragon GSR 1", "Snapdragon GSR 2", "FSR 3", "FSR 4"}));
                CHECK(row("upscaler").control.chosen == 4);
                CHECK(row("get-fsr4").control.id.empty()); // (not here: the launcher cannot get it)
                h.model.activate("get-fsr4", h.now);
                CHECK_EQ(h.model.said(), std::string("The launcher gets FSR 4 only on x86-64 Linux."));
                CHECK_EQ(h.model.task().last().title, std::string("Cannot get FSR 4"));
                CHECK(!h.model.task().running());
                h.model.activate("upscaler", h.now); // (the next: Off, and FSR 4 is no longer listed)
                CHECK(h.model.display().settings().upscaler == display::Upscaler::kOff);
                CHECK((row("upscaler").control.choices ==
                       std::vector<std::string>{"Off", "Snapdragon GSR 1", "Snapdragon GSR 2", "FSR 3"}));
                // A phone's: no FSR, the note says which GSR is the better, and that both are for every phone.
                h.model.mutable_facts().caps.fsr3 = false;
                u = row("upscaler");
                CHECK((u.control.choices == std::vector<std::string>{"Off", "Snapdragon GSR 1", "Snapdragon GSR 2"}));
                CHECK(!u.notes.empty() && u.notes[0].text.find("work on any phone's graphics chip") != std::string::npos);
                CHECK(row("upscale-to").about.find("up to 1920 × 1080") != std::string::npos);
                h.model.activate("upscaler", h.now);
                CHECK(h.model.display().settings().upscaler == display::Upscaler::kGsr1);
                h.model.activate("upscaler", h.now);
                CHECK(h.model.display().settings().upscaler == display::Upscaler::kGsr2);
                CHECK(read(file).find("upscaler = gsr2") != std::string::npos);
                h.model.activate("upscaler", h.now);
                CHECK(h.model.display().settings().upscaler == display::Upscaler::kOff);
            } else if (!windows) {
                // A PC offers no GSR 1; chosen in the file, it is shown as it is.
                std::ofstream(file) << "upscaler = gsr1\n";
                h.model.activate("back", h.now);
                h.model.activate("settings", h.now);
                CHECK((row("upscaler").control.choices ==
                       std::vector<std::string>{"Off", "Snapdragon GSR 1", "FSR 3", "FSR 4"}));
                CHECK(row("upscaler").control.chosen == 1);
                h.model.choose("upscaler", 3, h.now);
                CHECK((row("upscaler").control.choices == std::vector<std::string>{"Off", "FSR 3", "FSR 4"}));
                // Linux x86-64, FSR 4 chosen: Get FSR 4 right under Upscaling, saying the files are not here yet.
                const std::vector<std::string> with = ids();
                const auto get_at = std::find(with.begin(), with.end(), "get-fsr4") - with.begin();
                const auto up_at = std::find(with.begin(), with.end(), "upscaler") - with.begin();
                CHECK(get_at == up_at + 1);
                SettingRow g = row("get-fsr4");
                CHECK(g.control.kind == ActionKind::kButton && g.control.enabled);
                CHECK_EQ(g.name, std::string("Get FSR 4"));
                CHECK(!g.notes.empty() && g.notes[0].text.starts_with("FSR 4's files are not on this PC yet"));
                // Its task: get_fsr4.py --progress with the importer's Python, a download's bar, Cancel offered.
                h.starter.set_script([](Run& r) {
                    r.lines = {{"@step download Downloading ffx-vk-linux and AMD's FSR 4 files", false},
                               {"@progress 20000000 40000000", false},
                               {"@step build Building ffx-vk-linux with clang++", false},
                               {"@progress 50 99", false},
                               {"@done", false}};
                });
                h.model.activate("get-fsr4", h.now);
                CHECK(h.model.task().running());
                CHECK(h.model.task().spec().kind == TaskKind::kFsr4);
                CHECK_EQ(h.model.task().spec().title, std::string("Getting FSR 4"));
                const Command c = h.model.task().spec().command;
                CHECK(c.argv.size() >= 3 && c.argv[c.argv.size() - 2].ends_with("get_fsr4.py") &&
                      c.argv.back() == "--progress");
                CHECK(h.model.task().cancellable());
                // Another press while it runs: refused, nothing more started.
                const size_t started = h.starter.started.size();
                h.model.activate("get-fsr4", h.now);
                CHECK_EQ(h.model.said(), std::string("Wait for it to end, then get FSR 4."));
                CHECK(h.model.view().dialog && h.model.view().dialog->title == "Another task is running");
                CHECK_EQ(h.starter.started.size(), started);
                h.model.activate("message-ok", h.now);
                CHECK(!h.model.view().dialog);
                h.starter.step();
                h.starter.step();
                CHECK_EQ(h.model.task().progress_state().detail(), std::string("20.0 of 40.0 MB"));
                h.starter.step();
                h.starter.step();
                CHECK_EQ(h.model.task().progress_state().detail(), std::string("50 of 99"));
                // Done: the files are there (the look after the task), the row says so and offers it again.
                h.env.fsr4 = {"/home/u/.local/share/ttt2/fsr4", true, true};
                h.settle();
                CHECK(!h.model.task().running());
                CHECK(h.model.task().last().ok && h.model.task().last().kind == TaskKind::kFsr4);
                CHECK_EQ(h.model.task().last().title, std::string("FSR 4 is ready"));
                g = row("get-fsr4");
                CHECK_EQ(g.name, std::string("Get FSR 4 Again"));
                CHECK(!g.notes.empty() && g.notes[0].text.starts_with("FSR 4's files are in "));
                // Files of an older launcher's pins: Update FSR 4.
                h.env.fsr4.current = false;
                h.model.activate("back", h.now);
                h.model.mutable_facts().fsr4 = h.env.fsr4;
                h.model.activate("settings", h.now);
                g = row("get-fsr4");
                CHECK_EQ(g.name, std::string("Update FSR 4"));
                CHECK(!g.notes.empty() && g.notes[0].text.starts_with("This launcher builds a newer FSR 4"));
                // A failure says why (the missing packages, as get_fsr4.py words them); Try Again starts it again.
                h.starter.set_script([](Run& r) {
                    r.lines = {{"@error Building FSR 4 needs CMake 3.20 or newer. Install them with: sudo pacman -S "
                                "--needed cmake", false}};
                    r.code = 1;
                });
                h.model.activate("get-fsr4", h.now);
                h.settle();
                CHECK(!h.model.task().last().ok);
                CHECK_EQ(h.model.task().last().title, std::string("Getting FSR 4 failed"));
                CHECK(h.model.task().last().detail.find("sudo pacman -S --needed cmake") != std::string::npos);
                const size_t before = h.starter.started.size();
                h.model.activate("task-again", h.now);
                CHECK(h.model.task().spec().kind == TaskKind::kFsr4);
                CHECK_EQ(h.starter.started.size(), before + 1);
                h.settle();
                // Remove FSR 4: under Get FSR 4 while any file of it is there; its question; Upscaling stays as it is.
                CHECK(row("remove-fsr4").control.id.empty());
                h.env.fsr4.there = true;
                h.env.fsr4.work = "/home/u/.cache/ttt2/fsr4";
                h.model.mutable_facts().fsr4 = h.env.fsr4;
                const std::vector<std::string> rows = ids();
                const auto at_get = std::find(rows.begin(), rows.end(), "get-fsr4");
                CHECK(at_get != rows.end() && at_get + 1 != rows.end() && *(at_get + 1) == "remove-fsr4");
                h.model.activate("remove-fsr4", h.now);
                CHECK(h.model.view().dialog && h.model.view().dialog->title == "Remove FSR 4?");
                const std::vector<Effect> e = h.model.activate("remove-made-confirm", h.now);
                CHECK(e.size() == 1 && e[0].kind == Effect::Kind::kRemoveMade && e[0].made == Made::kFsr4 &&
                      e[0].made_places == (MadePlaces{h.env.fsr4.folder, h.env.fsr4.work, {}}));
                h.env.fsr4 = {h.env.fsr4.folder, false, false};
                h.model.made_removed({true, {}, {}}, h.now);
                h.settle();
                CHECK(h.model.task().last().ok && h.model.task().last().title == "FSR 4 is removed");
                CHECK(h.model.display().settings().upscaler == display::Upscaler::kFsr4);
                CHECK(row("remove-fsr4").control.id.empty() && row("get-fsr4").name == "Get FSR 4");
                // Upscaling off again: Get goes; Remove is there as long as the files are.
                h.model.choose("upscaler", 0, h.now);
                CHECK(row("get-fsr4").control.id.empty() && row("remove-fsr4").control.id.empty());
                h.env.fsr4.there = true;
                h.model.mutable_facts().fsr4 = h.env.fsr4;
                CHECK(row("remove-fsr4").control.enabled);
            } else {
                CHECK(row("get-fsr4").control.id.empty()); // (Windows: Set Up Game and Update get the files)
                h.model.mutable_facts().fsr4.there = true;
                CHECK(row("remove-fsr4").control.id.empty());
                h.model.activate("remove-fsr4", h.now);
                CHECK(!h.model.view().dialog);
            }
            h.model.choose("upscaler", 7, h.now);
            CHECK_EQ(h.model.said(), std::string("no such choice 7"));
        }});
    }
    // What Get FSR 4 left in a folder, as Linux's look reads it: ready with bridge.ini and the three files, current
    // when bridge.ini's lock is the SHA-256 of the importer's fsr4.lock.json.
    current = "upscaling: fsr4_files";
    const fs::path folder = scratch / "fsr4", lock = scratch / "fsr4.lock.json";
    fs::remove_all(folder);
    fs::create_directories(folder);
    std::ofstream(lock) << "{\"sdk\": \"2.4.0\"}\n";
    CHECK(!fsr4_files(folder, lock).ready);
    const auto pins = sha256(read(lock));
    std::ofstream(folder / "bridge.ini") << "# made by get_fsr4.py\nbridge = libffx_vk_linux.so\nlock = "
                                         << hex(pins.data(), pins.size()) << "\n";
    for (const char* f : {"libffx_vk_linux.so", "amd_fidelityfx_loader_vk.dll"}) std::ofstream(folder / f) << "x";
    CHECK(!fsr4_files(folder, lock).ready); // (the upscaler DLL is missing)
    std::ofstream(folder / "amd_fidelityfx_upscaler_vk.dll") << "x";
    Fsr4Files f = fsr4_files(folder, lock);
    CHECK(f.ready && f.current && f.folder == folder);
    std::ofstream(lock, std::ios::app) << " ";
    f = fsr4_files(folder, lock);
    CHECK(f.ready && !f.current);
    CHECK(fsr4_files(folder, {}).ready && !fsr4_files(folder, {}).current);
}

// Settings > Display's Ray tracing: greyed, with the reason, until the installed game (--dlss5-check, which answers for both) has
// said that this PC's card can; off by default; what is on can always be turned off.
void ray_tracing(const fs::path& golden, const fs::path& scratch) {
    const json::Value installed = fixture(golden, "installed");
    for (const bool windows : {false, true}) {
        current = windows ? "ray tracing (Windows)" : "ray tracing (Linux)";
        const Caps caps = windows ? Caps::windows_caps() : Caps::linux_caps(Processor::x86_64);
        if (!caps.ray_tracing) continue; // (Windows on ARM64)
        const std::string dir = windows ? "w" : "l";
        replay(installed, caps, scratch / dir, {0, [&](Harness& h) {
            const fs::path file = scratch / dir / "display.ini";
            const auto row = [&]() -> SettingRow {
                const View v = h.model.view();
                for (const SettingRow& r : v.settings->display)
                    if (r.control.id == "ray-tracing") return r;
                return {};
            };
            const auto says = [&](const std::string& text) {
                const SettingRow r = row();
                return std::any_of(r.notes.begin(), r.notes.end(),
                                   [&](const Line& l) { return l.text.find(text) != std::string::npos; });
            };
            h.model.activate("settings", h.now);
            Dlss5Check& check = h.model.mutable_facts().dlss5_check;
            // The game's answer, as it says it; one from before this row does not mention it.
            check = parse_dlss5_check(R"({"dlss5": 1, "ok": false, "reason": "vendor", "gpu": "G"})");
            CHECK(check.state == Dlss5Check::State::kKnown && check.rays == -1);
            CHECK(!row().control.enabled && row().control.why.find("update the game first") != std::string::npos);
            check = parse_dlss5_check(R"({"dlss5": 1, "ok": false, "gpu": "Old card", "rays": 0, "rays_lack": "VK_KHR_ray_query"})");
            CHECK_EQ(row().control.why, std::string("Ray tracing does not work on this PC: Old card or its driver lacks VK_KHR_ray_query."));
            h.model.choose("ray-tracing", 2, h.now);
            CHECK(h.model.said() == row().control.why && h.model.display().settings().ray_tracing == display::RayTracing::kOff);
            // A card that can, though it cannot run Neural Rendering.
            check = parse_dlss5_check(R"({"dlss5": 1, "ok": false, "reason": "vendor", "gpu": "G", "rays": 1, "rays_lack": ""})");
            CHECK(row().control.enabled && row().control.why.empty() && row().control.chosen == 0);
            CHECK((row().control.choices == std::vector<std::string>{"Off", "Low", "High"}));
            CHECK_EQ(row().mark, std::string(windows ? "Experimental" : ""));
            CHECK(says("Other graphics cards and Windows are untested") && !says("Hard work"));
            h.model.choose("ray-tracing", 2, h.now);
            CHECK(h.model.said().empty() && row().control.chosen == 2);
            CHECK(read(file).find("\nray_tracing = high  # ") != std::string::npos);
            CHECK(says("much more so without Upscaling"));
            h.model.choose("upscaler", 1, h.now);
            CHECK(says("holds 60 fps at 2560 × 1440") && !says("without Upscaling"));
            // On, on a card that cannot: said, and it can be turned off (after High: Off).
            check.rays = 0;
            CHECK(row().control.enabled && says("does not work on this PC"));
            h.model.activate("ray-tracing", h.now);
            CHECK(row().control.chosen == 0 && !row().control.enabled);
            CHECK(read(file).find("\nray_tracing = off  # ") != std::string::npos);
        }});
    }
}

// Settings > Display's Added fighters' detail: Reduced, Standard and Improved, by the names players see and the file's;
// a file from before 0.12.0, which called Standard full; and with Improved what the fighters without improved models need.
void fighters_detail(const fs::path& golden, const fs::path& scratch) {
    current = "added fighters' detail";
    const json::Value installed = fixture(golden, "installed");
    replay(installed, Caps::linux_caps(), scratch / "d", {0, [&](Harness& h) {
        const fs::path file = scratch / "d/display.ini";
        const auto row = [&]() -> SettingRow {
            const View v = h.model.view();
            for (const SettingRow& r : v.settings->display)
                if (r.control.id == "fighter-detail") return r;
            return {};
        };
        h.model.activate("settings", h.now);
        CHECK((row().control.choices == std::vector<std::string>{"Reduced", "Standard", "Improved"}));
        CHECK_EQ(row().control.describe.state, std::string("Standard"));
        std::ofstream(file) << "fighter_detail = full  # full, or reduced\n";
        h.model.activate("settings", h.now);
        CHECK(h.model.view().settings->display_notes.empty());
        CHECK_EQ(row().control.describe.state, std::string("Standard"));
        const auto written = [&](int value, const char* name) {
            h.model.choose("fighter-detail", value, h.now);
            return read(file).find(std::string("\nfighter_detail = ") + name + "  # ") != std::string::npos &&
                   row().control.chosen == value;
        };
        CHECK(written(0, "reduced") && written(1, "standard") && written(2, "improved"));
        // What the fighters added before Improved need: an update here, or a new export from the computer with the games.
        std::vector<Fighter>& fighters = h.model.mutable_facts().status->fighters;
        for (Fighter& f : fighters) f.improved = true;
        CHECK(row().notes.empty());
        for (Fighter& f : fighters) {
            if (f.name != "josie" && f.name != "lucky_chloe" && f.name != "kazumi") continue;
            f.improved = f.reexport = false;
            f.update = f.update_pack = f.name != "kazumi"; // (his pack made now without any: nothing an update would bring)
        }
        SettingRow r = row();
        CHECK(r.notes.size() == 1 && r.control.describe.more.size() == 1);
        CHECK_EQ(r.notes.at(0).text, std::string("2 fighters have no improved models yet and look as with Standard: "
                                                 "update them under Fighters."));
        for (Fighter& f : fighters) {
            if (f.name != "josie") continue;
            f.update = f.update_pack = false;
            f.reexport = true;
        }
        r = row();
        CHECK(r.notes.size() == 2 && r.notes[0].text.starts_with("1 fighter has no improved model yet") &&
              r.notes[1].text.find("export them to a file again there") != std::string::npos);
        CHECK(written(1, "standard") && row().notes.empty());
    }});
}

// Android: what the app's GPU check says of Ray tracing, for the driver the game takes, in the game's place.
void gpu_report() {
    current = "gpu report";
    const std::string app = "app 0.11.0 (0123abc), Maker Phone, Android 16 (API 36), arm64-v8a";
    const auto part = [](const std::string& driver, const std::string& gpu, const std::string& rays) {
        return "Driver: " + driver + "\nVulkan loader: 1.3.0\nDevice: " + gpu + " (graphics chip)\nNeeded:\n  yes  Vulkan 1.3\n" +
               (rays.empty() ? std::string() : "Ray tracing on " + gpu + ": " + rays + "\n") + "Verdict: the game can run on " + gpu +
               ".\n\nThe processor (the game's own calls, as an app may make them):\n";
    };
    const auto report = [&](const std::string& own, const std::string& other, const std::string& takes, const std::string& setting) {
        return app + "\n" + own + "\n" + (other.empty() ? "" : "\n== " + takes + " (the driver the game takes)\n" + other) +
               "\nThe game takes: " + takes + "\nVulkan driver in Settings: " + setting + "\n";
    };
    const auto answer = [](const std::string& text) { return parse_dlss5_check(gpu_report_answer(text)); };
    const std::string own = "the phone's own (libvulkan.so)", gpu = "Adreno (TM) 750";

    // The phone's own driver alone: it can; it cannot, and what it lacks.
    Dlss5Check c = answer(report(part(own, gpu, "yes"), "", "the phone's own driver (chosen in Settings)", "system"));
    CHECK(c.state == Dlss5Check::State::kKnown && c.rays == 1 && c.rays_lack.empty() && !c.ok);
    CHECK_EQ(c.gpu, gpu);
    c = answer(report(part(own, "Mali-G57 MC2", "no, it lacks VK_KHR_acceleration_structure"), "", "the phone's own driver", "auto"));
    CHECK(c.state == Dlss5Check::State::kKnown && c.rays == 0);
    CHECK(c.gpu == "Mali-G57 MC2" && c.rays_lack == "VK_KHR_acceleration_structure");
    // Two drivers: the one the game takes counts, not the phone's own, whichever has it.
    c = answer(report(part(own, "Adreno (TM) 740", "no, it lacks rayQuery"), part("Turnip", "Turnip Adreno (TM) 740", "yes"), "Turnip", "auto"));
    CHECK(c.rays == 1 && c.gpu == "Turnip Adreno (TM) 740");
    c = answer(report(part(own, gpu, "yes"), part("Turnip", "Turnip Adreno (TM) 750", "no, it lacks quad operations in pixel shaders"), "Turnip", "auto"));
    CHECK(c.rays == 0 && c.gpu == "Turnip Adreno (TM) 750" && c.rays_lack == "quad operations in pixel shaders");
    // A driver the player installed, its name as its package has it.
    c = answer(report(part(own, gpu, "yes"), part("My \"best\" driver", "GPU: \"X\"", "no, it lacks VK_KHR_ray_query"), "My \"best\" driver", "custom:ab12"));
    CHECK(c.rays == 0 && c.gpu == "GPU: \"X\"" && c.rays_lack == "VK_KHR_ray_query");
    // No line: an older app's report, the game's driver without a device, a check that could not run, none at all. The
    // phone's own driver's answer is not given for another's.
    CHECK(gpu_report_answer(report(part(own, gpu, ""), "", "the phone's own driver", "auto")).empty());
    CHECK(gpu_report_answer(report(part(own, gpu, "yes"), "No Vulkan (X): the game cannot run with it.\n", "X", "custom:ab12")).empty());
    CHECK(gpu_report_answer(app + "\nThe check could not run: java.lang.UnsatisfiedLinkError\n").empty() && gpu_report_answer("").empty());
    CHECK(answer("").state == Dlss5Check::State::kNoAnswer);

    // Whose report it is: this version of the app on this Android, and the driver chosen in Settings now.
    const std::string now = report(part(own, gpu, "yes"), "", "the phone's own driver", "custom:ab12");
    CHECK(gpu_report_current(now, app, "custom:ab12"));
    CHECK(!gpu_report_current(now, app, "custom:ab1") && !gpu_report_current(now, app, "auto"));
    CHECK(!gpu_report_current(now, "app 0.11.1 (4567def), Maker Phone, Android 16 (API 36), arm64-v8a", "custom:ab12"));
    CHECK(!gpu_report_current(app + "\n" + part(own, gpu, "") + "\nThe game takes: the phone's own driver\n", app, "auto")); // (an older app's)
    CHECK(!gpu_report_current("", app, "auto"));
}

// Settings > Display's Ray tracing on a phone: the same row, answered by the app's GPU check ("android:gpu-answer"), in a
// phone's words, marked Experimental, with what it costs said before it is turned on; asked again for another driver.
void phone_ray_tracing(const fs::path& golden, const fs::path& scratch) {
    current = "ray tracing (Android)";
    struct Commands final : LinuxCommands {
        std::optional<Command> dlss5_check(const Facts& facts) override { // (as backend_android.cpp's)
            if (!LinuxCommands::dlss5_check(facts)) return std::nullopt;
            return Command{{"android:gpu-answer"}, {}, {}, {}, {}};
        }
    } commands;
    const Caps caps = Caps::phone_caps();
    CHECK(caps.phone && caps.ray_tracing && !caps.dlss5 && !caps.fsr3 && !caps.fsr4 && caps.gsr && !caps.windows);
    CHECK(!Caps::linux_caps(Processor::aarch64).ray_tracing && !Caps::linux_caps(Processor::aarch64).phone);
    replay(fixture(golden, "installed"), caps, scratch, {0, [&](Harness& h) {
        const fs::path file = scratch / "display.ini";
        const auto row = [&]() -> SettingRow {
            const View v = h.model.view();
            for (const SettingRow& r : v.settings->display)
                if (r.control.id == "ray-tracing") return r;
            return {};
        };
        const auto words = [&] {
            const SettingRow r = row();
            std::string all = r.name + "\n" + r.about + "\n" + r.mark + "\n" + r.control.why;
            for (const Line& l : r.notes) all += "\n" + l.text;
            return all;
        };
        const auto says = [&](const std::string& text) { return words().find(text) != std::string::npos; };
        const std::string slow = "expect far fewer frames a second", device = "Turnip Adreno (TM) 740";
        std::string report;
        int asked = 0;
        bool waits = false;
        h.starter.set_script([&](Run& r) {
            if (r.command.argv.front() != "android:gpu-answer") return;
            ++asked;
            r.held = waits;
            if (const std::string said = gpu_report_answer(report); !waits && !said.empty()) r.lines = {{said, false}};
        });
        // A game another version of the app built does not know the setting: it is not asked, and says to update it.
        const std::string build = h.model.facts().this_build;
        h.model.mutable_facts().this_build = "9.9.9-ffffffffffff";
        h.model.activate("settings", h.now);
        CHECK(asked == 0 && !row().control.enabled && row().control.why.find("update the game first") != std::string::npos);
        h.model.choose("ray-tracing", 1, h.now);
        CHECK(h.model.display().settings().ray_tracing == display::RayTracing::kOff);
        // While the check runs: greyed, in a phone's words.
        h.model.mutable_facts().this_build = build;
        waits = true;
        h.model.activate("back", h.now);
        h.model.activate("settings", h.now);
        CHECK_EQ(asked, 1);
        CHECK_EQ(row().control.why, std::string("Checking whether this phone can run it…"));
        CHECK(!row().control.enabled && !says(slow));
        CHECK_EQ(row().mark, std::string("Experimental"));
        // It never answers: given up after a while, a choice all the same.
        h.now += LauncherModel::kDlss5CheckSeconds + 1;
        h.model.tick(h.now);
        h.settle();
        CHECK(h.model.facts().dlss5_check.state == Dlss5Check::State::kNoAnswer && row().control.enabled && says(slow));
        // The report is there after all: read again, and it says no.
        waits = false;
        report = "Ray tracing on Adreno (TM) 618: no, it lacks VK_KHR_ray_query\n";
        h.model.ask_card_again(false, h.now);
        h.settle();
        CHECK_EQ(row().control.why, std::string("Ray tracing does not work on this phone: Adreno (TM) 618 or its driver lacks VK_KHR_ray_query."));
        CHECK(!row().control.enabled && !says(slow));
        h.model.choose("ray-tracing", 2, h.now);
        CHECK(h.model.said() == row().control.why && h.model.display().settings().ray_tracing == display::RayTracing::kOff);
        // The same driver's report again: its last answer stands until the new one.
        waits = true;
        h.model.ask_card_again(false, h.now);
        CHECK(row().control.why.find("does not work on this phone") != std::string::npos);
        // Another driver chosen in Settings while that runs: nothing is known until its own answer, which is yes.
        waits = false;
        report = "Ray tracing on Adreno (TM) 740: no, it lacks rayQuery\n== Turnip (the driver the game takes)\nRay tracing on " + device + ": yes\n";
        h.model.ask_card_again(true, h.now);
        CHECK(!row().control.enabled && row().control.why.find("Checking whether this phone") != std::string::npos);
        h.settle();
        CHECK(h.model.facts().dlss5_check.gpu == device && row().control.enabled && row().control.chosen == 0);
        CHECK((row().control.choices == std::vector<std::string>{"Off", "Low", "High"}));
        // What it costs and where it was made, before it is turned on; nothing of a PC's.
        CHECK(says(slow) && says("Try Low first, and lower the Resolution") && says("Radeon RX 9060 XT; on phones it is an experiment"));
        CHECK(!says("this PC") && !says("graphics card") && !says("Upscaling") && !says("60 fps"));
        h.model.choose("ray-tracing", 1, h.now);
        CHECK(h.model.said().empty() && row().control.chosen == 1 && says(slow));
        CHECK(read(file).find("\nray_tracing = low  # ") != std::string::npos);
        // On, with a driver that cannot: said, and it can be turned off.
        report = "Ray tracing on Adreno (TM) 740: no, it lacks rayQuery\n";
        h.model.ask_card_again(true, h.now);
        h.settle();
        CHECK(row().control.enabled && says("does not work on this phone"));
        h.model.choose("ray-tracing", 0, h.now);
        CHECK(row().control.chosen == 0 && !row().control.enabled);
        CHECK(read(file).find("\nray_tracing = off  # ") != std::string::npos);
        // Not in Settings, another driver: asked when Settings opens again.
        h.model.activate("back", h.now);
        asked = 0;
        h.model.ask_card_again(true, h.now);
        CHECK_EQ(asked, 0);
        h.model.activate("settings", h.now);
        CHECK_EQ(asked, 1);
        h.settle();
        // Nothing of Neural Rendering on a phone.
        const View v = h.model.view();
        for (const SettingRow& r : v.settings->display) {
            CHECK(r.control.id.find("dlss5") == std::string::npos);
            CHECK(r.name.find("Neural") == std::string::npos && r.about.find("Neural") == std::string::npos);
            for (const Line& l : r.notes) CHECK(l.text.find("Neural") == std::string::npos && l.text.find("DLSS") == std::string::npos);
        }
    }, &commands});
}

// Settings > Display's DLSS 5 and Get Neural Rendering: greyed until the installed game (--dlss5-check) has said this PC can and
// the files are there, with the reason; off by default; Get Neural Rendering asks for the DLL, an update of the plugin does not.
void dlss5(const fs::path& golden, const fs::path& scratch) {
    const json::Value installed = fixture(golden, "installed");
    for (const bool windows : {false, true}) {
        current = windows ? "dlss5 (Windows)" : "dlss5 (Linux)";
        const Caps caps = windows ? Caps::windows_caps() : Caps::linux_caps(Processor::x86_64);
        if (!caps.dlss5) continue; // (Windows on ARM64)
        const std::string dir = windows ? "w" : "l";
        replay(installed, caps, scratch / dir, {0, [&](Harness& h) {
            const fs::path file = scratch / dir / "display.ini";
            const auto row = [&](const std::string& id) -> SettingRow {
                const View v = h.model.view();
                for (const SettingRow& r : v.settings->display)
                    if (r.control.id == id) return r;
                return {};
            };
            const auto says = [&](const std::string& id, const std::string& text) {
                const SettingRow r = row(id);
                return std::any_of(r.notes.begin(), r.notes.end(),
                                   [&](const Line& l) { return l.text.find(text) != std::string::npos; });
            };
            std::string answer;
            int asked = 0;
            const auto script = [&](Run& r) {
                if (r.command.argv.back() == "--dlss5-check") {
                    ++asked;
                    if (!answer.empty()) r.lines = {{"vulkan: some line", true}, {answer, false}};
                }
            };
            h.starter.set_script(script);
            if (windows) {
                Command play;
                play.argv = {"C:/Games/TTT2/TTT2 Ultimate.exe"};
                h.model.mutable_facts().windows.play = play;
                h.model.mutable_facts().windows.root = "C:/ttt2";
                h.model.mutable_facts().python = "C:/py/python.exe";
            }
            // A game another launcher built is not asked (it would start), and says to update it.
            h.model.mutable_facts().this_build = "9.9.9-ffffffffffff";
            h.model.activate("settings", h.now);
            CHECK_EQ(asked, 0);
            SettingRow d = row("dlss5");
            CHECK(d.control.kind == ActionKind::kSwitch && !d.control.checked && !d.control.enabled);
            CHECK(d.control.why.find("update the game first") != std::string::npos);
            CHECK(row("get-dlss5").control.id.empty());
            h.model.activate("dlss5", h.now);
            CHECK(!h.model.display().settings().dlss5 && h.model.said() == d.control.why);
            CHECK(says("dlss5", "neither AMD nor NVIDIA makes or supports it"));
            CHECK(says("dlss5", "NVIDIA licenses its file for use with its own graphics cards"));
            CHECK_EQ(says("dlss5", "Experimental on Windows"), windows);
            CHECK_EQ(d.mark, std::string(windows ? "Experimental" : ""));
            CHECK(says("dlss5", windows ? "AMD Software 25.10.2 or newer" : "Mesa 26.2 or newer"));
            // This launcher's game: asked once, off the window's way.
            const auto ask_again = [&](const std::string& with) {
                answer = with;
                h.model.mutable_facts().dlss5_check = {};
                h.model.activate("back", h.now);
                h.model.activate("settings", h.now);
            };
            h.env.built = "9.9.9-ffffffffffff";
            h.model.mutable_facts().game_built = h.env.built;
            ask_again(R"({"dlss5": 1, "ok": false, "reason": "architecture", "gpu": "AMD Radeon RX 7800 XT", "need": "", )"
                      R"("driver": "26.12.1", "folder": "missing", "text": "x"})");
            CHECK_EQ(asked, 1);
            CHECK_EQ(row("dlss5").control.why, std::string("Checking whether this PC can run it…"));
            h.settle();
            CHECK_EQ(row("dlss5").control.why,
                     std::string("Neural Rendering is not supported on this PC: it needs an RDNA 4 card (AMD Radeon RX 9000 series), and this PC has AMD "
                                 "Radeon RX 7800 XT."));
            CHECK(row("get-dlss5").control.id.empty());
            h.model.activate("back", h.now);
            h.model.activate("settings", h.now);
            CHECK_EQ(asked, 1); // (its answer is kept)
            ask_again(R"({"dlss5": 1, "ok": false, "reason": "driver", "gpu": "G", "driver": "D 1", "need": "N 2"})");
            h.settle();
            CHECK(row("dlss5").control.why.find("N 2 or newer, and this PC has D 1") != std::string::npos);
            // A game that never answers is given up.
            const std::string can = R"({"dlss5": 1, "ok": true, "reason": "ok", "gpu": "AMD Radeon RX 9060 XT", "need": "", )"
                                    R"("driver": "Mesa 26.3.1", "folder": "missing", "text": "x"})";
            ask_again(can);
            h.model.tick(h.now + LauncherModel::kDlss5CheckSeconds + 1);
            h.settle();
            CHECK(h.model.facts().dlss5_check.state == Dlss5Check::State::kNoAnswer);
            ask_again(can);
            h.settle();
            // It can, without the files: Get Neural Rendering right under it, the switch says so.
            d = row("dlss5");
            CHECK(!d.control.enabled && d.control.why.find("Get Neural Rendering, below") != std::string::npos);
            SettingRow g = row("get-dlss5");
            CHECK(g.control.enabled && g.name == "Get Neural Rendering" && g.control.kind == ActionKind::kButton);
            CHECK(says("get-dlss5", "Experimental on Windows") == windows && g.mark == d.mark);
            const std::vector<Effect> choose = h.model.activate("get-dlss5", h.now);
            CHECK(choose.size() == 1 && choose[0].kind == Effect::Kind::kChooseCopy && choose[0].text == kDlss5Dll);
            CHECK(!h.model.task().running());
            CHECK(h.model.chosen_copy(kDlss5Dll, {}, h.now).empty() && !h.model.task().running()); // (none chosen)
            h.model.chosen_copy(kDlss5Dll, "/games/x/nvngx_dlssnr.dll", h.now);
            CHECK(h.model.task().running() && h.model.task().spec().kind == TaskKind::kDlss5);
            const std::vector<std::string> argv = h.model.task().spec().command.argv;
            CHECK(std::find(argv.begin(), argv.end(), "/games/x/nvngx_dlssnr.dll") != argv.end());
            CHECK(std::find(argv.begin(), argv.end(), windows ? "dlss5" : "--dll") != argv.end());
            CHECK(h.model.task().cancellable());
            h.env.dlss5 = {"/data/dlss5", true, true, false};
            h.model.mutable_facts().dlss5 = h.env.dlss5;
            h.settle();
            CHECK_EQ(h.model.task().last().title, std::string("Neural Rendering is ready"));
            // There: it can be switched on, which display.ini says; Get Neural Rendering Again asks for the DLL as before.
            CHECK(row("dlss5").control.enabled && !row("dlss5").control.checked);
            CHECK_EQ(row("get-dlss5").name, std::string("Get Neural Rendering Again"));
            h.model.activate("dlss5", h.now);
            CHECK(row("dlss5").control.checked && read(file).find("\ndlss5 = on  # ") != std::string::npos);
            CHECK(says("dlss5", "the game draws 60 pictures a second"));
            h.model.choose("frame-rate", 1, h.now);
            CHECK(h.model.display().settings().extra_frames == display::ExtraFrames::kDrawn);
            for (const char* id : {"dlss5", "frame-rate", "extra-frames"})
                CHECK(says(id, "the game stays at 60 fps while Extra frames is Drawn: choose Generated for 120 fps"));
            h.model.choose("extra-frames", 1, h.now);
            for (const char* id : {"dlss5", "frame-rate", "extra-frames"}) CHECK(!says(id, "stays at 60 fps while"));
            // A PC that cannot run it any more: it can still be switched off.
            h.model.mutable_facts().dlss5_check.ok = false;
            h.model.mutable_facts().dlss5_check.reason = "vendor";
            CHECK(row("dlss5").control.enabled && says("dlss5", "Neural Rendering is not supported on this PC"));
            h.model.mutable_facts().dlss5_check.ok = true;
            // The game stopped while starting it: shown off, with why; switched on again, the marker file goes.
            const fs::path folder = scratch / dir / "dlss5";
            fs::create_directories(folder);
            std::ofstream(folder / kDlss5Marker) << "x";
            h.env.dlss5 = {folder, true, true, true};
            h.model.mutable_facts().dlss5 = h.env.dlss5;
            CHECK(!row("dlss5").control.checked && row("dlss5").control.enabled);
            CHECK(says("dlss5", "turned off because the game stopped while starting it"));
            h.model.mutable_facts().game_running = true; // (while the game runs, the file is only its start)
            CHECK(row("dlss5").control.checked);
            h.model.mutable_facts().game_running = false;
            h.model.activate("dlss5", h.now);
            CHECK(row("dlss5").control.checked && !fs::exists(folder / kDlss5Marker));
            CHECK(h.model.display().settings().dlss5);
            h.model.activate("dlss5", h.now);
            CHECK(!h.model.display().settings().dlss5 && read(file).find("\ndlss5 = off  # ") != std::string::npos);
            // Files of an older launcher: updated at once, without the DLL.
            h.env.dlss5 = {folder, true, false, false};
            h.model.mutable_facts().dlss5 = h.env.dlss5;
            CHECK_EQ(row("get-dlss5").name, std::string("Update Neural Rendering"));
            h.model.mutable_facts().game_running = true;
            CHECK(h.model.activate("get-dlss5", h.now).empty() && !h.model.task().running());
            h.model.mutable_facts().game_running = false;
            h.starter.set_script([](Run& r) {
                r.lines = {{"@error Building Neural Rendering needs CMake", false}};
                r.code = 1;
            });
            CHECK(h.model.activate("get-dlss5", h.now).empty() && h.model.task().running());
            CHECK(h.model.task().spec().file.empty());
            h.settle();
            CHECK_EQ(h.model.task().last().title, std::string("Getting Neural Rendering failed"));
            h.starter.set_script(script);
            // Remove Neural Rendering: under Get while any file of it is there, also on a PC that cannot run it any more
            // or while the game has not answered; its question; then it is off, and Get is offered.
            CHECK(row("remove-dlss5").control.id.empty());
            h.model.activate("remove-dlss5", h.now);
            CHECK(!h.model.view().dialog && h.model.said() == "nothing to remove");
            h.env.dlss5.there = true;
            h.env.dlss5.work = scratch / dir / "work";
            h.model.mutable_facts().dlss5 = h.env.dlss5;
            for (const bool ready : {true, false}) {
                h.model.mutable_facts().dlss5.ready = ready;
                for (const char* reason : {"", "vendor", "driver"}) {
                    h.model.mutable_facts().dlss5_check.state = Dlss5Check::State::kKnown;
                    h.model.mutable_facts().dlss5_check.ok = !*reason;
                    h.model.mutable_facts().dlss5_check.reason = reason;
                    const std::vector<SettingRow> rows = h.model.view().settings->display;
                    const auto at = [&](const std::string& id) {
                        return std::find_if(rows.begin(), rows.end(), [&](const SettingRow& r) { return r.control.id == id; }) -
                               rows.begin();
                    };
                    CHECK(at("remove-dlss5") == at("dlss5") + (*reason ? 1 : 2));
                    CHECK(row("remove-dlss5").control.enabled && says("remove-dlss5", "The files are in "));
                }
            }
            for (const auto state : {Dlss5Check::State::kNotAsked, Dlss5Check::State::kAsking, Dlss5Check::State::kNoAnswer}) {
                h.model.mutable_facts().dlss5_check.state = state;
                CHECK(row("remove-dlss5").control.enabled);
            }
            h.model.mutable_facts().dlss5_check = {Dlss5Check::State::kKnown, true, "ok", "", "", "", "broken", "", 1, ""};
            h.model.mutable_facts().dlss5 = h.env.dlss5;
            h.model.mutable_facts().game_running = true;
            CHECK(!row("remove-dlss5").control.enabled &&
                  row("remove-dlss5").control.why == "The game is running: quit it first.");
            h.model.activate("remove-dlss5", h.now);
            CHECK(!h.model.view().dialog && h.model.said() == "The game is running: quit it first.");
            h.model.mutable_facts().game_running = false;
            h.model.mutable_facts().dlss5_check.folder = "ready";
            h.model.activate("dlss5", h.now);
            CHECK(h.model.display().settings().dlss5);
            CHECK(h.model.activate("remove-dlss5", h.now).empty() && !h.model.task().running());
            std::optional<Dialog> q = h.model.view().dialog;
            CHECK(q && q->id == "remove-made" && q->title == "Remove Neural Rendering?" && q->default_id == q->cancel);
            CHECK(q && q->lines.size() == 4 && q->lines[1].text == shown_path(folder) &&
                  q->lines[2].text.starts_with("Your own nvngx_dlssnr.dll is not touched.") &&
                  q->lines[3].text.starts_with("Get Neural Rendering brings it back"));
            CHECK(h.model.activate("remove-made-cancel", h.now).empty() && !h.model.view().dialog);
            CHECK(!h.model.task().running() && h.model.display().settings().dlss5);
            // The game started while the question was open: refused.
            h.model.activate("remove-dlss5", h.now);
            h.model.mutable_facts().game_running = h.env.running_outside = true;
            CHECK(h.model.activate("remove-made-confirm", h.now).empty() && !h.model.task().running());
            CHECK_EQ(h.model.task().last().title, std::string("The game is running"));
            h.model.mutable_facts().game_running = h.env.running_outside = false;
            // In use: nothing changed, it stays on and Remove can be chosen again.
            const auto confirm = [&] {
                h.model.activate("remove-dlss5", h.now);
                const std::vector<Effect> e = h.model.activate("remove-made-confirm", h.now);
                CHECK(e.size() == 1 && e[0].kind == Effect::Kind::kRemoveMade && e[0].made == Made::kDlss5 &&
                      e[0].made_places.folder == folder && e[0].made_places.work == scratch / dir / "work");
                CHECK(h.model.task().running() && !h.model.task().cancellable());
                CHECK_EQ(h.model.task().spec().title, std::string("Removing Neural Rendering"));
            };
            confirm();
            CHECK_EQ(row("remove-dlss5").control.why, std::string("Another task is running: wait for it to end."));
            h.model.made_removed({false, {}, {{folder / "ttt2_nr.dll", "in use"}}}, h.now);
            CHECK(!h.model.task().last().ok && h.model.task().last().title == "Neural Rendering could not be removed");
            CHECK(h.model.task().last().detail.find("ttt2_nr.dll: in use. Nothing was changed. Close what uses it") !=
                  std::string::npos);
            CHECK(h.model.display().settings().dlss5 && row("remove-dlss5").control.enabled);
            // Try Again asks again; a part of it gone: off, and still there to remove.
            h.model.activate("task-again", h.now);
            CHECK(h.model.view().dialog && h.model.view().dialog->id == "remove-made");
            h.model.activate("remove-made-cancel", h.now);
            confirm();
            h.env.dlss5.ready = h.env.dlss5.current = false;
            h.model.made_removed({true, {}, {{folder / "model/a.bin", "in use"}}}, h.now);
            CHECK(!h.model.task().last().ok && h.model.task().last().detail.find("Nothing was changed") == std::string::npos);
            CHECK(!h.model.display().settings().dlss5 && read(file).find("\ndlss5 = off  # ") != std::string::npos);
            CHECK(row("remove-dlss5").control.enabled);
            // All of it: what the player put there is named, the game is asked again, Get is offered.
            confirm();
            h.env.dlss5.there = false;
            answer = can;
            const int before_asked = asked;
            h.model.made_removed({true, {"mine.txt"}, {}}, h.now);
            h.settle();
            CHECK(h.model.task().last().ok && h.model.task().last().title == "Neural Rendering is removed");
            CHECK(h.model.task().last().detail.find("as the launcher did not make them: mine.txt.") != std::string::npos);
            CHECK_EQ(asked, before_asked + 1);
            CHECK(row("remove-dlss5").control.id.empty() && row("get-dlss5").name == "Get Neural Rendering");
            CHECK(!row("dlss5").control.checked && row("dlss5").control.why.find("Get Neural Rendering, below") != std::string::npos);
            h.env.dlss5 = {folder, true, false, false};
            h.model.mutable_facts().dlss5 = h.env.dlss5;
            // Damaged ones: got anew, from the DLL.
            h.model.mutable_facts().dlss5_check.state = Dlss5Check::State::kKnown;
            h.model.mutable_facts().dlss5_check.ok = true;
            h.model.mutable_facts().dlss5_check.folder = "broken";
            CHECK_EQ(row("get-dlss5").name, std::string("Get Neural Rendering"));
            CHECK(!row("dlss5").control.enabled && says("get-dlss5", "are damaged"));
            CHECK_EQ(h.model.activate("get-dlss5", h.now).size(), size_t{1});
        }});
    }
    current = "dlss5 (Linux ARM64)";
    replay(installed, Caps::linux_caps(Processor::aarch64), scratch / "a", {0, [&](Harness& h) {
        h.model.activate("settings", h.now);
        const View v = h.model.view();
        for (const SettingRow& r : v.settings->display) CHECK(!r.control.id.ends_with("dlss5"));
    }});
    // What Get Neural Rendering left in a folder: ready with every file dlss5.json lists, current when its recipe is this
    // launcher's (the plugin's sources and the lock: any of them changed makes another).
    current = "dlss5: dlss5_files";
    const fs::path folder = scratch / "files", tree = scratch / "tree";
    fs::remove_all(folder);
    fs::remove_all(tree);
    fs::create_directories(folder / "root");
    CHECK(!dlss5_files(folder, "r").ready && !dlss5_files({}, "r").ready);
    CHECK(!dlss5_files(folder, "r").there && !dlss5_files({}, "r").there);
    std::ofstream(folder / "dlss5.json") << R"({"format": 1, "recipe": "r", "files": [{"path": "root/a", "size": 2}]})";
    CHECK(!dlss5_files(folder, "r").ready);
    std::ofstream(folder / "root/a") << "xy";
    CHECK(dlss5_files(folder, "r").ready && dlss5_files(folder, "r").current && !dlss5_files(folder, "r").stopped);
    CHECK(dlss5_files(folder, "q").ready && !dlss5_files(folder, "q").current && !dlss5_files(folder, {}).current);
    std::ofstream(folder / kDlss5Marker) << "x";
    CHECK(dlss5_files(folder, "r").stopped);
    std::ofstream(folder / "root/a") << "xyz";
    CHECK(!dlss5_files(folder, "r").ready && dlss5_files(folder, "r").there); // (damaged)
    CHECK(dlss5_recipe(tree / "0/tools/characters").empty());
    std::set<std::string> recipes;
    for (int i = 0; i < 4; ++i) {
        const fs::path root = tree / std::to_string(i + 1);
        fs::create_directories(root / "tools/characters/ttt2char");
        fs::create_directories(root / "plugins/nr/src/__pycache__");
        fs::create_directories(root / "runtime/src/gpu/vulkan");
        std::ofstream(root / "tools/characters/ttt2char/dlss5.lock.json") << (i == 1 ? "{ }" : "{}");
        std::ofstream(root / "plugins/nr/CMakeLists.txt") << "project(x)\n";
        std::ofstream(root / "plugins/nr/src/a.cpp") << (i == 2 ? "b" : "a");
        std::ofstream(root / "plugins/nr/README.md") << i;
        std::ofstream(root / "plugins/nr/src/__pycache__/x.py") << i;
        std::ofstream(root / "runtime/src/gpu/vulkan/nr_plugin.h") << (i == 3 ? "#define A 2\n" : "#define A 1\n");
        recipes.insert(dlss5_recipe(root / "tools/characters"));
    }
    CHECK_EQ(recipes.size(), size_t{4});
    // (As dlss5.py's recipe_id has it: tools/characters/tests/test_dlss5.py works out the same tree.)
    CHECK_EQ(dlss5_recipe(tree / "1/tools/characters"), std::string("471ac3805fb17b2ffb4ef02b2b52fc397d6d6855fd925afc7ea7bf5b0e326bf2"));
    CHECK(parse_dlss5_check("").state == Dlss5Check::State::kNoAnswer);
    CHECK(parse_dlss5_check("{\"other\": 1}\n").state == Dlss5Check::State::kNoAnswer);
}

void units(const fs::path& golden, const fs::path& scratch) {
    const int before = failures, made = checks;
    keys();
    display(scratch / "display");
    game_settings(golden, scratch / "game");
    upscaling(golden, scratch / "upscaling");
    ray_tracing(golden, scratch / "rays");
    fighters_detail(golden, scratch / "detail");
    gpu_report();
    phone_ray_tracing(golden, scratch / "phone-rays");
    dlss5(golden, scratch / "dlss5");
    task_runner();
    windows_worker_bar();
    self_update();
    importer_parts();
    preflight();
    model_rules(golden, scratch / "model");
    every_id(golden, scratch / "ids", Caps::linux_caps());
    every_id(golden, scratch / "ids", Caps::windows_caps());
    windows_before(scratch / "windows-before");
    update_all(golden, scratch / "update-all");
    dlc_groups(golden, scratch / "dlc-groups");
    subtitles_later(golden, scratch / "subtitles-later");
    add_all_everything(golden, scratch / "add-all-everything");
    windows_release(golden, scratch / "windows-release");
    tekken3_copies(golden, scratch / "tekken3-copies");
    finish_shared(golden, scratch / "finish-shared");
    remove_asks(golden, scratch / "remove-asks");
    fighters_in_a_file(golden, scratch / "file");
    new_exports(golden, scratch / "new-exports");
    std::printf("units: %d checks, %d ids activated, %d failed\n", checks - made, activated, failures - before);
}

} // namespace launcher::model::testing
