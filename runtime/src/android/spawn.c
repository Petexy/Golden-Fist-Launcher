/* The app's build process starts ttt2-build with this (android/java/.../BuildService.java): Java's ProcessBuilder
   closes every file but 0-2 in the child, and ttt2-build must inherit the open .wua the document picker gave
   (/proc/self/fd/N). posix_spawn with that one descriptor's close-on-exec cleared; the child's stdout and stderr
   into one pipe the service reads; the child in a process group of its own. */

#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <signal.h>
#include <spawn.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static char** strings(JNIEnv* env, jobjectArray array) {
    const jsize n = (*env)->GetArrayLength(env, array);
    char** out = calloc((size_t)n + 1, sizeof *out);
    if (!out) return NULL;
    for (jsize i = 0; i < n; ++i) {
        jstring s = (jstring)(*env)->GetObjectArrayElement(env, array, i);
        const char* chars = s ? (*env)->GetStringUTFChars(env, s, NULL) : NULL;
        out[i] = strdup(chars ? chars : "");
        if (chars) (*env)->ReleaseStringUTFChars(env, s, chars);
        if (s) (*env)->DeleteLocalRef(env, s);
    }
    return out;
}

static void release(char** list) {
    for (char** p = list; p && *p; ++p) free(*p);
    free(list);
}

JNIEXPORT jint JNICALL Java_io_github_petexy_goldenfist_BuildService_spawn(JNIEnv* env, jclass cls, jobjectArray argv,
                                                                           jobjectArray envp, jint keep, jintArray fds) {
    (void)cls;
    int out[2];
    if (pipe2(out, O_CLOEXEC) != 0) return -errno;
    char** args = strings(env, argv);
    char** vars = strings(env, envp);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, out[1], STDERR_FILENO);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
    sigset_t none, defaults;
    sigemptyset(&none);
    sigemptyset(&defaults);
    sigaddset(&defaults, SIGPIPE);
    posix_spawnattr_setsigmask(&attr, &none);
    posix_spawnattr_setsigdefault(&attr, &defaults);
    posix_spawnattr_setpgroup(&attr, 0);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSIGMASK | POSIX_SPAWN_SETSIGDEF | POSIX_SPAWN_SETPGROUP);
    const int flags = keep >= 0 ? fcntl(keep, F_GETFD) : -1;
    if (flags >= 0) fcntl(keep, F_SETFD, flags & ~FD_CLOEXEC);
    pid_t pid = 0;
    const int failed = args && vars ? posix_spawn(&pid, args[0], &actions, &attr, args, vars) : ENOMEM;
    if (flags >= 0) fcntl(keep, F_SETFD, flags);
    posix_spawnattr_destroy(&attr);
    posix_spawn_file_actions_destroy(&actions);
    release(args);
    release(vars);
    close(out[1]);
    if (failed) {
        close(out[0]);
        return -failed;
    }
    const jint read_end = out[0];
    (*env)->SetIntArrayRegion(env, fds, 0, 1, &read_end);
    return pid;
}

JNIEXPORT jint JNICALL Java_io_github_petexy_goldenfist_BuildService_waitFor(JNIEnv* env, jclass cls, jint pid) {
    (void)env;
    (void)cls;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return 1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

JNIEXPORT void JNICALL Java_io_github_petexy_goldenfist_BuildService_signal(JNIEnv* env, jclass cls, jint pid,
                                                                            jint sig) {
    (void)env;
    (void)cls;
    kill(pid, sig);
}
