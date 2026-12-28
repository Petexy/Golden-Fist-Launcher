#include "host/get_fsr4.h"

#include "host/display_settings.h"

#include <mutex>

#if defined(__linux__) && !defined(__ANDROID__) && defined(__x86_64__)
#define TTT2_GETS_FSR4 1
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <thread>
#endif

#include <algorithm>
#include <charconv>

namespace cafe::host::get_fsr4 {
namespace {

std::mutex g_mutex;
State g_state;

std::string_view word(std::string_view& rest) {
    const size_t end = std::min(rest.find(' '), rest.size());
    const std::string_view w = rest.substr(0, end);
    rest.remove_prefix(std::min(end + 1, rest.size()));
    return w;
}

} // namespace

State state() {
    std::lock_guard lock(g_mutex);
    return g_state;
}

void read_line(std::string_view line, State& state) {
    const std::string_view what = word(line);
    if (what == "@step") {
        const std::string_view step = word(line);
        state.step = step == "download" ? State::Step::kDownload : State::Step::kBuild;
        state.percent = step == "install" ? 100 : 0;
    } else if (what == "@progress") {
        uint64_t done = 0, of = 0;
        const std::string_view a = word(line), b = word(line);
        if (std::from_chars(a.data(), a.data() + a.size(), done).ec != std::errc{} ||
            std::from_chars(b.data(), b.data() + b.size(), of).ec != std::errc{} || of == 0) {
            return;
        }
        state.percent = static_cast<int>(100 * std::min(done, of) / of);
    }
}

#ifdef TTT2_GETS_FSR4
namespace {

uint64_t g_run = 0; // the one g_state is of (under g_mutex)
pid_t g_pid = 0;    // ... its process, while it is not waited for

// The state of run `run` (none: another has begun, or it was stopped).
template <typename Change> bool change(uint64_t run, Change&& to) {
    std::lock_guard lock(g_mutex);
    if (run != g_run) return false;
    to(g_state);
    return true;
}

void follow(uint64_t run, pid_t pid, int output) {
    std::string kept;
    char bytes[4096];
    bool wanted = true;
    while (wanted) {
        const ssize_t n = read(output, bytes, sizeof bytes);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        kept.append(bytes, static_cast<size_t>(n));
        for (size_t end; wanted && (end = kept.find('\n')) != std::string::npos; kept.erase(0, end + 1)) {
            const std::string line = kept.substr(0, end);
            wanted = change(run, [&](State& s) { read_line(line, s); });
            if (std::string_view said = line; wanted && (said.starts_with("@step ") || said.starts_with("@error "))) {
                if (word(said) == "@step") word(said); // (its short name)
                std::fprintf(stderr, "ttt2: FSR 4: %.*s\n", static_cast<int>(said.size()), said.data());
            }
        }
    }
    // (One that was stopped finds nobody reading, if the signal did not reach it.)
    close(output);
    // (Its number is its own until it is waited for: stop() sends no signal to another.)
    siginfo_t ended;
    while (waitid(P_PID, static_cast<id_t>(pid), &ended, WEXITED | WNOWAIT) < 0 && errno == EINTR) {}
    change(run, [](State&) { g_pid = 0; });
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    change(run, [&](State& s) {
        s = {};
        s.step = code == 0 ? State::Step::kReady : State::Step::kFailed;
        // (get_fsr4.py's exit codes)
        s.why = code == 3 ? State::Why::kTools : code == 4 ? State::Why::kInternet : State::Why::kOther;
        if (code != 0) std::fprintf(stderr, "ttt2: FSR 4: not got (%s %d)\n", code < 0 ? "signal" : "exit code", code < 0 ? WTERMSIG(status) : code);
    });
}

} // namespace

std::filesystem::path launcher() {
    std::ifstream in(display::file_path().parent_path() / "launcher-program");
    std::string line;
    if (!std::getline(in, line) || !line.starts_with('/')) return {};
    std::error_code ec;
    if (!std::filesystem::is_regular_file(line, ec) || access(line.c_str(), X_OK) != 0) return {};
    return line;
}

void start() {
    const std::string program = launcher().string();
    std::lock_guard lock(g_mutex);
    if (g_state.runs()) return;
    ++g_run;
    g_state = {};
    g_state.step = State::Step::kFailed;
    int ends[2];
    if (program.empty() || pipe2(ends, O_CLOEXEC) != 0) return;
    // An AppImage unpacked for want of FUSE is the open launcher's too: it is not removed at this one's end.
    std::string keep = "NO_CLEANUP=1";
    std::vector<char*> environment;
    for (char** e = environ; *e != nullptr; ++e) environment.push_back(*e);
    std::error_code ec;
    if (const char* unpacked = std::getenv("APPDIR"); unpacked != nullptr && std::filesystem::exists(unpacked, ec)) environment.push_back(keep.data());
    environment.push_back(nullptr);
    std::string name = program, option = "--get-fsr4";
    char* argv[] = {name.data(), option.data(), nullptr};
    posix_spawn_file_actions_t files;
    posix_spawn_file_actions_init(&files);
    posix_spawn_file_actions_addopen(&files, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&files, ends[1], 1);
    posix_spawn_file_actions_adddup2(&files, ends[1], 2);
    posix_spawnattr_t how;
    posix_spawnattr_init(&how);
    sigset_t none, all;
    sigemptyset(&none);
    sigfillset(&all);
    posix_spawnattr_setsigmask(&how, &none);
    posix_spawnattr_setsigdefault(&how, &all);
    posix_spawnattr_setflags(&how, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF);
    pid_t pid = 0;
    const int error = posix_spawn(&pid, program.c_str(), &files, &how, argv, environment.data());
    posix_spawnattr_destroy(&how);
    posix_spawn_file_actions_destroy(&files);
    close(ends[1]);
    if (error != 0) {
        close(ends[0]);
        std::fprintf(stderr, "ttt2: FSR 4: %s does not start: %s\n", program.c_str(), std::strerror(error));
        return;
    }
    std::fprintf(stderr, "ttt2: FSR 4: %s gets it\n", program.c_str());
    g_state.step = State::Step::kDownload;
    g_pid = pid;
    std::thread(follow, g_run, pid, ends[0]).detach();
}

void stop() {
    std::lock_guard lock(g_mutex);
    if (g_state.runs()) {
        std::fprintf(stderr, "ttt2: FSR 4: stopped getting it\n");
        if (g_pid != 0) kill(g_pid, SIGTERM);
    }
    g_pid = 0;
    ++g_run;
    g_state = {};
}
#else
std::filesystem::path launcher() { return {}; }
void start() {}
void stop() {}
#endif

} // namespace cafe::host::get_fsr4
