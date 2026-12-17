// padtool: a gamepad made with Linux's uinput (an Xbox 360 controller to the system: 045e:028e) that presses the
// buttons of a route, for unattended tests of the Android app on a device or the emulator (run as root: uinput).
// The app sees a real controller, through Android's input and SDL's, as a player's would be.
//
// usage: padtool LOG ROUTE [HOLD_SECONDS [SCALE]]
//   LOG    the game's log (the app's files/logs/game.log), from a run with TTT2_TRACE_ENTRIES=1: its
//          "entry: TIME ARCHIVE HASH" lines are the route's anchors; "-": none (the route starts at once)
//   ROUTE  the game's own TTT2_INPUT_SCRIPT syntax (runtime/src/os/input.cpp), its presses and anchors only:
//          "@3dbb1771" waits until the game reads the archive entry with that name hash, and the times after it count
//          from then (presses of a segment whose next anchor came already are dropped); "4.7:a" presses the GamePad's
//          button at that second. Buttons: a b x y (the Wii U's, by place: a is the right face button), up down left
//          right, l r zl zr, plus minus home.
//   HOLD_SECONDS  how long each press lasts (0.25)
//   SCALE  the times after an anchor multiplied by it (1): a route written at 60 frames/s for a device that runs the
//          game slower (the game counts frames, so at 30 frames/s a menu is ready after twice the time: 2);
//          "auto": the times are the game's, at the frame rate its log last gave ("ttt2: gpu: N frames/s")
//   ROUTE "follow:FILE": presses as they are written into FILE (emptied first), one line each: buttons together
//          joined by + ("down+right"), optionally the seconds to hold them ("a 1.5"); "quit" ends. For a device whose
//          app files the shell cannot read (no root: LOG "-"): adb shell "echo a >> FILE" presses a.
// It waits for the game to start (LOG's first line "ttt2: started"), then follows ROUTE; every press is logged.
// Build (not part of the app): $NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/x86_64-linux-android33-clang -O2 -static
//   -o padtool tools/android/padtool.c (aarch64-linux-android33-clang for a phone).
#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct item {
    double at;      // seconds after its segment's start; < 0: an anchor
    unsigned hash;  // the anchor's
    char name[8];   // the button's
};

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

// A line of padtool's log, after the time of day (to the millisecond: to match screen recordings and the game's log).
static void say(const char* format, ...) {
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    struct tm day;
    localtime_r(&t.tv_sec, &day);
    fprintf(stderr, "%02d:%02d:%02d.%03ld padtool: ", day.tm_hour, day.tm_min, day.tm_sec, t.tv_nsec / 1000000);
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
}

static void emit(int fd, int type, int code, int value) {
    struct input_event e;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.code = code;
    e.value = value;
    if (write(fd, &e, sizeof e) != sizeof e) perror("padtool: write");
}

static void sync_pad(int fd) { emit(fd, EV_SYN, SYN_REPORT, 0); }

// The Wii U button the game wants, as this Xbox pad's control: by place (window.cpp maps SDL's east button to the
// GamePad's A, south to B, north to X, west to Y), so a is the Xbox pad's B.
static int set_button(int fd, const char* name, int down) {
    static const struct { const char* name; int key; } keys[] = {
        {"a", BTN_B}, {"b", BTN_A}, {"x", BTN_Y}, {"y", BTN_X}, {"l", BTN_TL}, {"r", BTN_TR},
        {"plus", BTN_START}, {"minus", BTN_SELECT}, {"home", BTN_MODE},
    };
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; ++i) {
        if (strcmp(name, keys[i].name) == 0) {
            emit(fd, EV_KEY, keys[i].key, down);
            return 1;
        }
    }
    if (strcmp(name, "zl") == 0 || strcmp(name, "zr") == 0) {
        emit(fd, EV_ABS, name[1] == 'l' ? ABS_Z : ABS_RZ, down ? 255 : 0);
        return 1;
    }
    if (strcmp(name, "left") == 0 || strcmp(name, "right") == 0) {
        emit(fd, EV_ABS, ABS_HAT0X, down ? (name[0] == 'l' ? -1 : 1) : 0);
        return 1;
    }
    if (strcmp(name, "up") == 0 || strcmp(name, "down") == 0) {
        emit(fd, EV_ABS, ABS_HAT0Y, down ? (name[0] == 'u' ? -1 : 1) : 0);
        return 1;
    }
    return 0;
}

static int make_pad(void) {
    const int fd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (fd < 0) {
        perror("padtool: /dev/uinput (run as root)");
        exit(1);
    }
    ioctl(fd, UI_SET_EVBIT, EV_KEY);
    ioctl(fd, UI_SET_EVBIT, EV_ABS);
    const int keys[] = {BTN_A, BTN_B, BTN_X, BTN_Y, BTN_TL, BTN_TR, BTN_SELECT, BTN_START, BTN_MODE, BTN_THUMBL, BTN_THUMBR};
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; ++i) ioctl(fd, UI_SET_KEYBIT, keys[i]);
    struct uinput_user_dev dev;
    memset(&dev, 0, sizeof dev);
    snprintf(dev.name, sizeof dev.name, "Microsoft X-Box 360 pad");
    dev.id.bustype = BUS_USB;
    dev.id.vendor = 0x045e;
    dev.id.product = 0x028e;
    dev.id.version = 0x0114;
    const int sticks[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY};
    for (size_t i = 0; i < 4; ++i) {
        ioctl(fd, UI_SET_ABSBIT, sticks[i]);
        dev.absmin[sticks[i]] = -32768;
        dev.absmax[sticks[i]] = 32767;
        dev.absflat[sticks[i]] = 128;
        dev.absfuzz[sticks[i]] = 16;
    }
    const int triggers[] = {ABS_Z, ABS_RZ};
    for (size_t i = 0; i < 2; ++i) {
        ioctl(fd, UI_SET_ABSBIT, triggers[i]);
        dev.absmax[triggers[i]] = 255;
    }
    const int hats[] = {ABS_HAT0X, ABS_HAT0Y};
    for (size_t i = 0; i < 2; ++i) {
        ioctl(fd, UI_SET_ABSBIT, hats[i]);
        dev.absmin[hats[i]] = -1;
        dev.absmax[hats[i]] = 1;
    }
    if (write(fd, &dev, sizeof dev) != sizeof dev || ioctl(fd, UI_DEV_CREATE) < 0) {
        perror("padtool: making the pad");
        exit(1);
    }
    return fd;
}

// ROUTE "follow:FILE": each line written into FILE pressed when it comes (see the usage).
static int follow(const char* path, double hold) {
    FILE* in = fopen(path, "w+");
    if (!in) {
        say("cannot make %s\n", path);
        return 1;
    }
    const int pad = make_pad();
    say("the pad is there, following %s\n", path);
    char line[256];
    size_t used = 0;
    for (;;) {
        if (!fgets(line + used, (int)(sizeof line - used), in)) {
            clearerr(in);
            usleep(20000);
            continue;
        }
        used = strlen(line);
        if (line[used - 1] != '\n' && used < sizeof line - 1) continue; // (the rest is not written yet)
        used = 0;
        line[strcspn(line, "\r\n")] = 0;
        if (strcmp(line, "quit") == 0) break;
        char* seconds = strchr(line, ' ');
        double held = hold;
        if (seconds) {
            *seconds++ = 0;
            held = atof(seconds);
        }
        char names[16][32];
        int n = 0;
        for (char* save = NULL, *it = strtok_r(line, "+", &save); it && n < 16; it = strtok_r(NULL, "+", &save)) {
            snprintf(names[n], sizeof names[n], "%s", it);
            if (!set_button(pad, names[n], 1)) say("no button '%s'\n", names[n]);
            else say("%s (%.2f s)\n", names[n], held);
            ++n;
        }
        sync_pad(pad);
        usleep((useconds_t)(held * 1e6));
        for (int k = 0; k < n; ++k) set_button(pad, names[k], 0);
        sync_pad(pad);
    }
    say("quit\n");
    sleep(1);
    ioctl(pad, UI_DEV_DESTROY);
    fclose(in);
    return 0;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: padtool LOG ROUTE [HOLD_SECONDS [SCALE]]\n");
        return 2;
    }
    const char* log_path = argv[1];
    const double hold = argc > 3 ? atof(argv[3]) : 0.25;
    const int follow_rate = argc > 4 && strcmp(argv[4], "auto") == 0;
    const double scale = argc > 4 && !follow_rate ? atof(argv[4]) : 1.0;
    double rate = 60.0; // the game's frames per second, as its log last said (SCALE auto)
    // The route.
    static struct item items[8192];
    size_t count = 0;
    for (char* save = NULL, *it = strtok_r(argv[2], ",", &save); it && count < 8192; it = strtok_r(NULL, ",", &save)) {
        struct item* i = &items[count];
        if (it[0] == '@') {
            i->at = -1;
            i->hash = (unsigned)strtoul(it + 1, NULL, 16);
            ++count;
        } else if (strchr(it, ':')) {
            i->at = atof(it);
            snprintf(i->name, sizeof i->name, "%s", strchr(it, ':') + 1);
            ++count;
        }
    }
    if (strncmp(argv[2], "follow:", 7) == 0) return follow(argv[2] + 7, hold);
    const int pad = make_pad();
    say("the pad is there (%zu items), waiting for the game in %s\n", count, log_path);

    // The game's start: a log begun after this tool started ("-": no log, no anchors: at once).
    const time_t started = time(NULL);
    FILE* log = strcmp(log_path, "-") == 0 ? fopen("/dev/null", "r") : NULL;
    if (log) sleep(1); // (for the system to see the new pad)
    while (!log) {
        struct stat st;
        if (stat(log_path, &st) == 0 && st.st_mtime >= started - 1) {
            FILE* f = fopen(log_path, "r");
            char line[512];
            if (f && fgets(line, sizeof line, f) && strstr(line, "ttt2: started")) log = f;
            else if (f) fclose(f);
        }
        if (!log) usleep(200000);
    }
    say("the game started\n");

    double segment_start = now();
    double game_time = 0, last_look = segment_start; // seconds of the game's (at 60 frames/s) since the segment began
    size_t next = 0;
    char line[512];
    size_t used = 0;
    while (next < count) {
        // Anchors seen in the log since the last look.
        for (;;) {
            if (!fgets(line + used, (int)(sizeof line - used), log)) {
                clearerr(log);
                break;
            }
            used = strlen(line);
            if (used == 0 || line[used - 1] != '\n') {
                if (used < sizeof line - 1) continue; // (the rest of the line is not written yet)
            }
            used = 0;
            double t;
            char archive[256];
            unsigned hash;
            if (sscanf(line, "ttt2: gpu: %lf frames/s", &t) == 1 && t > 1) {
                rate = t;
                continue;
            }
            if (sscanf(line, "entry: %lf %255s %x", &t, archive, &hash) != 3) continue;
            // The next anchor that names it (presses of the segments before it that did not come yet: dropped).
            for (size_t k = next; k < count; ++k) {
                if (items[k].at < 0 && items[k].hash == hash) {
                    if (k != next) say("anchor %08x came early: %zu items dropped\n", hash, k - next);
                    next = k + 1;
                    segment_start = last_look = now();
                    game_time = 0;
                    say("anchor %08x\n", hash);
                    break;
                }
            }
        }
        if (next >= count) break;
        struct item* i = &items[next];
        if (i->at < 0) {
            usleep(20000);
            continue;
        }
        const double t = now();
        game_time += (t - last_look) * rate / 60.0;
        last_look = t;
        if (follow_rate ? game_time < i->at : t < segment_start + i->at * scale) {
            usleep(10000);
            continue;
        }
        // Presses due together (a diagonal: down + right) go down together.
        size_t last = next;
        while (last + 1 < count && items[last + 1].at >= 0 && items[last + 1].at <= i->at + 0.05) ++last;
        for (size_t k = next; k <= last; ++k) {
            if (!set_button(pad, items[k].name, 1)) say("no button '%s'\n", items[k].name);
            say("%.2f %s (%.0f frames/s)\n", items[k].at, items[k].name, rate);
        }
        sync_pad(pad);
        usleep((useconds_t)(hold * 1e6));
        for (size_t k = next; k <= last; ++k) set_button(pad, items[k].name, 0);
        sync_pad(pad);
        next = last + 1;
    }
    say("the route is done\n");
    sleep(2);
    ioctl(pad, UI_DEV_DESTROY);
    return 0;
}
