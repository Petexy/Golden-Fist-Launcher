// A stage's fireworks as light sources (gpu/stage_fireworks.h), on files made here: a burst of two squares whose
// strip is bright in one part of its height only. No game file is needed.
#include "gpu/stage_fireworks.h"

#include <bit>
#include <cassert>
#include <cmath>
#include <string>

using namespace cafe::gpu::fireworks;

namespace {

using Bytes = std::vector<uint8_t>;
void u8(Bytes& b, uint32_t v) { b.push_back(uint8_t(v)); }
void u16(Bytes& b, uint32_t v) { u8(b, v >> 8 & 255), u8(b, v & 255); }
void u32(Bytes& b, uint32_t v) { u16(b, v >> 16), u16(b, v & 0xFFFF); }
void f32(Bytes& b, float v) { u32(b, std::bit_cast<uint32_t>(v)); }
void put32(Bytes& b, size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) b[at + i] = uint8_t(v >> (24 - 8 * i)); }
void zeros(Bytes& b, size_t to) { b.resize(std::max(b.size(), to)); }
uint32_t half(float v) { // of 0 and of numbers from 2^-14 on
    const uint32_t s = v < 0 ? 0x8000 : 0;
    if (v == 0) return 0;
    int e;
    const float m = std::frexp(std::fabs(v), &e);
    return s | uint32_t(e + 14) << 10 | (uint32_t(std::lround(m * 2048)) & 1023);
}

struct Square {
    uint32_t textures; // 1 or 2
    float speed, side;
    bool added = true;
};

// A model of squares that face +z, side in millimetres, one polygon each.
Bytes model(const std::vector<Square>& squares) {
    Bytes b;
    for (const char c : std::string("NDP3")) u8(b, uint8_t(c));
    zeros(b, 0x30);
    const size_t mesh = b.size();
    zeros(b, mesh + 48);
    const size_t polygons = b.size();
    zeros(b, polygons + 48 * squares.size());
    Bytes indices, vertices, names;
    for (const char c : std::string("m")) u8(names, uint8_t(c));
    zeros(names, 16);
    const size_t word = names.size();
    for (const char c : std::string("NU_vScrollPrm")) u8(names, uint8_t(c));
    zeros(names, 32);
    for (size_t i = 0; i < squares.size(); ++i) {
        const Square& s = squares[i];
        const size_t p = polygons + 48 * i;
        put32(b, p + 16, uint32_t(b.size()));
        u32(b, 0), u32(b, 0), u16(b, 1), u16(b, s.textures), u16(b, s.added ? 2 : 3);
        zeros(b, b.size() + 18);
        for (uint32_t t = 0; t < s.textures; ++t) u32(b, 70 + t), zeros(b, b.size() + 20);
        u32(b, 0), u32(b, uint32_t(word)), u32(b, 4), u32(b, 0); // the last of its numbers: size 0, count 4
        b[b.size() - 5] = 4;
        f32(b, 0), f32(b, s.speed), f32(b, 0), f32(b, 0);
        put32(b, p, uint32_t(indices.size())), put32(b, p + 4, uint32_t(vertices.size()));
        b[p + 13] = 4, b[p + 14] = 6, b[p + 15] = 0x24;
        b[p + 33] = 4;
        for (const uint32_t k : {0, 1, 2, 3}) u16(indices, k);
        for (int k = 0; k < 4; ++k) { // a strip, its first triangle anticlockwise seen from +z
            f32(vertices, k < 2 ? -s.side / 2 : s.side / 2), f32(vertices, k & 1 ? -s.side / 2 : s.side / 2), f32(vertices, 0);
            zeros(vertices, vertices.size() + 8);
            for (const float c : {1.0f, 0.5f, 0.25f, 1.0f}) u16(vertices, half(c));
            for (int n = 0; n < 4; ++n) u16(vertices, half(0.25f));
        }
    }
    put32(b, 4, 0), put32(b, 16, uint32_t(b.size() - 0x30));
    put32(b, 20, uint32_t(indices.size())), put32(b, 24, uint32_t(vertices.size()));
    b[11] = 1;
    b[mesh + 43] = uint8_t(squares.size());
    put32(b, mesh + 44, uint32_t(polygons));
    for (const Bytes* x : {&indices, &vertices, &names}) b.insert(b.end(), x->begin(), x->end());
    put32(b, 4, uint32_t(b.size()));
    return b;
}

// Two 8 x 64 textures: number 70 white, 71 too; `lit` rows of blocks of the strip are white, the rest black.
Bytes textures(uint32_t lit) {
    Bytes b;
    for (const char c : std::string("NTP3")) u8(b, uint8_t(c));
    u16(b, 0x100), u16(b, 2);
    zeros(b, 16);
    for (uint32_t t = 0; t < 2; ++t) {
        const uint32_t header = 0x50, size = 2 * 16 * 8;
        const size_t at = b.size();
        u32(b, header + size), u32(b, 0), u32(b, size), u16(b, header), u16(b, 0);
        u8(b, 0), u8(b, 1), u8(b, 0), u8(b, 0), u16(b, 8), u16(b, 64);
        zeros(b, at + 0x40);
        for (const char c : std::string("GIDX")) u8(b, uint8_t(c));
        u32(b, 16), u32(b, 70 + t), u32(b, 0);
        for (uint32_t y = 0; y < 16; ++y) {
            for (int x = 0; x < 2; ++x) {
                const uint8_t v = y < lit ? 0xFF : 0; // (colour 0 of the block, everywhere)
                for (const uint8_t c : {v, v, uint8_t(0), uint8_t(0)}) u8(b, c);
                zeros(b, b.size() + 4);
            }
        }
    }
    return b;
}

Bytes placement(const Vec3& place, float low, float high, float period, float offset) {
    Bytes b;
    for (const char c : std::string("OELA")) u8(b, uint8_t(c));
    zeros(b, 128);
    const uint32_t base = 128, node = base + 88, names = node + 1024;
    put32(b, 56, base), put32(b, 104, names);
    b[124] = 1;
    zeros(b, names);
    put32(b, base + 24, node), put32(b, base + 52, 0);
    const auto number = [&](size_t at, float v) { put32(b, at, std::bit_cast<uint32_t>(v)); };
    put32(b, node + 64, 900), b[node + 69] = 1;
    for (int c = 0; c < 3; ++c) number(node + 904 + 4 * c, place[c]);
    number(node + 640, low), number(node + 648, high), number(node + 704, period), number(node + 712, offset);
    for (const char c : std::string("burst.nud")) u8(b, uint8_t(c));
    u8(b, 0);
    return b;
}

Bytes pack(const char* what, const Bytes& inside) {
    Bytes b;
    for (const char c : std::string("PCTB")) u8(b, uint8_t(c));
    zeros(b, 12);
    for (const char c : std::string(what)) u8(b, uint8_t(c));
    zeros(b, 16);
    b.insert(b.end(), inside.begin(), inside.end());
    return b;
}

std::vector<Bytes> stage(const std::vector<Square>& squares, uint32_t lit = 8, const Vec3& place = {0, 0, -100000},
                         float low = 1, float high = 1, float period = 0, float offset = 0) {
    const std::string list = "0,0,burst.nud,";
    return {Bytes(list.begin(), list.end()), pack("NUD ", model(squares)), pack("ALOB", placement(place, low, high, period, offset)),
            textures(lit)};
}

bool near(float a, float b, float within = 0.02f) { return std::fabs(a - b) <= within * std::max(std::fabs(b), 1e-9f); }

} // namespace

int main() {
    const Vec3 from{0, 0, 0};
    std::vector<Light> l;

    // One square of 10 m, 100 m away, its strip white in the first half. At row .25 + clock x .1: white to 2.5 s,
    // dark to 7.5 s, white to 12.5 s, and so again.
    auto show = Show::read(stage({{1, 0.1f, 10000}}), from);
    assert(show && show->size() == 1 && std::fabs(show->period(0) - 10) < 1e-4);
    for (const double again : {0.0, 10.0, 500.0}) {
        show->at(again + 5, 0, 1, l);
        assert(l.empty()); // no burst, no light
        show->at(again + 10, 0, 1, l);
        assert(l.size() == 1 && l[0].burst == 0);
        // Half of the vertex colour (the scene's exposure) x 100 m2 at 100 m.
        assert(near(l[0].colour[0], 0.005f) && near(l[0].colour[1], 0.0025f) && near(l[0].colour[2], 0.00125f));
        assert(near(l[0].direction[2], -1) && near(l[0].place[2], -100000));
        assert(near(l[0].radius, 10000 / std::sqrt(6.0f), 0.05f));
    }
    // The strength scales it; a clock before 0 is a clock too; nonsense gives nothing.
    show->at(10, 0, 96, l);
    assert(near(l[0].colour[0], 0.48f));
    show->at(-0.5, 0, 1, l);
    assert(l.size() == 1);
    show->at(std::nan(""), 0, 1, l);
    assert(l.empty());
    show->at(10, 0, 0, l);
    assert(l.empty());
    // The same clock gives the same light: a paused fight stands still, a frame drawn twice does not blink.
    std::vector<Light> again;
    show->at(7.513, 0, 1, l), show->at(7.513, 0, 1, again);
    assert(l.size() == again.size() && !l.empty() && (l[0].colour == again[0].colour));

    // Its points make one whole and lie on it.
    float share = 0;
    for (const Point& p : show->points(0)) {
        share += p.share;
        assert(std::fabs(p.place[0]) <= 5001 && std::fabs(p.place[1]) <= 5001 && near(p.place[2], -100000));
    }
    assert(near(share, 1));

    // A cloud (two textures) begins a burst, the parts after it belong to it.
    show = Show::read(stage({{2, 0.1f, 10000}, {1, 0.1f, 5000}, {2, 0.2f, 10000}}), from);
    assert(show && show->size() == 2 && std::fabs(show->period(1) - 5) < 1e-4);
    show->at(1.5, 0, 1, l);
    assert(l.size() == 1 && near(l[0].colour[0], 0.01f + 0.00125f, 0.03f)); // the second texture counts twice

    // The scale wave: area with its square.
    show = Show::read(stage({{1, 0.1f, 10000}}, 16, {0, 0, -100000}, 0.5f, 1.5f, 2000, 0), from);
    assert(show);
    show->at(1, 1000, 1, l);
    assert(l.size() == 1 && near(l[0].colour[0], 0.005f * 2.25f));
    show->at(1, 2000, 1, l);
    assert(l.size() == 1 && near(l[0].colour[0], 0.005f * 0.25f));
    assert(Wave{}.at(123) == 1);

    // The stage's frames go with the clock, stand with it, and do not start again with it.
    StageFrames count;
    double at = count.step(1.0 / 60, 0);
    for (int i = 2; i <= 600; ++i) assert(std::fabs(count.step(i / 60.0, i > 20 ? i - 20 : 0) - (at + i - 1)) < 1e-6);
    at = count.step(10, 580);
    assert(count.step(10, 580) == at);                  // paused, or the same frame again
    assert(near(float(count.step(9.9, 580) - at), 1));  // a replay, or a new round
    assert(near(float(count.step(9.9 + 0.5 / 60, 580) - at), 1.5f)); // and slowly on
    assert(count.step(0.1, 1580) >= 1580);              // a splash hid the stage
    assert(count.step(0, 0) < 200);                     // the next fight

    // Seen from behind it is not drawn, so it gives no light.
    assert(!Show::read(stage({{1, 0.1f, 10000}}), {0, 0, -200000}));
    // A polygon that is not added to the picture, or stands still: no fireworks.
    assert(!Show::read(stage({{1, 0.1f, 10000}, {1, 0.1f, 5000, false}}), from));
    assert(!Show::read(stage({{1, 0.0f, 10000}}), from));
    assert(!Show::read({}, from));

    // Every file cut short anywhere: none or some, never a read past its end (run with the address sanitizer).
    const auto whole = stage({{2, 8, 10000}, {1, 8, 5000}});
    for (size_t file = 0; file < whole.size(); ++file) {
        for (size_t size = 0; size < whole[file].size(); size += 37) {
            auto cut = whole;
            cut[file].resize(size);
            cut[file].shrink_to_fit();
            Show::read(cut, from);
        }
    }
    // And bytes of the model, the placement and the textures turned.
    for (const size_t file : {size_t{1}, size_t{2}, size_t{3}}) {
        for (size_t i = 0; i < std::min<size_t>(whole[file].size(), 1600); i += 5) {
            auto turned = whole;
            turned[file][i] ^= 0xFF;
            Show::read(turned, from);
        }
    }
}
