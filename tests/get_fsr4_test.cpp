// The game having the launcher get FSR 4's files (host/get_fsr4.h): what the getter says is understood, and (Linux on
// x86-64) a stand-in for the launcher started, followed, ended and stopped. Files go to a scratch folder.

#include "host/get_fsr4.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace fs = std::filesystem;
namespace get = cafe::host::get_fsr4;
using Step = get::State::Step;
using Why = get::State::Why;

namespace {

int failures = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    ++failures;
    std::printf("FAILED: %s\n", what.c_str());
}

void test_lines() {
    get::State s;
    get::read_line("Downloading ffx-vk-linux from https://example.com/", s);
    check(s == get::State{}, "what is no word of the getter's changes nothing");
    get::read_line("@step download Downloading ffx-vk-linux and AMD's FSR 4 files", s);
    check(s.step == Step::kDownload && s.percent == 0 && s.runs(), "the download");
    get::read_line("@progress 30 40", s);
    check(s.percent == 75, "its part");
    for (const char* bad : {"@progress", "@progress 3", "@progress a b", "@progress 1 0"}) get::read_line(bad, s);
    check(s.percent == 75, "no part of nothing");
    get::read_line("@progress 50 40", s);
    check(s.percent == 100, "never more than all");
    get::read_line("@step unpack Unpacking", s);
    check(s.step == Step::kBuild && s.percent == 0, "the build begins anew");
    get::read_line("@step install Checking it", s);
    check(s.step == Step::kBuild && s.percent == 100, "its end");
}

#if defined(__linux__) && !defined(__ANDROID__) && defined(__x86_64__)
template <typename Done> bool wait_for(Done&& done) {
    for (int i = 0; i < 500; ++i) {
        if (done()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    return false;
}

void test_runs(const fs::path& scratch) {
    setenv("XDG_CONFIG_HOME", scratch.c_str(), 1);
    fs::create_directories(scratch / "ttt2");
    const fs::path program = scratch / "a launcher", record = scratch / "ttt2" / "launcher-program";
    // `body`: what the stand-in does when it is asked for FSR 4.
    const auto launcher = [&](const std::string& body) {
        fs::remove(program);
        std::ofstream(program) << "#!/bin/sh\n[ \"$1\" = --get-fsr4 ] || exit 9\n" << body;
        fs::permissions(program, fs::perms::owner_all);
    };
    const auto ends = [&] { return wait_for([] { return !get::state().runs(); }); };

    check(get::launcher().empty(), "no launcher is known");
    get::start();
    check(get::state().step == Step::kFailed, "nor started");
    launcher("exit 0\n");
    std::ofstream(record) << "a launcher\n";
    check(get::launcher().empty(), "only a whole path is one");
    std::ofstream(record) << program.string() << "\n";
    check(get::launcher() == program, "the launcher's record");
    fs::permissions(program, fs::perms::owner_read);
    check(get::launcher().empty(), "a file that is no program");

    const fs::path go = scratch / "go";
    launcher("echo '@step download Downloading'; echo '@progress 1 4'\nwhile [ ! -e '" + go.string() + "' ]; do sleep 0.02; done\n"
             "echo '@step build Building'; echo '@progress 1 2'; echo said >&2; echo '@done'\n");
    get::start();
    check(wait_for([] { return get::state().percent == 25; }) && get::state().step == Step::kDownload, "it is followed");
    get::start();
    check(get::state().percent == 25, "one at a time");
    std::ofstream(go) << "\n";
    check(ends() && get::state().step == Step::kReady, "it ends well");

    launcher("echo '@error no compiler'; exit 3\n");
    get::start();
    check(ends() && get::state().step == Step::kFailed && get::state().why == Why::kTools, "the PC lacks what the build needs");
    launcher("exit 4\n");
    get::start();
    check(ends() && get::state().why == Why::kInternet, "nothing downloaded");
    launcher("kill -9 $$\n");
    get::start();
    check(ends() && get::state().step == Step::kFailed && get::state().why == Why::kOther, "it was killed");

    // Stopped: told so, and nothing of it is heard any more, also when another has begun.
    const fs::path told = scratch / "told", up = scratch / "up";
    launcher("trap 'echo told > \"" + told.string() + "\"; exit 143' TERM\necho '@step download Downloading'\necho up > '" + up.string() +
             "'\nwhile :; do sleep 0.02; done\n");
    get::start();
    check(wait_for([&] { return fs::exists(up); }), "it runs");
    get::stop();
    check(get::state() == get::State{}, "stopped: nothing runs");
    check(wait_for([&] { return fs::exists(told); }), "it is told to end");
    launcher("exit 0\n");
    get::start();
    check(ends() && get::state().step == Step::kReady, "the next is not taken for the one stopped");
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    check(get::state().step == Step::kReady, "nor changed by its end");
    get::stop();
    check(get::state() == get::State{}, "how it ended is forgotten");
}
#endif

} // namespace

int main() {
    test_lines();
#if defined(__linux__) && !defined(__ANDROID__) && defined(__x86_64__)
    std::error_code ec;
    const fs::path scratch = fs::temp_directory_path() / ("get_fsr4_test-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    test_runs(scratch);
    fs::remove_all(scratch, ec);
#endif
    if (failures == 0) std::printf("get_fsr4_test: all passed\n");
    return failures != 0;
}
