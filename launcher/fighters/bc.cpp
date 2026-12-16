// BC1-BC3 decoding and BC3 encoding (see bc.h).

#include "bc.h"

#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <unordered_map>

namespace fighters::bc {

namespace {

using RGB = std::array<uint32_t, 3>;

RGB from565(uint32_t c) {
    uint32_t r = c >> 11 & 31, g = c >> 5 & 63, b = c & 31;
    return {r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2};
}

void colour_texels(const uint8_t* blk, bool force4, uint8_t out[16][4]) {
    uint32_t c0 = blk[0] | blk[1] << 8, c1 = blk[2] | blk[3] << 8;
    uint32_t idx = blk[4] | blk[5] << 8 | blk[6] << 16 | static_cast<uint32_t>(blk[7]) << 24;
    RGB p[4];
    p[0] = from565(c0), p[1] = from565(c1);
    bool four = force4 || c0 > c1;
    for (int ch = 0; ch < 3; ++ch) {
        p[2][ch] = four ? (2 * p[0][ch] + p[1][ch]) / 3 : (p[0][ch] + p[1][ch]) / 2;
        p[3][ch] = four ? (p[0][ch] + 2 * p[1][ch]) / 3 : 0;
    }
    for (int i = 0; i < 16; ++i) {
        uint32_t s = idx >> (2 * i) & 3;
        for (int ch = 0; ch < 3; ++ch) out[i][ch] = static_cast<uint8_t>(p[s][ch]);
        out[i][3] = s == 3 && !four ? 0 : 255;
    }
}

void alpha_values(const uint8_t* blk, uint8_t out[16]) {
    int a0 = blk[0], a1 = blk[1];
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= static_cast<uint64_t>(blk[2 + i]) << (8 * i);
    int pal[8] = {a0, a1, 0, 0, 0, 0, 0, 0};
    bool eight = a0 > a1;
    for (int i = 1; i < 7; ++i) pal[1 + i] = eight ? ((7 - i) * a0 + i * a1) / 7 : 0;
    if (!eight) {
        for (int i = 1; i < 5; ++i) pal[1 + i] = ((5 - i) * a0 + i * a1) / 5;
        pal[6] = 0, pal[7] = 255;
    }
    for (int i = 0; i < 16; ++i) out[i] = static_cast<uint8_t>(pal[bits >> (3 * i) & 7]);
}

} // namespace

image::Bytes decode(int fmt, const std::string& data, int w, int h) {
    int bw = (w + 3) / 4, bh = (h + 3) / 4;
    size_t bsize = fmt == 0 ? 8 : 16;
    if (fmt < 0 || fmt > 2) throw std::runtime_error("NUT format " + std::to_string(fmt));
    if (data.size() < static_cast<size_t>(bw) * bh * bsize) throw std::runtime_error("texture data too short");
    image::Bytes out;
    out.w = w, out.h = h;
    out.px.assign(static_cast<size_t>(w) * h * 4, 0);
    const uint8_t* d = reinterpret_cast<const uint8_t*>(data.data());
    for (int by = 0; by < bh; ++by)
        for (int bx = 0; bx < bw; ++bx) {
            const uint8_t* blk = d + (static_cast<size_t>(by) * bw + bx) * bsize;
            uint8_t t[16][4];
            if (fmt == 0) {
                colour_texels(blk, false, t);
            } else {
                colour_texels(blk + 8, true, t);
                if (fmt == 1) {
                    for (int i = 0; i < 16; ++i) t[i][3] = static_cast<uint8_t>((blk[i / 2] >> (4 * (i & 1)) & 15) * 17);
                } else {
                    uint8_t a[16];
                    alpha_values(blk, a);
                    for (int i = 0; i < 16; ++i) t[i][3] = a[i];
                }
            }
            for (int i = 0; i < 16; ++i) {
                int x = bx * 4 + i % 4, y = by * 4 + i / 4;
                if (x < w && y < h) std::memcpy(&out.px[(static_cast<size_t>(y) * w + x) * 4], t[i], 4);
            }
        }
    return out;
}

namespace {

// np.rint, then the 565 colour of float64 (r, g, b) as bc._to565 makes it
uint32_t to565(const double c[3]) {
    double v[3];
    for (int i = 0; i < 3; ++i) v[i] = std::min(std::max(std::nearbyint(c[i]), 0.0), 255.0);
    uint32_t r = static_cast<uint32_t>(std::nearbyint(v[0] * 31 / 255));
    uint32_t g = static_cast<uint32_t>(std::nearbyint(v[1] * 63 / 255));
    uint32_t b = static_cast<uint32_t>(std::nearbyint(v[2] * 31 / 255));
    return r << 11 | g << 5 | b;
}

void from565f(uint32_t c, float out[3]) {
    RGB e = from565(c);
    for (int i = 0; i < 3; ++i) out[i] = static_cast<float>(e[i]);
}

float fsum_fma(const float* a, int sa, const float* b, int sb, int n) {    // float32 einsum: fused, in order
    float s = 0.0f;
    for (int k = 0; k < n; ++k) s = std::fma(a[k * sa], b[k * sb], s);
    return s;
}

double dot3(const double p0, const double p1, const double p2) { return (p0 + p2) + p1; }

// bc._fit_colour of one block: (c0, c1, indices) in four-colour mode
void fit_colour(const float px[16][3], uint16_t& c0_out, uint16_t& c1_out, uint32_t idx_out[16]) {
    float mean[3];
    for (int c = 0; c < 3; ++c) {
        float s = 0.0f;
        for (int k = 0; k < 16; ++k) s = s + px[k][c];
        mean[c] = s / 16.0f;
    }
    float d[16][3];
    for (int k = 0; k < 16; ++k)
        for (int c = 0; c < 3; ++c) d[k][c] = px[k][c] - mean[c];
    float cov[3][3];
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) cov[i][j] = fsum_fma(&d[0][i], 3, &d[0][j], 3, 16);
    double axis[3];
    double start = 1.0f / std::sqrt(3.0);     // (np.ones(float32) / np.sqrt(3): float64)
    for (double& a : axis) a = start;
    for (int it = 0; it < 8; ++it) {
        double nxt[3];
        for (int i = 0; i < 3; ++i)
            nxt[i] = dot3(static_cast<double>(cov[i][0]) * axis[0], static_cast<double>(cov[i][1]) * axis[1],
                          static_cast<double>(cov[i][2]) * axis[2]);
        double sq = 0.0 + nxt[0] * nxt[0];
        sq = sq + nxt[1] * nxt[1];
        sq = sq + nxt[2] * nxt[2];
        double norm = std::max(std::sqrt(sq), 1e-9);
        for (int i = 0; i < 3; ++i) axis[i] = nxt[i] / norm;
    }
    double tmin = 0, tmax = 0;
    for (int k = 0; k < 16; ++k) {
        double t = dot3(static_cast<double>(d[k][0]) * axis[0], static_cast<double>(d[k][1]) * axis[1],
                        static_cast<double>(d[k][2]) * axis[2]);
        if (k == 0 || t < tmin) tmin = t;
        if (k == 0 || t > tmax) tmax = t;
    }
    double a[3], b[3];
    for (int c = 0; c < 3; ++c) {
        b[c] = static_cast<double>(mean[c]) + axis[c] * tmin;
        a[c] = static_cast<double>(mean[c]) + axis[c] * tmax;
    }
    const float weights[4][2] = {{1.0f, 0.0f}, {0.0f, 1.0f}, {static_cast<float>(2.0 / 3), static_cast<float>(1.0 / 3)},
                                 {static_cast<float>(1.0 / 3), static_cast<float>(2.0 / 3)}};
    uint32_t c0 = 0, c1 = 0, idx[16] = {};
    for (int it = 0; it < 3; ++it) {
        c0 = to565(a), c1 = to565(b);
        float e0[3], e1[3], pal[4][3];
        from565f(c0, e0), from565f(c1, e1);
        for (int c = 0; c < 3; ++c) {
            pal[0][c] = e0[c], pal[1][c] = e1[c];
            pal[2][c] = (2.0f * e0[c] + e1[c]) / 3.0f;
            pal[3][c] = (e0[c] + 2.0f * e1[c]) / 3.0f;
        }
        for (int k = 0; k < 16; ++k) {
            float best = 0;
            for (int p = 0; p < 4; ++p) {
                float s = 0.0f;
                for (int c = 0; c < 3; ++c) {
                    float diff = px[k][c] - pal[p][c];
                    s = s + diff * diff;
                }
                if (p == 0 || s < best) best = s, idx[k] = static_cast<uint32_t>(p);
            }
        }
        if (it == 2) break;
        float w[16][2];
        for (int k = 0; k < 16; ++k) w[k][0] = weights[idx[k]][0], w[k][1] = weights[idx[k]][1];
        float ata[2][2], atb[2][3];
        for (int i = 0; i < 2; ++i) {
            for (int j = 0; j < 2; ++j) ata[i][j] = fsum_fma(&w[0][i], 2, &w[0][j], 2, 16);
            for (int c = 0; c < 3; ++c) atb[i][c] = fsum_fma(&w[0][i], 2, &px[0][c], 3, 16);
        }
        float det = ata[0][0] * ata[1][1];
        det = det - ata[0][1] * ata[1][0];
        bool ok = std::fabs(det) > 1e-6f;
        float inv[2][2] = {{ata[1][1], -ata[0][1]}, {-ata[1][0], ata[0][0]}};
        float div = ok ? det : 1.0f;
        for (int c = 0; c < 3; ++c) {
            float s0 = std::fma(inv[0][1], atb[1][c], std::fma(inv[0][0], atb[0][c], 0.0f)) / div;
            float s1 = std::fma(inv[1][1], atb[1][c], std::fma(inv[1][0], atb[0][c], 0.0f)) / div;
            if (ok) {
                a[c] = std::isnan(s0) ? s0 : std::min(std::max(s0, 0.0f), 255.0f);
                b[c] = std::isnan(s1) ? s1 : std::min(std::max(s1, 0.0f), 255.0f);
            }
        }
    }
    bool swap = c0 < c1;
    uint32_t c0s = swap ? c1 : c0, c1s = swap ? c0 : c1;
    for (int k = 0; k < 16; ++k) {
        uint32_t v = swap ? idx[k] ^ 1 : idx[k];
        idx_out[k] = c0s == c1s ? 0 : v;
    }
    c0_out = static_cast<uint16_t>(c0s), c1_out = static_cast<uint16_t>(c1s);
}

void alpha_block(const float al[16], uint8_t out[8]) {
    float mx = al[0], mn = al[0];
    for (int k = 1; k < 16; ++k) mx = std::max(mx, al[k]), mn = std::min(mn, al[k]);
    int a0 = static_cast<int>(std::min(std::max(std::nearbyint(mx), 0.0f), 255.0f));
    int a1 = static_cast<int>(std::min(std::max(std::nearbyint(mn), 0.0f), 255.0f));
    float pal[8];
    pal[0] = static_cast<float>(a0), pal[1] = static_cast<float>(a1);
    for (int k = 1; k < 7; ++k) pal[1 + k] = static_cast<float>(static_cast<double>((7 - k) * a0 + k * a1) / 7);
    uint64_t bits = 0;
    for (int i = 0; i < 16; ++i) {
        uint64_t best = 0;
        float bd = 0;
        for (int p = 0; p < 8; ++p) {
            float dd = std::fabs(al[i] - pal[p]);
            if (p == 0 || dd < bd) bd = dd, best = static_cast<uint64_t>(p);
        }
        if (a0 == a1) best = 0;
        bits |= best << (3 * i);
    }
    out[0] = static_cast<uint8_t>(a0), out[1] = static_cast<uint8_t>(a1);
    for (int k = 0; k < 6; ++k) out[2 + k] = static_cast<uint8_t>(bits >> (8 * k) & 0xFF);
}

struct BlockHash {
    size_t operator()(const std::array<uint8_t, 64>& b) const {
        size_t h = 1469598103934665603ull;
        for (uint8_t v : b) h = (h ^ v) * 1099511628211ull;
        return h;
    }
};

} // namespace

std::string encode_bc3(const image::Bytes& img) {
    int w = img.w, h = img.h, pw = (w + 3) / 4 * 4, ph = (h + 3) / 4 * 4;
    std::string out;
    out.reserve(static_cast<size_t>(pw / 4) * (ph / 4) * 16);
    std::unordered_map<std::array<uint8_t, 64>, std::array<uint8_t, 16>, BlockHash> made;
    for (int by = 0; by < ph / 4; ++by)
        for (int bx = 0; bx < pw / 4; ++bx) {
            std::array<uint8_t, 64> blk;
            for (int i = 0; i < 16; ++i) {
                int x = std::min(bx * 4 + i % 4, w - 1), y = std::min(by * 4 + i / 4, h - 1);   // (np.pad 'edge')
                std::memcpy(&blk[i * 4], &img.px[(static_cast<size_t>(y) * w + x) * 4], 4);
            }
            auto it = made.find(blk);
            if (it == made.end()) {
                float px[16][3], al[16];
                for (int i = 0; i < 16; ++i) {
                    for (int c = 0; c < 3; ++c) px[i][c] = blk[i * 4 + c];
                    al[i] = blk[i * 4 + 3];
                }
                std::array<uint8_t, 16> enc;
                alpha_block(al, enc.data());
                uint16_t c0, c1;
                uint32_t idx[16];
                fit_colour(px, c0, c1, idx);
                uint32_t bits = 0;
                for (int i = 0; i < 16; ++i) bits |= idx[i] << (2 * i);
                enc[8] = static_cast<uint8_t>(c0), enc[9] = static_cast<uint8_t>(c0 >> 8);
                enc[10] = static_cast<uint8_t>(c1), enc[11] = static_cast<uint8_t>(c1 >> 8);
                for (int k = 0; k < 4; ++k) enc[12 + k] = static_cast<uint8_t>(bits >> (8 * k));
                it = made.emplace(blk, enc).first;
            }
            out.append(reinterpret_cast<const char*>(it->second.data()), 16);
        }
    return out;
}

} // namespace fighters::bc
