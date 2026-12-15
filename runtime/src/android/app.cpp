// The game's ways in on Android (runtime/src/main.cpp's main is ttt2_main
// there):
// - main: the program tools/android/build.sh makes for `adb shell` runs;
// - SDL_main: the game as the app's shared object (libttt2.so), which the
//   app's GameActivity (android/) loads from its own storage and SDL's Java
//   part runs on a thread of its own, with the .wua as an open file
//   (/proc/self/fd/N, see android/descriptor_stream.h);
// - ShadersService_precompile: `--precompile`, the launcher's step before
//   Play, in a process of its own.
// The app's process has no terminal: TTT2_LOG_FILE names the file the game's
// messages go to (the launcher shows and shares it); its lines also go to
// logcat (tag ttt2). The app hands over the
// Vulkan driver it chose (Turnip through libadrenotools on Adreno GPUs) by
// GameActivity.useVulkanDriver, before SDL_main.

#include "gpu/vulkan/loader.h"

#include <android/log.h>
#include <jni.h>
#include <fcntl.h>
#include <pthread.h>
#include <sys/inotify.h>
#include <sys/resource.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <thread>

int ttt2_main(int argc, char** argv);

namespace {

// The log's lines also in Android's own log (logcat, tag "ttt2"), as the file
// gets them: the app's storage is closed to adb on phones without root (and
// to run-as on some systems), logcat is not (`adb logcat -s ttt2`). A thread
// follows the file, woken by inotify when it grows; the file stays the
// record (a message just before the process ends is in it even when the
// thread had no time to pass it on).
void mirror_log(const char* path) {
    std::thread([file = std::string(path)] {
        pthread_setname_np(pthread_self(), "log to logcat");
        setpriority(PRIO_PROCESS, 0, 10); // (this thread only: Linux's nice is per thread)
        const int fd = open(file.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return;
        int watch = inotify_init1(IN_CLOEXEC);
        if (watch >= 0 && inotify_add_watch(watch, file.c_str(), IN_MODIFY) < 0) {
            close(watch);
            watch = -1; // (then it looks four times a second)
        }
        std::string pending;
        char buffer[4096];
        for (;;) {
            ssize_t n;
            while ((n = read(fd, buffer, sizeof buffer)) > 0) {
                pending.append(buffer, static_cast<size_t>(n));
                for (size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1)) {
                    pending[end] = '\0';
                    __android_log_write(ANDROID_LOG_INFO, "ttt2", pending.c_str());
                }
            }
            alignas(inotify_event) char events[256];
            if (watch < 0 || read(watch, events, sizeof events) <= 0) usleep(250000);
        }
    }).detach();
}

// stdout and stderr into TTT2_LOG_FILE, written as they come (a message
// just before the process ends is not lost in a buffer or a pipe).
void open_log() {
    const char* path = std::getenv("TTT2_LOG_FILE");
    if (path == nullptr || *path == '\0') return;
    const int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) {
        __android_log_print(ANDROID_LOG_ERROR, "ttt2", "cannot write the game's log %s", path);
        return;
    }
    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    close(fd);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    char when[64] = "";
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S %z", std::localtime(&now));
    const char* about = std::getenv("TTT2_APP_INFO"); // the app's version and the device, from the app
    std::fprintf(stderr, "ttt2: started %s%s%s\n", when, about ? "; " : "", about ? about : "");
    mirror_log(path);
}

} // namespace

int main(int argc, char** argv) { return ttt2_main(argc, argv); }

extern "C" __attribute__((visibility("default"))) int SDL_main(int argc, char** argv) {
    open_log();
    const int result = ttt2_main(argc, argv);
    std::fprintf(stderr, "ttt2: the game ended (%d)\n", result);
    std::fflush(stdout);
    return result;
}

// The launcher's "Prepare shaders before playing" (its step before Play):
// `ttt2 --precompile` in the app's ":shaders" process (ShadersService), the
// game program loaded there with the Vulkan driver the game takes (its
// pipeline cache is that driver's). Its lines (@step, @progress, @done) go
// to TTT2_LOG_FILE, which the launcher follows.
extern "C" JNIEXPORT jint JNICALL Java_io_github_petexy_goldenfist_ShadersService_precompile(JNIEnv* env, jclass,
                                                                                         jlong handle, jstring name) {
    open_log();
    if (handle != 0) {
        const char* chars = name ? env->GetStringUTFChars(name, nullptr) : nullptr;
        cafe::gpu::vk::use_vulkan_driver(reinterpret_cast<void*>(static_cast<intptr_t>(handle)), chars ? chars : "");
        if (chars) env->ReleaseStringUTFChars(name, chars);
    }
    char program[] = "ttt2", option[] = "--precompile";
    char* argv[] = {program, option, nullptr};
    const int result = ttt2_main(2, argv);
    std::fflush(stdout);
    std::fflush(stderr);
    return result;
}

// The driver GameActivity chose (a Vulkan loader's dlopen handle), before the
// game starts.
extern "C" JNIEXPORT void JNICALL Java_io_github_petexy_goldenfist_GameActivity_useVulkanDriver(JNIEnv* env, jclass,
                                                                                               jlong handle,
                                                                                               jstring name) {
    const char* chars = name ? env->GetStringUTFChars(name, nullptr) : nullptr;
    cafe::gpu::vk::use_vulkan_driver(reinterpret_cast<void*>(static_cast<intptr_t>(handle)), chars ? chars : "");
    if (chars) env->ReleaseStringUTFChars(name, chars);
}
