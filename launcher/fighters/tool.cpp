// ttt2-fighters: the C++ file import on the command line, as the Python importer is run (for tests, and where there is
// no Python):
//
//   ttt2-fighters import FILE [names... | --all] --game FOLDER [--out FOLDER] [--no-shared]
//       as import_character.py --import FILE ... --progress: the same lines on stdout, the same exit code
//   ttt2-fighters file FILE [--out FOLDER]
//       as launcher.py file FILE: one line of JSON
//
// The texts are in the language TTT2_TEXT_LANGUAGE names (the launcher sets it), as the Python's are.

#include "fighters.h"
#include "i18n.h"
#include "shared_build.h"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

std::atomic<bool> g_stop{false};
std::atomic<int> g_signal{0};

void on_signal(int s) {
    if (!g_signal.load()) g_signal = s;
    g_stop = true;
}

int usage() {
    std::fputs("usage: ttt2-fighters import FILE [FIGHTER ... | --all] --game FOLDER [--out FOLDER] [--no-shared]\n"
               "       ttt2-fighters file FILE [--out FOLDER]\n", stderr);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    if (const char* lang = std::getenv("TTT2_TEXT_LANGUAGE")) launcher::i18n::set_language(lang);
    if (argc < 3) return usage();
    std::string command = argv[1];
    fighters::ImportOptions o;
    o.file = argv[2];
    for (int i = 3; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--all") o.all = true;
        else if (a == "--no-shared") o.no_shared = true;
        else if ((a == "--game" || a == "--out") && i + 1 < argc) (a == "--game" ? o.game : o.out) = argv[++i];
        else if (a == "--progress") continue;
        else if (!a.empty() && a[0] == '-') return usage();
        else o.names.push_back(a);
    }
    if (command == "file") {
        std::printf("%s\n", fighters::describe_file(o.file, o.out).c_str());
        return 0;
    }
    if (command == "shared-but-pictures") {     // (tests: shared/'s files but the pictures, into FILE's folder)
        auto files = fighters::shared::files_but_pictures(o.game, o.out, [](const std::string& l) {
            std::printf("%s\n", l.c_str());
        });
        for (const auto& [name, data] : files) {
            std::filesystem::path p = std::filesystem::path(argv[2]) / name;
            std::filesystem::create_directories(p.parent_path());
            std::ofstream(p, std::ios::binary) << data;
        }
        return 0;
    }
    if (command == "shared") {     // (tests: importer.make_shared: FILE = the characters folder whose shared/ is made)
        fighters::shared::make(
            o.game, argv[2], [](const std::string& l) { std::printf("%s\n", l.c_str()), std::fflush(stdout); },
            [](long long d, long long t) { std::printf("@progress %lld %lld\n", d, t), std::fflush(stdout); }, [] {});
        return 0;
    }
    if (command != "import") return usage();
    if (o.game.empty() && !o.no_shared) {
        std::fputs("ttt2-fighters: the following arguments are required: --game\n", stderr);
        return 2;
    }
    if (!o.all && o.names.empty()) {     // (an argument error, as the Python's argparse gives it: no @error line)
        std::fputs("ttt2-fighters: error: name the fighters to import, or --all\n", stderr);
        return 2;
    }
    for (int s : {SIGTERM, SIGHUP, SIGINT}) std::signal(s, on_signal);
    o.stop = &g_stop;
    std::string last_error;
    o.line = [&](const std::string& line) {
        std::fwrite(line.data(), 1, line.size(), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
        if (line.rfind("@error ", 0) == 0) last_error = line.substr(7);
    };
    int code = fighters::import_file(o);
    if (code >= 128 && g_signal.load()) code = 128 + g_signal.load();
    if (code == 1 && !last_error.empty()) std::fprintf(stderr, "import_character: %s\n", last_error.c_str());
    return code;
}
