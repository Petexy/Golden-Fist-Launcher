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
    uint32_t bits = Material::kVertexLight, source = 0, target = 0, test = 0;
    std::vector<uint32_t> textures{7};
    std::array<float, 4> shape{}, mirror{};
    float scroll = 0;
    uint32_t squares = 1; // side by side, 3 m apart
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
        put16(b, m + 18, 0x405);
        for (const uint32_t t : s.textures) {
            const size_t q = b.size();
            zeros(b, q + 24);
            put32(b, q, t), b[q + 12] = 1, b[q + 13] = 3;
        }
        const std::array<float, 4> numbers[3] = {s.shape, s.mirror, {s.scroll, 0, 0, 0}};
        for (int k = 0; k < 3; ++k) {
            u32(b, k < 2 ? 32 : 0), u32(b, words[size_t(k)]), u32(b, 4), u32(b, 0);
            for (const float v : numbers[k]) f32(b, v);
        }
        put32(b, p, uint32_t(indices.size())), put32(b, p + 4, uint32_t(vertices.size()));
        put16(b, p + 12, 4 * s.squares), b[p + 14] = 6, b[p + 15] = 0x14;
        put16(b, p + 32, 5 * s.squares);
        for (uint32_t q = 0; q < s.squares; ++q) {
            for (uint32_t k = 0; k < 4; ++k) u16(indices, 4 * q + k);
            u16(indices, 0xFFFF);
            for (int k = 0; k < 4; ++k) {
                f32(vertices, (k < 2 ? -1000.0f : 1000.0f) + 3000.0f * float(q)), f32(vertices, 0), f32(vertices, k & 1 ? 1000.0f : -1000.0f);
                for (const float n : {0.0f, 1.0f, 0.0f, 0.0f}) u16(vertices, half(n));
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

File textures() { // number 7: 8 x 4, its left half white, the right black
    File b;
    letters(b, "NTP3");
    u16(b, 0x100), u16(b, 1);
    zeros(b, 16);
    u32(b, 0x50 + 16), u32(b, 0), u32(b, 16), u16(b, 0x50), u16(b, 0), u8(b, 0), u8(b, 1), u8(b, 0), u8(b, 0), u16(b, 8), u16(b, 4);
    zeros(b, 16 + 0x40);
    letters(b, "GIDX");
    u32(b, 16), u32(b, 7), u32(b, 0);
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

} // namespace

int main() {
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
    assert(soil.mesh.flags == (RoomLight::kUnseen | 2u << RoomLight::kCullShift) && s.drawn.size() == s.materials.size() && near(s.vertices.back().normal[1], 1) && near(s.vertices.back().place[1], 1000) &&
           near(s.vertices.back().uv[0], 1));
    assert(near(s.field.tiles[0].world[3][2], -5000) && near(s.field.tiles[0].world[3][1], 1000) && s.field.vertices[1].corner == half(1.0f) << 16);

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
    assert(entries.size() >= 4 && std::adjacent_find(entries.begin(), entries.end()) == entries.end());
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
