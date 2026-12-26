#include "facts.h"

#include "json.h"
#include "sha256.h"
#include "utf8_path.h"

#include <algorithm>
#include <fstream>
#include <map>
#include <sstream>
#include <string_view>

#if defined(__ANDROID__)
#include "utf8_path.h"

#include <mutex>
#endif

namespace launcher::model {

const char* task_kind_name(TaskKind kind) {
    switch (kind) {
    case TaskKind::kInstall: return "install";
    case TaskKind::kUpdate: return "upgrade";
    case TaskKind::kImport: return "import";
    case TaskKind::kRemove: return "remove";
    case TaskKind::kExportFile: return "export";
    case TaskKind::kFileImport: return "import-file";
    case TaskKind::kUninstall: return "uninstall";
    case TaskKind::kLauncherUpdate: return "launcher";
    case TaskKind::kLauncherFiles: return "files";
    case TaskKind::kPackages: return "packages";
    case TaskKind::kShaders: return "shaders";
    case TaskKind::kSetup: return "setup";
    case TaskKind::kBuild: return "build";
    case TaskKind::kInstallSource: return "install";
    case TaskKind::kUpdateInstalled: return "update";
    case TaskKind::kBootstrap: return "bootstrap";
    case TaskKind::kFsr4: return "fsr4";
    case TaskKind::kDlss5: return "dlss5";
    case TaskKind::kRemoveDlss5: return "remove-dlss5";
    case TaskKind::kRemoveFsr4: return "remove-fsr4";
    case TaskKind::kRefusal: return "refusal";
    }
    return "";
}

Caps Caps::linux_caps(Processor processor) {
    Caps c;
    c.install_flow = true;
    c.uninstall = true;
    c.prerequisites_listed = true;
    c.packages_download = true;
    c.game_error_report = true;
    c.game_outside = true;
    c.cancellable = {TaskKind::kInstall,  TaskKind::kUpdate,  TaskKind::kImport,         TaskKind::kRemove,
                     TaskKind::kPackages, TaskKind::kShaders, TaskKind::kLauncherUpdate, TaskKind::kExportFile,
                     TaskKind::kFileImport, TaskKind::kFsr4, TaskKind::kDlss5};
    c.file_first = processor == Processor::aarch64;
    // (AMD's FSR 4 DLLs are x86-64 Windows code: ffx-vk-linux runs them in an x86-64 Linux program only.)
    c.fsr4 = c.fsr4_get = processor == Processor::x86_64;
    c.dlss5 = c.ray_tracing = processor == Processor::x86_64;
    c.gsr1 = processor == Processor::aarch64;
    c.close_policy = ClosePolicy::kAskStopAndQuit;
    c.platform_name = "Linux";
    return c;
}

Caps Caps::windows_caps() {
    Caps c;
    c.windows = true;
    c.setup_game = true;
    c.more_menu = true;
    c.folders = true;
    c.performance_preset = true;
    c.task_log_file = true;
    c.branch_updates = true;
    c.fsr4 = kProcessor == Processor::x86_64; // (AMD's FSR 4 files are Windows x86-64 programs)
    c.dlss5 = c.ray_tracing = kProcessor == Processor::x86_64;
    // (As window.py today: the workers that stop at a cancel file. OPEN: the long builds could too.)
    c.cancellable = {TaskKind::kImport,        TaskKind::kRemove,     TaskKind::kLauncherUpdate,
                     TaskKind::kLauncherFiles, TaskKind::kExportFile, TaskKind::kFileImport, TaskKind::kDlss5};
    c.close_policy = ClosePolicy::kRefuse;
    c.platform_name = "Windows";
    return c;
}

Caps Caps::phone_caps() {
    Caps c = linux_caps(Processor::aarch64);
    c.phone = true;
    c.uninstall = false;            // (the app's storage: Android's app settings clear it)
    c.prerequisites_listed = false; // (nothing to install on a phone: the tools are in the app)
    c.packages_download = false;
    c.game_outside = false; // (only the app starts the game)
    c.file_first = true;    // (no Tekken 7/8 on a phone: a file of fighters made on a PC)
    c.fsr3 = c.fsr4 = c.fsr4_get = false; // (a phone's game has no FSR)
    c.gsr1 = true;
    c.dlss5 = false;
    c.ray_tracing = true;
    c.cancellable = {TaskKind::kInstall, TaskKind::kUpdate, TaskKind::kFileImport, TaskKind::kImport, TaskKind::kRemove};
    c.platform_name = "Android";
    return c;
}

namespace {

std::string whole_file(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::stringstream text;
    if (in) text << in.rdbuf();
    return text.str();
}

std::string digest_of(const std::string& text) {
    const auto digest = sha256(text);
    return hex(digest.data(), digest.size());
}

} // namespace

Dlss5Files dlss5_files(const fs::path& folder, const std::string& recipe) {
    Dlss5Files f;
    f.folder = folder;
    std::error_code ec;
    if (folder.empty()) return f;
    f.there = made_there(Made::kDlss5, folder);
    const std::string text = whole_file(folder / "dlss5.json");
    const std::optional<json::Value> made = text.empty() ? std::nullopt : json::parse(text);
    if (!made || !made->is_object()) return f;
    const std::vector<json::Value>& files = (*made)["files"].items();
    f.ready = !files.empty() && std::all_of(files.begin(), files.end(), [&](const json::Value& e) {
        const uintmax_t size = fs::file_size(folder / utf8_path(e["path"].string()), ec);
        return !ec && static_cast<double>(size) == e["size"].number(-1);
    });
    f.current = f.ready && !recipe.empty() && (*made)["recipe"].string() == recipe;
    f.stopped = f.ready && fs::exists(folder / kDlss5Marker, ec);
    return f;
}

std::string dlss5_recipe(const fs::path& importer) {
    static std::map<fs::path, std::string> known; // (a launcher's own files stay as they are while it runs)
    if (importer.empty()) return {};
    if (const auto it = known.find(importer); it != known.end()) return it->second;
    std::string& recipe = known[importer];
    static const char* const kHeader = "runtime/src/gpu/vulkan/nr_plugin.h";
    static const char* const kKinds[] = {".cpp", ".h", ".comp", ".glsl", ".map", ".def", ".py", ".txt"};
    std::error_code ec;
    for (const fs::path& root : {importer / ".." / "..", importer / ".." / "dlss5"}) {
        if (!fs::is_regular_file(root / "plugins/nr/CMakeLists.txt", ec) || !fs::is_regular_file(root / kHeader, ec))
            continue;
        std::map<std::string, std::string> sums; // (by the paths' UTF-8 bytes)
        sums[kHeader] = digest_of(whole_file(root / kHeader));
        for (fs::recursive_directory_iterator it(root / "plugins/nr", ec), end; !ec && it != end; it.increment(ec)) {
            if (it->is_directory(ec)) {
                if (it->path().filename() == "__pycache__") it.disable_recursion_pending();
                continue;
            }
            const std::string kind = path_utf8(it->path().extension());
            if (std::find(std::begin(kKinds), std::end(kKinds), kind) == std::end(kKinds)) continue;
            std::string name = "plugins/nr/" + path_utf8(it->path().lexically_relative(root / "plugins/nr"));
            std::replace(name.begin(), name.end(), '\\', '/');
            sums[name] = digest_of(whole_file(it->path()));
        }
        const std::string lock = whole_file(importer / "ttt2char" / "dlss5.lock.json");
        if (lock.empty()) return recipe;
        std::string text;
        for (const auto& [name, sum] : sums) text += name + '\0' + sum + '\n';
        text += std::string("lock") + '\0' + digest_of(lock) + '\n';
        return recipe = digest_of(text);
    }
    return recipe;
}

Dlss5Check parse_dlss5_check(const std::string& output) {
    Dlss5Check c;
    c.state = Dlss5Check::State::kNoAnswer;
    std::istringstream lines(output);
    for (std::string line; std::getline(lines, line);) {
        if (!line.starts_with("{")) continue;
        const std::optional<json::Value> v = json::parse(line);
        if (!v || (*v)["dlss5"].number() < 1) continue;
        c.state = Dlss5Check::State::kKnown;
        c.ok = (*v)["ok"].boolean();
        c.reason = (*v)["reason"].string();
        c.gpu = (*v)["gpu"].string();
        c.driver = (*v)["driver"].string();
        c.need = (*v)["need"].string();
        c.folder = (*v)["folder"].string();
        c.text = (*v)["text"].string();
        c.rays = static_cast<int>((*v)["rays"].number(-1));
        c.rays_lack = (*v)["rays_lack"].string();
    }
    return c;
}

std::string gpu_report_answer(const std::string& report) {
    constexpr std::string_view kRays = "Ray tracing on ", kYes = ": yes", kNo = ": no, it lacks ";
    std::string answer;
    std::istringstream lines(report);
    for (std::string line; std::getline(lines, line);) {
        // (The part of the driver the game takes, "== NAME (the driver the game takes)": the phone's own is not it.)
        if (line.starts_with("== ")) answer.clear();
        if (!line.starts_with(kRays)) continue;
        const std::string said = line.substr(kRays.size());
        const size_t no = said.rfind(kNo);
        const bool yes = no == std::string::npos;
        if (yes && !said.ends_with(kYes)) continue;
        answer = "{\"dlss5\": 1, \"ok\": false, \"reason\": \"system\", \"gpu\": " +
                 json::quote(said.substr(0, yes ? said.size() - kYes.size() : no)) + ", \"rays\": " + (yes ? "1" : "0") +
                 ", \"rays_lack\": " + json::quote(yes ? std::string() : said.substr(no + kNo.size())) + "}";
    }
    return answer;
}

bool gpu_report_current(const std::string& report, const std::string& app, const std::string& driver) {
    if (report.substr(0, report.find('\n')) != app) return false;
    return report.find("\nVulkan driver in Settings: " + driver + "\n") != std::string::npos;
}

Fsr4Files fsr4_files(const fs::path& folder, const fs::path& lock) {
    Fsr4Files f;
    f.folder = folder;
    f.there = made_there(Made::kFsr4, folder);
    std::error_code ec;
    std::ifstream in(folder / "bridge.ini");
    std::map<std::string, std::string> values;
    const auto trim = [](const std::string& t) {
        const size_t a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
        return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
    };
    for (std::string line; std::getline(in, line);) {
        const size_t eq = line.find('=');
        if (!line.empty() && line[0] != '#' && eq != std::string::npos)
            values[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    const std::string& bridge = values["bridge"];
    f.ready = !bridge.empty() && bridge.find('/') == std::string::npos && fs::is_regular_file(folder / bridge, ec) &&
              fs::is_regular_file(folder / "amd_fidelityfx_loader_vk.dll", ec) &&
              fs::is_regular_file(folder / "amd_fidelityfx_upscaler_vk.dll", ec);
    if (f.ready && !lock.empty()) {
        std::ifstream pins(lock, std::ios::binary);
        std::stringstream text;
        text << pins.rdbuf();
        const auto digest = sha256(text.str());
        f.current = pins && !text.str().empty() && values["lock"] == hex(digest.data(), digest.size());
    }
    return f;
}

#if defined(__ANDROID__)
namespace {
std::mutex g_names_lock;
std::map<std::string, std::string> g_names; // content:// URI -> the name its provider gave
} // namespace

std::string shown_file_name(const fs::path& file) {
    const std::string text = path_utf8(file);
    {
        std::lock_guard<std::mutex> hold(g_names_lock);
        if (const auto it = g_names.find(text); it != g_names.end()) return it->second;
    }
    return path_utf8(file.filename());
}

void remember_document_name(const std::string& uri, const std::string& name) {
    if (uri.empty() || name.empty()) return;
    std::lock_guard<std::mutex> hold(g_names_lock);
    g_names[uri] = name;
}
#endif

} // namespace launcher::model
