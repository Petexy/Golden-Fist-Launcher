#include "facts.h"

#include "sha256.h"

#include <fstream>
#include <sstream>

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
                     TaskKind::kFileImport, TaskKind::kFsr4};
    c.file_first = processor == Processor::aarch64;
    // (AMD's FSR 4 DLLs are x86-64 Windows code: ffx-vk-linux runs them in an x86-64 Linux program only.)
    c.fsr4 = c.fsr4_get = processor == Processor::x86_64;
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
    // (As window.py today: the workers that stop at a cancel file. OPEN: the long builds could too.)
    c.cancellable = {TaskKind::kImport,        TaskKind::kRemove,     TaskKind::kLauncherUpdate,
                     TaskKind::kLauncherFiles, TaskKind::kExportFile, TaskKind::kFileImport};
    c.close_policy = ClosePolicy::kRefuse;
    c.platform_name = "Windows";
    return c;
}

Fsr4Files fsr4_files(const fs::path& folder, const fs::path& lock) {
    Fsr4Files f;
    f.folder = folder;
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
