// The test hooks: TTT2_LAUNCHER_TEST_ACTIONS played one after another through the
// same code as the window's items, each once everything has settled (nothing busy, 400 ms, two frames), with
// "@test <action> started" / "@test <action> ok|failed <words>" on standard error and a picture per step in
// TTT2_LAUNCHER_TEST_SHOTS (00-start, NN-<label>, -running at half the progress, -stopping when a test cancels);
// TTT2_LAUNCHER_TEST_CANCEL=<fraction> and TTT2_LAUNCHER_TEST_CANCEL_FILE=<file> press Cancel. --screenshot saves
// the window once the actions are done and everything has settled, then quits.
//
// The test clock (offscreen runs; TTT2_LAUNCHER_TEST_REAL_TIME=1 keeps real time): while nothing real is under way
// (no program, thread, task, game or update, no step waiting for one), the time is the run's own: 1/60 s a frame while
// anything moves, else straight on to what the step waits for (the 400 ms, a wait:). Real time otherwise, from
// there. Frames no picture is taken of are dry: worked out, audited and painted as ever, but not rasterized (SDL's
// software renderer was nearly all of a run's time).

#include "app.h"
#include "utf8_path.h"

#include "display.h"
#include "game_ini.h"
#include "keymap.h"
#include "rules.h"
#include "settings.h"

#include "host/game_settings.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace launcher::app {

using namespace ttt2::ui;

namespace {

std::string one_line(std::string s) {
    for (char& c : s)
        if (c == '\n' || c == '\r') c = ' ';
    return s;
}

bool is_task_action(const std::string& n) {
    return n == "update" || n == "update-launcher" || n == "update-everything" || n == "update-continued" ||
           n == "add" || n == "add-all-base" || n == "add-all" ||
           n == "add-all-owned" || n == "remove" || n == "remove-all" || n == "uninstall" || n == "get-packages" ||
           n == "get-fsr4" || n == "get-dlss5" || n == "remove-fsr4" || n == "remove-dlss5";
}

} // namespace

// same-line / in-view: where items are as painted. in-view: wholly in the view of the half (or dialog half) they are
// in, above the task strip; same-line: two of them so, their tops level.
bool App::test_layout(const std::string& n, const std::vector<std::string>& args, std::string* why) const {
    const auto in_view = [&](const std::string& id) {
        const Rect r = ui_->rect(id);
        if (r.empty()) return *why = id + " is not there", false;
        const Rect strip = ui_->rect("strip");
        for (const char* v : {"dlg/crimson", "dlg/blue", "fi/crimson", "fi/blue", "home/crimson", "home/blue",
                              "st/crimson", "st/blue", "pk/crimson", "pk/blue"}) {
            const Rect h = ui_->rect(v);
            if (h.empty() || r.center().x < h.x || r.center().x > h.right() || r.center().y < h.y ||
                r.center().y > h.bottom())
                continue;
            if (r.y < h.y - .5f || r.bottom() > h.bottom() + .5f) return *why = id + " is cut by " + v, false;
            if (!strip.empty() && r.bottom() > strip.y + .5f) return *why = id + " is under the task strip", false;
            return true;
        }
        return *why = id + " is in no half's view", false;
    };
    for (const std::string& id : args)
        if (!in_view(id)) return false;
    if (n != "same-line" || args.size() != 2) return n == "in-view";
    const Rect a = ui_->rect(args[0]), b = ui_->rect(args[1]);
    char said[96];
    std::snprintf(said, sizeof said, "tops %.1f and %.1f", static_cast<double>(a.y), static_cast<double>(b.y));
    *why = said;
    return std::fabs(a.y - b.y) <= .5f;
}

namespace {
constexpr double kSettle = 0.4;        // nothing busy that long (and two frames): settled
constexpr double kTestFrame = 1.0 / 60; // the test clock's frame while anything moves
} // namespace

bool App::settled(double t) const {
    return t - idle_since_ >= kSettle && frames_idle_ >= 2;
}

// (The browser reading its places, a folder, its folders' counts: off the UI thread.)
bool App::test_reading() const {
    return picker_ && (picker_->loading || picker_->counting || !picker_->places_ready);
}

// Anything that keeps a step from being settled: under way or moving.
bool App::test_busy(double t) const {
    return model_->busy() || working_ > 0 || stage_->animating() || wipe_->active(t) || readouts_animating(t) ||
           !test_raw_.empty() || test_reading();
}

bool App::test_real_work(double t) const {
    return model_->busy() || model_->task().running() || model_->in_update() || model_->facts().game_running ||
           model_->next_tick(t) < 1e17 || working_ > 0 || test_reading() || test_quit_ == 1 ||
           (test_wait_ != TestWait::kNone && test_wait_ != TestWait::kSettle && test_wait_ != TestWait::kTime);
}

// After each turn of the loop. (--frames holds and steps the clock itself while it captures.)
void App::test_clock(double t) {
    if (capturing_) return;
    if (test_real_work(t)) {
        if (clock_.held()) clock_.release();
        return;
    }
    double next = t + kTestFrame;
    // (Nothing moved on the last frame: on to what the step waits for. A frame still comes first.)
    if (frames_idle_ > 0) next = std::max(next, test_wait_ == TestWait::kTime ? test_until_ : idle_since_ + kSettle);
    clock_.hold(next);
}

// Whole (rasterized): the first frame, --ui-smoke-test's, and those pictures are taken of. --frames' capture: its
// frames at the times asked for, then the frame it ends on (settled, or at ten seconds). Before it, and in a run with
// TTT2_LAUNCHER_TEST_SHOTS or --screenshot: each frame once nothing moved on the last one nor moves now (a step's
// picture, --screenshot's, the frame a wipe keeps of the screen it leaves), and with TTT2_LAUNCHER_TEST_SHOTS every
// frame while something real is under way (a task's pictures: at half the progress, Quit's, Stopping's). A run
// without pictures has no other whole frame.
bool App::test_dry(double t) const {
    if (!test_clock_ || first_ || !o_.smoke.empty()) return false;
    if (capturing_) {
        if (capture_i_ < o_.frames_at.size()) return t + 1e-6 < capture_t0_ + o_.frames_at[capture_i_] / 1000.0;
        return t - capture_t0_ < 10 && (frames_idle_ == 0 || test_busy(t));
    }
    if (o_.shots.empty() && o_.screenshot.empty() && o_.frames.empty()) return true;
    if (!o_.shots.empty() && test_real_work(t)) return false;
    return frames_idle_ == 0 || test_busy(t);
}

// --ui-smoke-test FILE (CI's source ZIP check, build_launcher.py) / TTT2_LAUNCHER_TEST_SMOKE (a start as a player's):
// {"program": "ttt2-launcher", "version", the start's facts, "frame": "video=<driver> renderer=<name> colours=<crimson
// side>,<blue side>" (or ""), "error": why there is no frame (or "")}. Called before the frame is shown.
bool App::smoke(const std::string& error) {
    if (smoke_done_) return true;
    smoke_done_ = true;
    std::string frame;
    if (error.empty()) {
        const Vec2 px = window_.pixels();
        std::string colours;
        for (const float at : {0.08f, 0.92f}) {
            const SDL_Rect r{static_cast<int>(px.x * at), static_cast<int>(px.y * 0.55f), 1, 1};
            SDL_Surface* pixel = SDL_RenderReadPixels(window_.renderer(), &r);
            Uint8 red = 0, green = 0, blue = 0, alpha = 0;
            if (pixel) SDL_ReadSurfacePixel(pixel, 0, 0, &red, &green, &blue, &alpha);
            SDL_DestroySurface(pixel);
            char text[16];
            std::snprintf(text, sizeof text, "%s%02x%02x%02x", colours.empty() ? "" : ",", red, green, blue);
            colours += text;
        }
        const auto word = [](const char* w) {
            std::string t = w && *w ? w : "-";
            std::replace(t.begin(), t.end(), ' ', '_');
            return t;
        };
        frame = "video=" + word(SDL_GetCurrentVideoDriver()) + " renderer=" + word(SDL_GetRendererName(window_.renderer())) +
                " colours=" + colours;
    }
    const auto quoted = [](const std::string& text) {
        std::string out = "\"";
        for (const char ch : text) {
            if (ch == '"' || ch == '\\') out += '\\';
            if (static_cast<unsigned char>(ch) < 0x20) {
                char escape[8];
                std::snprintf(escape, sizeof escape, "\\u%04x", static_cast<unsigned>(ch));
                out += escape;
            } else {
                out += ch;
            }
        }
        return out + "\"";
    };
    std::string json = "{\"program\": \"ttt2-launcher\", \"version\": " + quoted(TTT2_LAUNCHER_VERSION);
    if (!o_.smoke_start.empty()) json += ", " + o_.smoke_start;
    json += ", \"frame\": " + quoted(frame) + ", \"error\": " + quoted(error) + "}\n";
#ifdef _WIN32
    std::FILE* file = _wfopen(o_.smoke.c_str(), L"wb");
#else
    std::FILE* file = std::fopen(o_.smoke.c_str(), "wb");
#endif
    if (!file || std::fputs(json.c_str(), file) < 0) {
        const std::u8string name = o_.smoke.u8string();
        std::fprintf(stderr, "ttt2-launcher: cannot write %s\n", std::string(name.begin(), name.end()).c_str());
        exit_code_ = 1;
    }
    if (file) std::fclose(file);
    std::fprintf(stderr, "ttt2-launcher: smoke test: %s\n", frame.empty() ? error.c_str() : frame.c_str());
    if (!error.empty()) exit_code_ = 1;
    return true;
}

void App::shot(const std::string& name) {
    if (o_.shots.empty()) return;
    std::string error;
    const fs::path file = o_.shots / (name + ".png");
    if (!window_.screenshot(path_utf8(file), &error)) std::fprintf(stderr, "@test shot failed %s\n", error.c_str());
}

void App::test_said(bool ok, const std::string& message) {
    std::fprintf(stderr, "@test %s %s%s%s\n", test_now_.text.c_str(), ok ? "ok" : "failed", message.empty() ? "" : " ",
                 one_line(message).c_str());
    std::fflush(stderr);
    test_wait_ = TestWait::kSettle;
}

// While a task runs: its picture at half the progress (as the screen shows it), Cancel when the test says so
// (TTT2_LAUNCHER_TEST_CANCEL: at that part of the progress, -1 at the first step; or once ..._CANCEL_FILE exists;
// TTT2_LAUNCHER_TEST_QUIT_AT: see below).
void App::test_watch_task() {
    const m::TaskRunner& r = model_->task();
    if (!r.running()) return;
    const double fraction = task_fraction();
    if (!test_running_shot_ && fraction >= 0.5) {
        test_running_shot_ = true;
        shot(test_label_ + "-running");
        // TTT2_LAUNCHER_TEST_RUNNING_CHECKS=<same-line:..;in-view:..>: checked then, while it runs (its own line each,
        // "@while-running in-view:fv/progress ok").
        if (const char* checks = std::getenv("TTT2_LAUNCHER_TEST_RUNNING_CHECKS"); checks && *checks) {
            std::string error;
            const auto list = launcher::parse_test_actions(checks, &error);
            for (const TestAction& c : list.value_or(std::vector<TestAction>{})) {
                std::string why;
                const bool ok = (c.name == "same-line" || c.name == "in-view") && test_layout(c.name, c.args, &why);
                std::fprintf(stderr, "@while-running %s %s%s%s\n", c.text.c_str(), ok ? "ok" : "failed",
                             why.empty() ? "" : " ", why.c_str());
            }
            if (!list) std::fprintf(stderr, "@while-running %s failed %s\n", checks, error.c_str());
            std::fflush(stderr);
        }
    }
    // TTT2_LAUNCHER_TEST_SHOT_EVERY=<seconds>: a picture that often while it runs (-t<seconds into it>).
    if (const char* every = std::getenv("TTT2_LAUNCHER_TEST_SHOT_EVERY"); every && std::atof(every) > 0) {
        if (test_shot_next_ <= 0) {
            test_shot_start_ = now();
            test_shot_next_ = now() + std::atof(every);
        } else if (now() >= test_shot_next_) {
            test_shot_next_ += std::atof(every);
            shot(test_label_ + "-t" + std::to_string(static_cast<int>(now() - test_shot_start_ + 0.5)));
        }
    }
    // TTT2_LAUNCHER_TEST_QUIT_AT: the window's Quit at that part of the progress; its question's picture
    // (-quit), then Keep Running (the task goes on).
    if (const char* at = std::getenv("TTT2_LAUNCHER_TEST_QUIT_AT"); at && *at && test_quit_ < 2) {
        if (test_quit_ == 0 && fraction >= std::atof(at)) {
            test_quit_ = 1;
            test_quit_at_ = now() + 0.8;
            activate("quit");
            std::fprintf(stderr, "@test quit-asked %s\n", model_->view().dialog ? "yes" : "no");
        } else if (test_quit_ == 1 && now() >= test_quit_at_) {
            test_quit_ = 2;
            shot(test_label_ + "-quit");
            std::fprintf(stderr, "@test quit-while-running %s\n", view_.dialog ? "asks" : "does not ask");
            // (The question's percent and the task strip's: the same number, the running task's own.)
            if (view_.dialog)
                std::fprintf(stderr, "@quit-percent dialog=%d strip=%d\n", launcher::percent(task_fraction()),
                             launcher::percent(view_.task.fraction));
            if (view_.dialog) handle(model_->activate("keep-running", now()));
        }
        if (test_quit_ == 1) return;
    }
    if (test_cancelled_) return;
    bool cancel = false;
    if (const char* at = std::getenv("TTT2_LAUNCHER_TEST_CANCEL"); at && *at) {
        const double want = std::atof(at);
        cancel = want < 0 ? !r.progress_state().step().empty() : fraction >= want;
    }
    if (const char* file = std::getenv("TTT2_LAUNCHER_TEST_CANCEL_FILE"); file && *file && now() >= cancel_poll_) {
        cancel_poll_ = now() + 0.25;
        std::error_code ec;
        if (fs::exists(file, ec)) cancel = true;
    }
    if (cancel) {
        test_cancelled_ = true;
        handle(model_->activate("task", now()));
        frame(now());
        shot(test_label_ + "-stopping");
    }
}

// Every frame of a test run: nothing of a half closer to its seam than the gutter (it would leave its plate), a
// highlight on whatever has the focus. Each problem is said once ("@audit failed <step>: <problem>").
void App::test_audit(double t) {
    std::vector<std::string> problems = ui_->audit();
    // Once it has settled (this frame too: a change that came without input, as checks' results, starts a move):
    // the highlight on the focused item, and something focused when anything can be (no empty or
    // stale focus frame until the next input).
    if (settled(t) && !ui_->animating() && !stage_->animating()) {
        const Rect h = painted_highlight_, f = painted_focus_rect_;
        if (!painted_focus_.empty() && !f.empty() &&
            (std::fabs(h.x - f.x) > 1 || std::fabs(h.y - f.y) > 1 || std::fabs(h.w - f.w) > 1 ||
             std::fabs(h.h - f.h) > 1))
            problems.push_back("the highlight is not on " + painted_focus_ + " once settled");
        if (painted_focus_.empty() && !ui_->focusable_ids().empty()) problems.push_back("nothing has the focus");
    }
    for (const std::string& p : problems) {
        ++audit_failures_;
        if (std::find(audit_seen_.begin(), audit_seen_.end(), p) != audit_seen_.end()) continue;
        if (audit_seen_.size() >= 40) continue;
        audit_seen_.push_back(p);
        std::fprintf(stderr, "@audit failed %s: %s\n", audit_where_.empty() ? "start" : audit_where_.c_str(),
                     p.c_str());
    }
}

// --frames: the frames after the last action at the times asked for (the clock held and stepped), then the frame
// once everything has settled; each one is saved and checked: the audit, and the highlight exactly on the focused
// item (no empty or stale frame).
void App::test_capture(double t) {
    const auto check = [&](const std::string& name) {
        std::string error;
        if (!window_.screenshot(path_utf8(o_.frames / (name + ".png")), &error))
            std::fprintf(stderr, "@frames %s failed %s\n", name.c_str(), error.c_str());
        std::vector<std::string> problems = ui_->audit();
        // (As painted: events move the focus after the frame.)
        const Rect h = painted_highlight_, f = painted_focus_rect_;
        if (!painted_focus_.empty() && !f.empty() &&
            (std::fabs(h.x - f.x) > 1 || std::fabs(h.y - f.y) > 1 || std::fabs(h.w - f.w) > 1 ||
             std::fabs(h.h - f.h) > 1)) {
            char b[200];
            std::snprintf(b, sizeof b, "the highlight %.0f,%.0f %.0fx%.0f is not on %s at %.0f,%.0f %.0fx%.0f", h.x,
                          h.y, h.w, h.h, painted_focus_.c_str(), f.x, f.y, f.w, f.h);
            problems.push_back(b);
        }
        if (painted_focus_.empty()) problems.push_back("nothing has the focus");
        std::string all;
        for (const std::string& p : problems) all += (all.empty() ? "" : "; ") + p;
        std::fprintf(stderr, "@frames %s %s%s%s (focus %s, seam %.1f)\n", name.c_str(),
                     problems.empty() ? "ok" : "failed", all.empty() ? "" : " ", all.c_str(), painted_focus_.c_str(),
                     static_cast<double>(stage_->seam_now().c));
        std::fflush(stderr);
    };
    const auto at = [&](size_t i) { return capture_t0_ + o_.frames_at[i] / 1000.0; };
    if (capture_i_ < o_.frames_at.size()) {
        if (t + 1e-6 >= at(capture_i_)) {
            char name[16];
            std::snprintf(name, sizeof name, "f%04d", o_.frames_at[capture_i_]);
            check(name);
            ++capture_i_;
        }
        const double next = capture_i_ < o_.frames_at.size() ? std::min(t + 1.0 / 60, at(capture_i_)) : t + 1.0 / 60;
        clock_.hold(next);
        return;
    }
    if (!settled(t) && t - capture_t0_ < 10) {
        // (The test clock, nothing moved on the last frame: on to the 400 ms.)
        double next = t + 1.0 / 60;
        if (test_clock_ && frames_idle_ > 0) next = std::max(next, std::min(idle_since_ + kSettle, capture_t0_ + 10));
        clock_.hold(next);
        return;
    }
    check("idle");
    capturing_ = false;
    clock_.release();
    if (o_.screenshot.empty()) quit_ = true;
}

// Input of a test step, through the router like the devices': press:<key> (an SDL scancode name: Return, Escape,
// Q, E, Down...), pad:<button> (south east west north lb rb lt rt up down left right start back), steam:<button>
// (the Steam Controller in desktop mode: the pad's button AND the key Steam types for it, at the same moment),
// steam-key:<button> (the same press in the other order: the key first, the pad's report 30 ms later, after the
// key's frame, as a pad read at its poll arrives), click:<id> / hover:<id> (the mouse on an item's centre).
bool App::test_input(const std::string& name, const std::vector<std::string>& args, double t) {
    const std::string arg = args.empty() ? std::string() : args[0];
    const auto key = [&](const std::string& k, double at) {
        // ("Ctrl+H": with Ctrl held.)
        const bool ctrl = k.starts_with("Ctrl+") && k.size() > 5;
        const SDL_Scancode code = SDL_GetScancodeFromName(ctrl ? k.c_str() + 5 : k.c_str());
        if (code == SDL_SCANCODE_UNKNOWN) return false;
        RawEvent down;
        down.kind = RawEvent::KeyDown;
        down.device = Device::Keyboard;
        down.ctrl = ctrl;
        down.code = static_cast<int>(code);
        RawEvent up = down;
        up.kind = RawEvent::KeyUp;
        test_raw_.push_back({at, down});
        test_raw_.push_back({at + 0.06, up});
        return true;
    };
    struct PadName {
        const char* name;
        int button;
        const char* key;  // what Steam types for it in desktop mode
    };
    static const PadName pads[] = {{"south", pad::South, "Return"},      {"east", pad::East, "Escape"},
                                   {"west", pad::West, ""},              {"north", pad::North, ""},
                                   {"lb", pad::LeftShoulder, ""},        {"rb", pad::RightShoulder, ""},
                                   {"lt", pad::LeftTrigger, ""},         {"rt", pad::RightTrigger, ""},
                                   {"up", pad::DpadUp, "Up"},            {"down", pad::DpadDown, "Down"},
                                   {"left", pad::DpadLeft, "Left"},      {"right", pad::DpadRight, "Right"},
                                   {"start", pad::Start, ""},            {"back", pad::Back, ""},
                                   {"leftstick", pad::LeftStick, ""},    {"rightstick", pad::RightStick, ""}};
    const auto button = [&](const std::string& b, double at) -> const PadName* {
        for (const PadName& p : pads) {
            if (b != p.name) continue;
            RawEvent down;
            down.kind = RawEvent::ButtonDown;
            down.device = Device::Gamepad;
            down.device_id = test_pad_id_ ? test_pad_id_ : 7;
            down.code = p.button;
            down.pad_kind = Glyphs::Xbox;
            RawEvent up = down;
            up.kind = RawEvent::ButtonUp;
            test_raw_.push_back({at, down});
            test_raw_.push_back({at + 0.06, up});
            return &p;
        }
        return nullptr;
    };
    if (name == "press") {
        if (!key(arg, t)) test_said(false, "no key named " + arg);
        else test_said(true, {});
        return true;
    }
    if (name == "pad") {
        if (!button(arg, t)) test_said(false, "no pad button " + arg);
        else test_said(true, {});
        return true;
    }
    if (name == "steam") {
        const PadName* p = button(arg, t);
        if (!p || !*p->key) return test_said(false, "Steam types no key for " + arg), true;
        key(p->key, t + 0.004);
        test_said(true, {});
        return true;
    }
    if (name == "steam-key") {
        const PadName* p = button(arg, t + 0.03);
        if (!p || !*p->key) return test_said(false, "Steam types no key for " + arg), true;
        key(p->key, t);
        test_said(true, {});
        return true;
    }
    if (name == "type") {
        // (As the system's text input gives it: the name being typed takes it.)
        RawEvent text;
        text.kind = RawEvent::Text;
        text.device = Device::Keyboard;
        text.text = arg;
        test_raw_.push_back({t, text});
        test_said(true, {});
        return true;
    }
    if (name == "click" || name == "right-click" || name == "hover") {
        const Rect r = ui_->rect(arg);
        if (r.empty()) return test_said(false, "no " + arg + " on the screen"), true;
        const Vec2 c = r.center();
        RawEvent move;
        move.kind = RawEvent::MouseMove;
        move.device = Device::Mouse;
        move.pos = c;
        move.delta = {12, 0};
        test_raw_.push_back({t, move});
        // (Real motion: far enough to count, and after the keyboard's navigation pause.)
        move.delta = {12, 0};
        test_raw_.push_back({t + 0.02, move});
        if (name != "hover") {
            RawEvent down = move;
            down.kind = RawEvent::MouseDown;
            down.code = name == "right-click" ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
            RawEvent up = down;
            up.kind = RawEvent::MouseUp;
            test_raw_.push_back({t + 0.05, down});
            test_raw_.push_back({t + 0.1, up});
        }
        test_said(true, {});
        return true;
    }
    if (name == "tap" || name == "drag" || name == "double-tap") {
        // A finger, as SDL gives a touch screen's: its mouse moved to where it lands, pressed, (moved,) lifted.
        const size_t at = arg.rfind('@');
        const std::string id = arg.substr(0, at);
        const float points = at == std::string::npos ? -1.f : std::strtof(arg.c_str() + at + 1, nullptr);
        const Rect r = ui_->rect(id);
        if (r.empty()) return test_said(false, "no " + id + " on the screen"), true;
        Vec2 p = r.center();
        if (name != "drag" && points >= 0) p.x = r.x + r.w - points;
        RawEvent move;
        move.kind = RawEvent::MouseMove;
        move.device = Device::Mouse;
        move.touch = true;
        move.pos = p;
        move.delta = {40, 40};
        test_raw_.push_back({t, move});
        RawEvent down = move;
        down.kind = RawEvent::MouseDown;
        down.code = 1;
        down.delta = {};
        test_raw_.push_back({t + 0.03, down});
        double when = t + 0.06;
        if (name == "drag") {
            // (In steps of 4 points, one every 1/120 s, as a finger's are reported.)
            const int steps = std::max(1, static_cast<int>(std::fabs(points) / 4));
            for (int i = 1; i <= steps; ++i) {
                RawEvent step = move;
                step.delta = {0, points / static_cast<float>(steps)};
                step.pos = {p.x, p.y + points * static_cast<float>(i) / static_cast<float>(steps)};
                test_raw_.push_back({when, step});
                when += 1.0 / 120;
            }
            p.y += points;
        }
        RawEvent up = down;
        up.kind = RawEvent::MouseUp;
        up.pos = p;
        test_raw_.push_back({when + 0.03, up});
        if (name == "double-tap") {
            // (The second, where the first was, as a finger taps twice: whatever is there by then.)
            test_raw_.push_back({t + 0.15, down});
            test_raw_.push_back({t + 0.18, up});
        }
        test_said(true, {});
        return true;
    }
    return false;
}

void App::test_tick(double t) {
    if (test_busy(t)) {
        idle_since_ = t;
        frames_idle_ = 0;
    } else {
        ++frames_idle_;
    }
    if (capturing_) return test_capture(t);
    // (An update going on from the launcher before runs ahead of the first action: its picture at half a part too.)
    if (!test_start_shot_ && model_->in_update()) test_watch_task();
    if (!test_start_shot_) {
        if (!settled(t)) return;
        test_start_shot_ = true;
        shot("00-start");
    }
    switch (test_wait_) {
    case TestWait::kSettle:
        // (A task a click or a key started: watched as the actions' own are, for its pictures and Cancel.)
        if (model_->task().running()) test_watch_task();
        if (!settled(t)) return;
        shot(test_label_);
        if (test_now_.name == "show-uninstall" && view_.dialog) handle(model_->activate("uninstall-cancel", t));
        test_wait_ = TestWait::kNone;
        return;
    case TestWait::kTime:
        if (t < test_until_) return;
        test_said(true, {});
        return;
    case TestWait::kTask: {
        test_watch_task();
        const m::TaskRunner& r = model_->task();
        if (r.running()) {
            test_task_seen_ = true;
            return;
        }
        if (working_ > 0) return;
        // (Home's UPDATE: until its last part is done, or it stops.)
        if (model_->in_update()) return;
        if (test_now_.name == "update-continued" && !test_task_seen_) {
            if (t < test_until_) return;
            test_said(false, "no update went on");
            return;
        }
        const m::TaskResult& last = r.last();
        if (model_->update_shown() && view_.task.chain.done) {
            test_said(true, view_.task.chain.summary);
            return;
        }
        test_said(last.ok, last.ok ? last.title : last.title + (last.detail.empty() ? "" : ": " + last.detail));
        return;
    }
    case TestWait::kPreflight: {
        const m::Facts& f = model_->facts();
        if (model_->task().running()) {
            test_wait_ = TestWait::kTask;
            return;
        }
        if (working_ > 0 || (f.preflight && f.preflight->running)) return;
        if (f.preflight) {
            test_said(false, model_->said());
        } else {
            const m::TaskView tv = model_->task().view();
            test_said(false, tv.title + (tv.detail.empty() ? "" : ": " + tv.detail));
        }
        return;
    }
    case TestWait::kPlay: {
        test_watch_task();
        const m::TaskRunner& r = model_->task();
        if (r.running() || working_ > 0) return;
        if (t < test_until_) return;
        const std::string& error = model_->facts().game_error;
        test_said(error.empty(), error);
        return;
    }
    case TestWait::kQuitting:
        return;
    case TestWait::kNone: break;
    }
    if (!settled(t)) return;
    if (test_next_ >= o_.tests.size()) {
        if (!o_.screenshot.empty() && !screenshot_done_) {
            screenshot_done_ = true;
            std::string error;
            if (!window_.screenshot(o_.screenshot, &error)) {
                std::fprintf(stderr, "ttt2-launcher: %s\n", error.c_str());
                exit_code_ = 1;
            } else {
                std::fprintf(stderr, "ttt2-launcher: %s (%dx%d points, scale %.2f, %s)\n", o_.screenshot.c_str(),
                             static_cast<int>(window_.points().x), static_cast<int>(window_.points().y),
                             window_.scale(), window_.renderer_name().c_str());
            }
            quit_ = true;
        }
        return;
    }
    // The next action.
    test_now_ = o_.tests[test_next_++];
    ++test_number_;
    char prefix[16];
    std::snprintf(prefix, sizeof prefix, "%02d-", test_number_);
    test_label_ = prefix + test_now_.label();
    audit_where_ = test_label_;
    test_running_shot_ = test_cancelled_ = test_task_seen_ = false;
    test_shot_next_ = 0;
    // --frames: the last action starts the capture (the clock held from now on).
    if (!o_.frames.empty() && test_next_ == o_.tests.size()) {
        capturing_ = true;
        capture_t0_ = t;
        capture_i_ = 0;
        clock_.hold(t);
    }
    test_since_ = t;
    std::fprintf(stderr, "@test %s started\n", test_now_.text.c_str());
    std::fflush(stderr);
    const std::string& n = test_now_.name;
    const std::vector<std::string>& args = test_now_.args;
    const std::string arg = args.empty() ? std::string() : args[0];
    const auto task_step = [&](const std::string& id) {
        handle(model_->activate(id, t));
        // (The actions remove: and remove-all: answer the question themselves; the buttons' routes ask it.)
        // (The model's question as it is now: view_ is the frame's, before this action.)
        const std::optional<m::Dialog> asked = model_->view().dialog;
        if (asked && asked->id == "remove-all") handle(model_->activate("remove-all-confirm", t));
        if (asked && asked->id == "remove") handle(model_->activate("remove-confirm", t));
        if (asked && asked->id == "remove-made") handle(model_->activate("remove-made-confirm", t));
        // (Home's UPDATE on Windows asks the files first, a check before each part's task: under way, not ended.)
        if (model_->task().running() || working_ > 0 || model_->in_update()) {
            test_wait_ = TestWait::kTask;
        } else {
            const m::TaskView tv = model_->task().view();
            const std::string said = model_->said();
            test_said(false, !said.empty() ? said : tv.title + (tv.detail.empty() ? "" : ": " + tv.detail));
        }
    };
    if (n == "install") {
        slot_folder_ = args.size() > 1 ? fs::path(args[1]) : slot_folder_;
        pending_choose_.clear();
        answer_game(arg);
        test_wait_ = TestWait::kPreflight;
    } else if (n == "update-continued" || (n == "update-everything" && o_.go_on_update)) {
        // (update-everything in a launcher opened to go on with an update (the same actions reach both the launcher
        // that hands over and the one it opens): the update going on is the one waited for.)
        // (It starts by itself once the launcher has looked, maybe before this action: waited for, a minute at most.)
        test_task_seen_ = model_->in_update() || model_->update_shown();
        test_until_ = t + 60;
        test_wait_ = TestWait::kTask;
    } else if (n == "update" || n == "get-packages" || n == "get-fsr4" || n == "update-launcher" ||
               n == "update-everything" || n == "remove-fsr4" || n == "remove-dlss5") {
        if (n == "update" && model_->facts().install.state != InstallState::kInstalled)
            return test_said(false, "no complete install to update");
        task_step(n);
    } else if (n == "get-dlss5") {
        if (args.empty()) {
            task_step(n);
        } else {
            handle(model_->chosen_copy(m::kDlss5Dll, utf8_path(arg), t));
            if (model_->task().running()) test_wait_ = TestWait::kTask;
            else test_said(false, model_->said());
        }
    } else if (n == "dlss5") {
        if (model_->page() != m::Page::kSettings) go(Screen::kSettings);
        if (model_->display().settings().dlss5 != (arg == "on")) handle(model_->activate(n, t));
        const display::Loaded back = display::load(display_file_);
        test_said(back.error.empty() && back.settings.dlss5 == (arg == "on"),
                  back.settings.dlss5 == (arg == "on") ? m::display_summary(back.settings) : model_->said());
    } else if (n == "add") {
        if (args.size() != 1) return test_said(false, "only one character at a time in this version");
        task_step("fighter:" + arg);
    } else if (n == "add-all-base" || (n == "add-all" && arg == "tekken7")) {
        task_step("add-all");
    } else if (n == "add-all") {
        task_step("add-all:" + arg);
    } else if (n == "add-all-owned") {
        task_step(arg.empty() ? n : n + ":" + arg);
    } else if (n == "remove") {
        task_step("remove:" + arg);
    } else if (n == "remove-all") {
        task_step("remove-all:" + arg);
    } else if (n == "uninstall") {
        if (model_->facts().install.state == InstallState::kNone) return test_said(false, "nothing is installed");
        handle(model_->activate("uninstall", t));
        if (arg == "all") {
            handle(model_->activate("uninstall-saves", t));
            handle(model_->activate("uninstall-characters", t));
        }
        handle(model_->activate("uninstall-confirm", t));
        test_wait_ = TestWait::kTask;
    } else if (n == "play") {
        handle(model_->activate("play", t));
        test_until_ = t + 3;
        test_wait_ = TestWait::kPlay;
    } else if (n == "quit") {
        std::fprintf(stderr, "@test quit ok\n");
        test_wait_ = TestWait::kQuitting;
        handle(model_->request_close(t));
        if (view_.dialog || !quit_) quit_ = true;
    } else if (n == "expand-dlc") {
        if (!model_->facts().dlc_expanded) handle(model_->activate("dlc", t));
        test_said(true, {});
    } else if (n == "expand-log") {
        if (!model_->task().view().details.checked) handle(model_->activate("details", t));
        test_said(true, {});
    } else if (n == "show-uninstall") {
        handle(model_->activate("uninstall", t));
        test_said(view_.dialog.has_value() || model_->view().dialog.has_value(), {});
    } else if (n == "focus") {
        const std::vector<std::string> ids = ui_->focusable_ids();
        // (A browser row not in view is not declared: it is when it has the focus.)
        const bool row = picker_ && arg.starts_with("pe:") &&
                         std::strtoul(arg.c_str() + 3, nullptr, 10) < picker_->entries.size();
        if (!row && std::find(ids.begin(), ids.end(), arg) == ids.end())
            return test_said(false, "no " + arg + " that can take the focus");
        ui_->focus(arg, true);
        test_said(true, {});
    } else if (n == "rows") {
        // The rows of a list in view (inside their scroll container's view, as painted): how many, how wide.
        const std::string& prefix = arg;
        const float least = static_cast<float>(std::atof(args.size() > 1 ? args[1].c_str() : "0"));
        int shown = 0, narrow = 0, declared = 0;
        float lo = 1e9f, hi = 0;
        std::string first_narrow;
        // (In view: inside the browser's list, else the screen's crimson list, as scrolled.)
        const Rect view = ui_->rect(picker_                         ? "pk/crimson"
                                    : screen_ == Screen::kFighters ? "fi/crimson"
                                    : screen_ == Screen::kSettings ? "st/crimson"
                                                                   : "home/crimson");
        for (const std::string& id : ui_->focusable_ids()) {
            if (!id.starts_with(prefix)) continue;
            ++declared;
            const Rect r = ui_->rect(id);
            if (!view.empty() && (r.y < view.y - .5f || r.bottom() > view.bottom() + .5f)) continue;
            ++shown;
            lo = std::min(lo, r.w);
            hi = std::max(hi, r.w);
            if (r.w < least && narrow++ == 0) first_narrow = id;
        }
        char said[200];
        std::snprintf(said, sizeof said, "%d in view of %d declared, %.0f-%.0f points wide%s%s", shown, declared,
                      shown ? lo : 0.f, hi, narrow ? ", narrower than wanted: " : "", first_narrow.c_str());
        test_said(shown > 0 && narrow == 0, said);
    } else if (n == "same-line" || n == "in-view") {
        std::string why;
        const bool ok = test_layout(n, args, &why);
        test_said(ok, why);
    } else if (n == "toggle") {
        // (As a click: the launcher's own ids too, "slot:game" opens its file browser.)
        activate(arg);
        test_said(true, {});
    } else if (n == "refresh") {
        handle(model_->activate("refresh", t));
        test_said(true, "focus " + (ui_->focused().empty() ? std::string("none") : ui_->focused()));
    } else if (n == "settings") {
        go(Screen::kSettings);
        test_said(model_->page() == m::Page::kSettings, "Settings");
    } else if (n == "back") {
        go(Screen::kHome);
        test_said(model_->page() == m::Page::kMain, "the main page");
    } else if (n == "bind") {
        if (model_->page() != m::Page::kSettings) return test_said(false, "Settings is not open");
        const int input = input_index(arg);
        if (model_->keys().picking() != input) handle(model_->activate("key:" + arg, t));
        std::vector<int> usages;
        const std::string codes = args.size() > 1 ? args[1] : "";
        for (size_t at = 0; at <= codes.size();) {
            const size_t plus = codes.find('+', at);
            usages.push_back(m::usage_of_xkb(std::atoi(codes.substr(at, plus - at).c_str())));
            if (plus == std::string::npos) break;
            at = plus + 1;
        }
        for (const int u : usages) model_->key_down(u, false, t);
        for (auto it = usages.rbegin(); it != usages.rend(); ++it) model_->key_up(*it, t);
        test_said(true, model_->said());
    } else if (n == "reset-keys") {
        handle(model_->activate("restore-keys", t));
        test_said(true, model_->said());
    } else if (n == "fullscreen" || n == "input-delay" || n == "async-shaders" ||
               n == "precompile-shaders" || n == "resolution" || n == "picture" || n == "upscaler" ||
               n == "upscale-to" || n == "extra-frames" || n == "frame-rate" || n == "sharpness" ||
               n == "ray-tracing") {
        if (model_->page() != m::Page::kSettings) go(Screen::kSettings);
        const display::Settings& s = model_->display().settings();
        if (n == "upscaler" || n == "upscale-to") {
            // (As the row's list has it: the system's upscalers, the targets at least Resolution's size. Refused as
            // the row refuses: Upscale to while upscaling is off.)
            int index = -1;
            if (n == "upscaler") {
                const auto all = launcher::upscaler_choices(model_->facts().caps.upscalers(), s.upscaler);
                const auto u = display::upscaler_named(arg);
                const auto it = u ? std::find(all.begin(), all.end(), *u) : all.end();
                index = it == all.end() ? -1 : static_cast<int>(it - all.begin());
            } else {
                const auto all = launcher::upscale_target_choices(s.resolution, s.upscale_to);
                const auto target = display::upscale_target_named(arg);
                const auto it = target ? std::find(all.begin(), all.end(), *target) : all.end();
                index = it == all.end() ? -1 : static_cast<int>(it - all.begin());
            }
            if (index < 0) return test_said(false, "no " + n + " " + arg + " offered");
            handle(model_->choose(n, index, t));
            if (!model_->said().empty()) return test_said(false, model_->said());
        } else if (n == "resolution") {
            const auto r = display::resolution_named(arg).value_or(display::Resolution::kAuto);
            const auto& all = display::kResolutions;
            handle(model_->choose("resolution",
                                  static_cast<int>(std::find(std::begin(all), std::end(all), r) - std::begin(all)), t));
        } else if (n == "frame-rate") {
            const auto& all = display::kFrameRates;
            const auto it = std::find(std::begin(all), std::end(all), static_cast<uint32_t>(std::atoi(arg.c_str())));
            if (it == std::end(all)) return test_said(false, "no frame-rate " + arg + " offered"); // (a phone: 180)
            handle(model_->choose(n, static_cast<int>(it - std::begin(all)), t));
        } else if (n == "sharpness") {
            const auto all = launcher::sharpness_choices(s.sharpness);
            const auto it = std::find(all.begin(), all.end(), static_cast<uint32_t>(std::atoi(arg.c_str())));
            handle(model_->choose(n, it == all.end() ? -1 : static_cast<int>(it - all.begin()), t));
            if (!model_->said().empty()) return test_said(false, model_->said());
        } else if (n == "ray-tracing") {
            handle(model_->choose(n, static_cast<int>(display::ray_tracing_named(arg).value_or(display::RayTracing::kOff)), t));
            if (!model_->said().empty()) return test_said(false, model_->said());
        } else if (n == "extra-frames") {
            handle(model_->choose(n, arg == "fsr" ? 1 : 0, t));
            if (!model_->said().empty()) return test_said(false, model_->said());
        } else if (n == "picture") {
            const auto p = display::picture_named(arg).value_or(display::Picture::kFill);
            const auto& all = display::kPictures;
            handle(model_->choose("picture",
                                  static_cast<int>(std::find(std::begin(all), std::end(all), p) - std::begin(all)), t));
        } else {
            const bool on = n == "fullscreen"      ? s.fullscreen
                            : n == "input-delay"   ? s.input_delay
                            : n == "async-shaders" ? s.async_shaders
                                                   : s.precompile_shaders;
            if (on != (arg == "yes")) handle(model_->activate(n, t));
        }
        const display::Loaded back = display::load(display_file_);
        if (!back.error.empty()) test_said(false, back.error);
        else test_said(true, m::display_summary(back.settings));
    } else if (n == "player-name") {
        // (As typed on Settings > Game's row: the old name cleared, the new one typed, Done.)
        if (model_->page() != m::Page::kSettings) go(Screen::kSettings);
        handle(model_->activate("player-name", t));
        if (!model_->name().editing()) return test_said(false, model_->said());
        handle(model_->activate("name:clear", t));
        model_->type_name(arg, t);
        handle(model_->activate("name:done", t));
        if (model_->name().editing()) {
            const std::string why = model_->said();
            handle(model_->activate("name:cancel", t));
            return test_said(false, why);
        }
        const game_ini::Loaded back = game_ini::load(game_ini::beside(display_file_));
        if (!back.error.empty()) test_said(false, back.error);
        else test_said(true, m::game_summary(back.settings));
    } else if (n == "language") {
        // (As Settings > Game's Language list set to it: its index in the game's languages.)
        if (model_->page() != m::Page::kSettings) go(Screen::kSettings);
        const cafe::host::game::Language* language = cafe::host::game::find_language(arg);
        const int index = language ? static_cast<int>(language - std::begin(cafe::host::game::kLanguages)) : -1;
        handle(model_->choose("language", index, t));
        if (!model_->said().empty()) return test_said(false, model_->said());
        const game_ini::Loaded back = game_ini::load(game_ini::beside(display_file_));
        if (!back.error.empty()) test_said(false, back.error);
        else test_said(language && back.settings.language == language->code, m::language_summary(back.settings));
    } else if (n == "tag-transforms") {
        if (model_->page() != m::Page::kSettings) go(Screen::kSettings);
        if (model_->game().tag_transforms() != (arg == "yes")) handle(model_->activate(n, t));
        if (!model_->said().empty()) return test_said(false, model_->said());
        const game_ini::Loaded back = game_ini::load(game_ini::beside(display_file_));
        if (!back.error.empty()) test_said(false, back.error);
        else test_said(model_->game().tag_transforms() == (arg == "yes"), m::tag_transforms_summary(back.settings));
    } else if (n == "touch-gamepad") {
        if (model_->page() != m::Page::kSettings) go(Screen::kSettings);
        const int index = arg == "auto" ? m::kTouchAuto : arg == "always" ? m::kTouchAlways : m::kTouchOff;
        handle(model_->choose(n, index, t));
        if (!model_->said().empty()) return test_said(false, model_->said());
        const game_ini::Loaded back = game_ini::load(game_ini::beside(display_file_));
        if (!back.error.empty()) test_said(false, back.error);
        else test_said(back.settings.touch_gamepad == arg, m::touch_gamepad_summary(back.settings));
    } else if (test_input(n, args, t)) {
    } else if (n == "tab") {
        // (As the shoulder buttons: Q / E.)
        const int to = arg == "next"       ? (static_cast<int>(screen_) + 1) % 3
                       : arg == "prev"     ? (static_cast<int>(screen_) + 2) % 3
                       : arg == "fighters" ? 1
                       : arg == "settings" ? 2
                                           : 0;
        go(static_cast<Screen>(to));
        test_said(true, {});
    } else if (n == "wait") {
        test_until_ = t + std::atof(arg.c_str());
        test_wait_ = TestWait::kTime;
    } else if (n == "focused") {
        // What has the focus now ("@test focused ok focus tile:kazumi").
        test_said(true, "focus " + (ui_->focused().empty() ? std::string("none") : ui_->focused()));
    } else if (n == "ids") {
        // What can take the focus now, in order (a sweep presses each one): "@ids a b c"; with the browser open,
        // what it chooses first ("@picker tekken3").
        if (picker_) std::fprintf(stderr, "@picker %s\n", picker_->purpose.c_str());
        std::string all;
        for (const std::string& id : ui_->focusable_ids()) all += " " + id;
        std::fprintf(stderr, "@ids%s\n", all.c_str());
        test_said(true, {});
    } else if (is_task_action(n)) {
        test_said(false, "not done by this launcher");
    } else {
        test_said(false, "unknown action");
    }
}

} // namespace launcher::app
