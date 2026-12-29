// The fighters' intros as the traced light has them (gpu/studio.h): made-up walls.

#include "gpu/studio.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <string>

using namespace cafe::gpu;

namespace {

// A half of the wall as the title draws it: two triangles, its picture from (u0, v0) at the lower left to (u1, v1).
void square(studio::Corner (&six)[6], float left, float bottom, float size, float z, float u0, float v0, float u1, float v1) {
    const int at[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
    for (int i = 0; i < 6; ++i) {
        six[i] = {{left + size * static_cast<float>(at[i][0]), bottom + size * static_cast<float>(at[i][1]), z}, {0.5f, 0.5f, 0.5f}, {at[i][0] ? u1 : u0, at[i][1] ? v1 : v0}};
    }
}

void halves() {
    studio::Corner six[6];
    studio::Half h;
    square(six, -4000, -100, 4000, -6000, 0.25f, 0.5f, 0.125f, 0.25f);
    assert(studio::half_of(six, h));
    assert(h.left == -4000 && h.right == 0 && h.bottom == -100 && h.top == 3900 && h.z == -6000);
    assert(h.u[0] == 0.25f && h.u[1] == 0.125f && h.v[0] == 0.5f && h.v[1] == 0.25f && h.colour[2] == 0.5f);
    six[4].place[2] = -5000; // (leans)
    assert(!studio::half_of(six, h));
    square(six, 0, 0, 40, 0, 0, 1, 1, 0); // (a fighter's own little effect)
    assert(!studio::half_of(six, h));
    square(six, 0, 0, 4000, 0, 0, 1, 1, 0);
    six[3].uv[0] = 0.5f; // (its picture is not straight on it)
    assert(!studio::half_of(six, h));
    square(six, 0, 0, 4000, 0, 0, 1, 1, 0);
    six[0].place[1] = std::nanf("");
    assert(!studio::half_of(six, h));
}

// A sheet of 64 x 32 texels: its left half red, its right half white below and black above (as the wall has it).
studio::Sheet sheet() {
    studio::Sheet s{64, 32, std::vector<uint8_t>(16 * 8 * 8)};
    for (size_t y = 0; y < 8; ++y) {
        for (size_t x = 0; x < 16; ++x) {
            const uint16_t c = x < 8 ? 0xF800 : y >= 4 ? 0xFFFF : 0;
            uint8_t* const b = &s.blocks[(y * 16 + x) * 8];
            b[0] = b[2] = static_cast<uint8_t>(c);
            b[1] = b[3] = static_cast<uint8_t>(c >> 8);
        }
    }
    return s;
}

studio::Wall wall(float z) {
    const studio::Sheet s = sheet();
    studio::Corner six[6];
    studio::Half h[2];
    studio::HalfLight light[2];
    const float times[3] = {2, 2, 2}, power[3] = {1.4f, 1.4f, 1.4f};
    square(six, 0, -100, 4000, z, 0, 1, 0.5f, 0); // (the right one first)
    assert(studio::half_of(six, h[0]));
    square(six, -4000, -100, 4000, z, 1, 1, 0.5f, 0);
    assert(studio::half_of(six, h[1]));
    for (int i = 0; i < 2; ++i) studio::half_light(s, h[i], times, power, light[i]);
    studio::Wall w;
    assert(studio::wall_of(h, light, w));
    assert(w.left == -4000 && w.right == 4000 && w.bottom == -100 && w.top == 3900 && w.z == z);
    h[1].z -= 1000;
    assert(!studio::wall_of(h, light, w));
    return w;
}

void pictures() {
    const studio::Wall w = wall(-6000);
    // The left half: white below, black above; the right one: red.
    assert(w.light[0][0][0] > 2 && w.light[0][0][2] > 2 && w.light[7][0][0] == 0 && w.light[3][7][1] > 2 && w.light[4][7][1] == 0);
    assert(w.light[0][8][0] > 2 && w.light[7][15][0] > 2 && w.light[7][15][1] == 0 && w.light[0][8][2] == 0);
    // Half its colour is much less light, and a sheet that is not there gives none.
    studio::Corner six[6];
    studio::Half h;
    square(six, 0, 0, 4000, 0, 0, 1, 0.5f, 0);
    assert(studio::half_of(six, h));
    studio::HalfLight light;
    const float one[3] = {1, 1, 1}, power[3] = {1.4f, 1.4f, 1.4f};
    studio::half_light(sheet(), h, one, power, light);
    assert(light[0][0][0] > 0.1f && light[0][0][0] < w.light[0][8][0] / 5);
    studio::half_light({64, 32, {}}, h, one, power, light);
    assert(light[0][0][0] == 0);
}

void tables(const studio::Light& light, studio::Light::Tables& t) {
    float at[3];
    light.place(at);
    light.tables(at, t);
}

void lights() {
    std::string why;
    const RoomLight room = studio::room();
    assert(room.sound(why));
    assert(room.lamps.size() == studio::kLamps && room.bulbs.size() == studio::kBulbs * 4 && room.triangles.size() == studio::kTriangles);

    studio::Light light;
    static studio::Light::Tables t;
    light.step();
    tables(light, t); // (before the wall was seen: the two in front, and nothing behind)
    assert(t.lamps[0].colour[0][0] > 0 && t.lamps[1].colour[0][0] > 0 && t.lamps[2].colour[0][0] == 0 && t.rim[1][0] == 0);
    assert(t.lamps[0].place[2] > 0 && t.lamps[0].way[2] < 0 && t.lamps[0].way[1] < 0);
    float at[3];
    light.place(at);
    assert(at[0] == 0 && at[1] == 900 && at[2] == -6000);
    for (const auto& l : t.lamps) assert(std::isfinite(l.colour[0][0]) && std::isfinite(l.place[0]) && l.radius > 0);

    studio::Wall dark = wall(-6000);
    for (auto& row : dark.light) {
        for (auto& cell : row) cell[0] = cell[1] = cell[2] = 0;
    }
    light.see(wall(-6000)); // (the first one is there at once)
    tables(light, t);
    const float bright = t.rim[2][0];
    light.see(dark);
    light.step();
    tables(light, t);
    assert(bright > 1 && t.rim[2][0] > 0.5f * bright && t.rim[2][0] < 0.9f * bright); // (softly)
    light.see(wall(-6000));
    for (int i = 0; i < 30; ++i) light.step();
    tables(light, t);
    assert(std::fabs(t.rim[2][0] - bright) < 0.01f * bright);
    light.place(at);
    assert(std::fabs(at[0]) < 1 && std::fabs(at[1] - 900) < 1 && std::fabs(at[2] + 6000) < 1);
    // (Red on the right; the left white below: its lamp is there. All of them stand in the wall and look at him.)
    assert(t.lamps[4].colour[0][0] > 0 && t.lamps[4].colour[0][1] < 0.01f * t.lamps[4].colour[0][0]);
    assert(t.lamps[2].colour[0][2] > 100 * t.lamps[5].colour[0][2] && t.lamps[2].place[0] < -2000 && t.lamps[4].place[0] > 2000);
    for (uint32_t i = 2; i < studio::kLamps; ++i) assert(std::fabs(t.lamps[i].place[2]) < 1 && t.lamps[i].way[2] == 1 && t.lamps[i].colour[0][0] <= 3000);
    assert(t.triangles[0].colour != t.triangles[studio::kTriangles - 1].colour);
    assert(t.rim[0][0] == -4000 && t.rim[0][1] == -100 && t.rim[0][3] == 8000 && t.rim[1][3] == 4000);

    // A wall twice as large and farther off: seen from him the room is the same one.
    studio::Wall w = wall(-6000);
    w.left = -8000, w.right = 8000, w.bottom = 1300 - 2800, w.top = w.bottom + 8000, w.z = 800 - 2 * 6800;
    light.see(w);
    light.place(at);
    assert(std::fabs(at[0]) < 1 && std::fabs(at[1] - 900) < 1 && std::fabs(at[2] + 6000) < 1);

    light.forget();
    tables(light, t);
    assert(t.rim[1][0] == 0 && t.lamps[2].colour[0][0] == 0 && t.lamps[0].colour[0][0] > 0);
}

// The select screen's fighters: a key light over the middle, each side its own colour, mirrored; and the wall is not there.
void stand() {
    studio::Light light;
    static studio::Light::Tables t, before;
    tables(light, before);
    light.stand(true);
    light.see(wall(-6000)); // (an intro's, a moment ago)
    light.forget();
    tables(light, t);
    float at[3];
    light.place(at);
    assert(at[0] == 0 && at[1] == 900 && at[2] == -6000);
    const auto& key = t.lamps[studio::kStandKey];
    assert(key.place[0] == 0 && key.place[1] + at[1] > 2500 && key.way[1] < 0 && key.way[2] < 0 && key.colour[0][0] > 0);
    float middle[3] = {};
    for (const auto& b : t.bulbs) {
        for (int c = 0; c < 3; ++c) middle[c] += b[c] / studio::kBulbs;
    }
    for (int c = 0; c < 3; ++c) assert(std::fabs(middle[c] - key.place[c]) < 1);
    const auto &red = t.lamps[studio::kStandRed], &blue = t.lamps[studio::kStandBlue];
    assert(red.place[0] == -blue.place[0] && red.place[2] == blue.place[2] && red.way[0] == -blue.way[0]);
    assert(red.colour[0][0] > 2 * red.colour[0][2] && blue.colour[0][2] > 2 * blue.colour[0][0]);
    // (Each edge on its own side alone; and as much light on the largest fighter, far behind, as on the ones in front.)
    assert((t.seen[studio::kStandRed][1] & 0xFF00FF00) == 0 && (t.seen[studio::kStandBlue][1] & 0x00FF00FF) == 0);
    for (int i = 0; i < studio::kStandLamps; ++i) {
        const auto& l = t.lamps[i];
        float gets[2];
        for (int z = 0; z < 2; ++z) {
            const float d[3] = {l.place[0], l.place[1] + at[1] - studio::Light::kChest, l.place[2] + at[2] - (z ? 0 : studio::Light::kBehind)};
            const uint32_t share = std::max(t.seen[i][z] & 0xFF, t.seen[i][z] >> 8 & 0xFF);
            gets[z] = l.colour[0][1] * static_cast<float>(share) / (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        }
        assert(std::fabs(gets[0] / gets[1] - 1) < 0.03f);
    }
    for (const auto& l : t.lamps) assert(std::isfinite(l.colour[0][0]) && std::isfinite(l.place[0]) && l.radius > 0 && l.cones == 1);
    assert(t.rim[2][0] > 2 * t.rim[2][2] && t.rim[2 + studio::kAcross - 1][2] > 2 * t.rim[2 + studio::kAcross - 1][0]);
    light.stand(false);
    light.forget();
    tables(light, t);
    assert(std::memcmp(&t, &before, sizeof(t)) == 0); // (the intros' as it was)
}

} // namespace

int main() {
    stand();
    halves();
    pictures();
    lights();
}
