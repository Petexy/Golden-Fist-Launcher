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

#include "display.h"
#include "game_ini.h"
#include "i18n.h"
#include "settings.h"
#include "utf8_path.h"

#include <SDL3/SDL.h>
#include <android/log.h>
#include <jni.h>
#include <sys/statvfs.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <thread>
#include <utility>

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
        {"android.driver_toast", tr("android.driver_toast", "{name} did not start: the game runs on Automatic.")},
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
        a.app_info = variable("TTT2_ANDROID_APP_INFO");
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

namespace {
std::string g_checked_for; // the choice of Vulkan driver the last check was started for ("": none was)
uint64_t g_followed_at = 0; // follow_gpu_check's last look (0: look at once)
} // namespace

void start_gpu_check() {
    g_checked_for = vulkan_driver();
    Jni j;
    j.call_void("startGpuCheck", "()V");
}

GpuCheckNews follow_gpu_check() {
    static bool first = true;
    static std::string driver;
    static double written = 0;
    const uint64_t now = SDL_GetTicks();
    if (g_followed_at != 0 && now - g_followed_at < 1000) return GpuCheckNews::kNone;
    g_followed_at = std::max<uint64_t>(now, 1);
    const std::string driver_now = vulkan_driver();
    double written_now = 0;
    const std::string report = gpu_report(&written_now);
    const bool other_driver = !first && driver_now != driver, other_report = !first && written_now != written;
    first = false;
    driver = driver_now;
    written = written_now;
    if (other_driver) g_checked_for.clear();
    if (g_checked_for != driver && !model::gpu_report_current(report, app_places().app_info, driver)) start_gpu_check();
    return other_driver                       ? GpuCheckNews::kDriver
           : other_report && !report.empty() ? GpuCheckNews::kReport
                                              : GpuCheckNews::kNone;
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

namespace {

fs::path drivers_folder() { return app_places().files / "drivers"; }

// A file of KEY = VALUE lines (DriverStore.java's).
std::map<std::string, std::string> read_values(const fs::path& file) {
    std::map<std::string, std::string> out;
    std::istringstream in(read_file(file, 1 << 16));
    for (std::string line; std::getline(in, line);) {
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line.starts_with("#")) continue;
        auto trim = [](std::string v) {
            v.erase(0, v.find_first_not_of(" \t"));
            v.erase(v.find_last_not_of(" \t\r") + 1);
            return v;
        };
        out[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    return out;
}

void write_values(const fs::path& file, const std::map<std::string, std::string>& values) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const fs::path part = file.string() + ".part";
    {
        std::ofstream out(part, std::ios::binary | std::ios::trunc);
        for (const auto& [k, v] : values) out << k << " = " << v << "\n";
    }
    fs::rename(part, file, ec);
}

std::string value(const std::map<std::string, std::string>& m, const std::string& key) {
    const auto it = m.find(key);
    return it == m.end() ? std::string() : it->second;
}

} // namespace

std::vector<InstalledDriver> installed_drivers() {
    std::vector<InstalledDriver> out;
    std::error_code ec;
    for (const fs::directory_entry& e : fs::directory_iterator(drivers_folder(), ec)) {
        const std::string id = path_utf8(e.path().filename());
        if (id.empty() || id[0] == '.' || !e.is_directory(ec)) continue;
        const auto v = read_values(e.path() / "driver.txt");
        if (value(v, "state") != "ok") continue;
        InstalledDriver d;
        d.id = id;
        d.name = value(v, "name").empty() ? id : value(v, "name");
        d.description = value(v, "description");
        d.author = value(v, "author");
        d.version = value(v, "version");
        d.vendor = value(v, "vendor");
        d.driver_version = value(v, "driver_version");
        d.library = value(v, "library");
        d.file = value(v, "file");
        d.device = value(v, "device");
        d.vulkan = value(v, "vulkan");
        d.driver = value(v, "driver");
        d.installed = std::strtoull(value(v, "installed").c_str(), nullptr, 10);
        out.push_back(std::move(d));
    }
    // (In the order they were installed: a new one comes last, the list does not jump.)
    std::sort(out.begin(), out.end(), [](const InstalledDriver& a, const InstalledDriver& b) {
        return a.installed != b.installed ? a.installed < b.installed : a.id < b.id;
    });
    return out;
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
            if (v == "system" || v == "auto" || (v.starts_with("custom:") && v.size() > 7)) return v;
        }
    }
    return "auto";
}

void set_vulkan_driver(const std::string& choice) {
    const fs::path f = app_places().settings();
    std::error_code ec;
    fs::create_directories(f.parent_path(), ec);
    const std::string v = choice == "system" || (choice.starts_with("custom:") && choice.size() > 7) ? choice : "auto";
    std::ofstream out(f, std::ios::binary | std::ios::trunc);
    out << "# The app's own settings (the launcher writes them; the game's activity reads them).\n"
        << "# vulkan_driver: auto (Turnip on Adreno GPUs it runs, else the phone's own), system (the phone's own) or\n"
        << "# custom:ID (a driver installed in Settings > Launcher: files/drivers/ID)\n"
        << "vulkan_driver = " << v << "\n";
}

bool install_driver(const std::string& uri, const std::string& name, std::string* error) {
    Jni j;
    jstring u = j ? j.string(uri) : nullptr;
    jstring n = j ? j.string(name) : nullptr;
    const bool started = j.call_bool("installDriver", "(Ljava/lang/String;Ljava/lang/String;)Z", {jv(u), jv(n)});
    if (u) j.env->DeleteLocalRef(u);
    if (n) j.env->DeleteLocalRef(n);
    if (!started && error)
        *error = j.call_bool("driverInstalling", "()Z")
                     ? tr("android.driver_install_busy", "A driver is being installed: wait for its check to end.")
                     : tr("android.driver_install_not_started", "The app could not start the install.");
    return started;
}

namespace {

// Game jobs following the game now (their thread handles a custom driver's failed start; notice() only when none
// does), and what one said when it started the game again (notice() shows it).
std::atomic<int> g_following{0};
std::string g_fell_back_now;

// A custom driver that failed the game (DriverStore's marks: logs/driver-trying left by a :game process that died
// trying it; logs/driver-taken with no swapchain in the game's log: the game stopped before it showed anything, or
// its driver made no swapchain and the player left a game that showed nothing): its name, why, and whether to start
// the game again on Automatic (not when the player left it). Once (the marks are taken away); never while the game
// runs. Vulkan driver is set back to Automatic.
struct StartFailed {
    std::string name, why;
    bool restart = true;
};
std::mutex g_start_marks;
std::optional<StartFailed> custom_start_failed() {
    std::lock_guard lock(g_start_marks);
    const AppPlaces& a = app_places();
    const fs::path trying = a.logs / "driver-trying", taken = a.logs / "driver-taken";
    const std::string tried = read_file(trying, 256), took = read_file(taken, 4096);
    if (tried.empty() && took.empty()) return std::nullopt;
    std::error_code ec;
    std::optional<StartFailed> failed;
    const auto name_of = [](const std::string& id) {
        const auto v = read_values(drivers_folder() / id / "driver.txt");
        return value(v, "name").empty() ? id : value(v, "name");
    };
    // ("ID PROCESS": only the game's own process; the shaders' leaves its mark to the game's start, which then takes
    // Automatic by itself.)
    if (const size_t sp = tried.find(' '); sp != std::string::npos && tried.substr(sp + 1).starts_with("game")) {
        failed = StartFailed{name_of(tried.substr(0, sp)), "it ended the game's process as it was tried"};
        fs::remove(trying, ec);
    }
    if (took.starts_with("custom:")) {
        const size_t sp = took.find(' ');
        const std::string id = took.substr(7, sp == std::string::npos ? std::string::npos : sp - 7);
        const bool left = there(a.game_left());
        const std::string log = read_file(a.game_log(), 64 << 20);
        const bool shown = log.find("ttt2: GPU: swapchain ") != std::string::npos;
        const bool none = log.find("ttt2: GPU: no swapchain ") != std::string::npos;
        if (!failed && !shown && none) failed = StartFailed{name_of(id), "it made no swapchain: the game showed nothing", !left};
        else if (!failed && !shown && !left) failed = StartFailed{name_of(id), "the game stopped before it showed anything"};
        fs::remove(taken, ec);
    }
    if (failed) {
        set_vulkan_driver("auto");
        // (Said over the game started again, and here: neither says it twice.)
        write_values(drivers_folder() / "fallback.txt",
                     {{"name", failed->name},
                      {"why", failed->why},
                      {"at", std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                std::chrono::system_clock::now().time_since_epoch())
                                                .count())},
                      {"shown", "yes"},
                      {"launcher_shown", "yes"}});
        std::fprintf(stderr, "ttt2-launcher: the custom driver %s failed the game (%s): Automatic%s\n",
                     failed->name.c_str(), failed->why.c_str(), failed->restart ? ", the game again" : "");
    }
    return failed;
}

// What the player reads of it: the game started again on Automatic, or (they left it) the setting set back.
std::string fell_back_text(const StartFailed& f) {
    if (!f.restart)
        return tr("android.driver_set_back", "The custom driver {name} did not work ({why}). Vulkan driver is set back "
                                             "to Automatic.",
                  {{"name", f.name}, {"why", f.why}});
    return tr("android.driver_fell_back", "The custom driver {name} did not start ({why}). The game runs on Automatic, "
                                          "and Vulkan driver is set back to it.",
              {{"name", f.name}, {"why", f.why}});
}

// Over the game, as an Android toast (two lines at most): the launcher's own message says why.
std::string fell_back_toast(const std::string& name) {
    return tr("android.driver_toast", "{name} did not start: the game runs on Automatic.", {{"name", name}});
}

// The game started again, on Automatic, after a custom driver ended its start: `message` over it.
bool restart_game(const std::string& message) {
    Jni j;
    if (!j) return false;
    jobjectArray texts = java_texts(j);
    jstring m = j.string(message);
    const bool started = j.call_bool("restartGame", "([Ljava/lang/String;Ljava/lang/String;)Z",
                                     {jv(static_cast<jobject>(texts)), jv(static_cast<jobject>(m))});
    j.env->DeleteLocalRef(texts);
    j.env->DeleteLocalRef(m);
    return started;
}

// What notice() said last of install.txt (its state and file) and when it last looked.
struct Noticed {
    bool first = true;
    std::string install;
    uint64_t at = 0;
} g_noticed;

} // namespace

bool notice(std::string* title, std::string* text, bool* bad, bool task_running) {
    const uint64_t now = SDL_GetTicks();
    if (!g_noticed.first && now - g_noticed.at < 1000) return false;
    g_noticed.at = now;
    // A custom driver that failed the game's start: what the game's job told when the game ended.
    if (!g_fell_back_now.empty()) {
        *title = tr("android.driver_fell_back_title", "Custom driver not used");
        *text = std::exchange(g_fell_back_now, std::string());
        *bad = true;
        return true;
    }
    // One that failed it while the launcher was not following the game (Android ended the launcher's process while
    // the game ran).
    const AppPlaces& a = app_places();
    if (!task_running && g_following == 0 && (there(a.logs / "driver-trying") || there(a.logs / "driver-taken")) && !game_running_now()) {
        // (Not followed: the launcher came back without the game, as after its own process ended. It is not started
        // again behind the player's back: Play starts it on Automatic.)
        if (auto failed = custom_start_failed()) {
            failed->restart = false;
            *title = tr("android.driver_fell_back_title", "Custom driver not used");
            *text = fell_back_text(*failed);
            *bad = true;
            return true;
        }
    }
    // An install that ended since the last look.
    const auto install = read_values(drivers_folder() / "install.txt");
    const std::string state = value(install, "state");
    const std::string key = state + "|" + value(install, "file") + "|" + value(install, "id") + "|" + value(install, "why");
    const bool first = std::exchange(g_noticed.first, false);
    if (key != g_noticed.install) {
        g_noticed.install = key;
        if (!first && state == "ok") {
            const auto v = read_values(drivers_folder() / value(install, "id") / "driver.txt");
            *title = tr("android.driver_installed", "Driver installed");
            *text = tr("android.driver_install_ok", "{name}, checked on {device}: Vulkan {vulkan}, {driver}. Choose it in "
                                                   "Vulkan driver.",
                       {{"name", value(v, "name")},
                        {"device", value(v, "device")},
                        {"vulkan", value(v, "vulkan")},
                        {"driver", value(v, "driver")}});
            *bad = false;
            return true;
        }
        if (!first && state == "refused") {
            *title = tr("android.driver_refused", "Driver not installed");
            *text = tr("android.driver_install_refused", "{file}: {why}.",
                       {{"file", value(install, "file")}, {"why", value(install, "why")}});
            *bad = true;
            return true;
        }
    }
    // A start that fell back to Automatic by itself (DriverStore.fellBack), not said here yet: once the game ended (a
    // notice shown while the shaders or the game were starting would be gone under it; Play's shaders are a task,
    // whose end starts the game's job at once).
    auto note = read_values(drivers_folder() / "fallback.txt");
    if (!note.empty() && value(note, "launcher_shown") != "yes" && !task_running && g_following == 0 &&
        !game_running_now()) {
        note["launcher_shown"] = "yes";
        write_values(drivers_folder() / "fallback.txt", note);
        *title = tr("android.driver_fell_back_title", "Custom driver not used");
        *text = fell_back_text(StartFailed{value(note, "name"), value(note, "why")});
        *bad = true;
        return true;
    }
    return false;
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
    // (A custom driver chosen that did not answer: what the game would take instead, then why.)
    std::string custom_failed;
    if (const size_t at = takes.find(" (the custom driver \""); at != std::string::npos && takes.ends_with(")")) {
        const std::string inner = takes.substr(at + 2, takes.size() - at - 3); // the custom driver "X" did not start: Y
        if (const size_t q = inner.find("\" did not start: "); q != std::string::npos) {
            custom_failed = tr("android.gpu_custom_failed", "The custom driver {name} does not start ({why}): the game "
                                                            "would take Automatic.",
                               {{"name", inner.substr(18, q - 18)}, {"why", inner.substr(q + 17)}});
        }
        takes.resize(at);
    }
    std::string driver;
    if (takes.empty()) {
    } else if (takes.starts_with("the custom driver \"")) {
        driver = tr("android.gpu_takes_custom", "The game takes the custom driver {driver}.",
                    {{"driver", takes.substr(18)}});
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
    if (!custom_failed.empty()) driver = custom_failed + (driver.empty() ? "" : "\n" + driver);
    return driver.empty() ? out : out + "\n" + driver;
}

// What the rows show, looked at again once a second (the view is made every frame).
struct SettingsLook {
    uint64_t at = 0;
    std::string driver, report;
    bool log = false;
    std::vector<InstalledDriver> drivers;
    std::map<std::string, std::string> install, fallback; // install.txt, fallback.txt
} g_look;

const SettingsLook& settings_look() {
    const uint64_t now = SDL_GetTicks();
    if (g_look.at == 0 || now - g_look.at >= 1000) {
        g_look.at = now;
        g_look.driver = vulkan_driver();
        g_look.report = gpu_report();
        g_look.log = there(app_places().game_log());
        g_look.drivers = installed_drivers();
        g_look.install = read_values(drivers_folder() / "install.txt");
        g_look.fallback = read_values(drivers_folder() / "fallback.txt");
    }
    return g_look;
}

// A driver's name for a choice (the blue side has it whole): at most about 24 letters.
std::string short_name(const std::string& name) {
    if (name.size() <= 26) return name;
    size_t cut = 23;
    while (cut > 0 && (static_cast<unsigned char>(name[cut]) & 0xC0) == 0x80) --cut; // (never inside a letter)
    return name.substr(0, cut) + "…";
}

// What the check found of a driver, in a line: "Adreno (TM) 618 · Vulkan 1.4.335 · turnip Mesa driver Mesa 26.2.8".
std::string checked_line(const InstalledDriver& d) {
    std::string out = d.device;
    if (!d.vulkan.empty()) out += " · Vulkan " + d.vulkan;
    if (!d.driver.empty()) out += " · " + d.driver;
    return out;
}

// (A Remove row's first Enter asks for a second within eight seconds: a tap on it by mistake removes nothing.)
constexpr uint64_t kRemoveAgainMs = 8000;
std::string g_remove_armed;
uint64_t g_remove_armed_at = 0;
} // namespace

void add_settings_rows(model::SettingsView& view) {
    using model::ActionKind;
    const SettingsLook& look = settings_look();
    model::SettingRow driver;
    driver.control.id = "android:driver";
    driver.control.kind = ActionKind::kChoice;
    driver.control.choices = {tr("android.driver_auto", "Automatic"), tr("android.driver_system", "The phone's own")};
    driver.control.chosen = look.driver == "system" ? 1 : 0;
    const InstalledDriver* chosen = nullptr;
    for (size_t i = 0; i < look.drivers.size(); ++i) {
        driver.control.choices.push_back(short_name(look.drivers[i].name));
        if (look.driver == "custom:" + look.drivers[i].id) {
            driver.control.chosen = static_cast<int>(i) + 2;
            chosen = &look.drivers[i];
        }
    }
    driver.control.label = driver.control.choices[static_cast<size_t>(driver.control.chosen)];
    driver.name = tr("android.driver", "Vulkan driver");
    driver.about = tr("android.driver_about",
                      "What draws the game, from its start. Automatic: Mesa's Turnip, which comes with the app, on the "
                      "Adreno GPUs it runs, else the phone's own driver. The phone's own: always the phone's driver. A "
                      "driver you installed: someone else's code, which you choose to run; if it fails as the game "
                      "starts, the game takes Automatic.");
    if (chosen) {
        driver.notes.push_back(model::text_line(
            tr("android.driver_chosen", "{name}: checked on {checked}.",
               {{"name", chosen->name}, {"checked", checked_line(*chosen)}}),
            model::Tone::kNormal, true));
    }
    if (!look.fallback.empty()) {
        driver.notes.push_back(model::text_line(
            tr("android.driver_fell_back_note", "Last start: the custom driver {name} did not start ({why}). The game "
                                                "took Automatic, and this was set back to it.",
               {{"name", value(look.fallback, "name")}, {"why", value(look.fallback, "why")}}),
            model::Tone::kError, true));
    }
    view.launcher.push_back(driver);

    model::SettingRow install;
    install.control.id = "android:driver-install";
    install.control.kind = ActionKind::kButton;
    install.name = tr("android.driver_install", "Install a driver…");
    install.about = tr("android.driver_install_about",
                       "A Vulkan driver for Adreno GPUs, such as a newer Turnip: a .zip package as emulators take it "
                       "(with meta.json), or a driver's .so. It is copied into the app and tried in a process of its "
                       "own before you can choose it. It is someone else's code: install only drivers you trust.");
    const std::string state = value(look.install, "state"), file = value(look.install, "file");
    if (state == "copying" || state == "checking") {
        install.control.enabled = false;
        install.control.why = state == "copying"
                                  ? tr("android.driver_install_copying", "Copying {file}…", {{"file", file}})
                                  : tr("android.driver_install_checking", "Checking {file} in a process of its own…",
                                       {{"file", file}});
    } else if (state == "refused") {
        install.notes.push_back(model::text_line(
            tr("android.driver_install_refused", "{file}: {why}.", {{"file", file}, {"why", value(look.install, "why")}}),
            model::Tone::kError, true));
    } else if (state == "ok") {
        for (const InstalledDriver& d : look.drivers)
            if (d.id == value(look.install, "id"))
                install.notes.push_back(model::text_line(
                    tr("android.driver_install_ok", "{name}, checked on {device}: Vulkan {vulkan}, {driver}. Choose it "
                                                    "in Vulkan driver.",
                       {{"name", d.name}, {"device", d.device}, {"vulkan", d.vulkan}, {"driver", d.driver}}),
                    model::Tone::kOk, true));
    }
    view.launcher.push_back(install);

    for (const InstalledDriver& d : look.drivers) {
        model::SettingRow remove;
        remove.control.id = "android:driver-remove:" + d.id;
        remove.control.kind = ActionKind::kButton;
        remove.control.destructive = true;
        const bool armed = g_remove_armed == d.id && SDL_GetTicks() - g_remove_armed_at < kRemoveAgainMs;
        remove.name = armed ? tr("android.driver_remove_again", "Again to remove {name}", {{"name", short_name(d.name)}})
                            : tr("android.driver_remove", "Remove {name}", {{"name", short_name(d.name)}});
        std::string about = d.name;
        if (!d.version.empty()) about += " · " + tr("android.driver_version", "version {version}", {{"version", d.version}});
        if (!d.author.empty()) about += " · " + tr("android.driver_author", "by {author}", {{"author", d.author}});
        if (!d.description.empty()) about += "\n" + d.description;
        remove.about = about;
        remove.notes.push_back(model::text_line(
            tr("android.driver_checked", "Checked on {checked}.", {{"checked", checked_line(d)}}), model::Tone::kNormal,
            true));
        if (!d.file.empty())
            remove.notes.push_back(
                model::text_line(tr("android.driver_from", "From {file}.", {{"file", d.file}}), model::Tone::kNormal, true));
        remove.notes.push_back(model::text_line(
            tr("android.driver_remove_about", "Press it twice to remove the driver. If the game takes it, Vulkan "
                                              "driver goes back to Automatic."),
            model::Tone::kNormal, true));
        view.launcher.push_back(remove);
    }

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
    g_look.at = g_followed_at = 0; // (what it changed, shown at once)
    if (id == "android:driver") {
        // (Automatic, the phone's own, then the drivers installed: Left/Right step through them, Accept takes the
        // next; a choice's chip steps to it.)
        const std::vector<InstalledDriver> drivers = installed_drivers();
        std::vector<std::string> order = {"auto", "system"};
        for (const InstalledDriver& d : drivers) order.push_back("custom:" + d.id);
        const std::string now = vulkan_driver();
        const int n = static_cast<int>(order.size());
        int at = static_cast<int>(std::find(order.begin(), order.end(), now) - order.begin());
        if (at >= n) at = 0;
        const std::string next = order[static_cast<size_t>(((at + (delta == 0 ? 1 : delta)) % n + n) % n)];
        set_vulkan_driver(next);
        // (The player chose again: the last fall-back's note has done its work.)
        std::error_code ec;
        fs::remove(drivers_folder() / "fallback.txt", ec);
    } else if (id.starts_with("android:driver-remove:")) {
        const std::string drv = id.substr(22);
        const uint64_t now = SDL_GetTicks();
        if (g_remove_armed != drv || now - g_remove_armed_at >= kRemoveAgainMs) {
            g_remove_armed = drv;
            g_remove_armed_at = now;
            return error;
        }
        g_remove_armed.clear();
        if (vulkan_driver() == "custom:" + drv) set_vulkan_driver("auto");
        std::error_code ec;
        // (Its pipelines, kept aside for it or in place: DriverStore.pipelinesFor.)
        if (const char* cache = std::getenv("XDG_CACHE_HOME")) {
            const fs::path dir = fs::path(cache) / "ttt2";
            fs::remove(dir / ("pipelines-custom-" + drv + ".bin"), ec);
            if (read_file(dir / "pipelines.driver", 256) == "custom-" + drv) {
                fs::remove(dir / "pipelines.bin", ec);
                fs::remove(dir / "pipelines.driver", ec);
            }
        }
        if (fs::remove_all(drivers_folder() / drv, ec) == static_cast<std::uintmax_t>(-1) || ec)
            error = tr("android.driver_not_removed", "The driver could not be removed: {error}", {{"error", ec.message()}});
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
    f.caps = model::Caps::phone_caps();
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
    if (banner) {
        *banner = std::string("ttt2-launcher ") + TTT2_LAUNCHER_VERSION + " (Android " + a.abi + ", app " +
                  a.app_version + "): files " + path_utf8(a.files) + ", tools " + path_utf8(a.tools) + ", kit " +
                  (f.this_build.empty() ? "(none)" : f.this_build);
    }
    // (The GPU check, for Settings: in its own process, written when it is done. Once per version of the app.)
    follow_gpu_check();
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

// The app has no game program to ask as a PC's --dlss5-check: its GPU check answers for the driver the game takes, for
// Ray tracing (Neural Rendering is not on phones). By the same rule: only a game this launcher built knows the setting.
std::optional<model::Command> AndroidCommands::dlss5_check(const model::Facts& facts) {
    if (!LinuxCommands::dlss5_check(facts)) return std::nullopt;
    return model::Command{{"android:gpu-answer"}, {}, {}, {}, {}};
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
    // (When it says more of an ended process than `ended`: its line then, or "".)
    std::function<std::string()> ended_because;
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
                    const std::string because = service.ended_because ? service.ended_because() : std::string();
                    lines.push_back("@error " + (because.empty() ? service.ended : because));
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
                                                             "Android stopped it. Install goes on from where it was."),
                              {}});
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
            "pack is left: close other apps, then do it again (Fighters says what is left to finish)."),
         {}});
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
                                  "the rest as the game needs them."),
                               // (A custom driver tried as it started, its mark left: the driver ended it.)
                               [] {
                                   const std::string tried = read_file(app_places().logs / "driver-trying", 256);
                                   const size_t sp = tried.find(' ');
                                   if (sp == std::string::npos || !tried.substr(sp + 1).starts_with("shaders"))
                                       return std::string();
                                   const auto v = read_values(drivers_folder() / tried.substr(0, sp) / "driver.txt");
                                   return tr("android.shaders_driver_ended",
                                             "The custom driver {name} ended the shaders' process: the game takes "
                                             "Automatic.",
                                             {{"name", value(v, "name").empty() ? tried.substr(0, sp)
                                                                                : value(v, "name")}});
                               }});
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

// The GPU check's answer for the game (model::gpu_report_answer), once the report is this app's and of the driver chosen
// now (follow_gpu_check has the check run); terminated (the model waited long enough, or the player chose another
// driver, whose answer it would not be): none.
std::unique_ptr<model::Job> gpu_answer(const Post& post, model::JobEvents events) {
    auto job = std::make_unique<Followed>();
    auto stopped = std::make_shared<std::atomic<bool>>(false);
    job->stop = [stopped] { stopped->store(true); };
    std::thread([gone = job->gone, stopped, post, events] {
        // (In the background the model's clock stands still and stops nothing: over by itself then.)
        const auto until = std::chrono::steady_clock::now() +
                           std::chrono::duration<double>(2 * model::LauncherModel::kDlss5CheckSeconds);
        std::string said;
        while (!gone->load() && !stopped->load() && std::chrono::steady_clock::now() < until) {
            const std::string report = gpu_report();
            if (model::gpu_report_current(report, app_places().app_info, vulkan_driver())) {
                said = model::gpu_report_answer(report);
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        post([gone, stopped, events, said] {
            if (gone->load()) return;
            const bool answered = !said.empty() && !stopped->load();
            if (events.line && answered) events.line(said, false);
            if (events.exited) events.exited(answered ? 0 : 1);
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

// The game's activity, in the app's ":game" process: followed until that process ends. A custom driver that failed
// the game (custom_start_failed) is left for Automatic and the game started again, followed on (unless the player
// left it); the launcher says so when the game ends (a notice while the game was over it would be gone).
std::unique_ptr<model::Job> follow_game(const Post& post, model::JobEvents events) {
    auto job = std::make_unique<Followed>();
    job->stop = [] {
        Jni j;
        j.call_void("stopGame", "()V");
    };
    ++g_following; // (at once: the notices wait for the game's end)
    std::thread([gone = job->gone, post, events] {
        auto started = std::chrono::steady_clock::now();
        bool seen = false, again = false;
        std::string told;
        const auto tell = [&] {
            if (!told.empty()) post([told] { g_fell_back_now = told; });
        };
        while (!gone->load()) {
            std::this_thread::sleep_for(std::chrono::seconds(1));
            const bool runs = game_running_now();
            seen = seen || runs;
            // (Its process starts within seconds; one that never showed is over too.)
            if (runs || (!seen && std::chrono::steady_clock::now() - started < std::chrono::seconds(15))) continue;
            if (!again) {
                if (const auto failed = custom_start_failed()) {
                    again = true; // (once: Automatic failing too is the game's own end)
                    told = fell_back_text(*failed);
                    if (failed->restart && restart_game(fell_back_toast(failed->name))) {
                        started = std::chrono::steady_clock::now();
                        seen = false;
                        continue;
                    }
                }
            }
            tell();
            const int code = game_end_code(app_places());
            post([gone, events, code] {
                if (!gone->load() && events.exited) events.exited(code);
            });
            --g_following;
            return;
        }
        tell();
        --g_following;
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
    if (what == "android:gpu-answer") return gpu_answer(post_, std::move(events));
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
// The launcher's first frame, said in logcat (tag GoldenFist) with the settings it starts with as Settings shows them:
// display.ini's added fighters' detail, game.ini's on-screen gamepad and android.ini's Vulkan driver (a phone's own
// defaults when the files have none). The app's storage is closed to adb on phones, logcat is not; CI's emulator
// test reads this line (tools/android/smoke_apk.sh).
void appimage_first_frame() {
    const fs::path display_file = Places::from_environment().display();
    model::DisplayController display(display_file);
    display.load();
    model::GameController game(game_ini::beside(display_file));
    game.load();
    const std::string detail(display::name_of(display.settings().fighter_detail));
    const char* touch = model::kTouchGamepadValues[game.touch_gamepad()];
    __android_log_print(ANDROID_LOG_INFO, "GoldenFist",
                        "launcher: first frame drawn; fighters' detail %s, on-screen gamepad %s, Vulkan driver %s",
                        detail.c_str(), touch, android::vulkan_driver().c_str());
}
std::string appimage_no_window() { return {}; }
std::string LinuxUpdateFiles::sha256(const fs::path&) { return {}; }

} // namespace launcher::app
