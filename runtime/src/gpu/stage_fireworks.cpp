#include "gpu/stage_fireworks.h"

#include "gpu/stage_files.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>
#include <map>

namespace cafe::gpu::fireworks {
struct Texture {
    uint32_t width = 0, height = 0;
    std::vector<std::array<float, 4>> pixels;
    std::array<float, 4> sample(float u, float v) const; // bilinear, repeating
};

// (Called some ten million times for a stage: no call of the library, no
// branch.)
std::array<float, 4> Texture::sample(float u, float v) const {
    const auto axis = [](float c, uint32_t size, uint32_t& a, uint32_t& b) {
        const int32_t whole = int32_t(c);
        c -= float(whole);
        c += c < 0 ? 1.0f : 0.0f;
        const float x = c * float(size) + 0.5f; // (a texel on, so that it is never below 0)
        const uint32_t i = std::min(uint32_t(x), size);
        a = i == 0 ? size - 1 : i - 1;
        b = i == size ? 0 : i;
        return x - float(i);
    };
    uint32_t x0, x1, y0, y1;
    const float fx = axis(u, width, x0, x1), fy = axis(v, height, y0, y1);
    const float *const p = pixels[size_t{y0} * width + x0].data(), *const q = pixels[size_t{y0} * width + x1].data();
    const float *const r = pixels[size_t{y1} * width + x0].data(), *const s = pixels[size_t{y1} * width + x1].data();
    const float wp = (1 - fx) * (1 - fy), wq = fx * (1 - fy), wr = (1 - fx) * fy, ws = fx * fy;
    std::array<float, 4> out;
    for (int c = 0; c < 4; ++c) out[c] = p[c] * wp + q[c] * wq + r[c] * wr + s[c] * ws;
    return out;
}

namespace {

using stage::Material;
using stage::Matrix;
using stage::Part;
using stage::Vertex;

// The first level of a BC1 or BC3 texture (the strips are BC1).
Texture decode(const stage::Texture& from) {
    Texture t;
    if (!stage::readable(from)) return t;
    t.width = from.width;
    t.height = from.height;
    t.pixels.assign(size_t{t.width} * t.height, {});
    const uint8_t* at = from.file->data() + from.at;
    stage::Block block;
    for (uint32_t by = 0; by < t.height; by += 4) {
        for (uint32_t bx = 0; bx < t.width; bx += 4, at += stage::block_size(from.format)) {
            stage::decode_block(at, from.format, block);
            for (uint32_t i = 0; i < 16; ++i) {
                const uint32_t x = bx + i % 4, y = by + i / 4;
                if (x < t.width && y < t.height) t.pixels[size_t{y} * t.width + x] = block[i];
            }
        }
    }
    return t;
}

// ------------------------------------------------------------------- meshes

constexpr uint32_t kSpots = 6000;    // places looked at on one part
constexpr size_t kHelpers = 4;       // threads at once
constexpr double kMomentsASecond = 60; // half as many lose the flicker of the quickest strip

// Whether a model's every polygon is added to the picture and slides with the
// clock: that is what the title's fireworks are made of.
bool slides(const std::vector<Material>& materials) {
    return !materials.empty() && std::all_of(materials.begin(), materials.end(), [](const Material& m) {
        return m.target == 2 && (m.source & 0xF) == 1 && !m.pictures.empty() && m.pictures.size() <= 2 && (m.scroll[0] != 0 || m.scroll[1] != 0);
    });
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
Vec3 shown(const Spot& s, const Part& part, const Texture& first, const Texture& sliding, float du, float dv) {
    std::array<float, 4> t;
    if (part.material.pictures.size() == 1) {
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

// One burst from its parts of a model.
std::optional<Show::Burst> Show::read_burst(std::span<const Part> parts, const stage::Placement& put,
                                            const std::map<uint32_t, Texture>& textures, const Vec3& from) {
    Burst burst;
    burst.wave = put.wave;
    for (int c = 0; c < 3; ++c) burst.origin[c] = put.matrix.m[3][c];
    float slowest = 0;
    for (const Part& part : parts) {
        const auto& scroll = part.material.scroll;
        const float speed = std::max(std::fabs(scroll[0]), std::fabs(scroll[1]));
        if (slowest == 0 || speed < slowest) slowest = speed;
    }
    burst.period = 1.0 / double(slowest);
    if (!(burst.period < 120)) return std::nullopt;
    const size_t frames = size_t(std::ceil(burst.period * kMomentsASecond));
    burst.moments.assign(frames + 1, {});
    std::vector<float> spot_light;
    std::vector<Vec3> spot_place;
    std::vector<float> second(burst.moments.size());
    const Texture none;
    for (const Part& part : parts) {
        const Texture* tex[2] = {&none, &none};
        for (size_t t = 0; t < part.material.pictures.size(); ++t) {
            tex[t] = &textures.at(part.material.pictures[t].id);
            if (tex[t]->pixels.empty()) return std::nullopt;
        }
        std::vector<Spot> spots;
        spread(part, put.matrix, from, kSpots, spots);
        const size_t before = spot_light.size();
        spot_light.resize(before + spots.size());
        for (const Spot& s : spots) spot_place.push_back(s.place);
        for (size_t f = 0; f < burst.moments.size(); ++f) {
            Moment& m = burst.moments[f];
            const double clock = double(f) * burst.period / double(frames);
            const float du = float(std::fmod(part.material.scroll[0] * clock, 1.0)), dv = float(std::fmod(part.material.scroll[1] * clock, 1.0));
            for (size_t s = 0; s < spots.size(); ++s) {
                const Vec3 c = shown(spots[s], part, *tex[0], *tex[1], du, dv);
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
    for (size_t f = 0; f < burst.moments.size(); ++f) {
        Moment& m = burst.moments[f];
        const float sum = m.power[0] + m.power[1] + m.power[2];
        if (!(sum > 0)) continue;
        for (float& c : m.middle) c /= sum;
        m.radius = std::sqrt(std::max(second[f] / sum - dot(m.middle, m.middle), 0.0f));
        burst.peak = std::max(burst.peak, sum);
    }
    if (!(burst.peak > 0)) return std::nullopt;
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
    return burst;
}

std::optional<Show> Show::read(std::span<const std::vector<uint8_t>> entries, const Vec3& from) {
    struct Found {
        std::vector<Part> parts;
        stage::Placement put;
    };
    std::vector<Found> found;
    std::map<uint32_t, Texture> textures;
    for (const stage::Model& model : stage::find_models(entries)) {
        if (!model.placement || !slides(stage::read_materials(stage::Reader{*model.file}, model.at))) continue;
        auto parts = stage::read_model(stage::Reader{*model.file}, model.at);
        if (!parts) continue;
        for (const Part& p : *parts) {
            for (const auto& picture : p.material.pictures) textures.try_emplace(picture.id);
        }
        // A burst begins with its cloud, the part of two textures.
        for (size_t first = 0; first < parts->size();) {
            size_t last = first + 1;
            while (last < parts->size() && (*parts)[last].material.pictures.size() == 1) ++last;
            found.push_back({{parts->begin() + std::ptrdiff_t(first), parts->begin() + std::ptrdiff_t(last)}, *model.placement});
            first = last;
        }
    }
    if (found.empty()) return std::nullopt;
    const auto all = stage::find_textures(entries);
    for (auto& [id, texture] : textures) {
        if (const auto at = all.find(id); at != all.end()) texture = decode(at->second);
    }
    // Each takes a good part of a second: a few side by side.
    Show show;
    show.from_ = from;
    std::vector<std::optional<Burst>> bursts(found.size());
    std::atomic<size_t> next{0};
    const auto work = [&] {
        for (size_t i; (i = next++) < found.size();) bursts[i] = read_burst(found[i].parts, found[i].put, textures, from);
    };
    std::vector<std::future<void>> helpers;
    for (size_t i = 1; i < std::min<size_t>(found.size(), kHelpers); ++i) helpers.push_back(std::async(std::launch::async, work));
    work();
    for (auto& h : helpers) h.get();
    for (auto& b : bursts) {
        if (b) show.bursts_.push_back(std::move(*b));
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
