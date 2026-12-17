// Pictures with the Python's arithmetic (see image.h).

#include "image.h"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace fighters::image {

Picture Picture::crop(int y0, int y1, int x0, int x1) const {
    y0 = std::clamp(y0, 0, h), y1 = std::clamp(y1, y0, h), x0 = std::clamp(x0, 0, w), x1 = std::clamp(x1, x0, w);
    Picture out(y1 - y0, x1 - x0, c);
    for (int y = y0; y < y1; ++y)
        std::copy(at(y, x0), at(y, x0) + static_cast<size_t>(x1 - x0) * c, out.at(y - y0, 0));
    return out;
}

Picture Picture::mirrored() const {
    Picture out(h, w, c);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) std::copy(at(y, w - 1 - x), at(y, w - 1 - x) + c, out.at(y, x));
    return out;
}

// ---------------------------------------------------------------------------------------------------- PNG

namespace {

uint32_t be(const std::string& d, size_t at) {
    return static_cast<uint32_t>(static_cast<unsigned char>(d[at])) << 24 |
           static_cast<uint32_t>(static_cast<unsigned char>(d[at + 1])) << 16 |
           static_cast<uint32_t>(static_cast<unsigned char>(d[at + 2])) << 8 | static_cast<unsigned char>(d[at + 3]);
}

} // namespace

std::optional<Bytes> read_png(const std::string& d) {
    if (d.size() < 8 || d.compare(0, 8, "\x89PNG\r\n\x1a\n") != 0) return std::nullopt;
    size_t pos = 8;
    uint32_t w = 0, h = 0;
    int depth = 0, type = -1, interlace = 0;
    std::string idat, palette, trns;
    while (pos + 12 <= d.size()) {
        uint32_t len = be(d, pos);
        std::string tag = d.substr(pos + 4, 4);
        if (pos + 12 + len > d.size()) return std::nullopt;
        std::string body = d.substr(pos + 8, len);
        if (tag == "IHDR" && len >= 13) {
            w = be(body, 0), h = be(body, 4);
            depth = static_cast<unsigned char>(body[8]), type = static_cast<unsigned char>(body[9]);
            interlace = static_cast<unsigned char>(body[12]);
        } else if (tag == "PLTE") {
            palette = body;
        } else if (tag == "tRNS") {
            trns = body;
        } else if (tag == "IDAT") {
            idat += body;
        } else if (tag == "IEND") {
            break;
        }
        pos += 12 + len;
    }
    int channels = type == 6 ? 4 : type == 2 ? 3 : type == 4 ? 2 : (type == 0 || type == 3) ? 1 : 0;
    if (!w || !h || depth != 8 || !channels || interlace != 0 || w > 1 << 15 || h > 1 << 15) return std::nullopt;
    size_t stride = static_cast<size_t>(w) * channels;
    std::string raw((stride + 1) * h, '\0');
    uLongf got = static_cast<uLongf>(raw.size());
    if (uncompress(reinterpret_cast<Bytef*>(raw.data()), &got, reinterpret_cast<const Bytef*>(idat.data()),
                   static_cast<uLong>(idat.size())) != Z_OK || got != raw.size())
        return std::nullopt;
    std::vector<uint8_t> img(stride * h);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* in = reinterpret_cast<const uint8_t*>(raw.data()) + y * (stride + 1);
        uint8_t* out = img.data() + y * stride;
        const uint8_t* up = y ? img.data() + (y - 1) * stride : nullptr;
        int filter = in[0];
        ++in;
        for (size_t i = 0; i < stride; ++i) {
            int a = i >= static_cast<size_t>(channels) ? out[i - channels] : 0;
            int b = up ? up[i] : 0;
            int c = up && i >= static_cast<size_t>(channels) ? up[i - channels] : 0;
            int v = in[i];
            switch (filter) {
                case 0: break;
                case 1: v += a; break;
                case 2: v += b; break;
                case 3: v += (a + b) / 2; break;
                case 4: {
                    int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
                    v += pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
                    break;
                }
                default: return std::nullopt;
            }
            out[i] = static_cast<uint8_t>(v);
        }
    }
    Bytes b;
    b.w = static_cast<int>(w), b.h = static_cast<int>(h);
    b.px.resize(static_cast<size_t>(w) * h * 4);
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        uint8_t* o = &b.px[i * 4];
        const uint8_t* s = &img[i * channels];
        switch (type) {
            case 6: std::copy(s, s + 4, o); break;
            case 2:
                std::copy(s, s + 3, o);
                o[3] = 255;
                break;
            case 4: o[0] = o[1] = o[2] = s[0], o[3] = s[1]; break;
            case 0: o[0] = o[1] = o[2] = s[0], o[3] = 255; break;
            case 3: {
                size_t k = s[0];
                if (3 * k + 2 >= palette.size()) return std::nullopt;
                for (int ch = 0; ch < 3; ++ch) o[ch] = static_cast<uint8_t>(palette[3 * k + ch]);
                o[3] = k < trns.size() ? static_cast<uint8_t>(trns[k]) : 255;
                break;
            }
        }
    }
    return b;
}

std::string write_png(const Bytes& b) {
    auto chunk = [](const std::string& tag, const std::string& body) {
        std::string out;
        for (int i = 3; i >= 0; --i) out += static_cast<char>(body.size() >> (8 * i));
        std::string tb = tag + body;
        uint32_t crc = static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(tb.data()), static_cast<uInt>(tb.size())));
        out += tb;
        for (int i = 3; i >= 0; --i) out += static_cast<char>(crc >> (8 * i));
        return out;
    };
    std::string ihdr;
    for (uint32_t v : {static_cast<uint32_t>(b.w), static_cast<uint32_t>(b.h)})
        for (int i = 3; i >= 0; --i) ihdr += static_cast<char>(v >> (8 * i));
    ihdr += std::string("\x08\x06\x00\x00\x00", 5);
    std::string raw;
    for (int y = 0; y < b.h; ++y) {
        raw += '\0';
        raw.append(reinterpret_cast<const char*>(&b.px[static_cast<size_t>(y) * b.w * 4]), static_cast<size_t>(b.w) * 4);
    }
    uLongf n = compressBound(static_cast<uLong>(raw.size()));
    std::string z(n, '\0');
    compress2(reinterpret_cast<Bytef*>(z.data()), &n, reinterpret_cast<const Bytef*>(raw.data()),
              static_cast<uLong>(raw.size()), 6);
    z.resize(n);
    return std::string("\x89PNG\r\n\x1a\n", 8) + chunk("IHDR", ihdr) + chunk("IDAT", z) + chunk("IEND", "");
}

Picture to_float(const Bytes& b) {
    Picture p(b.h, b.w, 4);
    for (size_t i = 0; i < p.px.size(); ++i) p.px[i] = static_cast<float>(b.px[i]) / 255.0f;
    return p;
}

Bytes to_uint8(const Picture& p) {
    Bytes b;
    b.h = p.h, b.w = p.w;
    b.px.resize(p.px.size());
    for (size_t i = 0; i < p.px.size(); ++i) {
        float v = p.px[i] * 255.0f;
        v = v + 0.5f;
        v = std::isnan(v) ? 0.0f : std::min(std::max(v, 0.0f), 255.0f);
        b.px[i] = static_cast<uint8_t>(v);
    }
    return b;
}

// ---------------------------------------------------------------------------------------------------- Pillow's resampling

namespace {

double sinc(double x) {
    if (x == 0.0) return 1.0;
    x = x * M_PI;
    return std::sin(x) / x;
}

double lanczos_filter(double x) {
    if (-3.0 <= x && x < 3.0) return sinc(x) * sinc(x / 3);
    return 0.0;
}

// Pillow's precompute_coeffs: per output pixel its first input pixel, how many, and their weights (ksize apart).
int coefficients(int in_size, float in0, float in1, int out_size, std::vector<int>& bounds, std::vector<double>& kk) {
    double scale = static_cast<double>(in1 - in0) / out_size, filterscale = scale;
    if (filterscale < 1.0) filterscale = 1.0;
    double support = 3.0 * filterscale;
    int ksize = static_cast<int>(std::ceil(support)) * 2 + 1;
    kk.assign(static_cast<size_t>(out_size) * ksize, 0.0);
    bounds.assign(static_cast<size_t>(out_size) * 2, 0);
    for (int xx = 0; xx < out_size; ++xx) {
        double center = in0 + (xx + 0.5) * scale;
        double ww = 0.0, ss = 1.0 / filterscale;
        int xmin = static_cast<int>(center - support + 0.5);
        if (xmin < 0) xmin = 0;
        int xmax = static_cast<int>(center + support + 0.5);
        if (xmax > in_size) xmax = in_size;
        xmax -= xmin;
        double* k = &kk[static_cast<size_t>(xx) * ksize];
        for (int x = 0; x < xmax; ++x) {
            double w = lanczos_filter((x + xmin - center + 0.5) * ss);
            k[x] = w;
            ww += w;
        }
        for (int x = 0; x < xmax; ++x)
            if (ww != 0.0) k[x] /= ww;
        bounds[static_cast<size_t>(xx) * 2] = xmin;
        bounds[static_cast<size_t>(xx) * 2 + 1] = xmax;
    }
    return ksize;
}

} // namespace

std::vector<float> lanczos(const std::vector<float>& plane, int w, int h, int to_w, int to_h) {
    if (w == to_w && h == to_h) return plane;           // (Image.resize: the same size is a copy)
    bool need_h = to_w != w, need_v = to_h != h;
    // (Pillow: the vertical pass first when the height shrinks by more than twice what the width does)
    bool horizontal_first = !((h - to_h) > 0 && (h - to_h) > (w - to_w) * 2);
    std::vector<int> bh, bv;
    std::vector<double> kh, kv;
    int ksv = coefficients(h, 0.0f, static_cast<float>(h), to_h, bv, kv);
    int ksh = coefficients(w, 0.0f, static_cast<float>(w), to_w, bh, kh);
    auto horizontal = [&](const std::vector<float>& in, int in_w, int rows, int offset) {
        std::vector<float> out(static_cast<size_t>(to_w) * rows);
        for (int yy = 0; yy < rows; ++yy)
            for (int xx = 0; xx < to_w; ++xx) {
                int xmin = bh[static_cast<size_t>(xx) * 2], xmax = bh[static_cast<size_t>(xx) * 2 + 1];
                const double* k = &kh[static_cast<size_t>(xx) * ksh];
                double ss = 0.0;
                for (int x = 0; x < xmax; ++x)
                    ss += static_cast<double>(in[static_cast<size_t>(yy + offset) * in_w + x + xmin]) * k[x];
                out[static_cast<size_t>(yy) * to_w + xx] = static_cast<float>(ss);
            }
        return out;
    };
    auto vertical = [&](const std::vector<float>& in, int cols) {
        std::vector<float> out(static_cast<size_t>(cols) * to_h);
        for (int yy = 0; yy < to_h; ++yy) {
            int ymin = bv[static_cast<size_t>(yy) * 2], ymax = bv[static_cast<size_t>(yy) * 2 + 1];
            const double* k = &kv[static_cast<size_t>(yy) * ksv];
            for (int xx = 0; xx < cols; ++xx) {
                double ss = 0.0;
                for (int y = 0; y < ymax; ++y) ss += static_cast<double>(in[static_cast<size_t>(y + ymin) * cols + xx]) * k[y];
                out[static_cast<size_t>(yy) * cols + xx] = static_cast<float>(ss);
            }
        }
        return out;
    };
    std::vector<float> cur = plane;
    if (horizontal_first) {
        if (need_h) {
            int first = bv[0], last = bv[static_cast<size_t>(to_h) * 2 - 2] + bv[static_cast<size_t>(to_h) * 2 - 1];
            for (int i = 0; i < to_h; ++i) bv[static_cast<size_t>(i) * 2] -= first;
            cur = horizontal(cur, w, last - first, first);
        }
        if (need_v) cur = vertical(cur, need_h ? to_w : w);
    } else {
        if (need_v) cur = vertical(cur, w);
        if (need_h) cur = horizontal(cur, w, to_h, 0);
    }
    return cur;
}

Picture resized(const Picture& a, int w, int h) {
    std::vector<float> planes[4];
    size_t n = static_cast<size_t>(a.h) * a.w;
    for (int c = 0; c < 4; ++c) planes[c].resize(n);
    for (size_t i = 0; i < n; ++i) {
        const float* p = &a.px[i * 4];
        for (int c = 0; c < 3; ++c) planes[c][i] = p[c] * p[3];
        planes[3][i] = p[3];
    }
    Picture out(h, w, 4);
    for (int c = 0; c < 4; ++c) {
        auto r = lanczos(planes[c], a.w, a.h, w, h);
        for (size_t i = 0; i < r.size(); ++i) out.px[i * 4 + c] = r[i];
    }
    const float floor_ = 1e-4f;
    for (size_t i = 0; i < static_cast<size_t>(w) * h; ++i) {
        float* p = &out.px[i * 4];
        for (int c = 0; c < 4; ++c) p[c] = std::isnan(p[c]) ? p[c] : std::min(std::max(p[c], 0.0f), 1.0f);
        float al = p[3];
        for (int c = 0; c < 3; ++c) p[c] = al > floor_ ? p[c] / std::max(al, floor_) : 0.0f;
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------- Pillow's blur

namespace {

float blur_radius(float radius, int passes) {
    float sigma2 = radius * radius / passes;
    float L = static_cast<float>(std::sqrt(12.0 * sigma2 + 1.0));
    float l = static_cast<float>(std::floor((L - 1.0) / 2.0));
    float a = (2 * l + 1) * (l * (l + 1) - 3 * sigma2);
    a /= 6 * (sigma2 - (l + 1) * (l + 1));
    return l + a;
}

void line_blur(uint8_t* out, const uint8_t* in, int lastx, int radius, int edgeA, int edgeB, uint32_t ww, uint32_t fw) {
    uint32_t acc, bulk;
    auto move = [&](int sub, int add) { acc += in[add] - in[sub]; };
    auto tails = [&](int l, int r) { bulk = acc * ww + (in[l] + in[r]) * fw; };
    auto save = [&](int x) { out[x] = static_cast<uint8_t>((bulk + (1u << 23)) >> 24); };
    acc = in[0] * (radius + 1);
    for (int x = 0; x < edgeA - 1; ++x) acc += in[x];
    acc += in[lastx] * (radius - edgeA + 1);
    if (edgeA <= edgeB) {
        for (int x = 0; x < edgeA; ++x) move(0, x + radius), tails(0, x + radius + 1), save(x);
        for (int x = edgeA; x < edgeB; ++x) move(x - radius - 1, x + radius), tails(x - radius - 1, x + radius + 1), save(x);
        for (int x = edgeB; x <= lastx; ++x) move(x - radius - 1, lastx), tails(x - radius - 1, lastx), save(x);
    } else {
        for (int x = 0; x < edgeB; ++x) move(0, x + radius), tails(0, x + radius + 1), save(x);
        for (int x = edgeB; x < edgeA; ++x) move(0, lastx), tails(0, lastx), save(x);
        for (int x = edgeA; x <= lastx; ++x) move(x - radius - 1, lastx), tails(x - radius - 1, lastx), save(x);
    }
}

void horizontal_blur(std::vector<uint8_t>& img, int w, int h, float float_radius) {
    int radius = static_cast<int>(float_radius);
    uint32_t ww = static_cast<uint32_t>(static_cast<float>(1u << 24) / (float_radius * 2 + 1));
    uint32_t fw = ((1u << 24) - (radius * 2 + 1) * ww) / 2;
    int edgeA = std::min(radius + 1, w), edgeB = std::max(w - radius - 1, 0);
    std::vector<uint8_t> line(w);
    for (int y = 0; y < h; ++y) {
        line_blur(line.data(), &img[static_cast<size_t>(y) * w], w - 1, radius, edgeA, edgeB, ww, fw);
        std::copy(line.begin(), line.end(), &img[static_cast<size_t>(y) * w]);
    }
}

std::vector<uint8_t> transposed(const std::vector<uint8_t>& img, int w, int h) {
    std::vector<uint8_t> out(img.size());
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) out[static_cast<size_t>(x) * h + y] = img[static_cast<size_t>(y) * w + x];
    return out;
}

} // namespace

std::vector<uint8_t> gaussian_blur(const std::vector<uint8_t>& plane, int w, int h, float radius) {
    const int passes = 3;
    float r = blur_radius(radius, passes);
    std::vector<uint8_t> img = plane;
    if (r != 0) {
        for (int i = 0; i < passes; ++i) horizontal_blur(img, w, h, r);
        std::vector<uint8_t> t = transposed(img, w, h);
        for (int i = 0; i < passes; ++i) horizontal_blur(t, h, w, r);
        img = transposed(t, h, w);
    }
    return img;
}

} // namespace fighters::image
