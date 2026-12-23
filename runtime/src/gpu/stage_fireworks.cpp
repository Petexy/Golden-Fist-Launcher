#include "gpu/stage_fireworks.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <string_view>

namespace cafe::gpu::fireworks {
namespace {

// Big-endian reads that stay inside the file: past its end they give 0 and
// set `bad`.
struct Reader {
    std::span<const uint8_t> data;
    mutable bool bad = false;

    bool holds(uint64_t at, uint64_t size) const {
        if (at <= data.size() && size <= data.size() - at) return true;
        bad = true;
        return false;
    }
    uint32_t u8(uint64_t at) const { return holds(at, 1) ? data[at] : 0; }
    uint32_t u16(uint64_t at) const { return holds(at, 2) ? uint32_t{data[at]} << 8 | data[at + 1] : 0; }
    uint32_t u32(uint64_t at) const { return u16(at) << 16 | u16(at + 2); }
    float f32(uint64_t at) const {
        const float f = std::bit_cast<float>(u32(at));
        if (std::isfinite(f)) return f;
        bad = true;
        return 0;
    }
    float f16(uint64_t at) const {
        const uint32_t h = u16(at), exponent = h >> 10 & 31, fraction = h & 1023;
        if (exponent == 31) {
            bad = true;
            return 0;
        }
        const float f = exponent == 0 ? std::ldexp(float(fraction), -24)
                                      : std::ldexp(float(1024 + fraction), int(exponent) - 25);
        return h & 0x8000 ? -f : f;
    }
    bool tag(uint64_t at, std::string_view t) const {
        return at + t.size() <= data.size() && std::memcmp(data.data() + at, t.data(), t.size()) == 0;
    }
    std::string text(uint64_t at) const {
        std::string s;
        while (at < data.size() && data[at] != 0 && s.size() < 200) s += char(data[at++]);
        return s;
    }
    size_t find(std::string_view t, size_t from) const {
        const std::string_view all(reinterpret_cast<const char*>(data.data()), data.size());
        return all.find(t, from);
    }
};

// ---------------------------------------------------------------- textures

struct Texture {
    uint32_t width = 0, height = 0;
    std::vector<std::array<float, 4>> pixels;
    std::array<float, 4> sample(float u, float v) const; // bilinear, repeating
};

std::array<float, 4> Texture::sample(float u, float v) const {
    const auto axis = [](float c, uint32_t size, uint32_t& a, uint32_t& b) {
        const float x = (c - std::floor(c)) * float(size) - 0.5f, low = std::floor(x);
        const int32_t i = int32_t(low);
        a = uint32_t(i + int32_t(size)) % size;
        b = (a + 1) % size;
        return x - low;
    };
    uint32_t x0, x1, y0, y1;
    const float fx = axis(u, width, x0, x1), fy = axis(v, height, y0, y1);
    std::array<float, 4> out;
    for (int c = 0; c < 4; ++c) {
        const float top = std::lerp(pixels[y0 * width + x0][c], pixels[y0 * width + x1][c], fx);
        const float low = std::lerp(pixels[y1 * width + x0][c], pixels[y1 * width + x1][c], fx);
        out[c] = std::lerp(top, low, fy);
    }
    return out;
}

// The first level of a BC1 or BC3 texture (the strips are BC1).
bool decode(const Reader& r, uint64_t at, uint32_t format, uint32_t width, uint32_t height, Texture& t) {
    const uint32_t block = format == 0 ? 8 : 16;
    if (width == 0 || height == 0 || width > 4096 || height > 4096) return false;
    const uint64_t across = (width + 3) / 4, down = (height + 3) / 4;
    if (!r.holds(at, across * down * block)) return false;
    t.width = width;
    t.height = height;
    t.pixels.assign(size_t{width} * height, {});
    const auto le16 = [&](uint64_t p) { return uint32_t{r.data[p]} | uint32_t{r.data[p + 1]} << 8; };
    for (uint64_t by = 0; by < down; ++by) {
        for (uint64_t bx = 0; bx < across; ++bx, at += block) {
            float alpha[8];
            uint64_t alpha_bits = 0;
            if (format != 0) {
                const uint32_t a0 = r.data[at], a1 = r.data[at + 1];
                for (int i = 0; i < 8; ++i) {
                    const float a = i == 0 ? float(a0) : i == 1 ? float(a1)
                                    : a0 > a1 ? float((8 - i) * a0 + (i - 1) * a1) / 7
                                    : i < 6   ? float((6 - i) * a0 + (i - 1) * a1) / 5
                                    : i == 6  ? 0.0f : 255.0f;
                    alpha[i] = a / 255;
                }
                for (int i = 0; i < 6; ++i) alpha_bits |= uint64_t{r.data[at + 2 + i]} << (8 * i);
            }
            const uint64_t p = at + block - 8;
            const uint32_t c0 = le16(p), c1 = le16(p + 2);
            const uint32_t bits = le16(p + 4) | le16(p + 6) << 16;
            std::array<float, 4> colour[4];
            for (int i = 0; i < 2; ++i) {
                const uint32_t c = i ? c1 : c0;
                colour[i] = {float(c >> 11) / 31, float(c >> 5 & 63) / 63, float(c & 31) / 31, 1};
            }
            const bool four = format != 0 || c0 > c1;
            for (int k = 0; k < 4; ++k) {
                colour[2][k] = four ? (2 * colour[0][k] + colour[1][k]) / 3 : (colour[0][k] + colour[1][k]) / 2;
                colour[3][k] = four ? (colour[0][k] + 2 * colour[1][k]) / 3 : 0;
            }
            for (uint32_t i = 0; i < 16; ++i) {
                const uint64_t x = bx * 4 + i % 4, y = by * 4 + i / 4;
                if (x >= width || y >= height) continue;
                auto& out = t.pixels[y * width + x];
                out = colour[bits >> (2 * i) & 3];
                if (format != 0) out[3] = alpha[alpha_bits >> (3 * i) & 7];
            }
        }
    }
    return true;
}

// The texture with a number, from whichever of the stage's texture packs
// holds it.
bool find_texture(std::span<const std::vector<uint8_t>> entries, uint32_t id, Texture& t) {
    for (const auto& e : entries) {
        const Reader r{e};
        for (size_t pack = r.find("NTP3", 0); pack != std::string_view::npos; pack = r.find("NTP3", pack + 4)) {
            uint64_t at = pack + 16;
            for (uint32_t n = r.u16(pack + 6); n != 0 && r.holds(at, 48); --n) {
                const uint32_t total = r.u32(at), header = r.u16(at + 12);
                const size_t name = r.find("GIDX", at + 48);
                if (total < 48 || header < 48) break;
                if (name < at + header && r.u32(name + 8) == id) {
                    const uint32_t format = r.u8(at + 0x13);
                    return format <= 2 && format != 1 &&
                           decode(r, at + header, format, r.u16(at + 0x14), r.u16(at + 0x16), t);
                }
                at += total;
            }
        }
    }
    return false;
}

// ------------------------------------------------------------------- meshes

struct Vertex {
    Vec3 place{};
    std::array<float, 4> colour{};
    std::array<float, 2> uv[2]{};
};
struct Part { // one draw
    std::vector<Vertex> vertices;
    std::vector<std::array<uint32_t, 3>> triangles;
    std::array<float, 2> scroll{};
    uint32_t textures[2]{};
    uint32_t texture_count = 0;
};

constexpr uint32_t kMostVertices = 1u << 16;
constexpr uint32_t kSpots = 6000;    // places looked at on one part
constexpr double kMomentsASecond = 60; // half as many lose the flicker of the quickest strip

// A model whose every polygon is added to the picture and slides with the
// clock: that is what the title's fireworks are made of. Any other: none.
std::vector<Part> sliding_parts(const Reader& r, uint64_t at) {
    std::vector<Part> parts;
    const uint64_t indices = at + r.u32(at + 16) + 0x30, vertices = indices + r.u32(at + 20);
    const uint64_t names = vertices + r.u32(at + 24) + r.u32(at + 28);
    const uint32_t meshes = r.u16(at + 10);
    if (meshes == 0 || meshes > 256) return {};
    for (uint32_t m = 0; m < meshes && !r.bad; ++m) {
        const uint64_t mesh = at + 0x30 + 48 * uint64_t{m};
        const uint32_t count = r.u16(mesh + 42);
        const uint64_t first = at + r.u32(mesh + 44);
        for (uint32_t k = 0; k < count && !r.bad; ++k) {
            const uint64_t p = first + 48 * uint64_t{k};
            const uint64_t material = r.u32(p + 16);
            const uint32_t vertex_type = r.u8(p + 14), uv_type = r.u8(p + 15), sets = uv_type >> 4;
            if (material == 0) return {};
            Part part;
            uint64_t q = at + material;
            part.texture_count = r.u16(q + 10);
            const uint32_t source = r.u16(q + 8), target = r.u16(q + 12);
            if ((target & 0xFF) != 2 || (source & 0xF) != 1) return {}; // not added to the picture
            if (part.texture_count == 0 || part.texture_count > 2 || sets == 0 || sets > 4) return {};
            q += 32;
            for (uint32_t i = 0; i < part.texture_count; ++i, q += 24) part.textures[i] = r.u32(q);
            for (int i = 0; i < 64 && !r.bad; ++i) { // its named numbers
                const uint32_t size = r.u32(q);
                if (r.u8(q + 11) >= 2 && r.text(names + r.u32(q + 4)) == "NU_vScrollPrm") {
                    part.scroll = {r.f32(q + 16), r.f32(q + 20)};
                }
                if (size == 0) break;
                q += size;
            }
            if (part.scroll[0] == 0 && part.scroll[1] == 0) return {};
            // Unskinned, position and half-float normal, half-float colour
            // and coordinates.
            if (vertex_type != 6 || (uv_type & 0xF) != 4) return {};
            const uint32_t stride = 20 + 8 + 4 * sets, total = r.u16(p + 12);
            const uint64_t v = vertices + r.u32(p + 4);
            if (!r.holds(v, uint64_t{total} * stride)) return {};
            for (uint32_t i = 0; i < total; ++i) {
                const uint64_t a = v + uint64_t{i} * stride;
                Vertex x;
                for (int c = 0; c < 3; ++c) x.place[c] = r.f32(a + 4 * c);
                for (int c = 0; c < 4; ++c) x.colour[c] = r.f16(a + 20 + 2 * c);
                for (uint32_t s = 0; s < 2; ++s) {
                    const uint32_t set = std::min(s, sets - 1);
                    x.uv[s] = {r.f16(a + 28 + 4 * set), r.f16(a + 30 + 4 * set)};
                }
                part.vertices.push_back(x);
            }
            const uint64_t strip = indices + r.u32(p);
            const uint32_t length = r.u16(p + 32);
            uint32_t start = 0; // of the strip under way: 0xFFFF begins the next
            for (uint32_t i = 0; i < length; ++i) {
                if (r.u16(strip + 2 * uint64_t{i}) == 0xFFFF) {
                    start = i + 1;
                } else if (i >= start + 2) {
                    std::array<uint32_t, 3> t{r.u16(strip + 2 * uint64_t{i - 2}), r.u16(strip + 2 * uint64_t{i - 1}),
                                              r.u16(strip + 2 * uint64_t{i})};
                    if ((i - start) & 1) std::swap(t[0], t[1]);
                    if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
                    if (std::max({t[0], t[1], t[2]}) >= total) return {};
                    part.triangles.push_back(t);
                }
            }
            if (part.triangles.empty() || total > kMostVertices) return {};
            parts.push_back(std::move(part));
        }
    }
    return r.bad ? std::vector<Part>{} : parts;
}

// ---------------------------------------------------------------- placement

struct Matrix { // rows: x, y, z, place (row vectors)
    float m[4][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 0, 0}};
};

// Where the stage's placement list puts a model, and its scale wave.
struct Placement {
    Matrix matrix;
    Wave wave;
};

std::optional<Placement> placement(const Reader& r, uint64_t list, const std::string& model) {
    const uint64_t base = list + r.u32(list + 56), names = list + r.u32(list + 104);
    const uint32_t count = r.u8(list + 124);
    for (uint32_t e = 0; e < count && !r.bad; ++e) {
        const uint64_t record = base + 88 * uint64_t{e};
        if (r.text(names + r.u32(record + 52)) != model) continue;
        const uint64_t node = list + r.u32(record + 24);
        const auto first_key = [&](uint32_t track, float otherwise) {
            Vec3 v{otherwise, otherwise, otherwise};
            if (r.u16(node + track + 4) != 0) {
                const uint64_t key = node + r.u32(node + track);
                for (int c = 0; c < 3; ++c) v[c] = r.f32(key + 4 + 4 * c);
            }
            return v;
        };
        const Vec3 place = first_key(64, 0), turn = first_key(88, 0), size = first_key(112, 1);
        Placement p;
        for (int axis = 0; axis < 3; ++axis) { // x, then y, then z
            const float c = std::cos(turn[axis]), s = std::sin(turn[axis]);
            const int a = (axis + 1) % 3, b = (axis + 2) % 3;
            for (int i = 0; i < 3; ++i) {
                float* row = p.matrix.m[i];
                const float x = row[a], y = row[b];
                row[a] = x * c - y * s;
                row[b] = x * s + y * c;
            }
        }
        for (int i = 0; i < 3; ++i) {
            for (int c = 0; c < 3; ++c) p.matrix.m[i][c] *= size[i];
        }
        for (int c = 0; c < 3; ++c) p.matrix.m[3][c] = place[c];
        const Wave wave{r.f32(node + 640), r.f32(node + 648), r.f32(node + 704), r.f32(node + 712)};
        if (wave.period > 0 && wave.low > 0 && wave.high >= wave.low && wave.high < 100) p.wave = wave;
        return p;
    }
    return std::nullopt;
}

// A stage's list of its model files, "pack,number,name,...": the names in
// one pack's order.
std::vector<std::string> model_names(const Reader& r, uint32_t pack) {
    std::vector<std::string> out;
    std::string field;
    std::vector<std::string> fields;
    for (const uint8_t c : r.data) {
        if (c == ',') {
            fields.push_back(std::move(field));
            field.clear();
        } else if (c >= ' ' && c < 127) {
            field += char(c);
        } else if (c != '\r' && c != '\n' && c != 0) {
            return {};
        }
    }
    if (!field.empty()) fields.push_back(std::move(field));
    for (size_t i = 0; i + 2 < fields.size(); i += 3) {
        if (fields[i] == std::to_string(pack) && fields[i + 1] == std::to_string(out.size())) out.push_back(fields[i + 2]);
    }
    return out;
}

Vec3 minus(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

// What is seen of a part from the fight: points spread over its front.
struct Spot {
    Vec3 place{}; // from the burst's origin
    float area = 0; // square metres it shows
    std::array<float, 4> colour{};
    std::array<float, 2> uv[2]{};
};

void spread(const Part& part, const Matrix& m, const Vec3& from, uint32_t wanted, std::vector<Spot>& out) {
    struct Seen {
        float area;
        const std::array<uint32_t, 3>* corners;
        Vec3 place[3];
    };
    std::vector<Seen> seen;
    float all = 0;
    for (const auto& t : part.triangles) {
        Seen s{0, &t, {}};
        for (int i = 0; i < 3; ++i) {
            const Vec3& v = part.vertices[t[i]].place;
            for (int c = 0; c < 3; ++c) s.place[i][c] = v[0] * m.m[0][c] + v[1] * m.m[1][c] + v[2] * m.m[2][c];
        }
        const Vec3 normal = cross(minus(s.place[1], s.place[0]), minus(s.place[2], s.place[0]));
        Vec3 to{};
        for (int c = 0; c < 3; ++c) to[c] = from[c] - m.m[3][c] - (s.place[0][c] + s.place[1][c] + s.place[2][c]) / 3;
        s.area = dot(normal, to) / std::sqrt(std::max(dot(to, to), 1.0f)) * 0.5e-6f;
        if (!(s.area > 0)) continue; // (its back: the title leaves it out)
        all += s.area;
        seen.push_back(s);
    }
    for (const Seen& s : seen) {
        const uint32_t n = std::clamp(uint32_t(s.area / all * float(wanted) + 0.5f), 4u, wanted);
        for (uint32_t i = 0; i < n; ++i) {
            // (an even spread over the triangle, the same each time)
            float a = (float(i) + 0.5f) / float(n), b = float(std::fmod(0.5 + i * 0.6180339887498949, 1.0));
            a = std::sqrt(a);
            const float w[3] = {1 - a, a * (1 - b), a * b};
            Spot x;
            x.area = s.area / float(n);
            for (int k = 0; k < 3; ++k) {
                const Vertex& v = part.vertices[(*s.corners)[k]];
                for (int c = 0; c < 3; ++c) x.place[c] += w[k] * s.place[k][c];
                for (int c = 0; c < 4; ++c) x.colour[c] += w[k] * v.colour[c];
                for (int u = 0; u < 2; ++u) {
                    for (int c = 0; c < 2; ++c) x.uv[u][c] += w[k] * v.uv[u][c];
                }
            }
            // (vertex colours below 0 are the title's way to end a part softly)
            if (x.colour[3] > 0 && std::max({x.colour[0], x.colour[1], x.colour[2]}) > 0) out.push_back(x);
        }
    }
}

// What the title's two pixel programs for these parts add to the picture:
// colour x texture (x twice the second one, which then slides), darkened by
// the scene's exposure of one half, x alpha.
Vec3 shown(const Spot& s, const Part& part, const Texture& first, const Texture& sliding, double clock) {
    const float du = float(std::fmod(part.scroll[0] * clock, 1.0)), dv = float(std::fmod(part.scroll[1] * clock, 1.0));
    std::array<float, 4> t;
    if (part.texture_count == 1) {
        t = first.sample(s.uv[0][0] + du, s.uv[0][1] + dv);
    } else {
        t = first.sample(s.uv[0][0], s.uv[0][1]);
        const auto second = sliding.sample(s.uv[1][0] + du, s.uv[1][1] + dv);
        for (int c = 0; c < 3; ++c) t[c] *= 2 * second[c];
    }
    const float alpha = std::clamp(s.colour[3] * t[3], 0.0f, 1.0f);
    Vec3 out;
    for (int c = 0; c < 3; ++c) out[c] = std::clamp(s.colour[c] * t[c] * 0.5f, 0.0f, 1.0f) * alpha;
    return out;
}

} // namespace

float Wave::at(double frame) const {
    if (!(period > 0)) return 1;
    double turn = std::fmod((frame + double(offset)) / double(period), 1.0);
    if (turn < 0) turn += 1;
    return std::lerp(low, high, float(turn < 0.5 ? 2 * turn : 2 - 2 * turn));
}

double StageFrames::step(double clock, uint32_t fight_frame) {
    if (!std::isfinite(clock)) return frames_;
    const bool back = clock < clock_;
    if (!started_ || fight_frame < fight_frame_ || (back && fight_frame == 0)) {
        started_ = true;
        frames_ = kBeforeClock + clock * 60;
    } else {
        frames_ += back ? 1 : (clock - clock_) * 60; // (the clock set back: one frame on)
    }
    clock_ = clock;
    fight_frame_ = fight_frame;
    if (fight_frame != 0) frames_ = std::max(frames_, double(fight_frame) + kBeforeFight);
    return frames_;
}

std::optional<Show> Show::read(std::span<const std::vector<uint8_t>> entries, const Vec3& from) {
    // The list of model files, and the packs of models and of placements,
    // which go in step.
    const std::vector<uint8_t>* list = nullptr;
    std::vector<const std::vector<uint8_t>*> models, places;
    for (const auto& e : entries) {
        const Reader r{e};
        if (r.tag(0, "PCTB")) {
            if (r.tag(12, "ALOB")) places.push_back(&e);
            else if (r.find("NDP3", 0) != std::string_view::npos) models.push_back(&e);
        } else if (!list && e.size() > 8 && r.tag(0, "0,0,")) {
            list = &e;
        }
    }
    if (!list) return std::nullopt;
    Show show;
    show.from_ = from;
    std::map<uint32_t, Texture> textures;
    for (size_t pack = 0; pack < models.size() && pack < places.size(); ++pack) {
        const Reader r{*models[pack]}, where{*places[pack]};
        const auto names = model_names(Reader{*list}, uint32_t(pack));
        size_t number = 0;
        for (size_t at = r.find("NDP3", 0); at != std::string_view::npos; ++number) {
            const uint32_t size = r.u32(at + 4);
            const auto parts = sliding_parts(Reader{r.data}, at);
            at = r.find("NDP3", at + std::max(size, 4u));
            if (parts.empty() || number >= names.size()) continue;
            std::optional<Placement> put;
            for (size_t l = where.find("OELA", 0); l != std::string_view::npos && !put; l = where.find("OELA", l + 4)) {
                put = placement(where, l, names[number]);
            }
            if (!put || where.bad) continue;
            // A burst begins with its cloud, the part of two textures.
            for (size_t first = 0; first < parts.size();) {
                size_t last = first + 1;
                while (last < parts.size() && parts[last].texture_count == 1) ++last;
                Burst burst;
                burst.wave = put->wave;
                for (int c = 0; c < 3; ++c) burst.origin[c] = put->matrix.m[3][c];
                float slowest = 0;
                for (size_t i = first; i < last; ++i) {
                    const float speed = std::max(std::fabs(parts[i].scroll[0]), std::fabs(parts[i].scroll[1]));
                    if (slowest == 0 || speed < slowest) slowest = speed;
                }
                burst.period = 1.0 / double(slowest);
                const size_t frames = size_t(std::ceil(burst.period * kMomentsASecond));
                bool whole = burst.period < 120;
                burst.moments.assign(whole ? frames + 1 : 0, {});
                std::vector<float> spot_light;
                std::vector<Vec3> spot_place;
                std::vector<float> second(burst.moments.size());
                for (size_t i = first; i < last && whole; ++i) {
                    const Part& part = parts[i];
                    const Texture* tex[2] = {};
                    for (uint32_t t = 0; t < part.texture_count; ++t) {
                        auto [it, fresh] = textures.try_emplace(part.textures[t]);
                        if (fresh) find_texture(entries, part.textures[t], it->second);
                        tex[t] = &it->second;
                        whole = whole && !it->second.pixels.empty();
                    }
                    if (!whole) break;
                    const Texture none;
                    const Texture* const pair[2] = {tex[0], tex[1] ? tex[1] : &none};
                    std::vector<Spot> spots;
                    spread(part, put->matrix, from, kSpots, spots);
                    const size_t before = spot_light.size();
                    spot_light.resize(before + spots.size());
                    for (const Spot& s : spots) spot_place.push_back(s.place);
                    for (size_t f = 0; f < burst.moments.size(); ++f) {
                        Moment& m = burst.moments[f];
                        for (size_t s = 0; s < spots.size(); ++s) {
                            const Vec3 c = shown(spots[s], part, *pair[0], *pair[1], double(f) * burst.period / double(frames));
                            const float light = (c[0] + c[1] + c[2]) * spots[s].area;
                            if (!(light > 0)) continue;
                            for (int k = 0; k < 3; ++k) {
                                m.power[k] += c[k] * spots[s].area;
                                m.middle[k] += spots[s].place[k] * light;
                            }
                            second[f] += dot(spots[s].place, spots[s].place) * light;
                            spot_light[before + s] += light;
                        }
                    }
                }
                first = last;
                if (!whole) continue;
                for (size_t f = 0; f < burst.moments.size(); ++f) {
                    Moment& m = burst.moments[f];
                    const float sum = m.power[0] + m.power[1] + m.power[2];
                    if (!(sum > 0)) continue;
                    for (float& c : m.middle) c /= sum;
                    m.radius = std::sqrt(std::max(second[f] / sum - dot(m.middle, m.middle), 0.0f));
                    burst.peak = std::max(burst.peak, sum);
                }
                if (!(burst.peak > 0)) continue;
                // The points for its layer: one for each 1/256 of its light.
                float sum = 0, done = 0;
                for (const float l : spot_light) sum += l;
                constexpr int kPoints = 256;
                size_t s = 0;
                for (int i = 0; i < kPoints && s < spot_light.size(); ++i) {
                    const float want = (float(i) + 0.5f) / kPoints * sum;
                    while (s + 1 < spot_light.size() && done + spot_light[s] < want) done += spot_light[s++];
                    Point p{{}, 1.0f / kPoints};
                    for (int c = 0; c < 3; ++c) p.place[c] = burst.origin[c] + spot_place[s][c];
                    burst.points.push_back(p);
                }
                show.bursts_.push_back(std::move(burst));
            }
        }
    }
    if (show.bursts_.empty()) return std::nullopt;
    return show;
}

void Show::at(double clock, double stage_frames, float strength, std::vector<Light>& out) const {
    out.clear();
    if (!std::isfinite(clock) || !std::isfinite(stage_frames) || !(strength > 0)) return;
    for (uint32_t b = 0; b < bursts_.size(); ++b) {
        const Burst& burst = bursts_[b];
        const size_t frames = burst.moments.size() - 1;
        double turn = std::fmod(clock / burst.period, 1.0);
        if (turn < 0) turn += 1;
        const double at = turn * double(frames);
        const size_t f = std::min(size_t(at), frames - 1);
        const float part = float(at - double(f));
        const Moment &a = burst.moments[f], &z = burst.moments[f + 1];
        Vec3 power;
        for (int c = 0; c < 3; ++c) power[c] = std::lerp(a.power[c], z.power[c], part);
        if (power[0] + power[1] + power[2] <= kDark * burst.peak) continue;
        const float grown = burst.wave.at(stage_frames);
        Light l;
        l.burst = b;
        for (int c = 0; c < 3; ++c) l.place[c] = burst.origin[c] + grown * std::lerp(a.middle[c], z.middle[c], part);
        l.radius = grown * std::lerp(a.radius, z.radius, part);
        const Vec3 way = minus(l.place, from_);
        const float far = std::max(std::sqrt(dot(way, way)), 1.0f);
        for (int c = 0; c < 3; ++c) {
            l.direction[c] = way[c] / far;
            l.colour[c] = strength * power[c] * grown * grown / (far * far * 1e-6f);
        }
        out.push_back(l);
    }
}

} // namespace cafe::gpu::fireworks
