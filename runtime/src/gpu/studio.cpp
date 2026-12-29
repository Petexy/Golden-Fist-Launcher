#include "gpu/studio.h"

#include "gpu/stage_files.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace cafe::gpu::studio {
namespace {

constexpr float kPi = 3.14159265f;
constexpr float kSize = 8000, kLow = -1000; // the title's wall: its width (its height is half of that), its lower edge from its place
constexpr float kHead = 1300, kStands = 800; // where a fighter stands: his chest's height, how far towards the camera
// On the screen the wall is not what its picture says: the black grid of its LEDs lets .61 of it through, the glow over
// them and the picture's own bloom add a third, and all of the scene is doubled at the end (what is lit is halved before).
constexpr float kOnScreen = 1.66f;
// Between the walls lies a factor of sixty. The eye would open before a dark one and close before a bright one: so half
// of that (as a power) is left, round one of the brighter ones.
constexpr float kMiddle = 0.16f, kDark = 0.004f;
constexpr float kSoft = 0.3f; // how much of a change is there after one picture

float bright(const float c[3]) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }

uint32_t packed(const float c[3]) { // RGB9E5
    const float top = std::clamp(std::max({c[0], c[1], c[2]}), 1.6e-5f, 65000.0f);
    int e = std::max(-16, static_cast<int>(std::floor(std::log2(top)))) + 16;
    if (static_cast<uint32_t>(top / std::exp2(static_cast<float>(e - 24)) + 0.5f) == 512) ++e;
    const float step = std::exp2(static_cast<float>(e - 24));
    uint32_t w = static_cast<uint32_t>(e) << 27;
    for (int i = 0; i < 3; ++i) w |= std::min(static_cast<uint32_t>(std::max(c[i], 0.0f) / step + 0.5f), 511u) << (9 * i);
    return w;
}

} // namespace

bool half_of(const Corner* six, Half& h) {
    h = {};
    float low[2], high[2];
    for (int c = 0; c < 2; ++c) {
        low[c] = high[c] = six[0].place[c];
        for (int i = 1; i < 6; ++i) low[c] = std::min(low[c], six[i].place[c]), high[c] = std::max(high[c], six[i].place[c]);
    }
    const float wide = high[0] - low[0];
    if (!(wide > 1000 && wide < 40000) || !(std::fabs(high[1] - low[1] - wide) < 0.01f * wide)) return false;
    h.left = low[0], h.right = high[0], h.bottom = low[1], h.top = high[1], h.z = six[0].place[2];
    std::copy(six[0].colour, six[0].colour + 3, h.colour);
    bool have[2][2] = {};
    for (int i = 0; i < 6; ++i) {
        const Corner& k = six[i];
        const bool right = k.place[0] > (low[0] + high[0]) / 2, up = k.place[1] > (low[1] + high[1]) / 2;
        for (const float n : k.colour) {
            if (!(n >= 0 && n < 100)) return false;
        }
        if (!(std::fabs(k.uv[0]) < 64 && std::fabs(k.uv[1]) < 64) || !(std::fabs(k.place[2] - h.z) < 1)) return false;
        if (std::min(std::fabs(k.place[0] - low[0]), std::fabs(k.place[0] - high[0])) > 1 || std::min(std::fabs(k.place[1] - low[1]), std::fabs(k.place[1] - high[1])) > 1) return false;
        if (have[0][right] && std::fabs(h.u[right] - k.uv[0]) > 1e-4f) return false;
        if (have[1][up] && std::fabs(h.v[up] - k.uv[1]) > 1e-4f) return false;
        h.u[right] = k.uv[0], h.v[up] = k.uv[1];
        have[0][right] = have[1][up] = true;
    }
    return have[0][0] && have[0][1] && have[1][0] && have[1][1];
}

void half_light(const Sheet& sheet, const Half& half, const float times[3], const float power[3], HalfLight& out) {
    std::memset(out, 0, sizeof(out));
    const uint32_t across = (sheet.width + 3) / 4, down = (sheet.height + 3) / 4;
    if (across == 0 || down == 0 || sheet.blocks.size() < size_t{across} * down * 8) return;
    float gives[3][256];
    for (int c = 0; c < 3; ++c) {
        for (int i = 0; i < 256; ++i) {
            gives[c][i] = std::min(std::pow(kOnScreen * std::pow(std::clamp(half.colour[c] * times[c], 0.0f, 100.0f) * static_cast<float>(i) / 255, std::clamp(power[c], 0.1f, 10.0f)), 2.2f), 8.0f);
        }
    }
    // (The blocks between two of its coordinates; a sheet repeats.)
    const auto blocks = [](float a, float b, uint32_t all) {
        const float from = std::min(a, b) * static_cast<float>(all), to = std::max(a, b) * static_cast<float>(all);
        const int first = static_cast<int>(std::floor(from + 0.01f));
        return std::pair{first, std::clamp(static_cast<int>(std::ceil(to - 0.01f)), first + 1, first + 256)};
    };
    for (uint32_t y = 0; y < kUp; ++y) {
        const auto at = [](const float (&v)[2], uint32_t i, uint32_t of) { return v[0] + (v[1] - v[0]) * static_cast<float>(i) / static_cast<float>(of); };
        const auto [top, bottom] = blocks(at(half.v, y, kUp), at(half.v, y + 1, kUp), down);
        for (uint32_t x = 0; x < kHalf; ++x) {
            const auto [left, right] = blocks(at(half.u, x, kHalf), at(half.u, x + 1, kHalf), across);
            double sum[3] = {};
            for (int j = top; j < bottom; ++j) {
                for (int i = left; i < right; ++i) {
                    const auto within = [](int n, uint32_t of) { return static_cast<size_t>((n % static_cast<int>(of) + static_cast<int>(of)) % static_cast<int>(of)); };
                    stage::Block texels;
                    stage::decode_block(&sheet.blocks[(within(j, down) * across + within(i, across)) * 8], 0, texels);
                    for (const auto& t : texels) {
                        for (int c = 0; c < 3; ++c) sum[c] += gives[c][static_cast<int>(std::clamp(t[static_cast<size_t>(c)], 0.0f, 1.0f) * 255 + 0.5f)];
                    }
                }
            }
            const double texels = 16.0 * (bottom - top) * (right - left);
            for (int c = 0; c < 3; ++c) out[y][x][c] = static_cast<float>(sum[c] / texels);
        }
    }
}

bool wall_of(const Half (&halves)[2], const HalfLight (&light)[2], Wall& wall) {
    const int left = halves[0].left < halves[1].left ? 0 : 1;
    const Half &a = halves[left], &b = halves[1 - left];
    const float near = 0.01f * (a.right - a.left);
    if (!(std::fabs(a.right - b.left) < near && std::fabs(a.bottom - b.bottom) < near && std::fabs(a.top - b.top) < near && std::fabs(a.z - b.z) < 10)) return false;
    wall.left = a.left, wall.right = b.right, wall.bottom = a.bottom, wall.top = a.top, wall.z = a.z;
    for (uint32_t y = 0; y < kUp; ++y) {
        for (uint32_t x = 0; x < kAcross; ++x) {
            const HalfLight& h = light[x < kHalf ? left : 1 - left];
            std::copy(h[y][x % kHalf], h[y][x % kHalf] + 3, wall.light[y][x]);
        }
    }
    return true;
}

void Light::see(const Wall& wall) {
    std::memcpy(wanted_, wall.light, sizeof(wanted_));
    Wall now = wall;
    if (seen_) std::memcpy(now.light, wall_.light, sizeof(now.light));
    wall_ = now;
    seen_ = true;
}

void Light::step() {
    for (uint32_t y = 0; y < kUp; ++y) {
        for (uint32_t x = 0; x < kAcross; ++x) {
            for (int c = 0; c < 3; ++c) wall_.light[y][x][c] += (wanted_[y][x][c] - wall_.light[y][x][c]) * kSoft;
        }
    }
}

void Light::place(float out[3]) const {
    const float own[3] = {(wall_.left + wall_.right) / 2, wall_.bottom + (wall_.top - wall_.bottom) / 4, wall_.z};
    const float usual[3] = {0, 900, -6000}, scale = seen_ ? (wall_.right - wall_.left) / kSize : 1, eye[3] = {0, kHead, kStands};
    for (int c = 0; c < 3; ++c) out[c] = seen_ ? eye[c] + (own[c] - eye[c]) / scale : usual[c];
}

// The select screen: a key lamp over the middle that both teams share, so that each fighter has his light from where the other
// team stands; on their outer sides, low behind them, a lamp in the team's colour; and the dark room behind them glows
// faintly in the same two colours, which edges and metal catch.
void Light::stand_tables(const float at[3], Tables& out) const {
    for (uint32_t i = 0; i < kLamps; ++i) {
        RoomLight::Lamp& l = out.lamps[i];
        l.way[1] = -1, l.cones = 1, l.radius = 1;
        if (i >= kStandLamps) continue;
        const StandLamp& s = kStand[i];
        const auto squares = [&](float x, float y, float z) {
            const float d[3] = {x - s.place[0], y - s.place[1], z - s.place[2]};
            return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        };
        const float far = std::sqrt(squares(s.at[0], s.at[1], s.at[2]));
        // (A giant stands metres behind the others: what a lamp loses on the way there its shares give back.)
        const float ways[2] = {squares(0, kChest, kBehind), squares(0, kChest, 0)}, most = std::max(ways[0], ways[1]);
        for (int c = 0; c < 3; ++c) {
            l.place[c] = s.place[c] - at[c];
            l.way[c] = (s.at[c] - s.place[c]) / far;
            l.colour[0][c] = s.tint[c] * s.gives * kPi * most / 1e6f;
        }
        l.radius = s.radius;
        l.cone[0][0] = 0.8f, l.cone[0][1] = 0.4f;
        const auto part = [](float f) { return static_cast<uint32_t>(std::clamp(f, 0.0f, 1.0f) * 255 + 0.5f); };
        for (int z = 0; z < 2; ++z) out.seen[i][z] = (part(s.left * ways[z] / most) | part(s.right * ways[z] / most) << 8) * 0x10001u;
    }
    // (The key's bulbs: a soft box that looks where it looks.)
    const RoomLight::Lamp& key = out.lamps[kStandKey];
    const float over[3] = {0, -key.way[2], key.way[1]};
    constexpr uint32_t kOrder[kBulbs] = {0, 1, 10, 11, 2, 3, 8, 9, 5, 4, 15, 14, 7, 6, 13, 12};
    for (uint32_t i = 0; i < kBulbs; ++i) {
        const float right = 220 * (static_cast<float>(kOrder[i] % 4) - 1.5f), up = 220 * (static_cast<float>(kOrder[i] / 4) - 1.5f);
        for (int c = 0; c < 3; ++c) out.bulbs[i][c] = key.place[c] + up * over[c] + (c == 0 ? right : 0);
        out.bulbs[i][3] = 115;
    }

    constexpr float kRed[3] = {0.08f, 0.009f, 0.013f}, kBlue[3] = {0.009f, 0.022f, 0.095f};
    constexpr float kLeft = -4000, kBottom = -100, kZ = -6000;
    const auto glow = [&](uint32_t x, uint32_t y, float* c) {
        const float side = 2 * (static_cast<float>(x) + 0.5f) / kAcross - 1, s = std::min(std::fabs(side) / 0.4f, 1.0f);
        const float part = s * s * (3 - 2 * s) * (1 - 0.6f * static_cast<float>(y) / kUp);
        for (int i = 0; i < 3; ++i) c[i] = (side < 0 ? kRed : kBlue)[i] * part;
    };
    const RoomLight blank = room();
    std::copy(blank.triangles.begin(), blank.triangles.end(), out.triangles);
    for (uint32_t i = 0; i < kTriangles; ++i) {
        float c[3];
        glow(i / 2 % kAcross, i / 2 / kAcross, c);
        for (float& n : c) n = std::pow(n, 1 / 2.2f);
        out.triangles[i].colour = packed(c);
    }
    const float first[2][4] = {{kLeft, kBottom, kZ, kSize}, {strength_.rim, strength_.slant, strength_.rough, kSize / 2}};
    std::memcpy(out.rim, first, sizeof(first));
    for (uint32_t i = 0; i < kAcross * kUp; ++i) glow(i % kAcross, i / kAcross, out.rim[2 + i]);

    // From all around: a little, in each side's colour.
    for (uint32_t p = 0; p < 8; ++p) {
        constexpr float kAround[2][3] = {{0.050f, 0.034f, 0.040f}, {0.032f, 0.036f, 0.054f}};
        for (int c = 0; c < 3; ++c) out.air[p * 36 + static_cast<uint32_t>(c)] = kAround[p & 1][c] / 0.282095f;
        out.air[p * 36 + 3] = 1;
    }
}

void Light::tables(const float at[3], Tables& out) const {
    out = {};
    if (stand_) return stand_tables(at, out);
    const float scale = seen_ ? (wall_.right - wall_.left) / kSize : 1;
    float all[3] = {};
    for (const auto& row : wall_.light) {
        for (const auto& cell : row) {
            for (int c = 0; c < 3; ++c) all[c] += cell[c] / (kAcross * kUp);
        }
    }
    const float even = std::sqrt(kMiddle / std::max(bright(all), kDark));

    // The two in front: where the title has them (its rays come from there), the first a good deal higher: a head
    // throws its shadow on the neck then, not on the wall. A giant's stand as much farther off.
    const auto lamp = [&](RoomLight::Lamp& l, const float (&from)[3], float gives, const float (&tint)[3], float radius) {
        const float middle[3] = {0, kHead * scale, kStands};
        float far = 0;
        for (int c = 0; c < 3; ++c) far += from[c] * from[c];
        far = std::sqrt(far);
        for (int c = 0; c < 3; ++c) {
            l.place[c] = middle[c] + from[c] * scale - at[c];
            l.way[c] = -from[c] / far;
            l.colour[0][c] = tint[c] * gives * kPi * far * far * scale * scale / 1e6f;
        }
        l.radius = radius * scale;
        l.cones = 1;
        l.cone[0][0] = 0.85f, l.cone[0][1] = 0.55f;
    };
    lamp(out.lamps[0], {-3000, 2100, 3900}, strength_.key, {1.02f, 1, 0.95f}, 600);
    lamp(out.lamps[1], {3500, -300, 2600}, strength_.fill, {0.97f, 0.99f, 1.06f}, 500);
    // (The first is a soft box, a good metre wide: sixteen bulbs side by side. Every other one alone covers it too.)
    constexpr uint32_t kOrder[kBulbs] = {0, 1, 10, 11, 2, 3, 8, 9, 5, 4, 15, 14, 7, 6, 13, 12};
    for (uint32_t i = 0; i < kBulbs; ++i) {
        const float right = 330 * scale * (static_cast<float>(kOrder[i] % 4) - 1.5f), up = 330 * scale * (static_cast<float>(kOrder[i] / 4) - 1.5f);
        constexpr float side[3] = {0.793f, 0, 0.61f}, over[3] = {0.239f, 0.92f, -0.311f}; // (it looks at him)
        for (int c = 0; c < 3; ++c) out.bulbs[i][c] = out.lamps[0].place[c] + right * side[c] + up * over[c];
        out.bulbs[i][3] = 170 * scale;
    }

    // The wall: six lamps, three beside each other in two rows, each where its part shines most.
    constexpr uint32_t kColumns = 3, kRows = 2;
    const float cell[2] = {(wall_.right - wall_.left) / kAcross, (wall_.top - wall_.bottom) / kUp};
    for (uint32_t k = 0; k < kColumns * kRows; ++k) {
        RoomLight::Lamp& l = out.lamps[2 + k];
        const uint32_t column = k % kColumns, row = k / kColumns;
        float sum[3] = {}, middle[2] = {}, weight = 0;
        for (uint32_t y = row * kUp / kRows; y < (row + 1) * kUp / kRows; ++y) {
            for (uint32_t x = column * kAcross / kColumns; x < (column + 1) * kAcross / kColumns; ++x) {
                const float* const c = wall_.light[y][x];
                const float w = bright(c) + 1e-4f;
                for (int i = 0; i < 3; ++i) sum[i] += c[i];
                middle[0] += w * (static_cast<float>(x) + 0.5f), middle[1] += w * (static_cast<float>(y) + 0.5f);
                weight += w;
            }
        }
        const float place[3] = {wall_.left + middle[0] / weight * cell[0], wall_.bottom + middle[1] / weight * cell[1], wall_.z};
        const float area = cell[0] * cell[1] / 1e6f;
        for (int i = 0; i < 3; ++i) {
            l.place[i] = (seen_ ? place[i] : 0) - (seen_ ? at[i] : 0);
            l.colour[0][i] = std::min(sum[i] * even * strength_.wall * area, 3000.0f);
        }
        l.way[2] = 1;
        l.radius = 1100 * scale;
        l.cones = 1;
        l.cone[0][0] = 1, l.cone[0][2] = 1; // (a mirror sees the wall itself)
    }

    // The mirrors': each cell in the colour the screen has there (as the title's scene has it: half of that).
    const RoomLight blank = room();
    std::copy(blank.triangles.begin(), blank.triangles.end(), out.triangles);
    for (uint32_t i = 0; i < kTriangles; ++i) {
        const float* const c = wall_.light[i / 2 / kAcross][i / 2 % kAcross];
        float shown[3];
        for (int k = 0; k < 3; ++k) shown[k] = std::pow(std::max(c[k], 0.0f), 1 / 2.2f);
        out.triangles[i].colour = packed(shown);
    }

    // What comes back from the dark, from everywhere.
    for (uint32_t p = 0; p < 8; ++p) {
        for (int c = 0; c < 3; ++c) out.air[p * 36 + static_cast<uint32_t>(c)] = std::min(all[c] * even * strength_.around, 1.0f) / 0.282095f;
        out.air[p * 36 + 3] = 1;
    }

    // The rim: the cells a little blurred (a surface that is not polished mixes its neighbours).
    const float first[2][4] = {{wall_.left, wall_.bottom, wall_.z, seen_ ? wall_.right - wall_.left : 1}, {seen_ ? strength_.rim * even : 0, strength_.slant, strength_.rough, seen_ ? wall_.top - wall_.bottom : 1}};
    std::memcpy(out.rim, first, sizeof(first));
    for (int y = 0; y < static_cast<int>(kUp); ++y) {
        for (int x = 0; x < static_cast<int>(kAcross); ++x) {
            float weight = 0, sum[3] = {};
            for (int j = std::max(y - 2, 0); j <= std::min(y + 2, static_cast<int>(kUp) - 1); ++j) {
                for (int i = std::max(x - 2, 0); i <= std::min(x + 2, static_cast<int>(kAcross) - 1); ++i) {
                    const float w = std::exp(-0.35f * static_cast<float>((i - x) * (i - x) + (j - y) * (j - y)));
                    for (int c = 0; c < 3; ++c) sum[c] += w * wall_.light[j][i][c];
                    weight += w;
                }
            }
            for (int c = 0; c < 3; ++c) out.rim[2 + y * static_cast<int>(kAcross) + x][c] = sum[c] / weight;
        }
    }
}

RoomLight room() {
    RoomLight r;
    for (uint32_t y = 0; y <= kUp; ++y) {
        for (uint32_t x = 0; x <= kAcross; ++x) {
            RoomLight::Vertex v{};
            v.place[0] = kSize * (static_cast<float>(x) / kAcross - 0.5f);
            v.place[1] = kLow + kSize / 2 * static_cast<float>(y) / kUp;
            v.normal[2] = v.tangent[0] = v.across[1] = 1;
            std::fill(v.colour, v.colour + 4, 1.0f);
            r.vertices.push_back(v);
        }
    }
    for (uint32_t i = 0; i < kTriangles; ++i) {
        const uint32_t x = i / 2 % kAcross, y = i / 2 / kAcross, row = kAcross + 1, a = y * row + x;
        RoomLight::Triangle t{};
        const uint32_t corners[2][3] = {{a, a + 1, a + row}, {a + 1, a + row + 1, a + row}};
        std::copy(corners[i & 1], corners[i & 1] + 3, t.corner);
        t.lamps[0] = t.lamps[1] = ~0u;
        r.triangles.push_back(t);
    }
    RoomLight::Mesh m{};
    m.flags = RoomLight::kShines;
    m.test = 7;
    m.glow = 1;
    m.picture = m.bumps = m.mask = -1;
    r.meshes = {m};
    RoomLight::Lamp l{};
    l.cones = 1;
    r.lamps.assign(kLamps, l);
    r.bulbs.assign(kBulbs * 4, 0.0f);
    r.rest = {0};
    r.seen[0] = r.seen[1] = {0};
    r.grid[0] = r.grid[1] = r.grid[2] = 2;
    const float low[3] = {-8000, -4000, -4000}, step[3] = {16000, 16000, 24000};
    std::copy(low, low + 3, r.grid_at);
    std::copy(step, step + 3, r.grid_step);
    r.air.assign(8 * 36, 0.0f);
    for (int p = 0; p < 8; ++p) r.air[static_cast<size_t>(p) * 36 + 3] = 1;
    for (int p = 0; p < 8; ++p) r.air_lamps.insert(r.air_lamps.end(), {0x03020100u, 0x07060504u});
    r.air_seen.assign(8 * 16, ~0u);
    r.pictures = {{1, 1, {255, 255, 255, 255}}};
    // (The first lamp leads everywhere: where another took its place there was an edge across a cheek. The wall has its rim.)
    r.shown = 1 / 2.2f;
    r.look.hue = 0.6f;
    return r;
}

} // namespace cafe::gpu::studio
