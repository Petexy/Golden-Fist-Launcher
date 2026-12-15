// What the launcher asks of Android (backend_android.h): JNI calls into the running LauncherActivity (its methods
// are the glue), the app's folders, the install's checks, and the app's own commands (the build, Play, the fighters'
// importer) as model Jobs.

#include "backend_android.h"
#include "backend_linux.h"
#include "definitions.h"
#include "fighters.h"
#include "fighters_status.h"
#include "status.h"
#include "steps.h"

#include "i18n.h"
#include "utf8_path.h"

#include <SDL3/SDL.h>
#include <jni.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <thread>

namespace launcher {
extern const char* const kBuildCommit; // (build_commit.cpp, made by CMake)
}

namespace launcher::app {

// (backend.h: what Linux's backend has. The process is Android's app_process: its own file says nothing.)
fs::path program_file() { return {}; }

fs::path home_folder() {
    const char* h = std::getenv("HOME");
    return h && *h ? fs::path(h) : fs::path("/");
}

namespace android {

using i18n::tr;

namespace {

std::string variable(const char* name) {
    const char* v = std::getenv(name);
    return v ? v : "";
}

bool there(const fs::path& p) {
    std::error_code ec;
    return !p.empty() && fs::exists(p, ec);
}

std::string read_file(const fs::path& file, size_t at_most = 1 << 20) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    std::string text(at_most, '\0');
    in.read(text.data(), static_cast<std::streamsize>(at_most));
    text.resize(static_cast<size_t>(std::max<std::streamsize>(0, in.gcount())));
    return text;
}

// One call into the running LauncherActivity (on any thread: SDL attaches it to Java).
struct Jni {
    JNIEnv* env = nullptr;
    jobject activity = nullptr;
    jclass cls = nullptr;

    Jni() {
        env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        if (!env) return;
        activity = static_cast<jobject>(SDL_GetAndroidActivity());
        if (activity) cls = env->GetObjectClass(activity);
    }
    ~Jni() {
        if (!env) return;
        if (cls) env->DeleteLocalRef(cls);
        if (activity) env->DeleteLocalRef(activity);
    }
    Jni(const Jni&) = delete;
    Jni& operator=(const Jni&) = delete;
    explicit operator bool() const { return env && activity && cls; }

    jmethodID method(const char* name, const char* signature) {
        jmethodID m = env->GetMethodID(cls, name, signature);
        if (!m) {
            env->ExceptionClear();
            std::fprintf(stderr, "ttt2-launcher: the app has no method %s%s\n", name, signature);
        }
        return m;
    }
    // A Java exception is the call's failure (said in the launcher's log), never left pending.
    bool failed() {
        if (!env->ExceptionCheck()) return false;
        env->ExceptionDescribe();
        env->ExceptionClear();
        return true;
    }
    jstring string(const std::string& s) { return env->NewStringUTF(s.c_str()); }
    std::string text(jstring s) {
        if (!s) return {};
        const char* chars = env->GetStringUTFChars(s, nullptr);
        std::string out = chars ? chars : "";
        if (chars) env->ReleaseStringUTFChars(s, chars);
        env->DeleteLocalRef(s);
        return out;
    }

    bool call_bool(const char* name, const char* signature, std::initializer_list<jvalue> args = {}) {
        if (!*this) return false;
        jmethodID m = method(name, signature);
        if (!m) return false;
        const jboolean r = env->CallBooleanMethodA(activity, m, args.size() ? args.begin() : nullptr);
        return !failed() && r == JNI_TRUE;
    }
    void call_void(const char* name, const char* signature, std::initializer_list<jvalue> args = {}) {
        if (!*this) return;
        if (jmethodID m = method(name, signature)) {
            env->CallVoidMethodA(activity, m, args.size() ? args.begin() : nullptr);
            failed();
        }
    }
    std::string call_string(const char* name, const char* signature, std::initializer_list<jvalue> args = {}) {
        if (!*this) return {};
        jmethodID m = method(name, signature);
        if (!m) return {};
        auto r = static_cast<jstring>(env->CallObjectMethodA(activity, m, args.size() ? args.begin() : nullptr));
        if (failed()) return {};
        return text(r);
    }
};

jvalue jv(jobject o) {
    jvalue v;
    v.l = o;
    return v;
}
jvalue jv(bool b) {
    jvalue v;
    v.z = b ? JNI_TRUE : JNI_FALSE;
    return v;
}

// The texts the app's Java shows (Texts.java: the build's and the importer's notifications and error lines, the game's
// "back again" and its problems at start), in the launcher's language, as KEY, TEXT pairs handed over with each start:
// the catalogs are here, Java has none. The keys are the catalogs'; "name.<fighter>" the fighters' names.
jobjectArray java_texts(Jni& j) {
    std::vector<std::pair<std::string, std::string>> t = {
        {"android.note_build_channel", tr("android.note_build_channel", "Building the game")},
        {"android.note_building", tr("android.note_building", "Building Tekken Tag Tournament 2")},
        {"android.note_starting", tr("android.note_starting", "Starting")},
        {"android.note_kit", tr("android.note_kit", "Unpacking the build kit")},
        {"android.note_fighters_channel", tr("android.note_fighters_channel", "Fighters")},
        {"android.note_importing", tr("android.note_importing", "Importing fighters")},
        {"android.note_removing", tr("android.note_removing", "Removing fighters")},
        {"android.note_fighter", tr("android.note_fighter", "{name} · {i} of {n}")},
        {"step.shared", tr("step.shared", "Updating what the added characters share")},
        {"app.android_choose_game", tr("app.android_choose_game", "Choose the game's .wua first.")},
        {"check.android_game_gone",
         tr("check.android_game_gone", "The chosen .wua cannot be opened any more: choose it again.")},
        {"app.android_file_gone", tr("app.android_file_gone", "The file cannot be opened any more: choose it again.")},
        {"android.build_no_kit", tr("android.build_no_kit", "This app has no kit to build the game with.")},
        {"android.build_not_started", tr("android.build_not_started", "The build's program did not start ({code}).")},
        {"android.fighters_not_started", tr("android.fighters_not_started", "The importer did not start ({code}).")},
        {"android.back_again", tr("android.back_again", "Press back again to leave the game")},
        {"android.game_no_program",
         tr("android.game_no_program", "There is no game program: install the game in the launcher first.")},
        {"android.game_cannot_open",
         tr("android.game_cannot_open", "The chosen game cannot be opened ({error}): choose it again in the launcher.")},
        {"android.game_folders", tr("android.game_folders", "The game's folders cannot be made ready: {error}")},
    };
    // (the builder's steps by their ids, "@step compile ...": as the launcher's own list names them)
    for (const StepLine& step : build_steps({}, false, false)) t.emplace_back("step." + step.id, step.text);
    for (const fighters::Definition& d : fighters::definitions())
        t.emplace_back(std::string("name.") + d.name, fighters::display_of(d));
    jclass string_class = j.env->FindClass("java/lang/String");
    jobjectArray out = j.env->NewObjectArray(static_cast<jsize>(2 * t.size()), string_class, nullptr);
    j.env->DeleteLocalRef(string_class);
    jsize at = 0;
    for (const auto& [key, text] : t) {
        for (const std::string* s : {&key, &text}) {
            jstring js = j.string(*s);
            j.env->SetObjectArrayElement(out, at++, js);
            j.env->DeleteLocalRef(js);
        }
    }
    return out;
}

// A document opened for reading in this process (the activity's openDocument): its descriptor, which the caller
// closes; -1 when it cannot be opened.
int open_document(const std::string& uri) {
    Jni j;
    if (!j) return -1;
    jstring u = j.string(uri);
    jint fd = -1;
    if (jmethodID m = j.method("openDocument", "(Ljava/lang/String;)I")) {
        jvalue a = jv(static_cast<jobject>(u));
        fd = j.env->CallIntMethodA(j.activity, m, &a);
        if (j.failed()) fd = -1;
    }
    j.env->DeleteLocalRef(u);
    return fd;
}

// The characters folder the game reads (Places::packs: XDG_DATA_HOME/ttt2/characters in the app's files).
fs::path g_packs;

bool game_running_now() {
    Jni j;
    return j.call_bool("gameRunning", "()Z");
}

// The game's end as its log and the activity's mark say (the game's process may end by _Exit: no code reaches the
// app). 0: it ended as it should (the player left it, or its main returned 0); else its own code, else 1.
int game_end_code(const AppPlaces& a) {
    if (there(a.game_left())) return 0;
    const std::string log = read_file(a.game_log(), 64 << 20);
    const size_t at = log.rfind("ttt2: the game ended (");
    if (at != std::string::npos) return std::atoi(log.c_str() + at + 22);
    return 1;
}

// A job whose lines and end come from a thread (the build's log, the game's process): they reach the model on the
// UI thread by `post`, never after the job is gone.
struct Followed final : model::Job {
    std::shared_ptr<std::atomic<bool>> gone = std::make_shared<std::atomic<bool>>(false);
    std::function<void()> stop;
    ~Followed() override { gone->store(true); }
    void terminate() override {
        if (stop) stop();
    }
};

std::unique_ptr<model::Job> refused(const Post& post, model::JobEvents events, const std::string& error) {
    auto job = std::make_unique<Followed>();
    post([gone = job->gone, events, error] {
        if (gone->load()) return;
        if (events.line) events.line("@error " + error, false);
        if (events.exited) events.exited(1);
    });
    return job;
}

} // namespace

fs::path AppPlaces::settings() const { return files / "home" / "config" / "ttt2" / "android.ini"; }

const AppPlaces& app_places() {
    static const AppPlaces places = [] {
        AppPlaces a;
        a.files = variable("TTT2_ANDROID_FILES");
        if (a.files.empty()) a.files = home_folder().parent_path(); // (HOME is files/home)
        a.game = a.files / "game";
        a.program = a.game / "libttt2.so";
        a.logs = a.files / "logs";
        a.work = a.files / "build";
        a.kit = a.files / "kit";
        a.tools = variable("TTT2_ANDROID_TOOLS");
        a.abi = variable("TTT2_ANDROID_ABI");
        a.app_version = variable("TTT2_ANDROID_APP_VERSION");
        std::error_code ec;
        fs::create_directories(a.logs, ec);
        return a;
    }();
    return places;
}

bool is_document(const fs::path& path) { return path.native().starts_with("content://"); }

std::optional<Document> describe(const std::string& uri) {
    Jni j;
    if (!j) return std::nullopt;
    jstring u = j.string(uri);
    const std::string answer = j.call_string("describeDocument", "(Ljava/lang/String;)Ljava/lang/String;", {jv(u)});
    j.env->DeleteLocalRef(u);
    const size_t tab = answer.find('\n');
    if (answer.empty() || tab == std::string::npos) return std::nullopt;
    return Document{answer.substr(0, tab), std::strtoull(answer.c_str() + tab + 1, nullptr, 10)};
}

bool keep_document(const std::string& uri, const std::string& what) {
    Jni j;
    jstring u = j ? j.string(uri) : nullptr;
    jstring w = j ? j.string(what) : nullptr;
    const bool kept = j.call_bool("keepDocument", "(Ljava/lang/String;Ljava/lang/String;)Z", {jv(u), jv(w)});
    if (u) j.env->DeleteLocalRef(u);
    if (w) j.env->DeleteLocalRef(w);
    return kept;
}

std::vector<model::Check> install_checks(const fs::path& game) {
    const AppPlaces& a = app_places();
    std::vector<model::Check> checks;
    model::Check g;
    g.title = tr("check.game", "The game");
    if (const auto d = describe(path_utf8(game))) {
        char size[32];
        std::snprintf(size, sizeof size, "%.1f GB", static_cast<double>(d->size) / 1e9);
        g.detail = d->name + " (" + size + ")";
        g.ok = d->size > 0;
    } else {
        g.ok = false;
        g.detail = tr("check.android_game_gone", "The chosen .wua cannot be opened any more: choose it again.");
    }
    checks.push_back(g);
    model::Check t;
    t.title = tr("check.android_tools", "The build's tools");
    t.ok = there(a.tools / "libttt2-build.so") && there(a.tools / "libclang-ld-lld.so") &&
           there(a.tools / "libcafe-recomp.so");
    t.detail = t.ok ? tr("check.android_tools_ok", "In the app") : tr("check.android_tools_missing",
                                                                         "This app was built without them.");
    checks.push_back(t);
    // (The kit unpacked, ~70 MB; the build's work, ~1 GB at most, kept until done; the game program, ~180 MB.)
    constexpr uint64_t kNeeded = 1'500'000'000;
    model::Check s;
    s.title = tr("check.space", "Free space");
    struct statvfs v {};
    if (statvfs(a.files.c_str(), &v) == 0) {
        const uint64_t free = static_cast<uint64_t>(v.f_bavail) * v.f_frsize;
        char text[64];
        std::snprintf(text, sizeof text, "%.1f GB free, %.1f GB needed", free / 1e9, kNeeded / 1e9);
        s.ok = free >= kNeeded;
        s.detail = text;
    } else {
        s.ok = false;
        s.detail = "statvfs failed";
    }
    checks.push_back(s);
    return checks;
}

void start_gpu_check() {
    Jni j;
    j.call_void("startGpuCheck", "()V");
}

std::string gpu_report(double* written) {
    const fs::path f = app_places().gpu_report();
    std::error_code ec;
    if (written) {
        const auto t = fs::last_write_time(f, ec);
        *written = ec ? 0 : static_cast<double>(t.time_since_epoch().count());
    }
    return read_file(f);
}

bool first_graphics(const fs::path& display_file) {
    static bool done = false;
    static uint64_t at = 0;
    const uint64_t now = SDL_GetTicks();
    if (done || (at != 0 && now - at < 1000)) return false;
    at = now;
    std::error_code ec;
    if (display_file.empty() || fs::exists(display_file, ec)) {
        done = !display_file.empty();
        return false;
    }
    const std::string report = gpu_report();
    if (report.empty()) return false;
    done = true;
    const GpuTier tier = gpu_tier(report);
    std::string error;
    const bool saved = save_display(display_file, with_graphics(display::Settings{}, tier), &error);
    std::fprintf(stderr, "ttt2-launcher: first graphics settings for this GPU: %s%s%s\n",
                 tier == GpuTier::kLow ? "Low" : tier == GpuTier::kMedium ? "Medium" : "High",
                 saved ? "" : ", not saved: ", error.c_str());
    return saved;
}

bool share_file(const fs::path& file, std::string* error) {
    if (!there(file)) {
        if (error) *error = tr("app.android_no_file", "There is nothing to share yet.");
        return false;
    }
    Jni j;
    jstring p = j ? j.string(path_utf8(file)) : nullptr;
    const bool shared = j.call_bool("shareFile", "(Ljava/lang/String;)Z", {jv(p)});
    if (p) j.env->DeleteLocalRef(p);
    if (!shared && error) *error = tr("app.android_share_failed", "The system's share sheet did not open.");
    return shared;
}

void leave_app() {
    Jni j;
    j.call_void("leaveApp", "()V");
}

std::string vulkan_driver() {
    std::istringstream in(read_file(app_places().settings()));
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("vulkan_driver")) {
            const size_t eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string v = line.substr(eq + 1);
            v.erase(0, v.find_first_not_of(" \t"));
            v.erase(v.find_last_not_of(" \t\r") + 1);
            if (v == "system" || v == "auto") return v;
        }
    }
    return "auto";
}

void set_vulkan_driver(const std::string& choice) {
    const fs::path f = app_places().settings();
    std::error_code ec;
    fs::create_directories(f.parent_path(), ec);
    std::ofstream out(f, std::ios::binary | std::ios::trunc);
    out << "# The app's own settings (the launcher writes them; the game's activity reads them).\n"
        << "# vulkan_driver: auto (Turnip on Adreno GPUs it runs, else the phone's own) or system (the phone's own)\n"
        << "vulkan_driver = " << (choice == "system" ? "system" : "auto") << "\n";
}

namespace {
// The GPU check in short, in the launcher's language: the verdict of the driver the game takes (the report's last
// one) and which driver that is. The report stays English: a diagnostic to send. Its lines come from
// runtime/src/android/gpu_check.cpp (the verdicts), GpuCheckService.java and GameActivity.chooseDriver (the driver
// taken); a line of another form is shown as it is.
std::string gpu_summary(const std::string& report) {
    std::istringstream in(report);
    std::string verdict, takes, none;
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("Verdict: ")) verdict = line.substr(9);
        else if (line.starts_with("The game takes: ")) takes = line.substr(16);
        else if (line.starts_with("No Vulkan ") || line.starts_with("The check could not run")) none = line;
    }
    // (The part between a known start and end; nullopt when the line is not of that form.)
    auto part = [](const std::string& line, std::string_view head, std::string_view tail) -> std::optional<std::string> {
        if (!line.starts_with(head) || !line.ends_with(tail) || line.size() < head.size() + tail.size()) return {};
        return line.substr(head.size(), line.size() - head.size() - tail.size());
    };
    auto capital = [](std::string s) {
        if (!s.empty() && s[0] >= 'a' && s[0] <= 'z') s[0] = static_cast<char>(s[0] - 'a' + 'A');
        return s;
    };
    std::string out;
    if (const auto gpu = part(verdict, "the game can run on ", "."))
        out = tr("android.gpu_can_run", "The game can run on {gpu}.", {{"gpu", *gpu}});
    else if (const auto lacks = part(verdict, "the game cannot run on this driver: it lacks ", "."))
        out = tr("android.gpu_cannot_run", "The game cannot run on this driver: it lacks {missing}.",
                 {{"missing", *lacks}});
    else if (!verdict.empty()) out = capital(verdict);
    else if (none.starts_with("No Vulkan "))
        out = tr("android.gpu_no_vulkan", "No Vulkan driver answered: the game cannot run on this phone.");
    else if (!none.empty())
        out = tr("android.gpu_check_failed", "The check could not run: Share the GPU check sends why.");
    else out = capital(report.substr(0, report.find('\n')));
    std::string driver;
    if (takes.empty()) {
    } else if (takes == "the phone's own driver (chosen in Settings)") {
        driver = tr("android.gpu_takes_own_chosen", "The game takes the phone's own driver, chosen in Vulkan driver "
                                                    "above.");
    } else if (const auto abi = part(takes, "the phone's own driver (this app has no Turnip for ", ")")) {
        driver = tr("android.gpu_takes_own_no_turnip", "The game takes the phone's own driver: this app has no Turnip "
                                                       "for {abi}.",
                    {{"abi", *abi}});
    } else if (takes == "the phone's own driver (no Adreno GPU: Turnip runs only those)") {
        driver = tr("android.gpu_takes_own_no_adreno", "The game takes the phone's own driver: Turnip runs only on "
                                                       "Adreno GPUs.");
    } else if (takes.starts_with("Turnip through libadrenotools: ")) {
        driver = tr("android.gpu_takes_turnip", "The game takes Turnip, which comes with the app: {driver}.",
                    {{"driver", takes.substr(31)}});
    } else if (auto why = part(takes, "the phone's own driver (Turnip: ", ")");
               why || (why = part(takes, "the phone's own driver (Turnip could not be tried: ", ")"))) {
        driver = tr("android.gpu_takes_own_turnip_failed", "The game takes the phone's own driver: Turnip did not "
                                                           "start ({why}).",
                    {{"why", *why}});
    } else {
        driver = "The game takes: " + takes + ".";
    }
    return driver.empty() ? out : out + "\n" + driver;
}

// What the rows show, looked at again once a second (the view is made every frame).
struct SettingsLook {
    uint64_t at = 0;
    std::string driver, report;
    bool log = false;
} g_look;

const SettingsLook& settings_look() {
    const uint64_t now = SDL_GetTicks();
    if (g_look.at == 0 || now - g_look.at >= 1000) {
        g_look.at = now;
        g_look.driver = vulkan_driver();
        g_look.report = gpu_report();
        g_look.log = there(app_places().game_log());
    }
    return g_look;
}
} // namespace

void add_settings_rows(model::SettingsView& view) {
    using model::ActionKind;
    const SettingsLook& look = settings_look();
    model::SettingRow driver;
    driver.control.id = "android:driver";
    driver.control.kind = ActionKind::kChoice;
    driver.control.choices = {tr("android.driver_auto", "Automatic"), tr("android.driver_system", "The phone's own")};
    driver.control.chosen = look.driver == "system" ? 1 : 0;
    driver.control.label = driver.control.choices[static_cast<size_t>(driver.control.chosen)];
    driver.name = tr("android.driver", "Vulkan driver");
    driver.about = tr("android.driver_about",
                      "What draws the game. Automatic: Mesa's Turnip, which comes with the app, on the Adreno GPUs it "
                      "runs, else the phone's own driver. The phone's own: always the phone's driver. The game takes "
                      "it when it starts.");
    view.launcher.push_back(driver);

    model::SettingRow check;
    check.control.id = "android:gpu-check";
    check.control.kind = ActionKind::kButton;
    check.name = tr("android.gpu_check", "GPU check");
    check.about = tr("android.gpu_check_about",
                     "What this phone's Vulkan driver offers of what the game needs, and which driver the game takes. "
                     "Enter runs it again.");
    const std::string& report = look.report;
    if (report.empty()) {
        check.notes.push_back(model::text_line(tr("android.gpu_check_none", "Not run yet: Enter runs it."),
                                               model::Tone::kNormal, true));
    } else {
        // (What it found, in short: the driver the game takes and its verdict; the whole report goes out with
        // Share.)
        check.about = gpu_summary(report);
    }
    view.launcher.push_back(check);

    model::SettingRow share_check;
    share_check.control.id = "android:share-gpu-check";
    share_check.control.kind = ActionKind::kButton;
    share_check.control.enabled = !report.empty();
    share_check.name = tr("android.share_gpu_check", "Share the GPU check");
    share_check.about = tr("android.share_gpu_check_about", "The whole report, through Android's share sheet.");
    view.launcher.push_back(share_check);

    model::SettingRow share_log;
    share_log.control.id = "android:share-log";
    share_log.control.kind = ActionKind::kButton;
    share_log.control.enabled = look.log;
    share_log.name = tr("android.share_log", "Share the game's log");
    share_log.about = tr("android.share_log_about",
                         "The last game's log, through Android's share sheet: send it with a report of a problem.");
    view.launcher.push_back(share_log);
}

std::string settings_action(const std::string& id, int delta) {
    std::string error;
    g_look.at = 0; // (what it changed, shown at once)
    if (id == "android:driver") {
        // (Two choices: any step, or Accept, takes the other.)
        (void)delta;
        set_vulkan_driver(vulkan_driver() == "system" ? "auto" : "system");
    } else if (id == "android:gpu-check") {
        std::error_code ec;
        fs::remove(app_places().gpu_report(), ec);
        start_gpu_check();
    } else if (id == "android:share-gpu-check") {
        share_file(app_places().gpu_report(), &error);
    } else if (id == "android:share-log") {
        share_file(app_places().game_log(), &error);
    }
    return error;
}

model::Facts start_facts(const Places& places, const fs::path& chosen_game, std::string* banner) {
    const AppPlaces& a = app_places();
    model::Facts f;
    f.caps = model::Caps::linux_caps();
    f.caps.uninstall = false;            // (the app's storage: Android's app settings clear it)
    f.caps.prerequisites_listed = false; // (nothing to install on a phone: the tools are in the app)
    f.caps.packages_download = false;
    f.caps.game_outside = false;         // (only the app starts the game)
    f.caps.file_first = true;            // (no Tekken 7/8 on a phone: a file of fighters made on a PC)
    f.caps.cancellable = {model::TaskKind::kInstall, model::TaskKind::kUpdate, model::TaskKind::kFileImport};
    f.caps.platform_name = "Android";
    f.launcher_version = TTT2_LAUNCHER_VERSION;
    f.kit = a.kit;
    f.builder = there(a.tools / "libttt2-build.so");
    f.this_build = variable("TTT2_ANDROID_KIT_VERSION"); // (the kit in the app's assets: unpacked at the build)
    f.build_commit = *kBuildCommit ? kBuildCommit : build_commit(f.this_build);
    f.chosen_game = !chosen_game.empty() ? chosen_game : fs::path(variable("TTT2_ANDROID_GAME"));
    if (!f.chosen_game.empty())
        if (const auto d = describe(path_utf8(f.chosen_game))) model::remember_document_name(path_utf8(f.chosen_game), d->name);
    f.saves = places.saves;
    g_packs = places.packs;
    // The fighters' importer is the C++ one (launcher/fighters): in this library for what a file holds and the packs'
    // state, and the app's libttt2-fighters.so for the rest. The model asks for "the importer and Python" before it
    // offers fighters: both name it (Python's part is in it).
    if (there(a.tools / "libttt2-fighters.so")) f.importer = f.python = a.tools / "libttt2-fighters.so";
    f.caps.cancellable.insert({model::TaskKind::kImport, model::TaskKind::kRemove});
    if (banner) {
        *banner = std::string("ttt2-launcher ") + TTT2_LAUNCHER_VERSION + " (Android " + a.abi + ", app " +
                  a.app_version + "): files " + path_utf8(a.files) + ", tools " + path_utf8(a.tools) + ", kit " +
                  (f.this_build.empty() ? "(none)" : f.this_build);
    }
    // (The GPU check once, for Settings: in its own process, written when it is done.)
    if (!there(a.gpu_report())) start_gpu_check();
    return f;
}

// ---------------------------------------------------------------- the environment

namespace {
fs::path started_file() { return app_places().files / "install-started"; }
} // namespace

void AndroidEnvironment::look(model::Facts& facts) {
    const AppPlaces& a = app_places();
    Install in;
    if (there(a.program) && there(a.game / kBuildRecord)) {
        in.state = InstallState::kInstalled;
        in.folder = a.game;
    } else if (there(started_file())) {
        in.state = InstallState::kUnfinished;
        in.folder = a.game;
        in.game = read_file(started_file());
    }
    facts.install = in;
    facts.game_built = in.state == InstallState::kInstalled ? built_version(a.game) : std::string();
    facts.icon = false;
    if (!facts.game_started_here) facts.game_running = game_runs(facts);
}

bool AndroidEnvironment::game_runs(const model::Facts& facts) {
    return facts.install.state == InstallState::kInstalled && game_running_now();
}

std::optional<fs::path> AndroidEnvironment::install_target(const fs::path&, std::string*) { return app_places().game; }

void AndroidEnvironment::write_started_record(const fs::path&, const fs::path& game) {
    std::ofstream(started_file(), std::ios::binary | std::ios::trunc) << path_utf8(game);
}

// (The program is written whole at the build's end: an install stopped before that left nothing in files/game.)
bool AndroidEnvironment::started(const fs::path&) { return there(started_file()) && there(app_places().work); }

void AndroidEnvironment::forget_started_record() {
    std::error_code ec;
    fs::remove(started_file(), ec);
}

std::string AndroidEnvironment::log_end(const fs::path& file) {
    const std::string all = read_file(file, 64 << 20);
    return all.size() > 65536 ? all.substr(all.size() - 65536) : all;
}

bool AndroidEnvironment::exists(const fs::path& path) { return is_document(path) ? describe(path_utf8(path)).has_value() : there(path); }

// ---------------------------------------------------------------- commands

model::Command AndroidCommands::install(const model::Facts& facts, const fs::path& game, const fs::path&) {
    const bool resume = facts.install.state == InstallState::kUnfinished && facts.install.game == game;
    return model::Command{{"android:build", path_utf8(game), resume ? "resume" : "fresh"}, {}, {}, {}, {}};
}

model::Command AndroidCommands::update(const model::Facts& facts) {
    return model::Command{{"android:build", path_utf8(facts.chosen_game), "fresh"}, {}, {}, {}, {}};
}

model::Command AndroidCommands::shaders(const model::Facts&) {
    // (The game program's --precompile in the app's ":shaders" process: AndroidStarter.)
    return model::Command{{"android:shaders"}, {}, {}, {}, {}};
}

std::optional<model::Command> AndroidCommands::play(const model::Facts&) {
    return model::Command{{"android:play"}, {}, {}, app_places().game_log(), {}, model::Command::Mode::kDetached};
}

namespace {
// The importer in the fighters' process: "android:fighters FILE_URI GAME_URI ARGS...", its arguments with "@file"
// and "@game" for the documents that process opens; the packs go where the game reads them.
model::Command fighters_command(const model::Facts& facts, const fs::path& file, const std::string& verb,
                                const std::vector<std::string>& names) {
    model::Command c{{"android:fighters", path_utf8(file), path_utf8(facts.chosen_game), verb}, {}, {}, {}, {}};
    if (!file.empty()) c.argv.insert(c.argv.end(), {"@file", "--name", model::shown_file_name(file)});
    c.argv.insert(c.argv.end(), names.begin(), names.end());
    c.argv.insert(c.argv.end(), {"--game", "@game", "--out", path_utf8(g_packs)});
    return c;
}
} // namespace

std::optional<model::Command> AndroidCommands::status(const model::Facts& facts) {
    model::Command c{{"android:status"}, {}, {}, {}, {}};
    if (facts.install.state == InstallState::kInstalled && !facts.chosen_game.empty())
        c.argv.push_back(path_utf8(facts.chosen_game));
    return c;
}

model::Command AndroidCommands::import(const model::Facts& facts, const std::vector<std::string>& names,
                                       const std::string&, bool only_shared) {
    // (Only finishing an import: fighters come from a file here, never from their games.)
    if (!only_shared) return model::Command{{"android:fighters-add"}, {}, {}, {}, {}};
    return fighters_command(facts, {}, "only-shared", names);
}

model::Command AndroidCommands::remove(const model::Facts& facts, const std::vector<std::string>& names) {
    return fighters_command(facts, {}, "remove", names);
}

std::optional<model::Command> AndroidCommands::file(const model::Facts&, const fs::path& path) {
    return model::Command{{"android:fighters-file", path_utf8(path)}, {}, {}, {}, {}};
}

std::optional<model::Command> AndroidCommands::import_file(const model::Facts& facts,
                                                           const std::vector<std::string>& names,
                                                           const fs::path& file) {
    return fighters_command(facts, file, "import", names);
}

// ---------------------------------------------------------------- the app's own jobs

namespace {

// A service's run in a process of the app's own (the build's BuildService, the importer's FightersService): its
// lines from its log, its end from its status file ("running", then "exit N"). The launcher may close and open
// again meanwhile: the log is read from its start.
struct Service {
    fs::path log, status;
    const char* running; // the activity's method that says whether its process runs
    std::string not_started, ended; // (@error lines: Android did not start it; its process ended before it did)
};

std::unique_ptr<model::Job> follow_service(const Post& post, model::JobEvents events, Service service) {
    auto job = std::make_unique<Followed>();
    std::thread([gone = job->gone, post, events, service = std::move(service)] {
        std::ifstream log;
        std::string partial;
        const auto started = std::chrono::steady_clock::now();
        bool running_seen = false;
        int missing = 0; // (checks in a row that found no process while its status says running)
        while (!gone->load()) {
            if (!log.is_open()) log.open(service.log, std::ios::binary);
            std::vector<std::string> lines;
            if (log.is_open()) {
                log.clear();
                char buf[4096];
                while (log.read(buf, sizeof buf) || log.gcount() > 0) {
                    partial.append(buf, static_cast<size_t>(log.gcount()));
                    if (log.eof()) break;
                }
                for (size_t nl; (nl = partial.find('\n')) != std::string::npos;) {
                    lines.push_back(partial.substr(0, nl));
                    partial.erase(0, nl + 1);
                }
            }
            const std::string status = read_file(service.status, 256);
            running_seen = running_seen || !status.empty();
            int code = -1;
            if (status.starts_with("exit ")) code = std::atoi(status.c_str() + 5);
            if (!running_seen && std::chrono::steady_clock::now() - started > std::chrono::seconds(30)) {
                lines.push_back("@error " + service.not_started);
                code = 1;
            }
            // A process Android ended (memory, an update of the app, a force stop) writes no end: once it is gone
            // for a second and its status still says running, the run stopped.
            if (code < 0 && running_seen) {
                Jni j;
                missing = j.call_bool(service.running, "()Z") ? 0 : missing + 1;
                if (missing >= 4 && !read_file(service.status, 256).starts_with("exit ")) {
                    lines.push_back("@error " + service.ended);
                    code = 1;
                }
            }
            if (!lines.empty() || code >= 0) {
                post([gone, events, lines = std::move(lines), code] {
                    if (gone->load()) return;
                    for (const std::string& l : lines)
                        if (events.line) events.line(l, false);
                    if (code >= 0 && events.exited) events.exited(code);
                });
            }
            if (code >= 0) return;
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }).detach();
    return job;
}

// The build, in the app's ":build" process (BuildService). A stopped build goes on at the next Install.
std::unique_ptr<model::Job> follow_build(const Post& post, model::JobEvents events) {
    const AppPlaces& a = app_places();
    auto job = follow_service(post, std::move(events),
                              {a.build_log(), a.build_status(), "buildRunning",
                               tr("app.android_build_not_started",
                                  "The build's process did not start: Android refused its service."),
                               tr("app.android_build_ended", "The build's process ended before the build did: "
                                                             "Android stopped it. Install goes on from where it was.")});
    static_cast<Followed&>(*job).stop = [] {
        Jni j;
        j.call_void("stopBuild", "()V");
    };
    return job;
}

// The importer, in the app's ":fighters" process (FightersService).
std::unique_ptr<model::Job> follow_fighters(const Post& post, model::JobEvents events) {
    const AppPlaces& a = app_places();
    auto job = follow_service(
        post, std::move(events),
        {a.fighters_log(), a.fighters_status(), "fightersRunning",
         tr("app.android_fighters_refused", "Android did not start the importer's process."),
         tr("app.android_fighters_ended",
            "Android ended the importer before it was done: the phone most likely ran short of memory. No half-made "
            "pack is left: close other apps, then do it again (Fighters says what is left to finish).")});
    static_cast<Followed&>(*job).stop = [] {
        Jni j;
        j.call_void("stopFighters", "()V");
    };
    return job;
}

// "Prepare shaders before playing", in the app's ":shaders" process (ShadersService): the game program's
// --precompile; stopped, its process ends (what it made stays in the caches).
std::unique_ptr<model::Job> follow_shaders(const Post& post, model::JobEvents events) {
    const AppPlaces& a = app_places();
    auto job = follow_service(post, std::move(events),
                              {a.shaders_log(), a.shaders_status(), "shadersRunning",
                               tr("app.android_shaders_refused", "Android did not start the shaders' process."),
                               tr("app.android_shaders_ended",
                                  "The shaders' process ended before it was done: Android stopped it. Play makes "
                                  "the rest as the game needs them.")});
    static_cast<Followed&>(*job).stop = [] {
        Jni j;
        j.call_void("stopShaders", "()V");
    };
    return job;
}

// An answer of the C++ importer worked out in this process, on a thread of its own: its lines (stdout) and its end.
std::unique_ptr<model::Job> answer(const Post& post, model::JobEvents events,
                                   std::function<std::string(std::string* error)> work) {
    auto job = std::make_unique<Followed>();
    std::thread([gone = job->gone, post, events, work = std::move(work)] {
        std::string error, out;
        try {
            out = work(&error);
        } catch (const std::exception& e) {
            error = e.what();
        }
        post([gone, events, out = std::move(out), error = std::move(error)] {
            if (gone->load()) return;
            if (events.line && !out.empty()) events.line(out, false);
            if (events.line && !error.empty()) events.line(error, true);
            if (events.exited) events.exited(error.empty() ? 0 : 1);
        });
    }).detach();
    return job;
}

// A JSON string's text for `s` (a document's name put into an answer in place of /proc/self/fd/N).
std::string json_inner(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        if (static_cast<unsigned char>(c) < 0x20) continue;
        out += c;
    }
    return out;
}

// The game's activity, in the app's ":game" process: followed until that process ends.
std::unique_ptr<model::Job> follow_game(const Post& post, model::JobEvents events) {
    auto job = std::make_unique<Followed>();
    job->stop = [] {
        Jni j;
        j.call_void("stopGame", "()V");
    };
    std::thread([gone = job->gone, post, events] {
        const auto started = std::chrono::steady_clock::now();
        bool seen = false;
        while (!gone->load()) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            const bool runs = game_running_now();
            seen = seen || runs;
            // (Its process starts within seconds; one that never showed is over too.)
            if (runs || (!seen && std::chrono::steady_clock::now() - started < std::chrono::seconds(15))) continue;
            const int code = game_end_code(app_places());
            post([gone, events, code] {
                if (!gone->load() && events.exited) events.exited(code);
            });
            return;
        }
    }).detach();
    return job;
}

} // namespace

std::unique_ptr<model::Job> AndroidStarter::start(const model::Command& command, model::JobEvents events,
                                                  std::string* error) {
    const std::vector<std::string>& argv = command.argv;
    const std::string what = argv.empty() ? std::string() : argv[0];
    if (!what.starts_with("android:")) return other_.start(command, std::move(events), error);
    if (what == "android:build") {
        if (argv.size() < 3 || argv[1].empty())
            return refused(post_, std::move(events), tr("app.android_choose_game", "Choose the game's .wua first."));
        Jni j;
        jstring u = j ? j.string(argv[1]) : nullptr;
        jobjectArray texts = j ? java_texts(j) : nullptr;
        const bool started = j.call_bool("startBuild", "(Ljava/lang/String;Z[Ljava/lang/String;)Z",
                                         {jv(u), jv(argv[2] == "resume"), jv(static_cast<jobject>(texts))});
        if (u) j.env->DeleteLocalRef(u);
        if (texts) j.env->DeleteLocalRef(texts);
        if (!started) {
            if (error) *error = tr("app.android_build_refused", "Android did not start the build's process.");
            return nullptr;
        }
        return follow_build(post_, std::move(events));
    }
    if (what == "android:play") {
        Jni j;
        jobjectArray texts = j ? java_texts(j) : nullptr;
        const bool started = j.call_bool("startGame", "([Ljava/lang/String;)Z", {jv(static_cast<jobject>(texts))});
        if (texts) j.env->DeleteLocalRef(texts);
        if (!started) {
            if (error) *error = tr("app.android_game_refused", "Android did not start the game's activity.");
            return nullptr;
        }
        return follow_game(post_, std::move(events));
    }
    if (what == "android:shaders") {
        Jni j;
        if (!j.call_bool("startShaders", "()Z")) {
            if (error) *error = tr("app.android_shaders_refused", "Android did not start the shaders' process.");
            return nullptr;
        }
        return follow_shaders(post_, std::move(events));
    }
    if (what == "android:status") {
        // (launcher.py status: the packs' state, and whether the importer reads the game, the .wua where it is)
        const std::string game = argv.size() > 1 ? argv[1] : std::string();
        return answer(post_, std::move(events), [game](std::string*) {
            const int fd = game.empty() ? -1 : open_document(game);
            const std::string path = fd >= 0 ? "/proc/self/fd/" + std::to_string(fd) : game;
            std::string json = fighters::status_json(g_packs, path);
            if (fd >= 0) close(fd);
            if (!game.empty()) {
                // (the game as the player knows it: the document's name)
                const auto d = describe(game);
                const std::string name = json_inner(d ? d->name : game);
                for (size_t at; (at = json.find(json_inner(path))) != std::string::npos;)
                    json.replace(at, json_inner(path).size(), name);
            }
            return json;
        });
    }
    if (what == "android:fighters-file") {
        // (launcher.py file: what the file holds, read through the open document)
        const std::string uri = argv.size() > 1 ? argv[1] : std::string();
        return answer(post_, std::move(events), [uri](std::string*) {
            const int fd = open_document(uri);
            if (fd < 0) {
                // (A document Android still lists that is gone, or no longer the app's to read: answered as the
                // importer answers a file that is not there, its sentence in the answer, shown as it is. As an
                // error line it was put in "The file could not be looked at: {why}.", which is for the importer's
                // own raw words.)
                return "{\"path\": \"" + json_inner(model::shown_file_name(utf8_path(uri))) + "\", \"error\": \"" +
                       json_inner(tr("app.android_file_gone", "The file cannot be opened any more: choose it again.")) +
                       "\", \"kind\": \"missing\", \"size\": null, \"launcher\": null, \"date\": null, \"free\": null, "
                       "\"shared_room\": 0, \"fighters\": []}";
            }
            std::string json;
            try {
                json = fighters::describe_file("/proc/self/fd/" + std::to_string(fd), g_packs,
                                               model::shown_file_name(utf8_path(uri)));
            } catch (...) {
                close(fd);
                throw;
            }
            close(fd);
            return json;
        });
    }
    if (what == "android:fighters") {
        if (argv.size() < 4 || argv[2].empty())
            return refused(post_, std::move(events), tr("app.android_choose_game", "Choose the game's .wua first."));
        Jni j;
        if (!j) {
            if (error) *error = tr("app.android_fighters_refused", "Android did not start the importer's process.");
            return nullptr;
        }
        jclass string_class = j.env->FindClass("java/lang/String");
        jobjectArray args = j.env->NewObjectArray(static_cast<jsize>(argv.size() - 3), string_class, nullptr);
        for (size_t i = 3; i < argv.size(); ++i) {
            jstring a = j.string(argv[i]);
            j.env->SetObjectArrayElement(args, static_cast<jsize>(i - 3), a);
            j.env->DeleteLocalRef(a);
        }
        jstring file = j.string(argv[1]), game = j.string(argv[2]), language = j.string(i18n::language());
        jobjectArray texts = java_texts(j);
        const bool started = j.call_bool(
            "startFighters",
            "([Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;[Ljava/lang/String;)Z",
            {jv(static_cast<jobject>(args)), jv(static_cast<jobject>(file)), jv(static_cast<jobject>(game)),
             jv(static_cast<jobject>(language)), jv(static_cast<jobject>(texts))});
        for (jobject o : {static_cast<jobject>(args), static_cast<jobject>(file), static_cast<jobject>(game),
                          static_cast<jobject>(language), static_cast<jobject>(string_class),
                          static_cast<jobject>(texts)})
            j.env->DeleteLocalRef(o);
        if (!started) {
            if (error) *error = tr("app.android_fighters_refused", "Android did not start the importer's process.");
            return nullptr;
        }
        return follow_fighters(post_, std::move(events));
    }
    if (what == "android:fighters-add") {
        return refused(post_, std::move(events),
                       tr("app.android_fighters_from_file",
                          "Fighters come from a file here: add them on a computer with their game, export them to a "
                          "file there, then import that file."));
    }
    if (error) *error = "unknown command " + what;
    return nullptr;
}

} // namespace android
} // namespace launcher::app

namespace launcher::app {

// (Linux's AppImage and its self-update: an APK is updated by Android, so there is none of either.)
void appimage_first_frame() {}
std::string appimage_no_window() { return {}; }
std::string LinuxUpdateFiles::sha256(const fs::path&) { return {}; }

} // namespace launcher::app
