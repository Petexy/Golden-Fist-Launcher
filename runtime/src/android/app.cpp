// The game's ways in on Android (runtime/src/main.cpp's main is ttt2_main
// there):
// - main: the program tools/android/build.sh makes for `adb shell` runs;
// - SDL_main: the game as the app's shared object (libttt2.so), which the
//   app's GameActivity (android/) loads from its own storage and SDL's Java
//   part runs on a thread of its own, with the .wua as an open file
//   (/proc/self/fd/N, see android/descriptor_stream.h).
// The app's process has no terminal: TTT2_LOG_FILE names the file the game's
// messages go to (the launcher shows and shares it). The app hands over the
// Vulkan driver it chose (Turnip through libadrenotools on Adreno GPUs) by
// GameActivity.useVulkanDriver, before SDL_main.

#include "gpu/vulkan/loader.h"

#include <android/log.h>
#include <jni.h>
#include <fcntl.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>

int ttt2_main(int argc, char** argv);

namespace {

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

// The driver GameActivity chose (a Vulkan loader's dlopen handle), before the
// game starts.
extern "C" JNIEXPORT void JNICALL Java_io_github_petexy_goldenfist_GameActivity_useVulkanDriver(JNIEnv* env, jclass,
                                                                                               jlong handle,
                                                                                               jstring name) {
    const char* chars = name ? env->GetStringUTFChars(name, nullptr) : nullptr;
    cafe::gpu::vk::use_vulkan_driver(reinterpret_cast<void*>(static_cast<intptr_t>(handle)), chars ? chars : "");
    if (chars) env->ReleaseStringUTFChars(name, chars);
}
