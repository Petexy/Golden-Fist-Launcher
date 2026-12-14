/* The app's build process starts ttt2-build with this (android/java/.../BuildService.java), and its fighters process
   the importer (FightersService.java): Java's ProcessBuilder closes every file but 0-2 in the child, and they must
   inherit the open files the document picker gave (the .wua; a .fighters file: /proc/self/fd/N). posix_spawn with
   those descriptors' close-on-exec cleared; the child's stdout and stderr into one pipe the service reads; the child
   in a process group of its own. */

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

static jint spawn_keeping(JNIEnv* env, jobjectArray argv, jobjectArray envp, const jint* keep, jsize kept,
                          jintArray fds) {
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
    int flags[8];
    if (kept > 8) kept = 8;
    for (jsize i = 0; i < kept; ++i) {
        flags[i] = keep[i] >= 0 ? fcntl(keep[i], F_GETFD) : -1;
        if (flags[i] >= 0) fcntl(keep[i], F_SETFD, flags[i] & ~FD_CLOEXEC);
    }
    pid_t pid = 0;
    const int failed = args && vars ? posix_spawn(&pid, args[0], &actions, &attr, args, vars) : ENOMEM;
    for (jsize i = 0; i < kept; ++i)
        if (flags[i] >= 0) fcntl(keep[i], F_SETFD, flags[i]);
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

JNIEXPORT jint JNICALL Java_io_github_petexy_goldenfist_BuildService_spawn(JNIEnv* env, jclass cls, jobjectArray argv,
                                                                           jobjectArray envp, jint keep, jintArray fds) {
    (void)cls;
    return spawn_keeping(env, argv, envp, &keep, 1, fds);
}

/* The importer: every descriptor of `keep` inherited. */
JNIEXPORT jint JNICALL Java_io_github_petexy_goldenfist_FightersService_spawn(JNIEnv* env, jclass cls,
                                                                              jobjectArray argv, jobjectArray envp,
                                                                              jintArray keep, jintArray fds) {
    (void)cls;
    const jsize n = (*env)->GetArrayLength(env, keep);
    jint* list = (*env)->GetIntArrayElements(env, keep, NULL);
    const jint pid = spawn_keeping(env, argv, envp, list, n, fds);
    if (list) (*env)->ReleaseIntArrayElements(env, keep, list, JNI_ABORT);
    return pid;
}

JNIEXPORT jint JNICALL Java_io_github_petexy_goldenfist_FightersService_waitFor(JNIEnv* env, jclass cls, jint pid) {
    (void)env;
    (void)cls;
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return 1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

JNIEXPORT void JNICALL Java_io_github_petexy_goldenfist_FightersService_signal(JNIEnv* env, jclass cls, jint pid,
                                                                               jint sig) {
    (void)env;
    (void)cls;
    kill(pid, sig);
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
