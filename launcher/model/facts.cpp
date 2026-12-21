#include "facts.h"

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
                     TaskKind::kFileImport};
    c.file_first = processor == Processor::aarch64;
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
