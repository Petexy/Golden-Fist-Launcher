// Android's performance hints and the GPU's clock (see perf_hint.h).
//
// The functions come from the system's libandroid.so by name: Android 13
// has the session and the CPU time (APerformanceHint_*), Android 15 the
// report with the GPU's time too (AWorkDuration, reportActualWorkDuration2),
// Android 11 the heat (AThermal_*). The GPU's time is what a GPU-limited phone
// needs reported: "GPU and CPU work durations can both be reported in hint
// sessions, allowing the system to adjust CPU and GPU frequencies together"
// (Android 15's notes). TTT2_PERF_HINTS=0: no session (to compare).
//
// The GPU's clock is read from Adreno's kgsl where the system lets the app
// read it: the clock now and the three ceilings that can hold it lower than
// the chip's top: kgsl's own (max_pwrlevel, set by the system's performance
// policy), the thermal one (max_gpuclk) and devfreq's (max_freq, requests of
// the system's services). The statistics then say which one held a GPU that
// was busy every frame. Read once and not again when it is closed to the app.

#include "android/perf_hint.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace cafe::android {
namespace {

// The NDK's opaque types (android/performance_hint.h, android/thermal.h),
// by name: the functions are looked up, not linked.
struct HintManager;
struct HintSession;
struct WorkDuration;
struct ThermalManager;

struct Api {
    HintManager* (*get_manager)() = nullptr;
    HintSession* (*create_session)(HintManager*, const int32_t*, size_t, int64_t) = nullptr;
    int (*update_target)(HintSession*, int64_t) = nullptr;
    int (*report)(HintSession*, int64_t) = nullptr;
    WorkDuration* (*duration_create)() = nullptr;
    void (*set_start)(WorkDuration*, int64_t) = nullptr;
    void (*set_total)(WorkDuration*, int64_t) = nullptr;
    void (*set_cpu)(WorkDuration*, int64_t) = nullptr;
    void (*set_gpu)(WorkDuration*, int64_t) = nullptr;
    int (*report2)(HintSession*, WorkDuration*) = nullptr;
    ThermalManager* (*thermal_acquire)() = nullptr;
    int (*thermal_status)(ThermalManager*) = nullptr;
    float (*thermal_headroom)(ThermalManager*, int) = nullptr;
};

struct State {
    bool opened = false;
    Api api;
    HintSession* session = nullptr;
    WorkDuration* duration = nullptr; // (Android 15: the GPU's time reported too)
    ThermalManager* thermal = nullptr;
    int64_t target = 0;
    uint64_t reports = 0, refused = 0, cpu_late = 0, gpu_late = 0;
    int first_error = 0;
    // The GPU's clock: kgsl's files, kept open (read again from the start).
    bool clock_opened = false;
    int now_fd = -1, devfreq_fd = -1, thermal_fd = -1, level_fd = -1;
    std::vector<long> levels; // kgsl's clocks, its levels' order (0: the top)
    uint64_t calls = 0, samples = 0;
    double sum_mhz = 0;
    long low_mhz = 0, high_mhz = 0;
    long devfreq_low = 0, thermal_low = 0, level_low = 0; // the window's lowest ceilings (0: none read)
    std::string clock_problem;
};

State& state() {
    static State s;
    return s;
}

template <typename F>
void find(void* library, const char* name, F& f) {
    f = reinterpret_cast<F>(dlsym(library, name));
}

std::string read_text(int fd) {
    char text[512];
    const ssize_t n = pread(fd, text, sizeof text - 1, 0);
    if (n <= 0) return {};
    text[n] = '\0';
    return text;
}

long read_mhz(int fd) {
    if (fd < 0) return -1;
    const std::string text = read_text(fd);
    return text.empty() ? -1 : std::strtol(text.c_str(), nullptr, 10) / 1000000;
}

int open_kgsl(const char* name) {
    char path[96];
    std::snprintf(path, sizeof path, "/sys/class/kgsl/kgsl-3d0/%s", name);
    return open(path, O_RDONLY | O_CLOEXEC);
}

void lowest(long& low, long value) {
    if (value > 0) low = low == 0 ? value : std::min(low, value);
}

void open_session(State& s, int64_t target_ns) {
    s.opened = true;
    void* library = dlopen("libandroid.so", RTLD_NOW | RTLD_LOCAL);
    if (library == nullptr) return;
    Api& a = s.api;
    find(library, "APerformanceHint_getManager", a.get_manager);
    find(library, "APerformanceHint_createSession", a.create_session);
    find(library, "APerformanceHint_updateTargetWorkDuration", a.update_target);
    find(library, "APerformanceHint_reportActualWorkDuration", a.report);
    find(library, "AWorkDuration_create", a.duration_create);
    find(library, "AWorkDuration_setWorkPeriodStartTimestampNanos", a.set_start);
    find(library, "AWorkDuration_setActualTotalDurationNanos", a.set_total);
    find(library, "AWorkDuration_setActualCpuDurationNanos", a.set_cpu);
    find(library, "AWorkDuration_setActualGpuDurationNanos", a.set_gpu);
    find(library, "APerformanceHint_reportActualWorkDuration2", a.report2);
    find(library, "AThermal_acquireManager", a.thermal_acquire);
    find(library, "AThermal_getCurrentThermalStatus", a.thermal_status);
    find(library, "AThermal_getThermalHeadroom", a.thermal_headroom);
    if (a.thermal_acquire) s.thermal = a.thermal_acquire();

    const char* off = std::getenv("TTT2_PERF_HINTS");
    if (off && std::strcmp(off, "0") == 0) {
        std::fprintf(stderr, "ttt2: hints: TTT2_PERF_HINTS=0: no performance hint session\n");
        return;
    }
    HintManager* manager = a.get_manager && a.create_session && a.report ? a.get_manager() : nullptr;
    const int32_t thread = static_cast<int32_t>(gettid());
    s.session = manager ? a.create_session(manager, &thread, 1, target_ns) : nullptr;
    if (s.session == nullptr) {
        std::fprintf(stderr, "ttt2: hints: the system offers no performance hint session (Android's ADPF): it sets "
                             "the clocks from how busy they were\n");
        return;
    }
    s.target = target_ns;
    if (a.duration_create && a.set_start && a.set_total && a.set_cpu && a.set_gpu && a.report2)
        s.duration = a.duration_create();
    std::fprintf(stderr, "ttt2: hints: a performance hint session for the renderer's thread, %.1f ms a frame: each "
                         "frame's CPU time%s reported\n",
                 target_ns / 1e6, s.duration ? " and GPU time" : " (the GPU's needs Android 15)");
}

} // namespace

void frame_done(int64_t start_ns, int64_t cpu_ns, int64_t gpu_ns, int64_t target_ns) {
    State& s = state();
    if (!s.opened) open_session(s, target_ns);
    if (s.session == nullptr || target_ns <= 0) return;
    if (target_ns != s.target && s.api.update_target && s.api.update_target(s.session, target_ns) == 0) s.target = target_ns;
    cpu_ns = std::max<int64_t>(cpu_ns, 0);
    gpu_ns = std::max<int64_t>(gpu_ns, 0);
    int result;
    if (s.duration) {
        // (The frame keeps up when each of the two fits in its time: the
        // CPU records the next while the GPU draws this one.)
        const int64_t total = std::max(cpu_ns, gpu_ns);
        if (total <= 0 || start_ns <= 0) return;
        s.api.set_start(s.duration, start_ns);
        s.api.set_total(s.duration, total);
        s.api.set_cpu(s.duration, cpu_ns);
        s.api.set_gpu(s.duration, gpu_ns);
        result = s.api.report2(s.session, s.duration);
    } else {
        if (cpu_ns <= 0) return;
        result = s.api.report(s.session, cpu_ns);
    }
    ++s.reports;
    if (result != 0) {
        ++s.refused;
        if (s.first_error == 0) s.first_error = result;
    }
    s.cpu_late += cpu_ns > target_ns;
    s.gpu_late += gpu_ns > target_ns;
}

void sample_gpu_clock() {
    State& s = state();
    if (!s.clock_opened) {
        s.clock_opened = true;
        s.now_fd = open_kgsl("devfreq/cur_freq");
        if (s.now_fd < 0) {
            if (errno != ENOENT) s.clock_problem = std::strerror(errno); // (no kgsl: not an Adreno, nothing to say)
            return;
        }
        s.devfreq_fd = open_kgsl("devfreq/max_freq");
        s.thermal_fd = open_kgsl("max_gpuclk");
        s.level_fd = open_kgsl("max_pwrlevel");
        const int list = open_kgsl("gpu_available_frequencies");
        if (list >= 0) {
            const std::string text = read_text(list);
            close(list);
            const char* p = text.c_str();
            for (char* end;; p = end) {
                const long hz = std::strtol(p, &end, 10);
                if (end == p) break;
                s.levels.push_back(hz / 1000000);
            }
        }
    }
    if (s.now_fd < 0 || s.calls++ % 15 != 0) return;
    const long mhz = read_mhz(s.now_fd);
    if (mhz <= 0) return;
    s.low_mhz = s.samples == 0 ? mhz : std::min(s.low_mhz, mhz);
    s.high_mhz = std::max(s.high_mhz, mhz);
    s.sum_mhz += static_cast<double>(mhz);
    ++s.samples;
    lowest(s.devfreq_low, read_mhz(s.devfreq_fd));
    lowest(s.thermal_low, read_mhz(s.thermal_fd));
    if (s.level_fd >= 0) {
        const std::string text = read_text(s.level_fd);
        const long level = text.empty() ? -1 : std::strtol(text.c_str(), nullptr, 10);
        if (level >= 0 && static_cast<size_t>(level) < s.levels.size()) lowest(s.level_low, s.levels[level]);
    }
}

std::string statistics() {
    State& s = state();
    std::string out;
    char line[320];
    if (!s.clock_problem.empty()) {
        std::snprintf(line, sizeof line, "ttt2: gpu clock: not readable by the app (%s)\n", s.clock_problem.c_str());
        out += line;
        s.clock_problem.clear(); // (said once)
    }
    if (s.samples > 0) {
        long top = 0;
        for (long l : s.levels) top = std::max(top, l);
        std::snprintf(line, sizeof line,
                      "ttt2: gpu clock: %.0f MHz on average (%ld-%ld); held under: kgsl's level %ld, thermal %ld, "
                      "devfreq %ld; the chip's top %ld MHz (0: not readable)\n",
                      s.sum_mhz / static_cast<double>(s.samples), s.low_mhz, s.high_mhz, s.level_low, s.thermal_low,
                      s.devfreq_low, top);
        out += line;
        s.samples = 0;
        s.sum_mhz = 0;
        s.high_mhz = s.devfreq_low = s.thermal_low = s.level_low = 0;
    }
    if (s.thermal && s.api.thermal_headroom && s.api.thermal_status) {
        const float headroom = s.api.thermal_headroom(s.thermal, 0);
        const int status = s.api.thermal_status(s.thermal);
        static const char* const kStatus[] = {"none", "light", "moderate", "severe", "critical", "emergency", "shutdown"};
        const char* said = status >= 0 && status < 7 ? kStatus[status] : "unknown";
        if (std::isnan(headroom))
            std::snprintf(line, sizeof line, "ttt2: heat: throttling status %s (no headroom figure)\n", said);
        else
            std::snprintf(line, sizeof line, "ttt2: heat: headroom %.2f (1.00 = the system throttles), status %s\n",
                          static_cast<double>(headroom), said);
        out += line;
    }
    if (s.session && s.reports > 0) {
        std::snprintf(line, sizeof line,
                      "ttt2: hints: %llu frames reported (%llu refused%s); over %.1f ms: CPU %llu, GPU %llu\n",
                      static_cast<unsigned long long>(s.reports), static_cast<unsigned long long>(s.refused),
                      s.first_error ? (std::string(", first: ") + std::strerror(s.first_error)).c_str() : "",
                      s.target / 1e6, static_cast<unsigned long long>(s.cpu_late),
                      static_cast<unsigned long long>(s.gpu_late));
        out += line;
        s.reports = s.refused = s.cpu_late = s.gpu_late = 0;
    }
    return out;
}

} // namespace cafe::android
