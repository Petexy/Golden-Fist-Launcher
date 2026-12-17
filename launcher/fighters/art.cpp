// The added fighters' pictures in the title's screens (see art.h), ported from tools/characters/ttt2char/convert/
// art.py with numpy's and Pillow's arithmetic: float32 pictures; numpy's reductions in their order (sums over a
// stack of pictures one picture after the other, a picture's own sum pairwise, three channels as (a + b) + c),
// its percentiles and medians, Pillow's LANCZOS and blur (image.cpp). Two things cannot be the Python's bit for bit
// on every computer, as the Python's own results are not either: the order of tied weights in compose_base's
// darkest quarter (numpy's argsort is not stable, and differs with the processor: here a stable order), and
// Tekken 8's bust grading (numpy's float32 power, cube root, arctan2, cos and sin are the processor's SIMD ones:
// here the C library's).

#include "art.h"

#include "bc.h"
#include "errors.h"
#include "image.h"
#include "lmb.h"
#include "nut.h"
#include "packs.h"
#include "sha256.h"
#include "unicode.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <fstream>
#include <future>
#include <limits>
#include <mutex>
#include <numeric>
#include <regex>
#include <sstream>
#include <thread>
#include <tuple>
#include <variant>

namespace fighters::art {

namespace {

using image::Picture;
using Plane = std::vector<float>;
namespace fs = std::filesystem;

constexpr const char* PAUL = "pau";
constexpr const char* LAYOUTS = "data007";
constexpr const char* GRID_BESIDE = "vio";
const char* const PITCH_FROM[2] = {"rog", "rav"};
const char* const ROW_PITCH_FROM[2] = {"rog", "mok"};
constexpr const char* SCRIPT_GRID = "chara_sentaku_p1_red";
constexpr float GREY_LEVEL = 0.8f;
constexpr double ROWS_DOWN = 65;
constexpr const char* STAGE_LABEL = "stage_in";
constexpr const char* OUT_LABEL = "face_all_out";
constexpr uint32_t PORTRAITS = 0x6CCDFC60;
constexpr int PORTRAIT_W = 356, PORTRAIT_H = 612;
constexpr uint32_t HUD = 0x7C476BDE;
constexpr int HUD_PAUL[3] = {30, 105, 164};
constexpr uint32_t TEAM_ITEMS = 0x115169A5, TEAM_FACES = 0x988DB668;
constexpr int TEAM_FACE_W = 56, TEAM_FACE_H = 88, TEAM_PAGE = 120;
constexpr int PAGE_WIDTH = 1024;
constexpr int UI_ROWS = 59;
constexpr int ENCODE_THREADS = 3;

struct FacePlace {
    double fx, fy, chin;
    std::string kind;
    bool operator<(const FacePlace& o) const {
        return std::tie(fx, fy, chin, kind) < std::tie(o.fx, o.fy, o.chin, o.kind);
    }
};
const FacePlace FACE_TALL{0.52, 0.40, 0.21, "bust"}, FACE_SQUARE{0.40, 0.38, 0.20, "bust"},
    FACE_STRIP{0.46, 0.42, 0.36, "bust"}, FACE_BAR{0.15, 0.40, 0.36, "bust"}, FACE_BANNER{0.56, 0.43, 0.29, "bust"},
    FACE_BODY{0.45, 0.13, 0.08, "body"}, FACE_PORTRAIT{0.47, 0.17, 0.105, "body"}, FACE_HUD{0.50, 0.42, 0.24, "bust"};

FacePlace face_place(int w, int h) {
    double a = static_cast<double>(w) / h;
    if (w >= 300 && h >= 300) return a > 0.75 ? FACE_BODY : FACE_PORTRAIT;
    if (a >= 3.2 && h >= 100) return FACE_BANNER;
    if (a >= 2.4) return a < 3.0 && h >= 50 ? FACE_STRIP : FACE_BAR;
    if (a >= 0.85) return FACE_SQUARE;
    return FACE_TALL;
}

// Python's round() of a float: to the nearest integer, halves to even
int64_t pyround(double x) { return static_cast<int64_t>(std::nearbyint(x)); }
// Python's // of integers
int64_t floordiv(int64_t a, int64_t b) {
    int64_t q = a / b;
    return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q;
}

// ------------------------------------------------------------------------------------------------ numpy's sums

// numpy's pairwise sum of float32 (FLOAT_pairwise_sum)
float pairwise(const float* a, size_t n, size_t stride) {
    if (n < 8) {
        float res = 0.0f;
        for (size_t i = 0; i < n; ++i) res = res + a[i * stride];
        return res;
    }
    if (n <= 128) {
        float r[8];
        for (int j = 0; j < 8; ++j) r[j] = a[j * stride];
        size_t i = 8;
        for (; i < n - n % 8; i += 8)
            for (int j = 0; j < 8; ++j) r[j] = r[j] + a[(i + j) * stride];
        float res = ((r[0] + r[1]) + (r[2] + r[3])) + ((r[4] + r[5]) + (r[6] + r[7]));
        for (; i < n; ++i) res = res + a[i * stride];
        return res;
    }
    size_t n2 = n / 2;
    n2 -= n2 % 8;
    return pairwise(a, n2, stride) + pairwise(a + n2 * stride, n - n2, stride);
}

// a.mean() of a whole float32 array
float mean_all(const float* a, size_t n) { return (0.0f + pairwise(a, n, 1)) / static_cast<float>(n); }

// numpy's percentile (method 'linear') of float32 values, `sorted` in order
float percentile_sorted(const std::vector<float>& sorted, double q) {
    size_t n = sorted.size();
    double vi = static_cast<double>(n - 1) * q;
    double prev_d = std::floor(vi);
    size_t prev = static_cast<size_t>(prev_d), next = prev + 1;
    if (vi >= static_cast<double>(n) - 1) prev = next = n - 1;
    double g = vi - prev_d;
    float a = sorted[prev], b = sorted[next];
    float diff = b - a;
    if (g >= 0.5) return b - diff * static_cast<float>(1.0 - g);
    return a + diff * static_cast<float>(g);
}

// np.median of float32 values
float median(std::vector<float> v) {
    size_t n = v.size(), h = n / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(h), v.end());
    float hi = v[h];
    if (n % 2) return hi;
    float lo = *std::max_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(h));
    return (lo + hi) / 2.0f;
}

// ------------------------------------------------------------------------------------------------ pictures

// _distances: per pixel, the distance to the nearest pixel of `mask` (inf beyond `limit`)
std::vector<double> distances(const std::vector<uint8_t>& mask, int w, int h, int limit) {
    double far = limit + 1.0;
    std::vector<double> column(static_cast<size_t>(w) * h);
    std::vector<double> run(static_cast<size_t>(w));
    for (int pass = 0; pass < 2; ++pass) {
        std::fill(run.begin(), run.end(), far);
        for (int k = 0; k < h; ++k) {
            int y = pass == 0 ? k : h - 1 - k;
            for (int x = 0; x < w; ++x) {
                size_t i = static_cast<size_t>(y) * w + x;
                run[x] = mask[i] ? 0.0 : std::min(run[x] + 1.0, far);
                column[i] = pass == 0 ? run[x] : std::min(column[i], run[x]);
            }
        }
    }
    for (double& c : column) c *= c;
    std::vector<double> out = column;
    for (int dx = 1; dx <= limit; ++dx) {
        double add = static_cast<double>(dx) * dx;
        for (int y = 0; y < h; ++y) {
            double* o = &out[static_cast<size_t>(y) * w];
            const double* c = &column[static_cast<size_t>(y) * w];
            for (int x = dx; x < w; ++x) o[x] = std::min(o[x], c[x - dx] + add);
            for (int x = 0; x + dx < w; ++x) o[x] = std::min(o[x], c[x + dx] + add);
        }
    }
    double lim = static_cast<double>(limit) * limit;
    for (double& o : out) o = o <= lim ? std::sqrt(o) : std::numeric_limits<double>::infinity();
    return out;
}

// np.stack of float32 RGBA pictures of one size: their floats, or their bytes (textures decoded: x / 255 as _float
// makes them, here as they are read)
struct Stack {
    int h = 0, w = 0;
    std::vector<std::vector<float>> f;
    std::vector<std::vector<uint8_t>> b;
    size_t size() const { return b.empty() ? f.size() : b.size(); }
    float v(size_t k, size_t i) const { return b.empty() ? f[k][i] : byte_float(b[k][i]); }
    static float byte_float(uint8_t x) {
        static const std::array<float, 256> table = [] {
            std::array<float, 256> t{};
            for (int i = 0; i < 256; ++i) t[i] = static_cast<float>(i) / 255.0f;
            return t;
        }();
        return table[x];
    }
    Picture picture(size_t k) const {
        Picture p(h, w, 4);
        for (size_t i = 0; i < p.px.size(); ++i) p.px[i] = v(k, i);
        return p;
    }
    void add(const Picture& p) {
        h = p.h, w = p.w;
        f.push_back(p.px);
    }
    void add(const image::Bytes& p) {
        h = p.h, w = p.w;
        b.push_back(p.px);
    }
};

// What compose takes from a stack of every fighter's pictures of a place (compose_base)
struct Base {
    std::vector<uint8_t> shared;
    Picture mean, background;
    Plane cover;
};

Base compose_base(const Stack& others, const std::string& backdrop) {
    size_t n = others.size();
    int h = others.h, w = others.w;
    size_t px = static_cast<size_t>(h) * w;
    Base b;
    b.shared.assign(px, 0);
    b.mean = Picture(h, w, 4), b.background = Picture(h, w, 4);
    b.cover.assign(px, 0.0f);
    float fn = static_cast<float>(n);
    size_t quarter = std::max<size_t>(1, n / 4);
    std::vector<float> weight(n), alphas(n);
    std::vector<size_t> order(n);
    std::vector<int> clear_count(px, 0);
    for (size_t p = 0; p < px; ++p) {
        float spread = 0.0f;
        for (int c = 0; c < 4; ++c) {
            size_t i = p * 4 + c;
            float s = others.v(0, i);
            for (size_t k = 1; k < n; ++k) s = s + others.v(k, i);
            float m = s / fn;
            float v = 0.0f;
            for (size_t k = 0; k < n; ++k) {
                float d = others.v(k, i) - m;
                v = v + d * d;
            }
            float sd = std::sqrt(v / fn);
            spread = c == 0 ? sd : std::max(spread, sd);
            b.mean.px[i] = m;
        }
        b.shared[p] = spread < 0.04f;
        for (size_t k = 0; k < n; ++k) {
            float q[4] = {others.v(k, p * 4), others.v(k, p * 4 + 1), others.v(k, p * 4 + 2), others.v(k, p * 4 + 3)};
            weight[k] = q[3] * (0.25f + ((q[0] + q[1]) + q[2]) / 3.0f);
            alphas[k] = q[3];
        }
        std::iota(order.begin(), order.end(), size_t(0));
        std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) { return weight[x] < weight[y]; });
        for (int c = 0; c < 4; ++c) {
            float s = others.v(order[0], p * 4 + c);
            for (size_t k = 1; k < quarter; ++k) s = s + others.v(order[k], p * 4 + c);
            b.background.px[p * 4 + c] = s / static_cast<float>(quarter);
        }
        std::sort(alphas.begin(), alphas.end());
        b.cover[p] = percentile_sorted(alphas, 0.85);
        for (size_t k = 0; k < n; ++k) clear_count[p] += others.v(k, p * 4 + 3) < 0.05f;
    }
    if (backdrop == "clear") {
        size_t some = 0;
        for (size_t p = 0; p < px; ++p) {
            double share = static_cast<double>(clear_count[p]) / static_cast<double>(n);
            some += share > 0.1 && share < 0.9;
        }
        if (static_cast<double>(some) / static_cast<double>(px) >= 0.05)
            std::fill(b.background.px.begin(), b.background.px.end(), 0.0f);
        for (size_t p = 0; p < px; ++p) {
            double f = 1.0 - std::min(static_cast<double>(clear_count[p]) / 3.0, 1.0);
            float& a = b.background.px[p * 4 + 3];
            a = static_cast<float>(static_cast<double>(a) * f);
        }
    }
    return b;
}

Picture over(const Picture& top, const Picture& bottom) {
    Picture out(top.h, top.w, 4);
    for (size_t p = 0; p < static_cast<size_t>(top.h) * top.w; ++p) {
        const float* t = &top.px[p * 4];
        const float* u = &bottom.px[p * 4];
        float* o = &out.px[p * 4];
        float rest = 1.0f - t[3];
        float a = t[3] + u[3] * rest;
        for (int c = 0; c < 3; ++c) {
            float rgb = t[c] * t[3] + (u[c] * u[3]) * rest;
            o[c] = a > 1e-4f ? rgb / std::max(a, 1e-4f) : 0.0f;
        }
        o[3] = a;
    }
    return out;
}

Picture compose(const Base& base, const Picture& picture, const Plane* fade = nullptr) {
    Picture p = picture;
    size_t px = static_cast<size_t>(p.h) * p.w;
    for (size_t i = 0; i < px; ++i) {
        p.px[i * 4 + 3] = p.px[i * 4 + 3] * base.cover[i];
        if (fade) p.px[i * 4 + 3] = p.px[i * 4 + 3] * (*fade)[i];
    }
    Picture out = over(p, base.background);
    for (size_t i = 0; i < px; ++i)
        if (base.shared[i] && (!fade || (*fade)[i] <= 0.0f))
            std::copy(&base.mean.px[i * 4], &base.mean.px[i * 4] + 4, &out.px[i * 4]);
    return out;
}

// edge_fade: how much of a fighter shows at each pixel of pictures like `others` (the big portraits)
Plane edge_fade(const Stack& others) {
    constexpr int FADE_REACH = 64;
    size_t n = others.size();
    int h = others.h, w = others.w;
    size_t px = static_cast<size_t>(h) * w;
    float fn = static_cast<float>(n);
    Plane spread(px);
    std::vector<float> v(n);
    for (size_t p = 0; p < px; ++p) {
        float sp = 0.0f;
        for (int c = 0; c < 4; ++c) {
            for (size_t k = 0; k < n; ++k) {
                float a = others.v(k, p * 4 + 3);
                v[k] = c < 3 ? others.v(k, p * 4 + c) * a : a;
            }
            float s = v[0];
            for (size_t k = 1; k < n; ++k) s = s + v[k];
            float m = s / fn, var = 0.0f;
            for (size_t k = 0; k < n; ++k) {
                float d = v[k] - m;
                var = var + d * d;
            }
            float sd = std::sqrt(var / fn);
            sp = c == 0 ? sd : std::max(sp, sd);
        }
        spread[p] = sp;
    }
    std::vector<float> sorted = spread;
    std::sort(sorted.begin(), sorted.end());
    float much = percentile_sorted(sorted, 0.9);
    if (much <= 0.0f) return Plane(px, 1.0f);
    float bar = 0.3f * much;
    std::vector<uint8_t> rough(px);
    for (size_t p = 0; p < px; ++p) rough[p] = spread[p] > bar ? 255 : 0;
    std::vector<uint8_t> blurred = image::gaussian_blur(rough, w, h, 3.0f);
    std::vector<uint8_t> window(px), outside_mask(px);
    bool any = false;
    for (size_t p = 0; p < px; ++p) {
        window[p] = blurred[p] > 127;
        outside_mask[p] = !window[p];
        any = any || window[p];
    }
    if (!any) return Plane(px, 1.0f);
    std::vector<double> inside = distances(outside_mask, w, h, FADE_REACH);
    std::vector<double> outside = distances(window, w, h, FADE_REACH);
    std::vector<int64_t> at(px);
    int64_t lo = 0, hi = 0;
    for (size_t p = 0; p < px; ++p) {
        double i = std::min(inside[p], static_cast<double>(FADE_REACH));
        double o = std::min(outside[p], static_cast<double>(FADE_REACH));
        at[p] = static_cast<int64_t>(std::nearbyint(window[p] ? i - 0.5 : 0.5 - o));
        lo = p == 0 ? at[p] : std::min(lo, at[p]);
        hi = p == 0 ? at[p] : std::max(hi, at[p]);
    }
    int64_t from = std::min<int64_t>(FADE_REACH - 8, static_cast<int64_t>(std::trunc(static_cast<double>(hi) * 0.7)));
    std::vector<std::vector<float>> by_step(static_cast<size_t>(hi - lo + 1));
    std::vector<float> deep;
    for (size_t p = 0; p < px; ++p) {
        by_step[static_cast<size_t>(at[p] - lo)].push_back(spread[p]);
        if (at[p] >= from) deep.push_back(spread[p]);
    }
    float deep_median = median(deep);
    std::vector<double> level(by_step.size(), 0.0);
    for (size_t i = 0; i < by_step.size(); ++i) {
        if (by_step[i].size() < 8) continue;
        float here = median(by_step[i]);
        float q = 1e-6 > static_cast<double>(deep_median) ? here / static_cast<float>(1e-6) : here / deep_median;
        level[i] = q;
    }
    double run = 0.0;
    for (size_t i = 0; i < level.size(); ++i) {
        run = i == 0 ? level[i] : std::max(run, level[i]);
        level[i] = std::min(std::max(run / 0.95, 0.0), 1.0);
    }
    Plane out(px);
    for (size_t p = 0; p < px; ++p) out[p] = static_cast<float>(level[static_cast<size_t>(at[p] - lo)]);
    return out;
}

Picture greyed(const Picture& picture) {
    Picture out = picture;
    for (size_t p = 0; p < static_cast<size_t>(out.h) * out.w; ++p) {
        float* q = &out.px[p * 4];
        float g = ((q[0] * 0.2126f + q[1] * 0.7152f) + q[2] * 0.0722f) * GREY_LEVEL;
        q[0] = q[1] = q[2] = g;
    }
    return out;
}

// whether picture b is rather a mirror image of a than a copy
bool mirrored(const Picture& a, const Picture& b) {
    if (a.h != b.h || a.w != b.w) return false;
    std::vector<float> m(a.px.size()), s(a.px.size());
    for (int y = 0; y < a.h; ++y)
        for (int x = 0; x < a.w; ++x)
            for (int c = 0; c < 4; ++c) {
                size_t i = (static_cast<size_t>(y) * a.w + x) * 4 + c;
                m[i] = std::fabs(a.at(y, a.w - 1 - x)[c] - b.px[i]);
                s[i] = std::fabs(a.px[i] - b.px[i]);
            }
    return mean_all(m.data(), m.size()) < mean_all(s.data(), s.size());
}

// ------------------------------------------------------------------------------------------------ the games' pictures

Picture deglow(const Picture& img) {          // Tekken 7's whole-body pictures
    Picture out = img;
    for (size_t p = 0; p < static_cast<size_t>(out.h) * out.w; ++p) {
        float* q = &out.px[p * 4];
        float alpha = q[3], pale = std::min(std::min(q[0], q[1]), q[2]);
        if (alpha < 0.97f && pale > 0.55f) {
            float f = (alpha - 0.6f) / 0.4f;
            f = std::min(std::max(f, 0.0f), 1.0f);
            q[3] = f * alpha;
        }
    }
    return out;
}

Picture deglow_rim(const Picture& img) {      // Tekken 8's busts: their rim light
    size_t px = static_cast<size_t>(img.h) * img.w;
    std::vector<size_t> faint;
    for (size_t p = 0; p < px; ++p) {
        float a = img.px[p * 4 + 3];
        if (a > 0.0f && a < 0.1f) faint.push_back(p);
    }
    if (faint.size() < 64) return img;
    std::vector<int64_t> keys(faint.size());
    std::map<int64_t, int64_t> counts;
    for (size_t k = 0; k < faint.size(); ++k) {
        int64_t q[3];
        for (int c = 0; c < 3; ++c) {
            float v = std::floor((img.px[faint[k] * 4 + c] * 255.0f) / 16.0f);
            q[c] = static_cast<int64_t>(std::min(v, 15.0f));
        }
        keys[k] = (q[0] * 256 + q[1]) * 256 + q[2];
        counts[keys[k]] += 1;
    }
    int64_t key = 0, best = -1;
    for (const auto& [k, c] : counts)
        if (c > best) best = c, key = k;
    if (static_cast<double>(best) < 0.25 * static_cast<double>(faint.size())) return img;
    float colour[3];
    bool first = true;
    float sum[3] = {0, 0, 0};
    int64_t m = 0;
    for (size_t k = 0; k < faint.size(); ++k) {
        if (keys[k] != key) continue;
        for (int c = 0; c < 3; ++c) sum[c] = first ? img.px[faint[k] * 4 + c] : sum[c] + img.px[faint[k] * 4 + c];
        first = false, ++m;
    }
    for (int c = 0; c < 3; ++c) colour[c] = sum[c] / static_cast<float>(m);
    const float far = 0.25f, span = static_cast<float>(0.25 - 0.06), lo = 0.35f, solid = static_cast<float>(0.6 - 0.35);
    Picture out = img;
    for (size_t p = 0; p < px; ++p) {
        float* q = &out.px[p * 4];
        float d = std::max(std::max(std::fabs(q[0] - colour[0]), std::fabs(q[1] - colour[1])),
                           std::fabs(q[2] - colour[2]));
        float near = std::min(std::max((far - d) / span, 0.0f), 1.0f);
        float alpha = img.px[p * 4 + 3];
        float thin = 1.0f - std::min(std::max((alpha - lo) / solid, 0.0f), 1.0f);
        q[3] = alpha * (1.0f - near * thin);
    }
    return out;
}

// Tekken 8's bust grading (warmed, skin_matched), in CIELAB
const float XYZ[3][3] = {{0.4124f, 0.3576f, 0.1805f}, {0.2126f, 0.7152f, 0.0722f}, {0.0193f, 0.1192f, 0.9505f}};
const float XYZ_INV_T[3][3] = {{3.24062538f, -0.968930662f, 0.0557101071f},
                               {-1.53720796f, 1.87575603f, -0.204021037f},
                               {-0.498628587f, 0.041517511f, 1.05699599f}};   // np.linalg.inv(_XYZ).T (float32)
const double EDGE = 6.0 / 29.0;

float white(int i) { return (XYZ[i][0] + XYZ[i][1]) + XYZ[i][2]; }

float srgb_to_linear(float x) { return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f); }
float linear_to_srgb(float x) {
    x = std::min(std::max(x, 0.0f), 1.0f);
    return x <= 0.0031308f ? x * 12.92f : 1.055f * std::pow(x, static_cast<float>(1 / 2.4)) - 0.055f;
}

void lab_of(const float lin[3], float out[3]) {
    float f[3];
    for (int i = 0; i < 3; ++i) {
        float t = ((lin[0] * XYZ[i][0] + lin[1] * XYZ[i][1]) + lin[2] * XYZ[i][2]) / white(i);
        f[i] = t > static_cast<float>(EDGE * EDGE * EDGE) ? std::cbrt(t)
                                                          : t / static_cast<float>(3 * EDGE * EDGE) +
                                                                static_cast<float>(4.0 / 29.0);
    }
    out[0] = 116.0f * f[1] - 16.0f, out[1] = 500.0f * (f[0] - f[1]), out[2] = 200.0f * (f[1] - f[2]);
}

void linear_of(const float lab[3], float out[3]) {
    float fy = (lab[0] + 16.0f) / 116.0f;
    float f[3] = {fy + lab[1] / 500.0f, fy, fy - lab[2] / 200.0f}, t[3];
    for (int i = 0; i < 3; ++i)
        t[i] = (f[i] > static_cast<float>(EDGE) ? std::pow(f[i], 3.0f)
                                                : static_cast<float>(3 * EDGE * EDGE) *
                                                      (f[i] - static_cast<float>(4.0 / 29.0))) *
               white(i);
    for (int j = 0; j < 3; ++j) out[j] = (t[0] * XYZ_INV_T[0][j] + t[1] * XYZ_INV_T[1][j]) + t[2] * XYZ_INV_T[2][j];
}

double pymod(double x, double m) {
    double r = std::fmod(x, m);
    if (r != 0 && ((r < 0) != (m < 0))) r += m;
    return r;
}

struct Turn {
    double at, turn, gain, reach;
    bool strong;
    double s0, s1;
};

void turned(float lab[3], const Turn& t) {
    const float to_deg = 180.0f / static_cast<float>(M_PI), to_rad = static_cast<float>(M_PI) / 180.0f;
    float hue = std::atan2(lab[2], lab[1]) * to_deg;
    float chroma = std::hypot(lab[1], lab[2]);
    float off = hue - static_cast<float>(t.at) + 180.0f;
    float r = std::fmod(off, 360.0f);
    if (r != 0 && r < 0) r += 360.0f;
    off = r - 180.0f;
    float near = std::fabs(off) < static_cast<float>(t.reach)
                     ? 0.5f + 0.5f * std::cos(static_cast<float>(M_PI) * off / static_cast<float>(t.reach))
                     : 0.0f;
    if (t.strong)
        near = near * std::min(std::max((static_cast<float>(t.s1) - chroma) / static_cast<float>(t.s1 - t.s0), 0.0f),
                               1.0f);
    float h = (hue + static_cast<float>(t.turn) * near) * to_rad;
    chroma = chroma * (1.0f + static_cast<float>(t.gain - 1.0) * near);
    lab[1] = chroma * std::cos(h), lab[2] = chroma * std::sin(h);
}

Picture warmed(const Picture& img) {
    Picture out = img;
    const float blue = 0.85f;
    Turn t{20.0, 20.0, 1.0, 70.0, true, 25.0, 45.0};
    for (size_t p = 0; p < static_cast<size_t>(img.h) * img.w; ++p) {
        float* q = &out.px[p * 4];
        float lin[3] = {srgb_to_linear(q[0]) * 1.0f, srgb_to_linear(q[1]) * 1.0f, srgb_to_linear(q[2]) * blue}, lab[3];
        lab_of(lin, lab);
        turned(lab, t);
        lab[1] = lab[1] * 1.2f, lab[2] = lab[2] * 1.2f;
        linear_of(lab, lin);
        for (int c = 0; c < 3; ++c) q[c] = linear_to_srgb(lin[c]);
    }
    return out;
}

struct Face {
    double x, y, chin;
};

std::vector<std::array<float, 3>> skin(const Picture& img, const Face& face) {
    const double x0 = -0.55, y0 = -0.1, x1 = 0.55, y1 = 0.85;
    int ya = std::max(0, static_cast<int>(face.y + y0 * face.chin)), yb = std::min(img.h, static_cast<int>(face.y + y1 * face.chin));
    int xa = std::max(0, static_cast<int>(face.x + x0 * face.chin)), xb = std::min(img.w, static_cast<int>(face.x + x1 * face.chin));
    std::vector<std::array<float, 3>> out;
    for (int y = ya; y < yb; ++y)
        for (int x = xa; x < xb; ++x) {
            const float* q = img.at(y, x);
            if (!(q[3] > 0.98f)) continue;
            float lin[3] = {srgb_to_linear(q[0]), srgb_to_linear(q[1]), srgb_to_linear(q[2])};
            std::array<float, 3> lab;
            lab_of(lin, lab.data());
            out.push_back(lab);
        }
    return out;
}

std::pair<double, double> hue_chroma(const std::vector<std::array<float, 3>>& lab) {
    float a = lab[0][1], b = lab[0][2];
    for (size_t k = 1; k < lab.size(); ++k) a = a + lab[k][1], b = b + lab[k][2];
    float n = static_cast<float>(lab.size());
    a = a / n, b = b / n;
    double hue = static_cast<double>(std::atan2(b, a) * (180.0f / static_cast<float>(M_PI)));
    std::vector<float> c(lab.size());
    for (size_t k = 0; k < lab.size(); ++k) c[k] = std::hypot(lab[k][1], lab[k][2]);
    return {hue, static_cast<double>(mean_all(c.data(), c.size()))};
}

Picture skin_matched(const Picture& bust, const Face& bust_face, const Picture& body, const Face& body_face) {
    auto mine = skin(bust, bust_face), theirs = skin(body, body_face);
    if (mine.size() < 500 || theirs.size() < 500) return bust;
    double reach = 70.0;
    auto [at, own] = hue_chroma(mine);
    double s0 = own * 1.5, s1 = own * 2.5;
    auto [hue, chroma] = hue_chroma(theirs);
    double turn = 0.0, gain = 1.0;
    for (int it = 0; it < 6; ++it) {
        auto now_lab = mine;
        Turn t{at, turn, gain, reach, true, s0, s1};
        for (auto& l : now_lab) turned(l.data(), t);
        auto now = hue_chroma(now_lab);
        turn = std::min(std::max(turn + pymod(hue - now.first + 180.0, 360.0) - 180.0, -15.0), 15.0);
        gain = std::min(std::max(gain * chroma / std::max(now.second, 1e-3), 0.8), 1.4);
    }
    Picture out = bust;
    Turn t{at, turn, gain, reach, true, s0, s1};
    for (size_t p = 0; p < static_cast<size_t>(bust.h) * bust.w; ++p) {
        float* q = &out.px[p * 4];
        float lin[3] = {srgb_to_linear(q[0]), srgb_to_linear(q[1]), srgb_to_linear(q[2])}, lab[3];
        lab_of(lin, lab);
        turned(lab, t);
        linear_of(lab, lin);
        for (int c = 0; c < 3; ++c) q[c] = linear_to_srgb(lin[c]);
    }
    return out;
}

// ------------------------------------------------------------------------------------------------ names

const std::map<std::string, std::string>& name_texts() {    // NAME_TEXTS: the title's fighters as its pictures spell them
    static const std::map<std::string, std::string> t = {
        {"ali", "ALISA"}, {"amk", "ARMOR KING"}, {"ann", "ANNA"}, {"ask", "ASUKA"}, {"bae", "BAEK"}, {"bob", "BOB"},
        {"bru", "BRUCE"}, {"bry", "BRYAN"}, {"chr", "CHRISTIE"}, {"dra", "DRAGUNOV"}, {"dvj", "DEVIL JIN"},
        {"edd", "EDDY"}, {"fen", "FENG"}, {"gan", "GANRYU"}, {"hei", "HEIHACHI"}, {"hwo", "HWOARANG"},
        {"jac", "JACK-6"}, {"jc", "JAYCEE"}, {"jin", "JIN"}, {"jun", "JUN"}, {"kaz", "KAZUYA"}, {"kin", "KING"},
        {"kum", "KUMA"}, {"lar", "LARS"}, {"law", "MARSHALL LAW"}, {"lee", "LEE"}, {"lei", "LEI"}, {"leo", "LEO"},
        {"lil", "LILI"}, {"mar", "MARDUK"}, {"mig", "MIGUEL"}, {"mok", "MOKUJIN"}, {"nin", "NINA"}, {"ogr", "OGRE"},
        {"pan", "PANDA"}, {"pau", "PAUL"}, {"rav", "RAVEN"}, {"rog", "ROGER Jr."}, {"ste", "STEVE"}, {"wan", "WANG"},
        {"xia", "XIAOYU"}, {"yos", "YOSHIMITSU"}, {"jnp", "JINPACHI"}, {"knm", "KUNIMITSU"}, {"sli", "SLIM BOB"},
        {"flw", "FOREST LAW"}, {"mih", "MIHARU"}, {"cbt", "COMBOT"}, {"ang", "ANGEL"}, {"mic", "MICHELLE"},
        {"pja", "P.JACK"}, {"alx", "ALEX"}, {"gre", "ANCIENT OGRE"}, {"vio", "VIOLET"}, {"bcv", "DR. BOSCONOVITCH"},
        {"seb", "SEBASTIAN"}, {"tig", "TIGER"}};
    return t;
}
constexpr float OPAQUE = 0.95f, BRIGHT = 0.35f;
constexpr int SHADOW = 12;

// np.median of integers, as int() takes it
int64_t int_median(std::vector<int64_t> v) {
    if (v.empty()) throw std::runtime_error("cannot convert float NaN to integer");
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    double m = n % 2 ? static_cast<double>(v[n / 2])
                     : (static_cast<double>(v[n / 2 - 1]) + static_cast<double>(v[n / 2])) / 2.0;
    return static_cast<int64_t>(std::trunc(m));
}

struct Glyph {
    bool touching;
    int64_t offset, width;
    Picture cut;
};

// The title's lettering for names, learnt from the fighters' name pictures (Letters)
struct Letters {
    std::map<char, std::vector<Glyph>> glyphs;
    std::vector<int64_t> gaps, spaces;
    std::vector<std::pair<int64_t, int64_t>> margins;
    double ring_sum[SHADOW + 1][4] = {};
    double ring_count[SHADOW + 1] = {};

    void learn(const std::string& text, const Picture& pic) {
        std::string chars;
        for (char c : text)
            if (c != ' ') chars += c;
        int w = pic.w, h = pic.h;
        std::vector<int64_t> bright(static_cast<size_t>(w), 0);
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                const float* q = pic.at(y, x);
                bright[x] += (((q[0] + q[1]) + q[2]) / 3.0f) * q[3] > BRIGHT;
            }
        std::vector<std::array<int64_t, 2>> runs;
        int64_t start = -1;
        for (int x = 0; x <= w; ++x) {
            bool v = x < w && bright[x] >= 2;
            if (v && start < 0) start = x;
            if (!v && start >= 0) runs.push_back({start, x}), start = -1;
        }
        bool touching = false;
        while (!runs.empty() && runs.size() < chars.size()) {
            size_t i = 0;
            for (size_t k = 1; k < runs.size(); ++k)
                if (runs[k][1] - runs[k][0] > runs[i][1] - runs[i][0]) i = k;
            int64_t a = runs[i][0], b = runs[i][1];
            int64_t lo = a + floordiv(b - a, 5), hi = b - floordiv(b - a, 5);
            if (hi <= lo) return;
            int64_t x = lo;
            for (int64_t k = lo; k < hi; ++k)
                if (bright[k] < bright[x]) x = k;
            runs[i] = {a, x};
            runs.insert(runs.begin() + static_cast<std::ptrdiff_t>(i) + 1, {x, b});
            touching = true;
        }
        if (runs.empty() || runs.size() != chars.size()) return;
        std::vector<int64_t> ink;
        for (int x = 0; x < w; ++x) {
            float m = 0;
            for (int y = 0; y < h; ++y) m = y == 0 ? pic.at(y, x)[3] : std::max(m, pic.at(y, x)[3]);
            if (h > 0 && m > 0.02f) ink.push_back(x);
        }
        std::vector<int64_t> cuts = {ink.at(0)};
        for (size_t i = 0; i + 1 < runs.size(); ++i) cuts.push_back(floordiv(runs[i][1] + runs[i + 1][0], 2));
        cuts.push_back(ink.back() + 1);
        for (size_t i = 0; i < chars.size(); ++i)
            glyphs[chars[i]].push_back({touching, runs[i][0] - cuts[i], runs[i][1] - runs[i][0],
                                        pic.crop(0, h, static_cast<int>(cuts[i]), static_cast<int>(cuts[i + 1]))});
        std::set<size_t> space_at;
        size_t at = 0, word = 0;
        std::vector<std::string> words = {""};
        for (char c : text) {
            if (c == ' ') words.emplace_back();
            else words.back() += c;
        }
        for (word = 0; word + 1 < words.size(); ++word) at += words[word].size(), space_at.insert(at);
        for (size_t i = 1; i < runs.size(); ++i) {
            if (space_at.count(i)) spaces.push_back(runs[i][0] - runs[i - 1][1]);
            else if (!touching) gaps.push_back(runs[i][0] - runs[i - 1][1]);
        }
        std::vector<uint8_t> solid(static_cast<size_t>(w) * h);
        bool any = false;
        int64_t c0 = -1, c1 = -1;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
                bool s = pic.at(y, x)[3] > OPAQUE;
                solid[static_cast<size_t>(y) * w + x] = s;
                if (s) {
                    any = true;
                    c0 = c0 < 0 ? x : std::min<int64_t>(c0, x);
                    c1 = std::max<int64_t>(c1, x);
                }
            }
        if (!any) return;
        margins.emplace_back(c0, w - 1 - c1);
        std::vector<double> d = distances(solid, w, h, SHADOW);
        for (size_t i = 0; i < d.size(); ++i) {
            int64_t ring = solid[i] || !std::isfinite(d[i]) ? 0 : static_cast<int64_t>(std::nearbyint(d[i]));
            if (ring < 1 || ring > SHADOW) continue;
            const float* q = &pic.px[i * 4];
            for (int c = 0; c < 3; ++c) ring_sum[ring][c] += static_cast<double>(q[c] * q[3]);
            ring_sum[ring][3] += static_cast<double>(q[3]);
            ring_count[ring] += 1;
        }
    }

    const Glyph* glyph(char ch) const {
        auto it = glyphs.find(ch);
        if (it == glyphs.end() || it->second.empty()) return nullptr;
        std::vector<const Glyph*> clean;
        for (const Glyph& g : it->second)
            if (!g.touching) clean.push_back(&g);
        if (clean.empty())
            for (const Glyph& g : it->second) clean.push_back(&g);
        std::stable_sort(clean.begin(), clean.end(), [](const Glyph* a, const Glyph* b) { return a->width < b->width; });
        return clean[clean.size() / 2];
    }

    std::optional<Picture> picture(const std::string& text) const {
        if (glyphs.empty() || gaps.empty()) return std::nullopt;
        std::vector<const Glyph*> parts;
        for (char c : text) {
            parts.push_back(c == ' ' ? nullptr : glyph(c));
            if (c != ' ' && !parts.back()) return std::nullopt;
        }
        int64_t gap = int_median(gaps);
        int64_t space = spaces.empty() ? 4 * gap : int_median(spaces);
        std::vector<int64_t> ls, rs;
        for (const auto& m : margins) ls.push_back(m.first), rs.push_back(m.second);
        int64_t left = int_median(ls), right = int_median(rs);
        const Glyph* first = nullptr;
        for (const Glyph* g : parts)
            if (g) {
                first = g;
                break;
            }
        if (!first) throw std::runtime_error("True is not in list");
        int h = first->cut.h;
        int64_t x = left;
        std::vector<std::pair<int64_t, const Picture*>> placed;
        for (const Glyph* g : parts) {
            if (!g) {
                x += space - gap;
                continue;
            }
            placed.emplace_back(x - g->offset, &g->cut);
            x += g->width + gap;
        }
        int64_t w = x - gap + right;
        const int64_t pad = SHADOW;
        if (w < 0) throw std::runtime_error("negative dimensions are not allowed");
        Picture letters(h, static_cast<int>(w + 2 * pad), 4);
        for (auto [x0, cut] : placed) {
            x0 += pad;
            if (x0 < 0 || x0 + cut->w > letters.w || cut->h != h)
                throw std::runtime_error("could not broadcast a letter into the name picture");
            for (int y = 0; y < h; ++y)
                for (int cx = 0; cx < cut->w; ++cx) {
                    const float* q = cut->at(y, cx);
                    if (q[3] > OPAQUE) std::copy(q, q + 4, letters.at(y, static_cast<int>(x0) + cx));
                }
        }
        letters = letters.crop(0, h, static_cast<int>(pad), static_cast<int>(pad + w));
        int lw = letters.w;
        std::vector<uint8_t> solid(static_cast<size_t>(lw) * h);
        for (size_t i = 0; i < solid.size(); ++i) solid[i] = letters.px[i * 4 + 3] > OPAQUE;
        std::vector<double> d = distances(solid, lw, h, SHADOW);
        Picture out = letters;
        for (int k = 1; k <= SHADOW; ++k) {
            double n = std::max(ring_count[k], 1.0);
            double mean[4];
            for (int c = 0; c < 4; ++c) mean[c] = ring_sum[k][c] / n;
            double alpha = mean[3];
            if (!(alpha > 0)) continue;
            float value[4] = {static_cast<float>(mean[0] / alpha), static_cast<float>(mean[1] / alpha),
                              static_cast<float>(mean[2] / alpha), static_cast<float>(alpha)};
            for (size_t i = 0; i < solid.size(); ++i)
                if (!solid[i] && std::nearbyint(d[i]) == k) std::copy(value, value + 4, &out.px[i * 4]);
        }
        return out;
    }
};

// ------------------------------------------------------------------------------------------------ a fighter's pictures

Picture read_picture(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    if (!in) throw InputError("cannot read " + path.string());
    auto b = image::read_png(s.str());
    if (!b) throw InputError("cannot identify image file " + path.string());
    return image::to_float(*b);
}

// The fighter's pictures (its pack's source/ copies of its game's), with where its face is in each (Sources)
struct Sources {
    std::map<std::string, Picture> pictures;
    std::map<std::string, Face> faces;
    std::string backdrop;
    Picture name;
    std::string short_name;
    const Letters* letters = nullptr;
    std::map<std::tuple<FacePlace, int, int, bool>, Picture> framed_made;
    std::map<std::pair<int, int>, Picture> names_made;

    Sources(const Definition& d, const fs::path& pack) {
        fs::path folder = pack / packs::kSource;
        std::string game = d.game;
        double zoom = game == "tekken8" ? 1.25 : 1.0, drop = game == "tekken8" ? 0.1 : 0.0;
        if (game == "tekken3") backdrop = "clear";
        std::optional<Picture> own;
        std::error_code ec;
        if (game == "tekken3" && fs::is_regular_file(folder / "own_bust.png", ec))
            own = read_picture(folder / "own_bust.png");
        std::vector<std::string> kinds = {"bust", "body"};
        if (game == "tekken3" && d.select.given()) kinds.push_back("select");
        for (const std::string& kind : kinds) {
            Picture img;
            Face face{};
            if (kind == "bust" && own) {
                img = *own;
                face = {0.5 * img.w, 0.35 * img.h, 0.175 * img.h};
            } else {
                const fighters::Picture& art = kind == "bust" ? d.bust : kind == "body" ? d.body : d.select;
                img = read_picture(folder / source_name(art.path));
                face = {art.x, art.y, art.chin};
            }
            if (game == "tekken7" && kind == "body") img = deglow(img);
            if (game == "tekken8" && kind == "bust") img = warmed(deglow_rim(img));
            if (kind == "bust" && (zoom != 1.0 || drop != 0.0)) face = {face.x, face.y - drop * face.chin, face.chin / zoom};
            pictures[kind] = std::move(img);
            faces[kind] = face;
        }
        if (game == "tekken8")
            pictures["bust"] = skin_matched(pictures["bust"], {d.bust.x, d.bust.y, d.bust.chin / zoom}, pictures["body"],
                                            faces["body"]);
        name = read_picture(folder / source_name(d.name_picture));
    }

    Picture framed(const FacePlace& place, int w, int h, bool mirror = false) {
        auto key = std::make_tuple(place, w, h, mirror);
        auto it = framed_made.find(key);
        if (it == framed_made.end()) it = framed_made.emplace(key, make_framed(place, w, h, mirror)).first;
        return it->second;
    }

    Picture make_framed(const FacePlace& place, int w, int h, bool mirror) const {
        double fx = place.fx, fy = place.fy, chin = place.chin;
        const Picture* img = &pictures.at(place.kind);
        Face f = faces.at(place.kind);
        Picture flipped;
        if (mirror) {
            flipped = img->mirrored();
            img = &flipped;
            f.x = img->w - f.x;
            fx = 1.0 - fx;
        }
        double scale = chin * h / f.chin;
        int64_t sw = std::max<int64_t>(1, pyround(img->w * scale)), sh = std::max<int64_t>(1, pyround(img->h * scale));
        Picture scaled = image::resized(*img, static_cast<int>(sw), static_cast<int>(sh));
        Picture out(h, w, 4);
        int64_t x0 = pyround(f.x * scale - fx * w), y0 = pyround(f.y * scale - fy * h);
        int64_t sx0 = std::max<int64_t>(x0, 0), sy0 = std::max<int64_t>(y0, 0);
        int64_t sx1 = std::min<int64_t>(x0 + w, sw), sy1 = std::min<int64_t>(y0 + h, sh);
        if (sx1 > sx0 && sy1 > sy0)
            for (int64_t y = sy0; y < sy1; ++y)
                std::copy(scaled.at(static_cast<int>(y), static_cast<int>(sx0)),
                          scaled.at(static_cast<int>(y), static_cast<int>(sx0)) + (sx1 - sx0) * 4,
                          out.at(static_cast<int>(y - y0), static_cast<int>(sx0 - x0)));
        return out;
    }

    Picture title_name(int w, int h) {
        auto key = std::make_pair(w, h);
        auto it = names_made.find(key);
        if (it == names_made.end()) {
            std::optional<Picture> pic;
            if (letters && !short_name.empty()) pic = letters->picture(short_name);
            Picture made;
            if (!pic) {
                made = name_picture(w, h);
            } else {
                made = *pic;
                if (made.h != h)
                    made = image::resized(made, static_cast<int>(std::max<int64_t>(
                                                    1, pyround(static_cast<double>(made.w) * h / made.h))),
                                          h);
            }
            it = names_made.emplace(key, std::move(made)).first;
        }
        return it->second;
    }

    Picture name_picture(int w, int h, double height = 0.6) const {
        int y0 = -1, y1 = -1, x0 = -1, x1 = -1;
        for (int y = 0; y < name.h; ++y)
            for (int x = 0; x < name.w; ++x)
                if (name.at(y, x)[3] > 0.05f) {
                    y0 = y0 < 0 ? y : y0, y1 = y;
                    x0 = x0 < 0 ? x : std::min(x0, x), x1 = std::max(x1, x);
                }
        Picture out(h, w, 4);
        if (y0 < 0) return out;
        Picture a = name.crop(y0, y1 + 1, x0, x1 + 1);
        int64_t nh = std::max<int64_t>(1, pyround(h * height));
        int64_t nw = std::max<int64_t>(1, pyround(static_cast<double>(a.w) * nh / a.h));
        if (nw > w - 2) nw = w - 2, nh = std::max<int64_t>(1, pyround(static_cast<double>(a.h) * (w - 2) / a.w));
        int64_t ox = floordiv(w - nw, 2), oy = floordiv(h - nh, 2);
        Picture r = image::resized(a, static_cast<int>(nw), static_cast<int>(nh));
        for (int64_t y = 0; y < nh; ++y)
            std::copy(r.at(static_cast<int>(y), 0), r.at(static_cast<int>(y), 0) + nw * 4,
                      out.at(static_cast<int>(oy + y), static_cast<int>(ox)));
        return out;
    }
};

// ------------------------------------------------------------------------------------------------ encoding

// The BC3 encodings of new pictures (nut.make_texture(picture, gidx, fmt=2, mips=1)), each different picture encoded
// once, on threads while the next ones are made (Encoder)
class Encoder {
public:
    struct Job {
        image::Bytes picture;
        std::string encoded;
        bool done = false;
    };
    struct Texture {
        int w, h;
        int64_t gidx;
        std::shared_ptr<Job> job;
    };

    explicit Encoder(const std::function<void()>& stop) : stop_(stop) {
        unsigned n = std::max(1u, std::min<unsigned>(ENCODE_THREADS, std::thread::hardware_concurrency()));
        for (unsigned i = 0; i < n; ++i) threads_.emplace_back([this] { work(); });
    }
    ~Encoder() { close(); }

    Texture texture(image::Bytes picture, int64_t gidx) {
        auto digest = launcher::sha256(std::string_view(reinterpret_cast<const char*>(picture.px.data()), picture.px.size()));
        std::string key = std::to_string(picture.w) + "x" + std::to_string(picture.h) + ":" +
                          std::string(reinterpret_cast<const char*>(digest.data()), digest.size());
        Texture t{picture.w, picture.h, gidx, nullptr};
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = made_.find(key);
        if (it != made_.end()) {
            t.job = it->second;
            return t;
        }
        t.job = std::make_shared<Job>();
        t.job->picture = std::move(picture);
        made_.emplace(std::move(key), t.job);
        queue_.push_back(t.job);
        wake_.notify_one();
        return t;
    }

    std::string written(const std::vector<Texture>& textures) {
        std::vector<nut::Texture> out;
        for (const Texture& t : textures) {
            {
                std::unique_lock<std::mutex> lock(mutex_);
                while (!t.job->done) {
                    if (failed_) std::rethrow_exception(failed_);
                    done_.wait_for(lock, std::chrono::milliseconds(100));
                    lock.unlock();
                    stop_();
                    lock.lock();
                }
            }
            nut::Texture n;
            n.fmt = 2, n.w = t.w, n.h = t.h, n.gidx = static_cast<uint32_t>(t.gidx);
            n.mips.push_back(t.job->encoded);
            out.push_back(std::move(n));
        }
        return nut::write(out);
    }

    void close() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closing_ = true;
            queue_.clear();
            wake_.notify_all();
        }
        for (std::thread& t : threads_)
            if (t.joinable()) t.join();
        threads_.clear();
    }

private:
    void work() {
        while (true) {
            std::shared_ptr<Job> job;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                wake_.wait(lock, [this] { return closing_ || !queue_.empty(); });
                if (queue_.empty()) return;
                job = queue_.front();
                queue_.pop_front();
            }
            try {
                std::string e = bc::encode_bc3(job->picture);
                std::lock_guard<std::mutex> lock(mutex_);
                job->encoded = std::move(e);
                job->picture = image::Bytes();
                job->done = true;
            } catch (...) {
                std::lock_guard<std::mutex> lock(mutex_);
                failed_ = std::current_exception();
            }
            done_.notify_all();
        }
    }

    std::function<void()> stop_;
    std::mutex mutex_;
    std::condition_variable wake_, done_;
    std::deque<std::shared_ptr<Job>> queue_;
    std::map<std::string, std::shared_ptr<Job>> made_;
    std::vector<std::thread> threads_;
    bool closing_ = false;
    std::exception_ptr failed_;
};

// ------------------------------------------------------------------------------------------------ layouts

std::string code_label(const std::string& label, const std::string& code) {
    // re.search(r'(?:^|(?<=_))pau(?=_|$)', label): Paul's code token replaced
    for (size_t at = label.find(PAUL); at != std::string::npos; at = label.find(PAUL, at + 1)) {
        bool before = at == 0 || label[at - 1] == '_';
        bool after = at + 3 == label.size() || label[at + 3] == '_';
        if (before && after) return label.substr(0, at) + code + label.substr(at + 3);
    }
    return {};
}

bool has_code_token(const std::string& label) { return !code_label(label, "x").empty(); }

std::string number_key(double v) {
    uint64_t u;
    std::memcpy(&u, &v, 8);
    return std::to_string(u);
}

std::string shape_key(const lmb::Shape& shape) {      // _shape_key
    const lmb::Graphic& g = shape.graphics.at(0);
    auto b = g.uv_box();
    return std::to_string(shape.id) + "/" + std::to_string(g.atlas.value_or(-1)) + "/" + number_key(b[0]) + "," +
           number_key(b[1]) + "," + number_key(b[2]) + "," + number_key(b[3]);
}

// numpy's a[start:stop] bounds of one axis
std::pair<int64_t, int64_t> py_slice(int64_t start, int64_t stop, int64_t n) {
    auto fix = [n](int64_t i) { return i < 0 ? std::max<int64_t>(i + n, 0) : std::min(i, n); };
    int64_t a = fix(start), b = fix(stop);
    return {a, std::max(a, b)};
}

const std::vector<double>& pick(const std::vector<std::vector<double>>& table, int64_t at) {
    int64_t n = static_cast<int64_t>(table.size()), k = at < 0 ? at + n : at;
    if (k < 0 || k >= n) throw std::runtime_error("list index out of range (LMB table)");
    return table[static_cast<size_t>(k)];
}

// _place_xy: where placement c puts its object
std::optional<std::pair<double, double>> place_xy(lmb::Lmb& lm, const lmb::Child& c) {
    if (c.posflags == lmb::POS_MATRIX) {
        const auto& m = pick(lm.matrices(), c.posid);
        return std::make_pair(m.at(4), m.at(5));
    }
    if (c.posflags == lmb::POS_POSITION) {
        const auto& p = pick(lm.positions(), c.posid);
        return std::make_pair(p.at(0), p.at(1));
    }
    return std::nullopt;
}

std::pair<double, double> y_extent(lmb::Lmb& lm, int64_t cid, int depth = 0) {
    if (lmb::Shape* s = lm.shape(cid)) {
        if (s->graphics.empty()) return {0.0, 0.0};
        double top = 0, bottom = 0;
        for (size_t k = 0; k < s->graphics.size(); ++k) {
            auto b = s->graphics[k].xy_box();
            top = k == 0 ? b[1] : std::min(top, b[1]);
            bottom = k == 0 ? b[3] : std::max(bottom, b[3]);
        }
        return {top, bottom};
    }
    lmb::Sprite* sp = lm.sprite(cid);
    if (!sp || sp->frames.empty() || depth > 8) return {0.0, 0.0};
    std::vector<double> ends;
    for (const auto& c : sp->frames[0]->children) {
        if (c->kind != lmb::Child::PLACE || c->mode != lmb::MODE_PLACE) continue;
        auto [top, bottom] = y_extent(lm, c->chr, depth + 1);
        double scale = c->posflags == lmb::POS_MATRIX ? pick(lm.matrices(), c->posid).at(3) : 1.0;
        auto xy = place_xy(lm, *c);
        double y = xy && xy->second != 0.0 ? xy->second : 0.0;
        ends.push_back(y + top * scale), ends.push_back(y + bottom * scale);
    }
    if (ends.empty()) return {0.0, 0.0};
    double lo = ends[0], hi = ends[0];
    for (double e : ends) lo = std::min(lo, e), hi = std::max(hi, e);
    return {lo, hi};
}

double card_offset(lmb::Lmb& lm, const lmb::Sprite& panel, const lmb::Sprite& other) {
    auto places = [&](const lmb::Sprite& sprite) {
        std::vector<std::pair<int64_t, double>> out;
        std::set<int64_t> seen;
        std::vector<const lmb::Frame*> frames;
        for (const auto& f : sprite.frames) frames.push_back(f.get());
        std::stable_sort(frames.begin(), frames.end(), [](const lmb::Frame* a, const lmb::Frame* b) {
            return a->index < b->index;
        });
        for (const lmb::Frame* f : frames)
            for (const auto& c : f->children) {
                if (c->kind != lmb::Child::PLACE || c->mode != lmb::MODE_PLACE) continue;
                auto xy = place_xy(lm, *c);
                if (xy && !seen.count(c->chr)) seen.insert(c->chr), out.emplace_back(c->chr, xy->second);
            }
        return out;
    };
    auto mine = places(panel), theirs = places(other);
    for (const auto& [cid, y] : mine)
        for (const auto& [tid, ty] : theirs)
            if (tid == cid) return ty - y;
    return 0.0;
}

// What the Layouts of one layout share (Title): its atlases decoded, the title's stacks and what compose takes
struct Title {
    std::map<int64_t, Picture> decoded;
    std::map<std::string, std::optional<Stack>> stacks;
    std::map<std::string, Base> bases;
    Encoder* encoder;
    const Base& base(const std::string& stack_key, const Stack& stack, const std::string& backdrop) {
        std::string key = stack_key + "|" + backdrop;
        auto it = bases.find(key);
        if (it == bases.end()) it = bases.emplace(key, compose_base(stack, backdrop)).first;
        return it->second;
    }
};

struct NewPicture {
    int64_t cid;
    lmb::Shape like;
    Picture picture;
};

class Layout {
public:
    Layout(lmb::Lmb& lm, const nut::Nut& textures, Sources& sources, std::string code,
           const std::vector<std::string>& codes, packs::Place cell, Title& title)
        : lm_(lm), sources_(sources), code_(std::move(code)), codes_(codes), cell_(std::move(cell)), title_(title) {
        for (const nut::Texture& t : textures.textures)
            if (t.gidx) atlases_.emplace(*t.gidx, &t);
    }

    bool changed = false, grey = false;

    bool has_atlas(const std::optional<int64_t>& aid) const { return aid && atlases_.count(*aid); }

    const Picture& atlas(int64_t aid) {
        auto it = title_.decoded.find(aid);
        if (it == title_.decoded.end()) it = title_.decoded.emplace(aid, image::to_float(nut::decode(*atlases_.at(aid)))).first;
        return it->second;
    }

    // a shape's picture (its first graphic's region of its atlas) and the region's size (w, h)
    std::pair<Picture, std::pair<int64_t, int64_t>> shape_picture(const lmb::Shape& shape) {
        const lmb::Graphic& g = shape.graphics.at(0);
        const Picture& a = atlas(*g.atlas);
        auto b = g.uv_box();
        int64_t x0 = pyround(b[0] * a.w), y0 = pyround(b[1] * a.h), x1 = pyround(b[2] * a.w), y1 = pyround(b[3] * a.h);
        auto [ya, yb] = py_slice(y0, y1, a.h);
        auto [xa, xb] = py_slice(x0, x1, a.w);
        return {a.crop(static_cast<int>(ya), static_cast<int>(yb), static_cast<int>(xa), static_cast<int>(xb)),
                {x1 - x0, y1 - y0}};
    }

    lmb::Frame* label_frame(lmb::Sprite& sprite, const lmb::Labels& labels, const std::string& name, bool last) {
        if (!last) return sprite.frame(labels[name], true);
        auto [start, end] = lm_.label_span(sprite, name);
        return end - start > 1 ? sprite.frame(end - 1) : nullptr;
    }

    // every fighter's picture at `depth` of its label, resized to `size` (fighters_pictures); its key in the Title
    std::pair<std::string, const std::optional<Stack>*> fighters_pictures(lmb::Sprite& sprite, const lmb::Labels& labels,
                                                                         const std::string& prefix,
                                                                         const std::string& suffix, int64_t depth,
                                                                         std::pair<int64_t, int64_t> size, bool last) {
        std::vector<lmb::Shape*> shapes;
        for (const std::string& code : codes_) {
            std::string name = prefix + code + suffix;
            if (!labels.has(name)) continue;
            lmb::Frame* key = label_frame(sprite, labels, name, last);
            lmb::Child* hit = nullptr;
            if (key)
                for (const auto& c : key->children)
                    if (c->kind == lmb::Child::PLACE && c->depth == depth && c->mode != lmb::MODE_MOVE) {
                        hit = c.get();
                        break;
                    }
            lmb::Shape* shape = hit ? lm_.shape(hit->chr) : nullptr;
            if (!shape || shape->graphics.empty() || !has_atlas(shape->graphics[0].atlas)) continue;
            shapes.push_back(shape);
        }
        std::string key = "fighters";
        for (lmb::Shape* s : shapes) key += ";" + shape_key(*s);
        key += ";" + std::to_string(size.first) + "x" + std::to_string(size.second);
        auto it = title_.stacks.find(key);
        if (it == title_.stacks.end()) {
            Stack out;
            for (lmb::Shape* s : shapes) {
                Picture pic = shape_picture(*s).first;
                if (pic.empty()) continue;
                if (pic.w == size.first && pic.h == size.second) out.add(pic);
                else out.add(image::resized(pic, static_cast<int>(size.first), static_cast<int>(size.second)));
            }
            std::optional<Stack> made;
            if (out.size()) made = std::move(out);
            it = title_.stacks.emplace(key, std::move(made)).first;
        }
        return {key, &it->second};
    }

    void add_labels() {
        for (lmb::Sprite* sprite : lm_.sprites()) {
            lmb::Labels labels = lm_.labels_of(*sprite);
            std::vector<std::string> pauls;
            for (const auto& [n, _] : labels.items)
                if (has_code_token(n)) pauls.push_back(n);
            for (const std::string& paul : pauls) {
                std::string made = code_label(paul, code_);
                if (labels.has(made)) continue;
                std::string prefix, suffix;
                if (paul.rfind(PAUL, 0) == 0) {
                    prefix = "", suffix = paul.substr(3);
                } else {
                    // re.split(r'(?<=_)pau(?=_|$)', paul, maxsplit=1)
                    size_t at = std::string::npos;
                    for (size_t k = paul.find(PAUL); k != std::string::npos; k = paul.find(PAUL, k + 1))
                        if (k > 0 && paul[k - 1] == '_' && (k + 3 == paul.size() || paul[k + 3] == '_')) {
                            at = k;
                            break;
                        }
                    prefix = paul.substr(0, at), suffix = paul.substr(at + 3);
                }
                auto char_map = own_shapes(*sprite, labels, paul, prefix, suffix);
                lm_.add_label_like(*sprite, paul, made, char_map);
                changed = true;
            }
        }
    }

    std::map<int64_t, int64_t> own_shapes(lmb::Sprite& sprite, const lmb::Labels& labels, const std::string& paul,
                                          const std::string& prefix, const std::string& suffix) {
        static const std::regex game_drawn("^p[12]_chara_waku_$");
        std::vector<std::string> names;
        for (const std::string& c : codes_)
            if (c != PAUL && labels.has(prefix + c + suffix)) names.push_back(prefix + c + suffix);
        std::map<int64_t, int64_t> char_map;
        bool drawn = std::regex_match(prefix, game_drawn);
        for (bool last : {false, true}) {
            lmb::Frame* mine = label_frame(sprite, labels, paul, last);
            if (!mine || (drawn && !last)) continue;
            std::vector<lmb::Frame*> others;
            for (const std::string& n : names) others.push_back(label_frame(sprite, labels, n, last));
            for (size_t ci = 0; ci < mine->children.size(); ++ci) {
                lmb::Child& c = *mine->children[ci];
                lmb::Shape* shape = c.kind == lmb::Child::PLACE && c.mode != lmb::MODE_MOVE ? lm_.shape(c.chr) : nullptr;
                if (!shape || char_map.count(shape->id)) continue;
                std::vector<std::vector<int64_t>> theirs;
                for (lmb::Frame* o : others) {
                    if (!o) continue;
                    std::vector<int64_t> t;
                    for (const auto& x : o->children)
                        if (x->kind == lmb::Child::PLACE && x->depth == c.depth && x->mode != lmb::MODE_MOVE)
                            t.push_back(x->chr);
                    theirs.push_back(std::move(t));
                }
                bool every = !theirs.empty();
                for (const auto& t : theirs) every = every && t == std::vector<int64_t>{shape->id};
                if (every) continue;
                if (shape->graphics.empty() || !has_atlas(shape->graphics[0].atlas)) continue;
                auto [pic, size] = shape_picture(*shape);
                if (!std::min(size.first, size.second)) continue;
                if (prefix.find("name") != std::string::npos || (last && drawn)) {
                    char_map[shape->id] = new_shape(*shape, sources_.title_name(static_cast<int>(size.first),
                                                                                static_cast<int>(size.second)));
                    continue;
                }
                auto [stack_key, stack] = fighters_pictures(sprite, labels, prefix, suffix, c.depth, size, last);
                bool mirror = false;
                if (prefix.find("p2") != std::string::npos) {
                    std::string p1 = prefix;
                    for (size_t k = p1.find("p2"); k != std::string::npos; k = p1.find("p2", k + 2)) p1.replace(k, 2, "p1");
                    const std::optional<Stack>* ref = player_one(sprite, labels, p1, suffix, c.depth, size, last);
                    mirror = ref && *ref && mirrored(ref->value().picture(0), pic);
                }
                FacePlace place = face_place(static_cast<int>(size.first), static_cast<int>(size.second));
                Picture mine_pic = sources_.framed(place, static_cast<int>(size.first), static_cast<int>(size.second), mirror);
                Picture picture = *stack && (*stack)->size() >= 3
                                      ? compose(title_.base(stack_key, **stack, sources_.backdrop), mine_pic)
                                      : mine_pic;
                char_map[shape->id] = new_shape(*shape, picture);
            }
        }
        return char_map;
    }

    const std::optional<Stack>* player_one(lmb::Sprite& sprite, const lmb::Labels& labels, const std::string& prefix,
                                           const std::string& suffix, int64_t depth, std::pair<int64_t, int64_t> size,
                                           bool last) {
        std::string paul = prefix + PAUL + suffix;
        if (!labels.has(paul)) {
            for (lmb::Sprite* other : lm_.sprites()) {
                lmb::Labels theirs = lm_.labels_of(*other);
                if (theirs.has(paul)) return fighters_pictures(*other, theirs, prefix, suffix, depth, size, last).second;
            }
            return nullptr;
        }
        return fighters_pictures(sprite, labels, prefix, suffix, depth, size, last).second;
    }

    int64_t new_shape(const lmb::Shape& like0, const Picture& picture) {
        lmb::Shape like = like0;
        int64_t w = shape_picture(like0).second.first;
        double scale = w ? static_cast<double>(picture.w) / static_cast<double>(w) : 1.0;
        if (std::fabs(scale - 1.0) > 1e-6) {
            auto b = like.graphics.at(0).xy_box();
            double cx = (b[0] + b[2]) / 2;
            for (lmb::Graphic& g : like.graphics)
                for (auto& v : g.verts) v[0] = cx + (v[0] - cx) * scale;
        }
        int64_t cid = lm_.take_id();
        new_.push_back({cid, like, picture});
        lmb::Graphic first = like.graphics.at(0);
        lm_.add_shape(cid, {first});
        return cid;
    }

    void add_cell() {
        auto below = lm_.find_named("face_panel_" + cell_.anchor);
        auto beside = lm_.find_named(std::string("face_panel_") + GRID_BESIDE);
        std::vector<std::vector<lmb::Hit>> pitch, rows;
        for (const char* c : PITCH_FROM) pitch.push_back(lm_.find_named(std::string("face_panel_") + c));
        for (const char* c : ROW_PITCH_FROM) rows.push_back(lm_.find_named(std::string("face_panel_") + c));
        if (below.empty() || beside.empty() || pitch[0].empty() || pitch[1].empty() || rows[0].empty() ||
            rows[1].empty() || !lm_.find_named("face_panel_" + code_).empty())
            return;
        lmb::Sprite* grid = below[0].sprite;
        lmb::Child* place = below[0].place;
        lmb::Sprite* panel = lm_.sprite(place->chr);
        lmb::Sprite* other = lm_.sprite(beside[0].place->chr);
        if (!panel || !other) return;
        std::set<int64_t> theirs;
        other->each_child([&](lmb::Frame&, lmb::Child& c) {
            if (c.kind == lmb::Child::PLACE) theirs.insert(c.chr);
        });
        std::map<int64_t, int64_t> char_map;
        auto [stack_key, stack] = panel_pictures();
        std::vector<lmb::Child*> children;
        panel->each_child([&](lmb::Frame&, lmb::Child& c) { children.push_back(&c); });
        for (lmb::Child* c : children) {
            lmb::Shape* shape = c->kind == lmb::Child::PLACE ? lm_.shape(c->chr) : nullptr;
            if (!shape || theirs.count(shape->id) || char_map.count(shape->id)) continue;
            auto [pic, size] = shape_picture(*shape);
            Picture mine = sources_.framed(face_place(static_cast<int>(size.first), static_cast<int>(size.second)),
                                           static_cast<int>(size.first), static_cast<int>(size.second));
            if (grey) mine = greyed(mine);
            bool ok = stack && *stack && (*stack)->h == size.second && (*stack)->w == size.first;
            char_map[shape->id] =
                new_shape(*shape, ok ? compose(title_.base(stack_key, **stack, sources_.backdrop), mine) : mine);
        }
        std::vector<std::optional<std::pair<double, double>>> xs_, ys_;
        auto top = place_xy(lm_, *beside[0].place);
        auto x0 = place_xy(lm_, *pitch[0][0].place), x1 = place_xy(lm_, *pitch[1][0].place);
        auto r0 = place_xy(lm_, *rows[0][0].place), r1 = place_xy(lm_, *rows[1][0].place);
        if (!top || !x0 || !x1 || !r0 || !r1) return;
        if (char_map.empty()) throw std::runtime_error("max() arg is an empty sequence");
        int64_t highest = 0;
        for (const auto& [_, v] : char_map) highest = std::max(highest, v);
        int64_t sid = lm_.take_id(grid->id, std::max(panel->id, highest));
        lm_.clone_sprite(panel->id, sid, char_map);
        double dx = (x1->first - x0->first) * cell_.columns;
        bool in_top = cell_.grid_row <= 0;
        double row_pitch = r1->second - r0->second;
        double y;
        if (in_top) {
            y = top->second + card_offset(lm_, *panel, *other) + row_pitch * cell_.grid_row;
        } else {
            auto xy = place_xy(lm_, *place);
            if (!xy) throw std::runtime_error("unsupported operand type(s) for +: 'NoneType' and 'float'");
            y = xy->second;
        }
        std::vector<std::pair<int64_t, std::optional<double>>> panels;
        const auto& symbols = lm_.symbols();
        grid->each_child([&](lmb::Frame&, lmb::Child& c) {
            if (c.kind == lmb::Child::PLACE && c.mode == lmb::MODE_PLACE && c.name &&
                symbols.at(static_cast<size_t>(c.name)).rfind("face_panel_", 0) == 0) {
                auto xy = place_xy(lm_, c);
                panels.emplace_back(c.depth, xy ? std::optional<double>(xy->second) : std::nullopt);
            }
        });
        std::optional<int64_t> above;
        for (const auto& [d, py] : panels)
            if (py && *py <= y + row_pitch / 2) above = above ? std::max(*above, d) : d;
        if (!above && panels.empty()) throw std::runtime_error("min() arg is an empty sequence");
        int64_t depth = 0;
        if (above) {
            depth = *above + 1;
        } else {
            depth = panels[0].first;
            for (const auto& [d, _] : panels) depth = std::min(depth, d);
        }
        lm_.insert_depth(*grid, depth);
        auto to_cell = [&](std::vector<double> m) {
            m.at(4) += dx;
            if (in_top) m.at(5) = y;
            return m;
        };
        auto to_cell_position = [&](std::vector<double> p) {
            p.at(0) += dx;
            if (in_top) p.at(1) = y;
            return p;
        };
        lm_.clone_depth(*grid, place->depth, depth, sid, "face_panel_" + code_, to_cell, to_cell_position);
        changed = true;
    }

    std::pair<std::string, const std::optional<Stack>*> panel_pictures() {
        std::vector<lmb::Sprite*> sprites;
        for (const std::string& code : codes_) {
            auto hit = lm_.find_named("face_panel_" + code);
            if (!hit.empty())
                if (lmb::Sprite* sp = lm_.sprite(hit[0].place->chr)) sprites.push_back(sp);
        }
        std::vector<lmb::Shape*> shapes;
        for (size_t i = 0; i < sprites.size(); ++i) {
            lmb::Sprite* nxt = sprites[(i + 1) % sprites.size()];
            std::set<int64_t> theirs;
            nxt->each_child([&](lmb::Frame&, lmb::Child& c) {
                if (c.kind == lmb::Child::PLACE) theirs.insert(c.chr);
            });
            lmb::Shape* own = nullptr;
            sprites[i]->each_child([&](lmb::Frame&, lmb::Child& c) {
                if (own || c.kind != lmb::Child::PLACE) return;
                lmb::Shape* s = lm_.shape(c.chr);
                if (s && !theirs.count(c.chr)) own = s;
            });
            if (own) shapes.push_back(own);
        }
        static const std::optional<Stack> none;
        if (shapes.size() < 3) return {"", &none};
        std::string key = "panels";
        for (lmb::Shape* s : shapes) key += ";" + shape_key(*s);
        auto it = title_.stacks.find(key);
        if (it == title_.stacks.end()) {
            std::vector<std::pair<Picture, std::pair<int64_t, int64_t>>> pics;
            for (lmb::Shape* s : shapes) pics.push_back(shape_picture(*s));
            // max(set(sizes), key=count): the commonest size (a tie: see NOTES, none seen in the title)
            std::map<std::pair<int64_t, int64_t>, int> count;
            for (const auto& p : pics) count[p.second] += 1;
            std::pair<int64_t, int64_t> size = pics[0].second;
            for (const auto& [s, n] : count)
                if (n > count[size]) size = s;
            Stack out;
            for (const auto& p : pics)
                if (p.second == size) out.add(p.first);
            it = title_.stacks.emplace(key, std::optional<Stack>(std::move(out))).first;
        }
        return {key, &it->second};
    }

    // the new pictures on a new texture page (pages): its texture, if any
    std::optional<Encoder::Texture> pages() {
        if (new_.empty()) return std::nullopt;
        std::vector<NewPicture*> items;
        for (NewPicture& n : new_) items.push_back(&n);
        std::stable_sort(items.begin(), items.end(), [](const NewPicture* a, const NewPicture* b) {
            return -a->picture.h < -b->picture.h;
        });
        struct At {
            NewPicture* n;
            int64_t x, y;
        };
        std::vector<At> placed;
        int64_t x = 0, y = 0, row = 0, width = 0;
        for (NewPicture* n : items) {
            int64_t h = n->picture.h, w = n->picture.w;
            if (x + w > PAGE_WIDTH) x = 0, y = y + row + 4, row = 0;
            placed.push_back({n, x, y});
            x += w + 4;
            row = std::max(row, h);
            width = std::max(width, x);
        }
        int64_t pw = (width + 3) & ~int64_t(3), ph = (y + row + 3) & ~int64_t(3);
        Picture page(static_cast<int>(ph), static_cast<int>(pw), 4);
        int64_t aid = lm_.add_atlas(static_cast<int>(pw), static_cast<int>(ph));
        for (const At& a : placed) {
            const Picture& pic = a.n->picture;
            for (int r = 0; r < pic.h; ++r)
                std::copy(pic.at(r, 0), pic.at(r, 0) + static_cast<size_t>(pic.w) * 4,
                          page.at(static_cast<int>(a.y) + r, static_cast<int>(a.x)));
            lmb::Shape* shape = lm_.shape(a.n->cid);
            std::array<double, 4> box = {static_cast<double>(a.x) / pw, static_cast<double>(a.y) / ph,
                                         static_cast<double>(a.x + pic.w) / pw, static_cast<double>(a.y + pic.h) / ph};
            std::vector<lmb::Graphic> graphics;
            for (const lmb::Graphic& g : a.n->like.graphics) graphics.push_back(remap(g, a.n->like.graphics.at(0), box));
            shape->graphics = std::move(graphics);
        }
        return title_.encoder->texture(image::to_uint8(page), aid);
    }

    static lmb::Graphic remap(const lmb::Graphic& g, const lmb::Graphic& first, const std::array<double, 4>& box) {
        auto b = first.uv_box();
        lmb::Graphic out;
        out.atlas = std::nullopt, out.fill = g.fill, out.indices = g.indices;
        for (const auto& v : g.verts) {
            double su = b[2] > b[0] ? (v[2] - b[0]) / (b[2] - b[0]) : 0.0;
            double sv = b[3] > b[1] ? (v[3] - b[1]) / (b[3] - b[1]) : 0.0;
            out.verts.push_back({v[0], v[1], box[0] + su * (box[2] - box[0]), box[1] + sv * (box[3] - box[1])});
        }
        return out;
    }

    const std::map<int64_t, const nut::Texture*>& atlases() const { return atlases_; }

private:
    lmb::Lmb& lm_;
    Sources& sources_;
    std::string code_;
    const std::vector<std::string>& codes_;
    packs::Place cell_;
    Title& title_;
    std::map<int64_t, const nut::Texture*> atlases_;
    std::vector<NewPicture> new_;
};

// four_rows: a select screen's layout made for the grid with a new top row (ROWS_DOWN)
bool four_rows(lmb::Lmb& lm) {
    static const std::regex grid_line("^face_waku_up_line"), random_panel("^(sentaku_)?random_face_panel");
    auto y_of = [&](const std::string& name) -> std::optional<double> {
        auto hit = lm.find_named(name);
        if (!hit.empty() && hit[0].place->posflags == lmb::POS_MATRIX) return pick(lm.matrices(), hit[0].place->posid).at(5);
        return std::nullopt;
    };
    auto hit = lm.find_named(std::string("face_panel_") + ROW_PITCH_FROM[0]);
    auto random = lm.find_named("random_face_panel");
    if (hit.empty() || random.empty() || !place_xy(lm, *random[0].place)) return false;
    lmb::Sprite* grid = hit[0].sprite;
    auto [ey0, ey1] = y_extent(lm, random[0].place->chr);
    double ry = place_xy(lm, *random[0].place)->second;
    std::pair<double, double> old = {ry + ey0, ry + ey1}, made = {old.first, old.second + ROWS_DOWN};
    double scale = (made.second - made.first) / (old.second - old.first);
    auto line = y_of("face_waku_up_line_2");
    lmb::Labels labels = lm.labels_of(*grid);
    int64_t stage = labels.has(STAGE_LABEL) ? labels[STAGE_LABEL] : (int64_t(1) << 30);
    int64_t out = labels.has(OUT_LABEL) ? labels[OUT_LABEL] : (int64_t(1) << 30);
    struct Kind {
        bool stretch;
        double dy;
    };
    auto kind_of = [&](const lmb::Child& c, double y, int64_t index) -> std::optional<Kind> {
        std::string name = c.name ? lm.symbols().at(static_cast<size_t>(c.name)) : std::string();
        if (name.empty() && index >= out) return std::nullopt;
        if (name.rfind("face_panel_", 0) == 0) return Kind{false, ROWS_DOWN};
        if (std::regex_search(name, grid_line) || (name.empty() && line && std::fabs(y - *line) <= 3)) return std::nullopt;
        if (std::regex_search(name, random_panel) ||
            (name.empty() && old.first <= y && y <= old.second && [&] {
                auto [t, b] = y_extent(lm, c.chr);
                return std::fabs(b - t) >= 0.8 * (old.second - old.first);
            }()))
            return Kind{true, 0};
        if (name == "choose_your_character_moji") return Kind{false, 1000.0};
        if (name == "face_waku_under_line") return Kind{false, ROWS_DOWN};
        if (name == "spacer_left" || name == "spacer_right" || (name.empty() && y >= old.first)) return Kind{false, ROWS_DOWN};
        return std::nullopt;
    };
    auto position = [&](const lmb::Child& c) -> std::optional<double> {
        if (c.posflags == lmb::POS_MATRIX) return pick(lm.matrices(), c.posid).at(5);
        if (c.posflags == lmb::POS_POSITION) return pick(lm.positions(), c.posid).at(1);
        return std::nullopt;
    };
    auto move = [&](lmb::Child& c, const std::optional<Kind>& kind) {
        if (!kind || c.posflags == lmb::POS_NONE) return;
        if (!kind->stretch) {
            if (c.posflags == lmb::POS_MATRIX) {
                auto m = pick(lm.matrices(), c.posid);
                m.at(5) += kind->dy;
                c.posid = static_cast<int64_t>(lm.add_record(lmb::T_MATRICES, m));
            } else {
                auto p = pick(lm.positions(), c.posid);
                p.at(1) += kind->dy;
                c.posid = static_cast<int64_t>(lm.add_record(lmb::T_POSITIONS, p));
            }
            return;
        }
        std::vector<double> m;
        if (c.posflags == lmb::POS_MATRIX) {
            m = pick(lm.matrices(), c.posid);
        } else {
            const auto& p = pick(lm.positions(), c.posid);
            m = {1.0, 0.0, 0.0, 1.0, p.at(0), p.at(1)};
            c.posflags = lmb::POS_MATRIX;
        }
        m.at(1) *= scale;
        m.at(3) *= scale;
        m.at(5) = made.first + (m.at(5) - old.first) * scale;
        c.posid = static_cast<int64_t>(lm.add_record(lmb::T_MATRICES, m));
    };
    std::map<int64_t, std::optional<Kind>> kinds;
    std::vector<lmb::Frame*> frames;
    for (const auto& f : grid->frames) frames.push_back(f.get());
    std::stable_sort(frames.begin(), frames.end(), [](const lmb::Frame* a, const lmb::Frame* b) { return a->index < b->index; });
    for (lmb::Frame* f : frames) {
        if (f->index >= stage) break;
        for (auto& c : f->children) {
            if (c->kind == lmb::Child::REMOVE) {
                kinds.erase(c->depth);
            } else if (c->kind == lmb::Child::PLACE) {
                auto y = position(*c);
                if (c->mode == lmb::MODE_PLACE && y) kinds[c->depth] = kind_of(*c, *y, f->index);
                auto it = kinds.find(c->depth);
                move(*c, it == kinds.end() ? std::nullopt : it->second);
            }
        }
    }
    for (const auto& f : grid->keyframes) {
        if (f->index >= stage) continue;
        for (auto& c : f->children) {
            if (c->kind != lmb::Child::PLACE) continue;
            auto y = position(*c);
            if (y) move(*c, kind_of(*c, *y, f->index));
        }
    }
    return true;
}

// ------------------------------------------------------------------------------------------------ containers

std::vector<std::pair<uint32_t, uint32_t>> container_frames(const std::string& d) {
    uint32_t n = game::be32(d, 0);
    std::vector<std::pair<uint32_t, uint32_t>> out;
    for (uint32_t i = 0; i < n; ++i) out.emplace_back(game::be32(d, 4 + 8 * i), game::be32(d, 8 + 8 * i));
    return out;
}

std::string slice(const std::string& d, size_t o, size_t s) {
    o = std::min(o, d.size());
    return d.substr(o, std::min(s, d.size() - o));
}

std::string with_frames(const std::string& d, const std::vector<std::string>& frames) {
    std::vector<std::string> all;
    for (auto [o, s] : container_frames(d)) all.push_back(slice(d, o, s));
    all.insert(all.end(), frames.begin(), frames.end());
    size_t head = (4 + 8 * all.size() + 15) & ~size_t(15);
    std::string out(head, '\0');
    game::put_be32(out, 0, static_cast<uint32_t>(all.size()));
    for (size_t i = 0; i < all.size(); ++i) {
        game::put_be32(out, 4 + 8 * i, static_cast<uint32_t>(out.size()));
        game::put_be32(out, 8 + 8 * i, static_cast<uint32_t>(all[i].size()));
        out += all[i];
        out.append((16 - out.size() % 16) % 16, '\0');
    }
    return out;
}

// ------------------------------------------------------------------------------------------------ team bars

std::vector<std::map<std::string, std::string>> team_items(const std::string& text) {
    static const std::regex item(R"re(<Item\b([^>]*?)/?>)re"), attribute(R"re((\w+)="([^"]*)")re");
    std::vector<std::map<std::string, std::string>> out;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), item); it != std::sregex_iterator(); ++it) {
        std::string body = (*it)[1].str();
        std::map<std::string, std::string> attrs;
        for (auto a = std::sregex_iterator(body.begin(), body.end(), attribute); a != std::sregex_iterator(); ++a)
            attrs[(*a)[1].str()] = (*a)[2].str();
        out.push_back(std::move(attrs));
    }
    return out;
}

// int(text) of an attribute, as Python takes it (none: a ValueError)
std::optional<int64_t> py_int(const std::string& text) {
    size_t a = 0, b = text.size();
    auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; };
    while (a < b && ws(text[a])) ++a;
    while (b > a && ws(text[b - 1])) --b;
    bool neg = false;
    if (a < b && (text[a] == '+' || text[a] == '-')) neg = text[a] == '-', ++a;
    if (a == b) return std::nullopt;
    int64_t v = 0;
    bool digit_before = false;
    for (size_t i = a; i < b; ++i) {
        char c = text[i];
        if (c == '_' && digit_before && i + 1 < b && text[i + 1] >= '0' && text[i + 1] <= '9') {
            digit_before = false;
            continue;
        }
        if (c < '0' || c > '9') return std::nullopt;
        if (v > (std::numeric_limits<int64_t>::max() - 9) / 10) return std::nullopt;
        v = v * 10 + (c - '0'), digit_before = true;
    }
    return neg ? -v : v;
}

struct TeamRow {
    int64_t texid, u, v, w, h;
    std::string name;
};

std::string with_team_items(const std::string& text, const std::vector<TeamRow>& rows) {
    if (rows.empty()) return text;
    size_t end = text.rfind("</Root>");
    if (end == std::string::npos) throw std::runtime_error("substring not found");
    std::string newline = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    size_t last = end >= 2 ? text.rfind("/>", end - 2) : std::string::npos;
    size_t at;
    if (last != std::string::npos) {
        at = last + 2;
    } else {
        size_t gt = end ? text.rfind('>', end - 1) : std::string::npos;
        if (gt == std::string::npos) throw std::runtime_error("substring not found");
        at = gt + 1;
    }
    std::string lead;
    if (text.compare(at, newline.size(), newline) == 0) at += newline.size();
    else lead = newline;
    size_t first = team_items(text).size();
    std::string made;
    for (size_t i = 0; i < rows.size(); ++i) {
        const TeamRow& r = rows[i];
        made += "\t<Item id=\"" + std::to_string(first + i) + "\" texid=\"" + std::to_string(r.texid) + "\" u=\"" +
                std::to_string(r.u) + "\" v=\"" + std::to_string(r.v) + "\" width=\"" + std::to_string(r.w) +
                "\" height=\"" + std::to_string(r.h) + "\" name=\"" + r.name + "\" />" + newline;
    }
    return text.substr(0, at) + lead + made + text.substr(at);
}

// ------------------------------------------------------------------------------------------------ the build

image::Bytes decoded(const nut::Texture& t) { return nut::decode(t); }

std::string key_name(uint32_t key, const char* ext) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "keys/%08x.%s", key, ext);
    return buf;
}

}  // namespace

Files shared_files(game::Archives& archives, const game::Rpx&, const std::vector<Fighter>& fighters_in, bool new_row,
                   const std::set<std::string>& closed, const std::function<void(const std::string&)>& log,
                   const std::function<void(int done, int total)>& went_cb, const std::function<void()>& stop) {
    std::vector<Fighter> fighters = fighters_in;
    std::stable_sort(fighters.begin(), fighters.end(), [](const Fighter& a, const Fighter& b) { return a.slot < b.slot; });
    size_t entries = archives.count(LAYOUTS) ? archives.count(LAYOUTS) - 1 : 0;
    int total = static_cast<int>(fighters.size() + entries + 3), done = 0;
    auto went = [&] { went_cb(++done, total); };
    std::map<size_t, std::string> blobs;
    std::set<std::string> found;
    static const std::regex panel_code("^(?:.*_)?face_panel_([a-z]{3})$"), face_code("^face_([a-z]{3})$");
    for (size_t i = 0; i < entries; ++i) {
        std::string data = archives.entry(LAYOUTS, i);
        if (data.compare(0, 4, std::string("LMB\0", 4)) != 0) continue;
        for (const std::string& s : lmb::symbols_of(data)) {
            std::smatch m;
            if (std::regex_match(s, m, panel_code) || std::regex_match(s, m, face_code)) found.insert(m[1].str());
        }
        blobs.emplace(i, std::move(data));
    }
    for (const Fighter& f : fighters) found.erase(f.definition->code);
    std::vector<std::string> codes = {PAUL};
    for (const std::string& c : found)
        if (c != PAUL) codes.push_back(c);
    std::map<int, std::unique_ptr<Sources>> sources;
    for (const Fighter& f : fighters) {
        auto s = std::make_unique<Sources>(*f.definition, f.pack);
        s->short_name = f.definition->short_name;
        sources[f.slot] = std::move(s);
        went();
    }
    // the fighters' names in the title's lettering, learnt from the select screen's names
    std::optional<Letters> letters;
    for (size_t i = 0; i < entries && !fighters.empty(); ++i) {
        auto it = blobs.find(i);
        if (it == blobs.end() || it->second.find(std::string("p1_chara_waku_") + PAUL) == std::string::npos) continue;
        std::string nxt = archives.entry(LAYOUTS, i + 1);
        if (nxt.compare(0, 4, "NTP3") == 0) {
            lmb::Lmb lm = lmb::Lmb::read(it->second);
            nut::Nut textures = nut::read(nxt);
            Title title;
            title.encoder = nullptr;
            Layout layout(lm, textures, *sources[fighters[0].slot], PAUL, codes, packs::place(0), title);
            Letters learnt;
            bool got = false;
            for (lmb::Sprite* sprite : lm.sprites()) {
                lmb::Labels labels = lm.labels_of(*sprite);
                static const std::regex name_label("^p1_chara_waku_([a-z]+)$");
                for (const auto& [name, _] : labels.items) {
                    std::smatch m;
                    if (!std::regex_match(name, m, name_label) || !name_texts().count(m[1].str())) continue;
                    lmb::Frame* frame = layout.label_frame(*sprite, labels, name, true);
                    if (!frame) continue;
                    for (const auto& c : frame->children) {
                        lmb::Shape* shape =
                            c->kind == lmb::Child::PLACE && c->mode != lmb::MODE_MOVE ? lm.shape(c->chr) : nullptr;
                        if (shape && !shape->graphics.empty() && layout.has_atlas(shape->graphics[0].atlas))
                            learnt.learn(name_texts().at(m[1].str()), layout.shape_picture(*shape).first);
                    }
                }
                if (!learnt.glyphs.empty()) {
                    got = true;
                    break;
                }
            }
            if (got) letters = std::move(learnt);
        }
        if (letters) break;
    }
    for (const Fighter& f : fighters) {
        Sources& s = *sources[f.slot];
        s.letters = letters ? &*letters : nullptr;
        std::optional<Picture> made = letters ? letters->picture(s.short_name) : std::nullopt;
        log(std::string(f.definition->full_name) + " in the title's letters: " +
            (made ? std::to_string(made->w) + " x " + std::to_string(made->h) : "no (its game's name picture instead)"));
    }

    Encoder encoder(stop);
    Files files;            // (a name whose pictures are still being encoded is in it, empty, where the Python has it)
    std::map<std::string, std::vector<Encoder::Texture>> pending;
    int count = 0;
    for (size_t n = 0; n < entries; ++n) {
        if (n) went();
        auto blob = blobs.find(n);
        if (blob == blobs.end()) continue;
        std::string nxt = archives.entry(LAYOUTS, n + 1);
        if (nxt.compare(0, 4, "NTP3") != 0) continue;
        lmb::Lmb lm = lmb::Lmb::read(blob->second);
        nut::Nut textures = nut::read(nxt);
        Title title;
        title.encoder = &encoder;
        std::vector<Encoder::Texture> pages;
        bool changed = false;
        for (const Fighter& f : fighters) {
            packs::Place cell = packs::place(f.slot);
            if (!cell.has_cell) continue;
            bool any = false;
            for (const std::string& s : lm.symbols())
                if (has_code_token(s)) {
                    any = true;
                    break;
                }
            if (!any && !lm.has_symbol("face_panel_" + cell.anchor)) continue;
            Layout layout(lm, textures, *sources[f.slot], f.definition->code, codes, cell, title);
            layout.grey = closed.count(f.definition->code) && lm.has_symbol(SCRIPT_GRID);
            layout.add_labels();
            layout.add_cell();
            if (!layout.changed) continue;
            changed = true;
            if (auto tex = layout.pages()) {
                for (lmb::Shape* shape : lm.shapes())
                    for (lmb::Graphic& g : shape->graphics)
                        if (!g.atlas) g.atlas = tex->gidx;
                pages.push_back(*tex);
            }
        }
        if (!changed) continue;
        if (new_row) four_rows(lm);
        files[key_name(archives.key_at(LAYOUTS, n), "bin")] = lm.write();
        if (!pages.empty()) {
            std::string name = key_name(archives.key_at(LAYOUTS, n + 1), "add");
            files[name];
            pending[name] = pages;
        }
        ++count;
    }
    if (entries) went();

    // the big portraits: two frames per place (Paul's for a place with no fighter)
    std::string cont = archives.read(PORTRAITS);
    auto frames = container_frames(cont);
    Stack pics[2];
    for (size_t k = 0; k < frames.size(); ++k) {
        nut::Nut t = nut::read(slice(cont, frames[k].first, frames[k].second));
        pics[k % 2].add(decoded(t.textures.at(0)));
    }
    Plane fades[2] = {edge_fade(pics[0]), edge_fade(pics[1])};
    std::map<std::string, Base> bases[2];
    std::vector<std::variant<Encoder::Texture, std::string>> portraits;
    int last_slot = sources.empty() ? -1 : sources.rbegin()->first;
    for (int slot = 0; slot <= last_slot; ++slot) {
        auto it = sources.find(slot);
        if (it == sources.end()) {
            for (size_t k = 0; k < 2; ++k) portraits.emplace_back(slice(cont, frames.at(k).first, frames.at(k).second));
            continue;
        }
        Sources& s = *it->second;
        for (int p = 0; p < 2; ++p) {
            FacePlace place = s.pictures.count("select") ? FacePlace{FACE_PORTRAIT.fx, FACE_PORTRAIT.fy, FACE_PORTRAIT.chin, "select"}
                                                         : FACE_PORTRAIT;
            Picture mine = s.framed(place, PORTRAIT_W, PORTRAIT_H, p == 1);
            auto b = bases[p].find(s.backdrop);
            if (b == bases[p].end()) b = bases[p].emplace(s.backdrop, compose_base(pics[p], s.backdrop)).first;
            portraits.emplace_back(encoder.texture(image::to_uint8(compose(b->second, mine, &fades[p])), 0));
        }
    }
    files[key_name(PORTRAITS, "bin")];
    went();

    // the HUD's names and faces: three per place up to the last one with a fighter
    std::vector<nut::Texture> hud = nut::read(archives.read(HUD)).textures;
    std::vector<Picture> hud_pictures;
    std::map<int, Stack> hud_stacks;
    std::map<std::pair<int, std::string>, Base> hud_bases;
    for (int slot = 0; slot <= last_slot; ++slot) {
        auto it = sources.find(slot);
        if (it == sources.end()) {
            for (int n : HUD_PAUL) hud_pictures.push_back(image::to_float(decoded(hud.at(static_cast<size_t>(n)))));
            continue;
        }
        Sources& s = *it->second;
        const nut::Texture& name_tex = hud.at(HUD_PAUL[0]);
        Picture name = s.title_name(name_tex.w, name_tex.h);
        if (name.w % 4) {
            Picture padded(name.h, name.w + 4 - name.w % 4, 4);
            for (int y = 0; y < name.h; ++y) std::copy(name.at(y, 0), name.at(y, 0) + static_cast<size_t>(name.w) * 4, padded.at(y, 0));
            name = std::move(padded);
        }
        hud_pictures.push_back(std::move(name));
        for (int player = 0; player < 2; ++player) {
            if (!hud_stacks.count(player)) {
                Stack st;
                for (int ui = 0; ui < UI_ROWS; ++ui) st.add(decoded(hud.at(static_cast<size_t>(HUD_PAUL[1 + player] + ui))));
                hud_stacks[player] = std::move(st);
            }
            const Stack& others = hud_stacks[player];
            auto key = std::make_pair(player, s.backdrop);
            auto b = hud_bases.find(key);
            if (b == hud_bases.end()) b = hud_bases.emplace(key, compose_base(others, s.backdrop)).first;
            hud_pictures.push_back(compose(b->second, s.framed(FACE_HUD, others.w, others.h, player == 1)));
        }
    }
    std::vector<Encoder::Texture> hud_textures;
    for (size_t i = 0; i < hud_pictures.size(); ++i)
        hud_textures.push_back(encoder.texture(image::to_uint8(hud_pictures[i]), static_cast<int64_t>(hud.size() + 1 + i)));
    files[key_name(HUD, "add")];
    pending[key_name(HUD, "add")] = hud_textures;
    went();

    // Team Battle's team bars: the faces' items and a page per place
    std::string text = archives.read(TEAM_ITEMS);
    if (!unicode::decode(text)) throw std::runtime_error("'utf-8' codec can't decode the team bars' items");
    std::vector<nut::Texture> team = nut::read(archives.read(TEAM_FACES)).textures;
    auto items = team_items(text);
    std::map<int64_t, Picture> team_decoded;
    std::optional<Stack> team_stacks[2];
    for (int player = 0; player < 2; ++player) {
        Stack faces;
        for (const auto& item : items) {
            auto get = [&](const char* k) -> std::optional<int64_t> {
                auto it = item.find(k);
                return it == item.end() ? std::nullopt : py_int(it->second);
            };
            auto texid = get("texid"), u = get("u"), v = get("v"), w = get("width"), h = get("height");
            if (!texid || !u || !v || !w || !h) continue;
            if (*texid != player || *w != TEAM_FACE_W || *h != TEAM_FACE_H || *texid >= static_cast<int64_t>(team.size()))
                continue;
            auto d = team_decoded.find(*texid);
            if (d == team_decoded.end())
                d = team_decoded.emplace(*texid, image::to_float(decoded(team.at(static_cast<size_t>(*texid))))).first;
            auto [ya, yb] = py_slice(*v, *v + TEAM_FACE_H, d->second.h);
            auto [xa, xb] = py_slice(*u, *u + TEAM_FACE_W, d->second.w);
            Picture face = d->second.crop(static_cast<int>(ya), static_cast<int>(yb), static_cast<int>(xa), static_cast<int>(xb));
            if (face.h == TEAM_FACE_H && face.w == TEAM_FACE_W) faces.add(face);
        }
        if (faces.size()) team_stacks[player] = std::move(faces);
    }
    std::vector<Encoder::Texture> team_pages;
    std::vector<TeamRow> rows;
    std::map<std::pair<int, std::string>, Base> team_bases;
    for (int slot = 0; slot <= last_slot; ++slot) {
        Picture page(TEAM_FACE_H, TEAM_PAGE, 4);
        auto it = sources.find(slot);
        if (it != sources.end()) {
            Sources& s = *it->second;
            std::string code;
            for (const Fighter& f : fighters)
                if (f.slot == slot) code = f.definition->code;
            for (int player = 0; player < 2; ++player) {
                Picture mine = s.framed(FACE_TALL, TEAM_FACE_W, TEAM_FACE_H, player == 1);
                if (team_stacks[player] && team_stacks[player]->size() >= 3) {
                    auto key = std::make_pair(player, s.backdrop);
                    auto b = team_bases.find(key);
                    if (b == team_bases.end()) b = team_bases.emplace(key, compose_base(*team_stacks[player], s.backdrop)).first;
                    mine = compose(b->second, mine);
                }
                int x = player * TEAM_PAGE / 2;
                for (int y = 0; y < TEAM_FACE_H; ++y)
                    std::copy(mine.at(y, 0), mine.at(y, 0) + TEAM_FACE_W * 4, page.at(y, x));
                rows.push_back({static_cast<int64_t>(team.size()) + slot, x, 0, TEAM_FACE_W, TEAM_FACE_H,
                                "face_" + code + "_85_p" + std::to_string(player + 1)});
            }
        }
        team_pages.push_back(encoder.texture(image::to_uint8(page), static_cast<int64_t>(team.size() + 1 + team_pages.size())));
    }
    files[key_name(TEAM_ITEMS, "bin")] = with_team_items(text, rows);
    files[key_name(TEAM_FACES, "add")];
    pending[key_name(TEAM_FACES, "add")] = team_pages;

    // (written once encoded)
    std::vector<std::string> portrait_frames;
    for (auto& p : portraits) {
        if (auto* t = std::get_if<Encoder::Texture>(&p)) portrait_frames.push_back(encoder.written({*t}));
        else portrait_frames.push_back(std::get<std::string>(p));
    }
    files[key_name(PORTRAITS, "bin")] = with_frames(cont, portrait_frames);
    for (const auto& [name, textures] : pending) files[name] = encoder.written(textures);
    encoder.close();
    went();
    log("pictures in " + std::to_string(count) + " layouts; the big select portraits; the names and faces in fights; "
        "the faces on Team Battle's team bars");
    return files;
}

} // namespace fighters::art
