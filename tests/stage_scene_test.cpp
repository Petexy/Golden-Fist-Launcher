// A stage read for the traced light (gpu/stage_files.h, gpu/stage_scene.h), on files made here: a floor with a mirror
// mask, a grating, a sky, a lamp's glass, a painted beam and a model that is not shown. No game file is needed.
#include "gpu/stage_scene.h"

#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <string>

using namespace cafe::gpu;
using namespace cafe::gpu::stage;

namespace {

void u8(File& b, uint32_t v) { b.push_back(uint8_t(v)); }
void u16(File& b, uint32_t v) { u8(b, v >> 8 & 255), u8(b, v & 255); }
void u32(File& b, uint32_t v) { u16(b, v >> 16), u16(b, v & 0xFFFF); }
void f32(File& b, float v) { u32(b, std::bit_cast<uint32_t>(v)); }
void put16(File& b, size_t at, uint32_t v) { b[at] = uint8_t(v >> 8), b[at + 1] = uint8_t(v); }
void put32(File& b, size_t at, uint32_t v) { put16(b, at, v >> 16), put16(b, at + 2, v & 0xFFFF); }
void put_f32(File& b, size_t at, float v) { put32(b, at, std::bit_cast<uint32_t>(v)); }
void letters(File& b, const std::string& s) { b.insert(b.end(), s.begin(), s.end()); }
void zeros(File& b, size_t to) { b.resize(std::max(b.size(), to)); }
uint32_t half(float v) { // of 0 and of numbers from 2^-14 on
    if (v == 0) return 0;
    int e;
    const float m = std::frexp(std::fabs(v), &e);
    return (v < 0 ? 0x8000 : 0) | uint32_t(e + 14) << 10 | (uint32_t(std::lround(m * 2048)) & 1023);
}

struct Square { // 2 m wide, looking up
    uint32_t bits = 0x400, source = 0, target = 0, test = 0;
    std::vector<uint32_t> textures{7};
    std::array<float, 4> shape{}, mirror{};
    float scroll = 0;
    uint32_t squares = 1; // side by side, 3 m apart
    std::vector<uint32_t> wraps{}; // of its textures: 1 repeats, 3 stays (none given: across it repeats, down it stays)
    uint32_t cull = 0x405;
    uint32_t leaning = 0; // the corners of each square that look along it (bits)
    bool inside_out = false; // its normals look the other way than its corners go round
    bool bones = false; // skinned: its colours and coordinates alone stand here
};

File model(const std::vector<Square>& parts) {
    File b, indices, vertices, names;
    letters(b, "NDP3");
    zeros(b, 0x30);
    const size_t mesh = b.size(), records = mesh + 48;
    zeros(b, records + 48 * parts.size());
    std::vector<uint32_t> words;
    for (const char* n : {"NU_vReg_01", "NU_vReg_03", "NU_vScrollPrm"}) {
        words.push_back(uint32_t(names.size()));
        letters(names, n);
        zeros(names, words.back() + 16);
    }
    for (size_t i = 0; i < parts.size(); ++i) {
        const Square& s = parts[i];
        const size_t p = records + 48 * i, m = b.size();
        put32(b, p + 16, uint32_t(m));
        zeros(b, m + 32);
        put32(b, m, s.bits), put16(b, m + 8, s.source), put16(b, m + 10, uint32_t(s.textures.size())), put16(b, m + 12, s.target);
        if (s.test != 0) b[m + 14] = 2, b[m + 15] = uint8_t(s.test), put16(b, m + 16, 128);
        put16(b, m + 18, s.cull);
        for (size_t k = 0; k < s.textures.size(); ++k) {
            const size_t q = b.size();
            zeros(b, q + 24);
            put32(b, q, s.textures[k]), b[q + 12] = 1, b[q + 13] = 3;
            if (k < s.wraps.size()) b[q + 12] = b[q + 13] = uint8_t(s.wraps[k]);
        }
        const std::array<float, 4> numbers[3] = {s.shape, s.mirror, {s.scroll, 0, 0, 0}};
        for (int k = 0; k < 3; ++k) {
            u32(b, k < 2 ? 32 : 0), u32(b, words[size_t(k)]), u32(b, 4), u32(b, 0);
            for (const float v : numbers[k]) f32(b, v);
        }
        put32(b, p, uint32_t(indices.size())), put32(b, p + 4, uint32_t(vertices.size()));
        put16(b, p + 12, 4 * s.squares), b[p + 14] = s.bones ? 0x11 : 6, b[p + 15] = 0x14;
        put16(b, p + 32, 5 * s.squares);
        for (uint32_t q = 0; q < s.squares; ++q) {
            for (uint32_t k = 0; k < 4; ++k) u16(indices, 4 * q + k);
            u16(indices, 0xFFFF);
            for (int k = 0; k < 4; ++k) {
                if (!s.bones) {
                    f32(vertices, (k < 2 ? -1000.0f : 1000.0f) + 3000.0f * float(q)), f32(vertices, 0), f32(vertices, k & 1 ? 1000.0f : -1000.0f);
                    const bool leans = s.leaning >> k & 1;
                    for (const float n : {leans ? 1.0f : 0.0f, leans ? 0.0f : s.inside_out ? -1.0f : 1.0f, 0.0f, 0.0f}) u16(vertices, half(n));
                }
                for (const float c : {1.0f, 0.5f, 0.25f, 1.0f}) u16(vertices, half(c));
                u16(vertices, half(k < 2 ? 0.0f : 1.0f)), u16(vertices, half(k & 1 ? 1.0f : 0.0f));
            }
        }
    }
    put32(b, 16, uint32_t(b.size() - 0x30)), put32(b, 20, uint32_t(indices.size())), put32(b, 24, uint32_t(vertices.size()));
    b[11] = 1, b[mesh + 43] = uint8_t(parts.size());
    put32(b, mesh + 44, uint32_t(records));
    for (const File* x : {&indices, &vertices, &names}) b.insert(b.end(), x->begin(), x->end());
    put32(b, 4, uint32_t(b.size()));
    return b;
}

// A list that puts a.nud 5 m along x under a parent turned a quarter round y and 1 m up, b.nud where it is.
File placements() {
    File b;
    letters(b, "OELA");
    constexpr uint32_t kBase = 128, kNode = kBase + 3 * 88, kEach = 1024, kNames = kNode + 3 * kEach, kChildren = kNames + 64;
    zeros(b, kChildren + 16);
    put32(b, 56, kBase), put32(b, 104, kNames), b[124] = 3;
    const auto key = [&](uint32_t e, uint32_t track, uint32_t to, const Vec3& v) {
        const uint32_t node = kNode + e * kEach;
        put32(b, node + track, to), b[node + track + 5] = 1;
        for (int c = 0; c < 3; ++c) put_f32(b, node + to + 4 + 4 * size_t(c), v[size_t(c)]);
    };
    for (uint32_t e = 0; e < 3; ++e) put32(b, kBase + 88 * e + 24, kNode + e * kEach), put32(b, kBase + 88 * e + 52, 16 * e);
    put32(b, kBase, kChildren), b[kBase + 75] = 1; // the first is the parent of the second
    put32(b, kChildren, kBase + 88);
    key(0, 64, 900, {0, 1000, 0}), key(0, 88, 920, {0, 1.5707963f, 0});
    key(1, 64, 900, {5000, 0, 0});
    const char* names[3] = {"group", "a.nud", "b.nud"};
    for (size_t e = 0; e < 3; ++e) std::copy_n(names[e], 5, b.begin() + std::ptrdiff_t(kNames + 16 * e));
    return b;
}

File textures(uint32_t number = 7) { // number 7: 8 x 4, its left half white, the right black
    File b;
    letters(b, "NTP3");
    u16(b, 0x100), u16(b, 1);
    zeros(b, 16);
    u32(b, 0x50 + 16), u32(b, 0), u32(b, 16), u16(b, 0x50), u16(b, 0), u8(b, 0), u8(b, 1), u8(b, 0), u8(b, 0), u16(b, 8), u16(b, 4);
    zeros(b, 16 + 0x40);
    letters(b, "GIDX");
    u32(b, 16), u32(b, number), u32(b, 0);
    for (const uint32_t v : {0xFFFF0000u, 0u, 0u, 0u}) u32(b, v);
    return b;
}

File pack(const char* what, const std::vector<File>& inside) {
    File b;
    letters(b, "PCTB");
    zeros(b, 12);
    letters(b, what);
    for (const File& f : inside) b.insert(b.end(), f.begin(), f.end());
    return b;
}

std::vector<File> stage_files() {
    Square floor, grating, sky, glass, beam;
    floor.bits |= Material::kMirrors | Material::kMask, floor.textures = {7, 7}, floor.shape = {0, 0.5f, 0, 0}, floor.mirror = {1, 2, 0, 0.25f};
    grating.test = 6, grating.squares = 13;
    sky.bits = 0;
    glass.squares = 3;
    beam.source = 1, beam.target = 2;
    Square haze = beam;
    haze.scroll = 0.1f, haze.squares = 2;
    const std::string list = "0,0,a.nud,0,1,b.nud,0,2,c.nud,";
    return {File(list.begin(), list.end()), pack("NUD ", {model({floor, grating, beam, haze}), model({sky, glass}), model({floor})}),
            pack("ALOB", {placements()}), textures()};
}

Hand hand() {
    Hand h{};
    h.models = {{0, 0, 1}};
    h.sky = {{0, 1, 0, 0}};
    h.lamp_parts = {{0, 1, 1, 1}};
    h.bulbs = {0, 1, 1, 1};
    h.kinds = {{1000, false, {{180, {3, 2, 1}}}}, {50, true, {{20, {1, 1, 1}}, {30, {2, 2, 2}}}}};
    h.lamps = {{0, {0, 5000, 0}, {0, -1, 0}}, {1, {1, 2, 3}, {0, -2, 0}}};
    h.air = {{2, 3, 4}, {0, 0, 0}, {1, 1, 1}};
    h.marks = {{0, 0, 0}};
    h.triangles = 36;
    return h;
}

bool near(float a, float b) { return std::fabs(a - b) < 0.01f; }

// What stages outdoors need besides a sun: each of it by a short list, or by what the files say.
void outdoors() {
    constexpr uint32_t kHidden = 2u << RoomLight::kCullShift, kBlended = 1u << RoomLight::kLayerShift;
    Square bytes, plain, film, water, tree, people, mapped, shine;
    bytes.bits = 0x100;                                                   // 0: vertex light kept in bytes
    plain.bits = 0, plain.squares = 13;                                   // 1: no light of the title's at all
    film.source = 1, film.target = 1, film.squares = 1;                   // 2: a shade painted before a wall
    water.bits = 0x100 | Material::kMirrors, water.source = 1, water.target = 1, water.squares = 9; // 3
    tree.source = 1, tree.target = 1, tree.squares = 2;                   // 4: two flat pictures of trees
    people.test = 6;                                                      // 5: one of many pictures on a sheet
    mapped.bits = Material::kLightPicture, mapped.textures = {8, 7}, mapped.wraps = {3, 1}; // 6: its light first, then its colour
    shine.source = 1, shine.target = 2;                                   // 7: added: the shine on a window
    const std::string list = "0,0,a.nud,0,1,b.nud,";
    Square sky;
    sky.bits = 0;
    const std::vector<File> files = {File(list.begin(), list.end()), pack("NUD ", {model({bytes, plain, film, water, tree, people, mapped, shine}), model({sky})}), pack("ALOB", {placements()}), textures(), textures(8)};
    Hand h{};
    h.models = {{0, 0, 1}};
    h.sky = {{0, 1, 0, 0}};
    h.sun = Hand::Sun{90, 30, {2, 1, 0.5f}};
    h.sky_picture = true;
    h.sky_colour = 0.25f;
    h.plain_mirrors = true;
    h.marks = {{0, 0, 0}};
    h.air = {{2, 3, 4}, {0, 0, 0}, {1, 1, 1}};
    RoomScene s;
    std::string why;
    // By day nothing shines but the sky; what has no light of its own is known by its draw. Nothing that is added is taken for a lamp's beam.
    assert(read_scene(files, h, s, why) && s.materials.size() == 8 && s.sky_colour == 0.25f && s.plain_mirrors);
    for (size_t i = 0; i < 7; ++i) assert((s.materials[i].mesh.flags & RoomLight::kShines) == 0);
    assert((s.materials[7].mesh.flags & RoomLight::kSky) != 0 && s.plain.size() == 1 && s.plain[0].indices == 65 && s.added.empty());
    // (The picture that stays at its edge is the light, wherever it stands in the list.)
    assert(s.pictures[size_t(s.materials[6].mesh.picture)].id == 7 && s.materials[6].mesh.picture_wrap == 0);
    // A small one that keeps its look (a cloud on four corners) is known by its strip and first vertex, not among those of many indices.
    Hand other = h;
    other.far = {{0, 0, 4, 4}};
    assert(read_scene(files, other, s, why) && s.own_looks.empty() && s.small_looks.size() == 2 && s.small_looks[0].indices == 10 && near(s.small_looks[0].place[0], -1000));
    // What stays the title's own (a lantern in the air, puppets on a lit sheet) is known the same way and is no part of the room.
    other = h;
    other.as_is = {{0, 0, 2, 2}};
    assert(read_scene(files, other, s, why) && s.materials.size() == 7 && s.shades.empty() && s.as_is.size() == 1 && s.as_is[0].indices == 5 && near(s.as_is[0].place[2], -1000));
    // A body that rides past: parked far below, its lamps with it and last; its marks are its own.
    other = h;
    other.rides = {{0, 0, 0}};
    other.ride_period = 9000;
    other.marks = {{0, 1, 1}};
    other.stands = {};
    other.kinds = {{100, false, {{180, {1, 1, 1}}}}};
    other.riding_lamps = {{0, {1, 2, 3}, {0, -1, 0}}};
    {
        const std::vector<File> two = {files[0], pack("NUD ", {model({bytes, plain}), model({plain})}), files[2], files[3], files[4]};
        RoomScene still;
        Hand as_one = h;
        as_one.sky = other.sky = {};
        assert(read_scene(two, as_one, still, why) && still.ride.period == 0);
        const bool good = read_scene(two, other, s, why);
        if (!good) std::fprintf(stderr, "%s\n", why.c_str());
        assert(good && s.ride.period == 9000 && !s.ride.marks.empty() && !s.marks.empty() && s.lamps.size() == 2);
        assert(near(s.lamps[1].place[1], 2 + RoomLight::Ride::kParked) && !RoomLight::Ride::parked(s.lamps[0].place[1]));
        size_t parked = 0;
        for (size_t i = 0; i < s.vertices.size(); ++i) {
            const bool rides = RoomLight::Ride::parked(s.vertices[i].place[1]);
            parked += rides;
            assert(std::fabs(s.vertices[i].place[1] - still.vertices[i].place[1] - (rides ? RoomLight::Ride::kParked : 0)) < 1 && s.vertices[i].place[0] == still.vertices[i].place[0]);
        }
        assert(parked != 0 && parked < s.vertices.size());
        other.ride_period = 0;
        assert(!read_scene(two, other, s, why));
    }
    // So is a skinned one, a lantern that flies: by its rows of colours and coordinates.
    Square lantern, paper;
    lantern.bones = paper.bones = true, lantern.squares = 10;
    std::vector<File> flies = files;
    const std::string names = "0,0,a.nud,0,1,b.nud,0,2,c.nud,";
    flies[0] = File(names.begin(), names.end());
    flies[1] = pack("NUD ", {model({bytes, plain, film, water, tree, people, mapped, shine}), model({sky}), model({lantern, paper})});
    other = h;
    other.as_is = {{0, 2, 0, 9}};
    assert(read_scene(flies, other, s, why) && s.materials.size() == 8 && s.as_is.size() == 2 && s.unfound.empty() && s.elsewhere.empty());
    assert(s.as_is[0].indices == 50 && s.as_is[0].rows == 32 && s.as_is[0].stride == 12 && s.as_is[1].indices == 5 && s.as_is[1].rows == 4 && s.as_is[0].look != s.as_is[1].look);
    // What a list names and the files have not is said: no such part or model, one this state does not show, a skinned one where a place is needed.
    other = h;
    other.thin = {{0, 0, 7, 9}, {0, 0, 6, 8}, {0, 0, 8, 8}, {0, 7, 0, 0}, {0, 2, 0, 0}};
    other.loose = {{0, 2, 3}};
    other.marks = {{0, 0, 0}, {0, 1, 1}};
    assert(read_scene(flies, other, s, why));
    assert((s.unfound == std::vector<std::string>{"loose 0/2: it is skinned", "loose 0/3: no such model", "marks 0/1: no part is large enough to be known again", "thin 0/0/8: it has 8 parts", "thin 0/0/8: it has 8 parts", "thin 0/7: no such model"}));
    assert(s.elsewhere.size() == 1 && s.elsewhere[0].what == "thin 0/2/0: not among the models shown");
    const Hand shows = [&] { // (the state after a break shows it: no slip of a list for both)
        Hand x = h;
        x.models = {{0, 0, 2}};
        return x;
    }();
    RoomScene clean;
    assert(read_scene(flies, h, clean, why) && slips(h, clean, nullptr).empty() && slips(other, s, nullptr).size() == 7);
    other.broken = &shows;
    assert(slips(other, s, &clean).size() == 6);
    // Painted colours of a part too small to be known by its strip alone: by its first vertex too.
    other = h;
    other.painted = {{0, 0, 2, 3}};
    assert(read_scene(files, other, s, why) && s.painted.size() == 1 && s.painted[0].indices == 45 && s.small_painted.size() == 1 && s.small_painted[0].indices == 5 && near(s.small_painted[0].place[2], -1000));
    // Unless the list names it; and indoors as ever, but for the light in bytes.
    other = h;
    other.shining = {{0, 0, 1, 1}};
    assert(read_scene(files, other, s, why) && (s.materials[1].mesh.flags & RoomLight::kShines) != 0 && s.plain.empty());
    other = h;
    other.sun.reset();
    other.bulbs = {0, 0, 1, 1};
    assert(read_scene(files, other, s, why) && (s.materials[1].mesh.flags & RoomLight::kShines) != 0 && (s.materials[0].mesh.flags & RoomLight::kShines) == 0 && s.plain.empty());

    // A painted shade is no part of the room, however small, and known by its strip and place.
    other = h;
    other.shades = {{0, 0, 2, 2}};
    assert(read_scene(files, other, s, why) && s.materials.size() == 7 && s.shades.size() == 1 && s.shades[0].indices == 5 && near(s.shades[0].place[0], -1000) && near(s.shades[0].place[2], -1000));
    // What lies under water with lamps in it is known the same way; the bottom itself stays a part of the room.
    other = h;
    other.under_water = {{0, 0, 2, 2}};
    other.lamps_in_water = true;
    assert(read_scene(files, other, s, why) && s.lamps_in_water && s.under_water.size() == 1 && s.under_water[0].indices == 5 && s.shades.empty());
    // Water: no lamp's ray stops at it (it is among what glows), it mirrors, and its draw is known.
    const uint32_t cut = s.glow_cut;
    other = h;
    other.water = {{0, 0, 3, 3}};
    assert(read_scene(files, other, s, why) && s.glow_cut == cut + 18 && s.materials[3].mesh.flags == (RoomLight::kWater | kHidden | kBlended) && near(s.materials[3].mesh.mirror, 1) && s.water.size() == 1 && s.water[0].indices == 45 && near(s.water[0].place[0], -1000));
    other.water = {{0, 0, 2, 2}}; // (a pane of one square is known by its first vertex as well)
    assert(read_scene(files, other, s, why) && s.water.size() == 1 && s.water[0].indices == 5 && near(s.water[0].place[2], -1000));
    // Boards of flowers: they look up, and stay on the side they are seen from.
    other = h;
    other.beds = {{0, 0, 4, 4}};
    assert(read_scene(files, other, s, why));
    for (uint32_t i = 0, seen = 0; i < s.triangles.size() || (assert(seen > 0), false); ++i) {
        const auto& c = s.triangles[i].corner;
        if (s.triangles[i].material != 4) continue;
        ++seen;
        assert((s.materials[4].mesh.flags & RoomLight::kBed) != 0);
        const auto &p = s.vertices[c[0]], &q = s.vertices[c[1]], &r = s.vertices[c[2]];
        double e[3], f[3];
        for (int k = 0; k < 3; ++k) e[k] = q.place[k] - p.place[k], f[k] = r.place[k] - p.place[k];
        const double n[3] = {e[1] * f[2] - e[2] * f[1], e[2] * f[0] - e[0] * f[2], e[0] * f[1] - e[1] * f[0]};
        const double length = std::hypot(n[0], n[1], n[2]), with = (n[0] * p.normal[0] + n[1] * p.normal[1] + n[2] * p.normal[2]) / length;
        assert(p.normal[1] > 0.5f && with > 0);
    }

    // A sheet of sky the title adds to the sky (whatever stands with the kind of blending) is a hole in what is behind it.
    Square open = sky;
    open.source = 0x101, open.target = 0xA2;
    std::vector<File> torn = files;
    torn[1] = pack("NUD ", {model({bytes, plain, film, water, tree, people, mapped, shine}), model({sky, open})});
    other = h;
    other.sky = {{0, 1, 0, 1}};
    assert(read_scene(torn, other, s, why) && s.materials.size() == 9 && (s.materials[7].mesh.flags >> RoomLight::kLayerShift & 3) == 0 && (s.materials[8].mesh.flags >> RoomLight::kLayerShift & 3) == 2 && (s.materials[8].mesh.flags & RoomLight::kSky) != 0);
    other.sky = h.sky; // (not in the list: a glow, no part of the room)
    assert(read_scene(torn, other, s, why) && s.materials.size() == 8);
    // One of 4 x 2 pictures; and flat trees as round ones: each piece's normals away from its own middle.
    other = h;
    other.sheets = {{{0, 0, 5, 5}, 4, 2}};
    other.bodies = {{0, 0, 4, 4}};
    assert(read_scene(files, other, s, why));
    const auto first_of = [&](uint32_t material) { return std::find_if(s.triangles.begin(), s.triangles.end(), [&](const auto& t) { return t.material == material; }); };
    const uint32_t sheet = first_of(5)->corner[0], trees = first_of(4)->corner[0];
    float most[2] = {};
    for (uint32_t v = sheet; v < sheet + 4; ++v) most[0] = std::max(most[0], s.vertices[v].uv[0]), most[1] = std::max(most[1], s.vertices[v].uv[1]);
    assert(near(most[0], 0.25f) && near(most[1], 0.5f));
    for (uint32_t piece = 0; piece < 2; ++piece) {
        float middle[3] = {};
        for (uint32_t v = trees + 4 * piece; v < trees + 4 * piece + 4; ++v) {
            for (int c = 0; c < 3; ++c) middle[c] += s.vertices[v].place[c] / 4;
        }
        for (uint32_t v = trees + 4 * piece; v < trees + 4 * piece + 4; ++v) {
            const float* const n = s.vertices[v].normal;
            assert(near(n[0] * n[0] + n[1] * n[1] + n[2] * n[2], 1) && n[1] > 0.4f);
            assert(n[0] * (s.vertices[v].place[0] - middle[0]) + n[2] * (s.vertices[v].place[2] - middle[2]) > 500);
        }
    }
    // A slab's top whose corners have its edge's direction: with the list its face's, all others as they are, and no triangle more.
    Square slab;
    slab.squares = 3, slab.leaning = 0b1000;
    std::vector<File> paved = files;
    paved[1] = pack("NUD ", {model({slab, plain}), model({sky})});
    const auto leaning = [&] {
        return std::count_if(s.triangles.begin(), s.triangles.end(), [&](const auto& t) { return t.material == 0 && std::any_of(t.corner, t.corner + 3, [&](uint32_t v) { return s.vertices[v].normal[1] < 0.5f; }); });
    };
    assert(read_scene(paved, h, s, why) && leaning() > 0);
    const size_t triangles = s.triangles.size(), corners = s.vertices.size();
    other = h;
    other.faces = {{0, 0, 0, 0}};
    assert(read_scene(paved, other, s, why) && leaning() == 0 && s.triangles.size() == triangles && s.vertices.size() > corners);
    slab.leaning = 0b1100; // (one of the two triangles has all but one corner along it: the part says which side is up)
    paved[1] = pack("NUD ", {model({slab, plain}), model({sky})});
    assert(read_scene(paved, other, s, why) && leaning() == 0);
    assert(read_scene(files, h, s, why));
    // Each material knows its model: lids are told apart by it.
    assert(s.materials[0].model == 0 && s.materials.back().model == 1);
    // The list of names may begin at a later pack: the packs there are go by its numbers, in order.
    std::vector<File> later = files;
    const std::string third = "3,0,a.nud,3,1,b.nud,3,2,c.nud,";
    later[0].assign(third.begin(), third.end());
    RoomScene moved;
    assert(read_scene(later, h, moved, why) && moved.triangles.size() == s.triangles.size() && moved.vertices[0].place[0] == s.vertices[0].place[0]);
    // A fire on a sheet of two moments, one white, one black: a burst's share of its own from where the first glows, and its light by the moment, round and round.
    other = h;
    other.thrown = 3;
    other.flares = {{{0, 0, 7, 7}, 2, 1, 10, 3000, {4, 2, 0}}};
    assert(read_scene(files, other, s, why) && s.bursts.size() == 1 && s.bursts[0].from == 3000 && s.bursts[0].points.size() >= 4 && s.thrown == 3 && s.flares.size() == 1 && s.flares[0].burst == 0 && s.flares[0].known.indices == 5);
    assert(near(s.flares[0].at(0), 1) && near(s.flares[0].at(0.5f), 0.5f) && s.flares[0].at(1) == 0 && s.flares[0].at(5) == 0 && near(s.flares[0].at(20), 1) && s.flares[0].at(-1) == 0 && near(s.flares[0].colour[0], 4));
    for (size_t i = 0; i < s.bursts[0].points.size(); i += 4) assert(near(s.bursts[0].points[i + 1], 1000)); // (on the sheet, which lies 1 m up)
    other.flares[0].sheet.first = 30;
    RoomScene none;
    assert(!read_scene(files, other, none, why));
    // A floor of equal tiles without end: its mark counts, and says where the stage is only where the eye stands over it.
    other = h;
    other.repeats = 36000;
    RoomScene endless;
    assert(read_scene(files, other, endless, why) && !endless.marks.empty() && endless.marks[0].repeats == 36000);
    const float middle[3] = {36000, 0, 0}, over[3] = {20000, 1500, -17000}, beside[3] = {17000, 1500, 0};
    assert(endless.marks[0].here(middle, over) && !endless.marks[0].here(middle, beside) && RoomLight::Mark{}.here(middle, beside));
    // A colour that changes: its own burst without points, whose measure is the brightest glow that follows it; the others have a share.
    other = h;
    other.pulses = {{{0, 0, 7, 7}, {0.5f, 1, 0}}};
    other.glows = {{{0, 0, 0, 99}, {2, 2, 2}, 1}, {{0, 1, 0, 99}, {1, 1, 1}, 1}};
    RoomScene pulsing;
    assert(read_scene(files, other, pulsing, why) && pulsing.pulses.size() == 1 && pulsing.bursts.size() == 1 && pulsing.bursts[0].points.empty() && pulsing.pulses[0].known.indices == 5);
    for (const RoomScene::Material& m : pulsing.materials) assert(m.burst == 0 && near(m.throws[0], m.model == 0 ? 1.0f : 0.5f));
    float lit_now[3];
    pulsing.pulses[0].light(pulsing.pulses[0].start, lit_now);
    assert(near(lit_now[0], 2 * std::pow(0.5f, 2.2f)) && near(lit_now[1], 2) && lit_now[2] == 0);
    other.glows.clear();
    assert(!read_scene(files, other, none, why)); // (nothing shines in it)
    // Leaves drawn from one side, cloth, a lid and the ground under it. (What rays have to ask about is no solid triangle.)
    const uint32_t solid = s.room_solid;
    other = h;
    other.thin = {{0, 0, 0, 0}};
    other.thin_one_sided = {{0, 0, 5, 5}};
    other.cloth = {{0, 0, 0, 0}};
    other.lids = {{0, 0, 1, 1}};
    other.under_lids = {{0, 0, 6, 6}};
    assert(read_scene(files, other, s, why) && s.room_solid == solid - 2 - 26);
    assert(s.materials[0].mesh.flags == (RoomLight::kCloth | kHidden)); // (`thin` is for what is drawn from both sides alone)
    assert(s.materials[1].mesh.flags == (RoomLight::kLid | kHidden) && s.materials[5].mesh.flags == (RoomLight::kThin | kHidden) && s.materials[6].mesh.flags == (RoomLight::kUnderLid | kHidden));
    // Clear water: a surface, and what gathers light goes on under it.
    other = h;
    other.water = other.clear = {{0, 0, 3, 3}};
    assert(read_scene(files, other, s, why) && (s.materials[3].mesh.flags & (RoomLight::kWater | RoomLight::kClear)) == (RoomLight::kWater | RoomLight::kClear) && (s.materials[1].mesh.flags & RoomLight::kClear) == 0);
    other = h;
    assert(read_scene(files, other, s, why));

    // Under clouds: outdoors without a sun. The first lamp shines from a ball of its own, and nothing dark shines for being dark.
    assert(s.outdoors && s.sun && s.shown == 1 && s.curtains);
    other = h;
    other.sun.reset();
    other.bulbs = {9, 9, 0, 0};
    other.shown = 0.5f;
    other.eye = {6, 5000};
    other.curtains = false;
    assert(!read_scene(files, other, s, why) && !why.empty()); // (neither sun nor clouds nor bulbs)
    other.overcast = true;
    other.kinds = {{150, false, {{180, {3, 2, 1}}}}};
    assert(!read_scene(files, other, s, why)); // (and no lamp)
    other.lamps = {{0, {1, 5000, 2}, {0, -1, 0}}};
    assert(read_scene(files, other, s, why) && s.outdoors && !s.sun && s.lamps.size() == 1 && s.shown == 0.5f && !s.curtains);
    assert(s.eye.at(4999) == 6 && s.eye.at(5000) == 1 && RoomLight::Eye{}.at(-1e6f) == 1); // (open where the camera is lower than that)
    const RoomLight::Eye falling{4, 3000, 0.25f};
    assert(falling.at(2999) == 4 && falling.at(3000) == 0.25f);
    RoomLight::Seeing eye; // (from the first look on right; closes at once, opens slowly; two askings in a picture are one; after a pause right again)
    assert(eye.now(0.5f, 100, true) == 0.5f && std::abs(eye.now(5, 101, true) - 0.53f) < 1e-5f && std::abs(eye.now(5, 101, true) - 0.53f) < 1e-5f && eye.now(5, 141, true) > 4.9f);
    assert(eye.now(0.5f, 142, true) == 0.5f && eye.now(5, 143, true) < 0.6f && eye.now(5, 200, true) == 5);
    assert(eye.now(0.5f, 201, false) == 0.5f && eye.now(5, 202, false) == 5); // (at once where the stage does not ask for it)
    assert(s.bulbs.size() == 4 && near(s.bulbs[1], 5000) && near(s.bulbs[3], 150) && (s.materials[1].mesh.flags & RoomLight::kShines) == 0 && s.plain.size() == 1);
    // Lamp glass the title draws no brighter than a wall: brighter for us, all of a part; or one piece of it, the one that is there.
    other = h;
    other.lamp_parts = other.dull_lamps = {{0, 0, 0, 0}};
    other.lit = {{{0, 0, 4, 4}, {0, 1000, -8000}, 1.5f}, {{0, 0, 3, 3}, {0, 1000, -5500}, 9}}; // (nothing within 60 mm of the second)
    assert(read_scene(files, other, s, why));
    const auto colour_of = [&](uint32_t material, uint32_t vertex) { return s.vertices[first_of(material)->corner[0] + vertex].colour; };
    assert(near(colour_of(0, 0)[0], 1.4f) && near(colour_of(0, 0)[1], 0.7f) && near(colour_of(0, 0)[3], 1));
    assert(near(colour_of(4, 0)[1], 0.5f) && near(colour_of(4, 4)[0], 1.5f) && near(colour_of(4, 7)[2], 1.5f) && near(colour_of(3, 0)[0], 1) && near(colour_of(3, 4)[1], 0.5f));
    // Another sun, to choose it by.
    const Hand::Sun sun{90, 30, {2, 1, 0.5f}}, two = chosen_sun(sun, "10,20"), three = chosen_sun(sun, "10,20,0.5");
    assert(two.heading == 10 && two.height == 20 && two.light[0] == 2 && three.light[0] == 1 && three.light[2] == 0.25f);
    assert(chosen_sun(sun, nullptr).heading == 90 && chosen_sun(sun, "10").heading == 90 && chosen_sun(sun, "").height == 30);
}

} // namespace

int main() {
    outdoors();
    const std::vector<File> files = stage_files();
    const Hand h = hand();
    RoomScene s;
    std::string why;
    assert(read_scene(files, h, s, why));
    assert(s.room_solid == 2 && s.room_cut == 26 && s.glow_solid == 8 && s.glow_cut == 0 && s.materials.size() == 4);

    // The floor: 5 m along the parent's x, which the quarter turn makes -z, and 1 m up.
    const RoomScene::Vertex& v = s.vertices[0];
    assert(near(v.place[0], -1000) && near(v.place[1], 1000) && near(v.place[2], -4000));
    assert(near(v.normal[1], 1) && near(v.colour[1], 0.5f) && near(s.vertices[1].uv[1], 1));
    // Too small to know a stage by, every one: only the grating is a mark, with its own place and how the model stands.
    assert(s.marks.size() == 1 && s.marks[0].indices == 65 && near(s.marks[0].place[0], -1000) && near(s.marks[0].place[1], 0) && near(s.marks[0].place[2], -1000));
    const RoomLight::Mark& mark = s.marks[0];
    float there[3];
    for (int c = 0; c < 3; ++c) there[c] = mark.place[0] * mark.turned[0][c] + mark.place[1] * mark.turned[1][c] + mark.place[2] * mark.turned[2][c] + mark.at[c];
    assert(near(there[0], -1000) && near(there[1], 1000) && near(there[2], -4000));
    // What both of a stage's states show says where it stands, but not which state it is.
    {
        Hand both = hand();
        std::swap(both.marks, both.stands);
        both.unseen = {{0, 0, 0, 0}};
        RoomScene other;
        assert(mark.alone && read_scene(files, both, other, why) && other.marks.size() == 1 && !other.marks[0].alone && other.marks[0].indices == 65);
        assert((other.materials[0].mesh.flags & RoomLight::kUnseen) != 0 && (other.materials[1].mesh.flags & RoomLight::kUnseen) == 0);
    }
    // A part named by itself is a mark however small it is.
    {
        Hand named = hand();
        named.mark_parts = {{0, 1, 1, 1}};
        RoomScene other;
        assert(read_scene(files, named, other, why) && other.marks.size() == 2 && other.marks[0].alone && other.marks[1].alone);
        assert(other.marks[0].indices == 15 || other.marks[1].indices == 15);
        // (But not if another part begins at the same corner: that is no mark.)
        named.mark_parts = {{0, 0, 0, 0}};
        assert(read_scene(files, named, other, why) && other.marks.size() == 1 && other.marks[0].indices == 65);
    }
    // Each material as the title's own draw: its indices, its first vertex, where that stands.
    assert(s.drawn.size() == 4 && s.drawn[0].indices == 5 && s.drawn[1].indices == 65 && near(s.drawn[1].start[1], 0));
    for (int c = 0; c < 3; ++c) assert(near(s.drawn[1].at[c], there[c]));
    const RoomLight::Mesh& floor = s.materials[0].mesh;
    assert(floor.flags == 2u << RoomLight::kCullShift && floor.test == 7 && floor.picture == 0 && floor.picture_wrap == 6);
    assert(floor.mask == 0 && floor.bumps == -1 && near(floor.mirror, 1) && near(floor.mirror_turn, 0.5f));
    assert(near(floor.mirror_gain, 3) && near(floor.mirror_power, 2));
    assert(s.materials[1].cut_out && !s.materials[1].blended && s.materials[1].mesh.test == 6 && near(s.materials[1].mesh.limit, 128 / 255.0f));
    assert(s.materials[2].mesh.flags == (RoomLight::kSky | RoomLight::kShines | 2u << RoomLight::kCullShift));
    assert(s.materials[3].mesh.flags == (RoomLight::kLampPart | 2u << RoomLight::kCullShift));

    // What is added to the picture is no part of the room.
    assert(s.added.size() == 2 && s.added[0].indices == 5 && s.added[0].what == RoomLight::kPaintedBeam);
    assert(s.added[1].indices == 10 && s.added[1].what == RoomLight::kInTheAir);

    // Three bulbs, 3 m apart, and the lamps of the list.
    assert(s.bulbs.size() == 12 && s.lamps.size() == 2 && s.beams == std::vector<uint32_t>{1});
    float most = 0;
    for (size_t i = 0; i < 12; i += 4) most = std::max(most, s.bulbs[i]);
    assert(near(most, 6000));
    assert(near(s.lamps[1].way[1], -1) && near(s.lamps[1].cones, 2) && near(s.lamps[1].cone[0][0], std::cos(18 * 0.0174533f)));
    assert(near(s.lamps[0].cone[0][1], -2));

    assert(s.pictures.size() == 1 && s.pictures[0].width == 8 && s.pictures[0].pixels[0] == 255 && s.pictures[0].pixels[4 * 4] == 0);

    // Another version of the files, a missing texture, a missing list: no scene, and it says why.
    Hand other = h;
    other.triangles = 13;
    assert(!read_scene(files, other, s, why) && !why.empty());
    assert(!read_scene({files.data(), 3}, h, s, why) && !read_scene({files.data() + 1, 3}, h, s, why) && !read_scene({}, h, s, why));

    // A picture that is no blocks but plain texels, alpha first: a sky's. One of a kind we do not know: no scene.
    {
        std::vector<File> smooth(files.begin(), files.end());
        File& f = smooth.back();
        f[16 + 0x13] = 17, f[16 + 0x15] = 2, f[16 + 0x17] = 2;
        for (size_t i = 0; i < 16; ++i) f[f.size() - 16 + i] = static_cast<uint8_t>(i + 1);
        assert(read_scene(smooth, h, s, why));
        const auto is = [](const RoomLight::Picture& p) { return p.width == 2 && p.height == 2 && p.pixels.size() == 16 && p.pixels[0] == 2 && p.pixels[2] == 4 && p.pixels[3] == 1 && p.pixels[15] == 13; };
        assert(std::any_of(s.pictures.begin(), s.pictures.end(), is));
        f[16 + 0x13] = 5;
        assert(!read_scene(smooth, h, s, why));
    }

    // What keeps the title's look: known by its strip (none of fewer than 32), and marked for the shaders.
    other = h;
    other.far = {{0, 0, 0, 1}};
    other.loose = {{0, 1, 1}};
    assert(read_scene(files, other, s, why) && s.own_looks.size() == 1 && s.own_looks[0].indices == 65);
    assert((s.materials[0].mesh.flags & RoomLight::kFar) != 0 && (s.materials[1].mesh.flags & RoomLight::kFar) != 0 && (s.materials[2].mesh.flags & RoomLight::kFar) == 0);
    // Pieces that may break off, by strip and first vertex: every solid part of their models.
    assert(s.loose.size() == 2 && s.loose[0].indices == 5 && s.loose[1].indices == 15 && near(s.loose[1].place[0], -1000) && s.loose[0].strip != s.loose[1].strip);
    const uint8_t strip[4] = {0, 1, 0, 2}, another[4] = {0, 1, 0, 3};
    assert(RoomLight::strip_hash(strip, 2) != RoomLight::strip_hash(another, 2) && RoomLight::strip_hash(strip, 1) == RoomLight::strip_hash(another, 1));

    // Outdoors: the sun is the first lamp, far off, and stands for the bulbs; the sky's own picture; a card gives no light;
    // paint is known; and a field of tiles, each part of one look together.
    other = h;
    other.bulbs = {9, 9, 0, 0};
    other.sun = Hand::Sun{90, 30, {2, 1, 0.5f}};
    other.sky_picture = true;
    other.cards = {{0, 0, 0, 0}};
    other.painted = {{0, 0, 1, 1}};
    other.field = {{0, 0, 0}};
    other.field_period = 15000;
    other.triangles = 38; // (and the tile's solid part once more, for the light alone)
    assert(read_scene(files, other, s, why) && s.sun && s.sky_picture && s.lamps.size() == 3 && s.bulbs.size() == 64);
    const RoomLight::Lamp& sun = s.lamps[0];
    const float far = std::sqrt(sun.place[0] * sun.place[0] + sun.place[1] * sun.place[1] + sun.place[2] * sun.place[2]);
    assert(sun.place[0] > 0.86f * far && std::fabs(sun.place[1] - 0.5f * far) < 1e-3f * far && std::fabs(sun.place[2]) < 1e-3f * far && near(sun.way[1], -0.5f));
    assert(near(sun.colour[0][0] * 1e6f / (far * far) / 3.14159265f, 2)); // (as every lamp's light is worked out)
    for (size_t i = 0; i < 64; i += 4) assert(std::hypot(s.bulbs[i] - sun.place[0], s.bulbs[i + 1] - sun.place[1], s.bulbs[i + 2] - sun.place[2]) + s.bulbs[i + 3] < 1.001f * sun.radius);
    assert((s.materials[0].mesh.flags & (RoomLight::kFar | RoomLight::kShines)) == 0 && s.own_looks.empty());
    assert((s.materials[1].mesh.flags & RoomLight::kPainted) != 0 && s.painted.size() == 1 && s.painted[0].indices == 65);
    assert(s.field.tiles.size() == 1 && s.field.pieces.size() == 2 && s.field.draws.size() == 2 && s.field.draws[1].known.indices == 65 && s.field.draws[0].known.indices == 0); // (what is laid over is none of it)
    assert(s.field.pieces[0].count == 2 && s.field.pieces[1].first == 2 && s.field.pieces[1].count == 26 && s.field.pieces[1].test == 6);
    const RoomScene::Material& soil = s.materials.back();
    assert(soil.cut_out && soil.model == 0xFFFE && soil.mesh.flags == (RoomLight::kUnseen | RoomLight::kLid | 2u << RoomLight::kCullShift) && s.drawn.size() == s.materials.size() && near(s.vertices.back().normal[1], 1) && near(s.vertices.back().place[1], 1000) &&
           near(s.vertices.back().uv[0], 1));
    assert(near(s.field.tiles[0].world[3][2], -5000) && near(s.field.tiles[0].world[3][1], 1000) && s.field.vertices[1].corner == half(1.0f) << 16);
    // A tile whose parts are all too small to know again is ground all the same (its place is known without its draw); what
    // moves by itself is not to be had then.
    other.triangles = 0;
    other.field = {{0, 1, 1}};
    assert(read_scene(files, other, s, why) && s.field.tiles.size() == 1 && !s.field.tiles[0].moves);
    for (const auto& d : s.field.draws) assert(d.known.indices == 0);
    other.field.clear();
    other.movers = {{0, 1, 1}};
    assert(read_scene(files, other, s, why) && s.field.tiles.empty());

    // A train's windows: a row of bursts along its way, each lit by as much of the train as is before it, round after round.
    other.movers.clear();
    other.passings = {{{0, 1, 1}, {0, 0, 2}, -30000, -10000, 10000, 60000, 10, {-11000, 1800, 0}, 8000, 3, 1000, {2, 1, 0}}};
    assert(read_scene(files, other, s, why) && s.passings.size() == 1 && s.passings[0].cars.empty() && s.bursts.size() == 3 && s.passings[0].bursts == 3 && s.bursts[1].from == 1000); // (none of its cars is a mover: it is never seen)
    assert(std::find(s.unfound.begin(), s.unfound.end(), "passings 0/1: not in `movers`") != s.unfound.end());
    float middle_of = 0;
    for (size_t i = 0; i < s.bursts[1].points.size(); i += 4) middle_of += s.bursts[1].points[i + 2] * s.bursts[1].points[i + 3];
    assert(near(middle_of, 8000));
    const RoomLight::Passing& train = s.passings[0];
    assert(train.share(0, 0) == 0 && near(train.share(0, 10000), 0.5f) && near(train.share(0, 14000), 1) && near(train.share(1, 18000), 0.5f) && train.share(0, 40000) == 0 && train.share(0, 60000) == 0);
    assert(near(train.gone(5000, 1), 15000) && near(train.gone(5000, 10), 5000) && train.share(0, -1) == 0);
    // Where it is once its cars are out of sight; and that nothing of it stays when it is not there.
    {
        using cafe::gpu::PassedBy;
        using cafe::gpu::ShownMeshes;
        assert(near(train.beside[0], -11000) && near(train.beside[1], 1800) && near(train.beside[2], 0));
        ShownMeshes::View to{{0, 1800, 8000}, {0, 0, -1}, {0, 1, 0}, {1, 0, 0}, 1, 0.5f, 10}, away = to; // (from the platform to the track)
        away.back[0] = -1;
        PassedBy by;
        assert(by.at(train, 3) < 0 && train.share(0, by.at(train, 3)) == 0);
        by.seen(10000, 5);
        assert(near(by.at(train, 5.4), 14000) && near(by.at(train, 4.9), 9000)); // (an extra frame: a little before)
        by.set_back(4); // a new round
        assert(near(by.at(train, 1.4), 14000));
        assert(PassedBy::in_sight(train, to, 20000) && !PassedBy::in_sight(train, away, 20000) && !PassedBy::in_sight(train, to, 60000) && !PassedBy::in_sight(train, to, 0));
        for (int i = 0; i < 100; ++i) by.missed(train, away, 2);
        assert(by.at(train, 2) > 0); // (nobody looked)
        by.missed(train, to, 2), by.missed(train, to, 2);
        by.seen(20000, 2);
        by.missed(train, to, 2), by.missed(train, to, 2);
        assert(by.at(train, 2) > 0);
        by.missed(train, to, 2);
        assert(by.at(train, 2) < 0); // looked for three times, not there
        by.seen(20000, 2);
        by.forget();
        assert(by.at(train, 2) < 0);
    }

    // A mark that the stage has at another place as well is none, as long as there is a surer one; if all that a list names
    // is of that kind, it is said.
    {
        Square tile, wall;
        tile.squares = 13, wall.squares = 15;
        const std::string list = "0,0,a.nud,0,1,b.nud,";
        const std::vector<File> floor = {File(list.begin(), list.end()), pack("NUD ", {model({tile}), model({tile, wall})}), pack("ALOB", {placements()}), textures()};
        Hand of = h;
        of.sky.clear(), of.lamp_parts.clear();
        of.sun = Hand::Sun{90, 30, {2, 1, 0.5f}};
        of.triangles = 0;
        of.marks = {{0, 1, 1}};
        of.stands = {{0, 0, 0}};
        assert(read_scene(floor, of, s, why) && s.marks.size() == 1 && s.marks[0].indices == 75);
        assert(s.unfound == std::vector<std::string>{"stands 0/0: no sure mark, all of it is drawn at another place as well"});
        of.stands.clear();
        assert(read_scene(floor, of, s, why) && s.marks.size() == 1 && s.unfound.empty());
        of.marks = {{0, 0, 0}};
        assert(read_scene(floor, of, s, why) && s.marks.size() == 1 && s.unfound.size() == 1); // (better than none)
    }

    // A part whose whole face is a lamp throws what the list says, the others what their picture has; a lamp that stands for
    // a share of it has no spot of its own; and of the pieces that break off some say that something is gone.
    other = h;
    other.glows = {{{0, 0, 0, 0}, {0.5f, 0.6f, 0.7f}}};
    other.loose = {{0, 1, 1}, {0, 2, 2}};
    other.torn = {{0, 1, 1}};
    assert(read_scene(files, other, s, why));
    size_t throwing = 0;
    for (const auto& m : s.materials) throwing += near(m.throws[0], 0.5f) && near(m.throws[2], 0.7f);
    assert(throwing == 1 && std::any_of(s.loose.begin(), s.loose.end(), [](const auto& l) { return l.torn; }));
    const float with_spot = s.lamps[0].cone[0][2];
    for (Hand::Kind& k : other.kinds) k.flush = true;
    assert(read_scene(files, other, s, why) && with_spot == 0 && s.lamps[0].cone[0][2] == 1);

    // A beam's length and strength go with its lamp; without them it is as ever.
    other = h;
    other.kinds[1].reaches = 9000, other.kinds[1].haze = 0.5f;
    assert(read_scene(files, h, s, why) && s.lamps[1].cone[0][3] == 0 && s.lamps[1].cone[1][3] == 0);
    assert(read_scene(files, other, s, why) && s.lamps[1].cone[0][3] == 9000 && s.lamps[1].cone[1][3] == 0.5f && s.lamps[0].cone[0][3] == 0);

    // What is seen from one side has its normals there, however its file has them; what is seen from both keeps them.
    {
        Square good, bad, both;
        bad.inside_out = both.inside_out = true, both.cull = 0;
        std::vector<File> turned = files;
        turned[1] = pack("NUD ", {model({good, bad, both, Square{}}), model({Square{}, Square{}}), model({Square{}})});
        Hand t{};
        t.models = {{0, 0, 0}};
        t.marks = {{0, 0, 0}};
        t.overcast = true;
        t.kinds = {{100, false, {{180, {1, 1, 1}}}}};
        t.lamps = {{0, {0, 5000, 0}, {0, -1, 0}}};
        t.air = h.air;
        assert(read_scene(turned, t, s, why) || !why.empty());
        assert(s.vertices.size() >= 12);
        const float up = s.vertices[0].normal[1];
        assert(std::fabs(up) > 0.9f && s.vertices[4].normal[1] == up && s.vertices[8].normal[1] == -up);
    }

    // Damaged files never read outside themselves and never give an index that leads out of its table.
    uint32_t dice = 1;
    int read = 0;
    for (int round = 0; round < 3000; ++round) {
        std::vector<File> bad = files;
        for (int k = 0; k < 3; ++k) {
            dice = dice * 1664525 + 1013904223;
            File& f = bad[dice >> 28 & 3];
            if ((dice >> 24 & 15) == 0) f.resize(f.size() * (dice & 255) / 256);
            else if (!f.empty()) f[(dice >> 4) % f.size()] = uint8_t(dice >> 16);
        }
        if (!read_scene(bad, h, s, why)) continue;
        ++read;
        for (const auto& t : s.triangles) {
            assert(t.material < s.materials.size());
            for (const uint32_t c : t.corner) assert(c < s.vertices.size());
        }
        for (const auto& m : s.materials) assert(m.mesh.picture < int32_t(s.pictures.size()) && m.mesh.mask < int32_t(s.pictures.size()));
    }
    assert(read > 100); // (most bytes do no harm)
    // Every stage's own files, and what only looks like it.
    std::vector<uint32_t> entries;
    for (const Hand* one : all_hands()) {
        entries.push_back(one->first_entry);
        entries.insert(entries.end(), one->twins.begin(), one->twins.end());
        assert((one->sun || !one->lamps.empty()) && !one->marks.empty() && !one->models.empty() && one->triangles != 0);
    }
    std::sort(entries.begin(), entries.end());
    assert(entries.size() >= 10 && std::adjacent_find(entries.begin(), entries.end()) == entries.end());
    // Each is one stage of the title's by number, and no two are the same.
    std::vector<const Hand*> numbered;
    for (uint32_t n = 0; n < 60; ++n) {
        if (const Hand* one = hand_of(n)) numbered.push_back(one);
    }
    std::sort(numbered.begin(), numbered.end());
    assert(numbered.size() == all_hands().size() && std::adjacent_find(numbered.begin(), numbered.end()) == numbered.end());
    assert(hand_of(40) == &bar() && hand_of(46) == &tulip());
    assert(hand_of(32) == nullptr && hand_of(111) == nullptr && hand_of(0xFFFFFFFF) == nullptr); // (the main menu, none)
    // The lists by hand for the bar, whole and broken, hold together.
    assert(bar().broken != nullptr && bar().broken->broken == nullptr);
    for (const Hand* one : {&bar(), bar().broken}) {
        size_t beams = 0;
        for (const Hand::Lamp& l : one->lamps) {
            assert(l.kind < one->kinds.size());
            beams += one->kinds[l.kind].beam;
        }
        for (const Hand::Kind& k : one->kinds) assert(!k.rings.empty() && k.rings.size() <= 4);
        assert(one->kinds[one->lamps[0].kind].radius >= 999 && one->lamps.size() <= 64 && beams <= 8);
        // (A mark of one is shown in no other.)
        for (const Hand::Models& a : one->marks) {
            for (const Hand::Models& b : (one == &bar() ? bar().broken : &bar())->marks) assert(a.pack != b.pack || a.last < b.first || b.last < a.first);
        }
    }
}
