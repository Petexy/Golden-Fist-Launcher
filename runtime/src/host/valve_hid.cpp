#include "host/valve_hid.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#if defined(__linux__) && !defined(__ANDROID__) // (an Android app may not read /dev/hidraw)
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <fstream>
#include <unistd.h>
#endif

namespace cafe::host::valve_hid {
namespace {

// The Deck's input report: a header (the format's version, 1; the report's
// type, 9 for the controller's state; the length of what follows), then the
// state, little-endian. Where its fields are in the report:
constexpr size_t kButtons = 8;
constexpr size_t kTriggerLeft = 44, kTriggerRight = 46;
constexpr size_t kLeftStick = 48, kRightStick = 52; // x, then y
constexpr size_t kStateSize = 56;

uint16_t u16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
int16_t s16(const uint8_t* p) { return static_cast<int16_t>(u16(p)); }
uint32_t u32(const uint8_t* p) {
    return uint32_t{p[0]} | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16 | uint32_t{p[3]} << 24;
}

// Past half way: a stick (as SDL's gamepad events count a move), a trigger.
bool active(const State& s) {
    const auto out = [](int16_t v) { return v > 16000 || v < -16000; };
    return out(s.left_x) || out(s.left_y) || out(s.right_x) || out(s.right_y) || s.trigger_left > 32767 / 2 ||
           s.trigger_right > 32767 / 2;
}

} // namespace

bool read_state_report(const uint8_t* data, size_t size, State& state) {
    if (size < kStateSize || data[0] != 1 || data[1] != 0 || data[2] != 9) return false;
    state.buttons = u32(data + kButtons);
    state.trigger_left = u16(data + kTriggerLeft);
    state.trigger_right = u16(data + kTriggerRight);
    state.left_x = s16(data + kLeftStick);
    state.left_y = s16(data + kLeftStick + 2);
    state.right_x = s16(data + kRightStick);
    state.right_y = s16(data + kRightStick + 2);
    return true;
}

bool listed(const char* list, uint16_t vendor, uint16_t product) {
    if (list == nullptr) return false;
    for (const char* p = list; *p;) {
        char* end = nullptr;
        const unsigned long v = std::strtoul(p, &end, 0);
        if (end != p && *end == '/') {
            const char* q = end + 1;
            const unsigned long d = std::strtoul(q, &end, 0);
            if (end != q && v == vendor && d == product) return true;
        }
        p = end != p ? end : p + 1;
        while (*p && *p != ',') ++p;
        if (*p == ',') ++p;
    }
    return false;
}

bool leave(uint16_t vendor, uint16_t product, const std::vector<std::pair<uint16_t, uint16_t>>& sdl,
           const char* ignore, const char* only) {
    for (const auto& [v, p] : sdl) {
        if ((v == vendor && p == product) || (v == kValve && p == kSteamVirtualGamepad)) return true;
    }
    return listed(ignore, vendor, product) || (only != nullptr && *only != '\0' && !listed(only, vendor, product));
}

#if defined(__linux__) && !defined(__ANDROID__)
namespace {

using Clock = std::chrono::steady_clock;
constexpr auto kLookEvery = std::chrono::seconds(2);
constexpr auto kFirstReport = std::chrono::seconds(2);

struct Node {
    std::string name;      // hidrawN
    std::string hid_id;    // its uevent's HID_ID: the same name can be another device later
    uint16_t vendor = 0, product = 0;
    int fd = -1;
    Clock::time_point opened{};
    bool pad = false;      // a state report came
    uint32_t number = 0;
    State state{};
};

std::vector<Node> g_open;
std::vector<std::pair<std::string, std::string>> g_left; // name, HID_ID: not pads, left alone
uint32_t g_numbers = 0;
Clock::time_point g_looked{};
bool g_ever_looked = false;

// "0003:000028DE:000012F0" (bus, vendor, product) from the node's uevent.
bool read_hid_id(const std::string& name, std::string& hid_id, uint16_t& vendor, uint16_t& product) {
    std::ifstream uevent("/sys/class/hidraw/" + name + "/device/uevent");
    std::string line;
    while (std::getline(uevent, line)) {
        if (line.rfind("HID_ID=", 0) != 0) continue;
        unsigned bus = 0, v = 0, p = 0;
        if (std::sscanf(line.c_str() + 7, "%x:%x:%x", &bus, &v, &p) != 3) return false;
        hid_id = line.substr(7);
        vendor = static_cast<uint16_t>(v);
        product = static_cast<uint16_t>(p);
        return true;
    }
    return false;
}

void close_node(Node& node) {
    if (node.fd >= 0) close(node.fd);
    node.fd = -1;
}

void look(const std::function<bool(uint16_t, uint16_t)>& leave_it) {
    std::vector<std::pair<std::string, std::string>> present; // Valve nodes there now
    if (DIR* dir = opendir("/sys/class/hidraw")) {
        while (const dirent* entry = readdir(dir)) {
            const std::string name = entry->d_name;
            if (name.rfind("hidraw", 0) != 0) continue;
            std::string hid_id;
            uint16_t vendor = 0, product = 0;
            if (!read_hid_id(name, hid_id, vendor, product) || vendor != kValve) continue;
            present.emplace_back(name, hid_id);
            const std::pair<std::string, std::string> key(name, hid_id);
            if (std::find(g_left.begin(), g_left.end(), key) != g_left.end()) continue;
            if (std::any_of(g_open.begin(), g_open.end(),
                            [&](const Node& n) { return n.name == name && n.hid_id == hid_id; }) ||
                leave_it(vendor, product)) {
                continue;
            }
            const int fd = open(("/dev/" + name).c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) continue; // not this user's: asked again next time
            Node node;
            node.name = name;
            node.hid_id = hid_id;
            node.vendor = vendor;
            node.product = product;
            node.fd = fd;
            node.opened = Clock::now();
            g_open.push_back(std::move(node));
        }
        closedir(dir);
    }
    std::erase_if(g_left, [&](const auto& l) { return std::find(present.begin(), present.end(), l) == present.end(); });
    // Gone, or SDL or Steam has it now.
    for (Node& node : g_open) {
        const bool there = std::find(present.begin(), present.end(), std::pair(node.name, node.hid_id)) != present.end();
        if (!there || leave_it(node.vendor, node.product)) close_node(node);
    }
    std::erase_if(g_open, [](const Node& n) { return n.fd < 0; });
}

} // namespace

std::vector<Pad> poll(const std::function<bool(uint16_t vendor, uint16_t product)>& leave_it) {
    const auto now = Clock::now();
    if (!g_ever_looked || now - g_looked >= kLookEvery) {
        g_ever_looked = true;
        g_looked = now;
        look(leave_it);
    }
    std::vector<Pad> pads;
    for (Node& node : g_open) {
        std::array<uint8_t, 128> report{};
        bool read_one = false, gone = false;
        State state{};
        for (int i = 0; i < 64; ++i) { // what came since the last poll, the latest kept
            const ssize_t n = read(node.fd, report.data(), report.size());
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
            if (n <= 0) {
                gone = true;
                break;
            }
            if (read_state_report(report.data(), static_cast<size_t>(n), state)) read_one = true;
        }
        if (gone) {
            close_node(node);
            continue;
        }
        if (!node.pad && !read_one) {
            if (now - node.opened >= kFirstReport) { // not a pad in the Deck's format
                g_left.emplace_back(node.name, node.hid_id);
                close_node(node);
            }
            continue;
        }
        Pad pad{node.number, node.state, false, false};
        if (!node.pad) {
            node.pad = true;
            node.number = g_numbers++;
            pad.number = node.number;
            pad.added = true;
            std::fprintf(stderr, "ttt2: input: %s (%04x:%04x) read as a Steam Deck controller\n", node.name.c_str(),
                         node.vendor, node.product);
        }
        if (read_one) {
            pad.pressed = (state.buttons & ~node.state.buttons) != 0 || (active(state) && !active(node.state));
            node.state = state;
        }
        pad.state = node.state;
        pads.push_back(pad);
    }
    std::erase_if(g_open, [](const Node& n) { return n.fd < 0; });
    return pads;
}

void close_all() {
    for (Node& node : g_open) close_node(node);
    g_open.clear();
    g_ever_looked = false;
}
#else
std::vector<Pad> poll(const std::function<bool(uint16_t, uint16_t)>&) { return {}; }
void close_all() {}
#endif

} // namespace cafe::host::valve_hid
