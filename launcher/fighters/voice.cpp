// Name calls in the select screen's announcer bank (see voice.h).

#include "voice.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <stdexcept>

namespace fighters::voice {

namespace {

uint32_t le32(const std::string& d, size_t at) {
    if (at + 4 > d.size()) throw std::runtime_error("unpack_from requires a buffer of at least 4 bytes");
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = v << 8 | static_cast<unsigned char>(d[at + i]);
    return v;
}

void put_le32(std::string& d, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) d[at + i] = static_cast<char>(v >> (8 * i));
}

std::string le32_bytes(uint32_t v) {
    std::string s(4, '\0');
    put_le32(s, 0, v);
    return s;
}

std::string slice(const std::string& d, size_t a, size_t b) {     // d[a:b], as Python clamps it
    a = std::min(a, d.size());
    b = std::min(std::max(a, b), d.size());
    return d.substr(a, b - a);
}

const std::string kFF("\xff\xff\xff\xff", 4);

// ---------------------------------------------------------------------------------------------------- nus3bank.py

class Bank {
public:
    explicit Bank(const std::string& d) {
        if (d.compare(0, 4, "NUS3") != 0 || d.size() < 16 || d.compare(8, 8, "BANKTOC ") != 0)
            throw std::runtime_error("not a NUS3BANK");
        uint32_t toc = le32(d, 16), n = le32(d, 20);
        size_t pos = 0x14 + toc;
        for (uint32_t i = 0; i < n; ++i) {
            std::string tag = slice(d, 24 + 8 * i, 28 + 8 * i);
            uint32_t size = le32(d, 28 + 8 * i);
            if (slice(d, pos, pos + 4) != tag) throw std::runtime_error("NUS3BANK chunk table disagrees at " + tag);
            chunks_.emplace_back(tag, slice(d, pos + 8, pos + 8 + size));
            pos += 8 + size;
        }
        const std::string& tone = chunk("TONE");
        uint32_t count = le32(tone, 0);
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t o = le32(tone, 4 + 8 * i), s = le32(tone, 8 + 8 * i);
            tones_.push_back(slice(tone, o, static_cast<size_t>(o) + s));
        }
        std::string pack = has_chunk("PACK") ? chunk("PACK") : std::string();
        for (const std::string& t : tones_) {
            auto f = fields(t);
            if (!f) {
                audio_.emplace_back();
                source_.push_back({0, 0});
            } else {
                uint32_t o = le32(t, *f + 8), s = le32(t, *f + 12);
                audio_.emplace_back(slice(pack, o, static_cast<size_t>(o) + s));
                source_.push_back({0, o});       // (tones with the same source share their audio)
            }
        }
    }

    size_t size() const { return tones_.size(); }
    bool has_chunk(const std::string& tag) const {
        return std::any_of(chunks_.begin(), chunks_.end(), [&](auto& c) { return c.first == tag; });
    }
    const std::string& chunk(const std::string& tag) const {
        for (const auto& c : chunks_)
            if (c.first == tag) return c.second;
        throw std::runtime_error("'" + tag + "'");
    }
    void set_chunk(const std::string& tag, std::string data) {
        for (auto& c : chunks_)
            if (c.first == tag) {
                c.second = std::move(data);
                return;
            }
        throw std::runtime_error("'" + tag + "'");
    }
    static size_t name_at(const std::string& t) { return static_cast<unsigned char>(t[4]) == 0x7F ? 8 : 12; }
    static std::optional<size_t> fields(const std::string& t) {
        if (t.size() <= 16) return std::nullopt;
        size_t at = name_at(t);
        size_t o = at + 1 + static_cast<unsigned char>(t[at]);
        o += (4 - o % 4) % 4;
        if (o + 16 > t.size() || le32(t, o + 4) != 8) return std::nullopt;
        return o;
    }
    std::optional<std::string> name(size_t i) const {
        const std::string& t = tones_[i];
        if (t.size() <= 16) return std::nullopt;
        size_t at = name_at(t);
        return slice(t, at + 1, at + static_cast<unsigned char>(t[at]));     // (latin-1: bytes as they are)
    }
    bool has_audio(size_t i) const { return fields(tones_[i]).has_value(); }
    static size_t after_ff(const std::string& t) {
        size_t at = t.rfind(kFF);
        if (at == std::string::npos) throw std::runtime_error("subsection not found");
        return at + 4;
    }
    std::tuple<uint32_t, uint32_t, uint32_t> format(size_t i) const {
        const std::string& t = tones_[i];
        size_t o = after_ff(t);
        return {le32(t, o), le32(t, o + 4), le32(t, o + 8)};
    }
    void replace(size_t i, const std::string& audio, uint32_t rate, uint32_t channels, uint32_t samples) {
        std::string& t = tones_[i];
        if (!fields(t)) throw std::runtime_error("tone has no audio");
        audio_[i] = audio;
        source_[i] = {2, i};
        size_t o = after_ff(t);
        if (o + 12 > t.size()) throw std::runtime_error("pack_into requires a buffer of at least 12 bytes");
        put_le32(t, o, rate);
        put_le32(t, o + 4, channels);
        put_le32(t, o + 8, samples);
    }
    size_t append(const std::string& tone, std::optional<std::string> audio) {
        tones_.push_back(tone);
        audio_.push_back(std::move(audio));
        source_.push_back({1, tones_.size() - 1});
        return tones_.size() - 1;
    }
    std::string renamed(size_t i, const std::string& name) const {
        std::string t = tones_[i];
        auto old = this->name(i);
        if (!old || old->size() != name.size())
            throw std::runtime_error("a tone name can only change to one of the same length");
        std::memcpy(t.data() + name_at(t) + 1, name.data(), name.size());
        return t;
    }
    std::vector<std::pair<size_t, size_t>> links(size_t i) const {
        const std::string& t = tones_[i];
        size_t start = after_ff(t);
        std::vector<std::pair<size_t, size_t>> out;
        for (size_t o = start; o + 7 < t.size(); o += 4)
            if (t.compare(o, 4, std::string("\x00\x00\x80\x3f", 4)) == 0) {
                uint32_t k = le32(t, o + 4);
                if (k < tones_.size() && has_audio(k)) out.emplace_back(o + 4, k);
            }
        return out;
    }
    const std::optional<std::string>& audio(size_t i) const { return audio_[i]; }

    std::string write() {
        std::string pack;
        std::map<std::pair<int, size_t>, uint32_t> placed;
        for (size_t i = 0; i < tones_.size(); ++i) {
            std::string& t = tones_[i];
            auto o = fields(t);
            if (!o || !audio_[i] || audio_[i]->empty()) continue;
            if (!placed.count(source_[i])) {
                pack.append((16 - pack.size() % 16) % 16, '\0');
                placed[source_[i]] = static_cast<uint32_t>(pack.size());
                pack += *audio_[i];
            }
            put_le32(t, *o + 8, placed[source_[i]]);
            put_le32(t, *o + 12, static_cast<uint32_t>(audio_[i]->size()));
        }
        std::string table = le32_bytes(static_cast<uint32_t>(tones_.size())), body;
        size_t start = 4 + 8 * tones_.size();
        for (const std::string& t : tones_) {
            table += le32_bytes(static_cast<uint32_t>(start + body.size())) + le32_bytes(static_cast<uint32_t>(t.size()));
            body += t;
            body.append((4 - body.size() % 4) % 4, '\0');
        }
        set_chunk("TONE", table + body);
        if (has_chunk("PACK")) set_chunk("PACK", pack);
        std::string toc = le32_bytes(static_cast<uint32_t>(chunks_.size()));
        for (const auto& [tag, data] : chunks_) toc += tag + le32_bytes(static_cast<uint32_t>(data.size()));
        std::string rest = "BANKTOC " + le32_bytes(static_cast<uint32_t>(toc.size())) + toc;
        for (const auto& [tag, data] : chunks_) rest += tag + le32_bytes(static_cast<uint32_t>(data.size())) + data;
        return "NUS3" + le32_bytes(static_cast<uint32_t>(rest.size())) + rest;
    }

private:
    std::vector<std::pair<std::string, std::string>> chunks_;
    std::vector<std::string> tones_;
    std::vector<std::optional<std::string>> audio_;
    std::vector<std::pair<int, size_t>> source_;     // (0: the bank's offset, 1: appended, 2: replaced; which)
};

// ---------------------------------------------------------------------------------------------------- numpy's sums

// np.sum of a contiguous float64 array: 0.0 + numpy's pairwise sum (blocks of 8 accumulators up to 128).
double pairwise(const double* a, size_t n) {
    if (n < 8) {
        double r = -0.0;
        for (size_t i = 0; i < n; ++i) r += a[i];
        return r;
    }
    if (n <= 128) {
        double r[8];
        for (int j = 0; j < 8; ++j) r[j] = a[j];
        size_t i = 8;
        for (; i < n - n % 8; i += 8)
            for (int j = 0; j < 8; ++j) r[j] += a[i + j];
        double res = ((r[0] + r[1]) + (r[2] + r[3])) + ((r[4] + r[5]) + (r[6] + r[7]));
        for (; i < n; ++i) res += a[i];
        return res;
    }
    size_t n2 = n / 2;
    n2 -= n2 % 8;
    return pairwise(a, n2) + pairwise(a + n2, n - n2);
}

double np_sum(const std::vector<double>& a) { return 0.0 + pairwise(a.data(), a.size()); }

// np.linalg.lstsq(a (rows x 2), y) for a full-rank or rank-deficient two-column problem: the minimum-norm least
// squares solution (Householder QR, then the 2 x 2 triangle's singular values with numpy's rcond: eps * rows).
std::pair<double, double> lstsq2(const double* h1, const double* h2, const double* y, size_t rows) {
    std::vector<double> a0(h1, h1 + rows), a1(h2, h2 + rows), b(y, y + rows);
    auto house = [&](std::vector<double>& col, size_t from, std::vector<std::vector<double>*> others) {
        double norm = 0;
        for (size_t i = from; i < rows; ++i) norm = std::hypot(norm, col[i]);
        if (norm == 0) return 0.0;
        double alpha = col[from] > 0 ? -norm : norm;
        std::vector<double> v(rows, 0.0);
        v[from] = col[from] - alpha;
        for (size_t i = from + 1; i < rows; ++i) v[i] = col[i];
        double vv = 0;
        for (size_t i = from; i < rows; ++i) vv += v[i] * v[i];
        if (vv == 0) return alpha;
        for (std::vector<double>* o : others) {
            double d = 0;
            for (size_t i = from; i < rows; ++i) d += v[i] * (*o)[i];
            double f = 2 * d / vv;
            for (size_t i = from; i < rows; ++i) (*o)[i] -= f * v[i];
        }
        col[from] = alpha;
        for (size_t i = from + 1; i < rows; ++i) col[i] = 0;
        return alpha;
    };
    double r00 = house(a0, 0, {&a1, &b});
    double r01 = a1[0];
    double r11 = house(a1, 1, {&b});
    double c0 = b[0], c1 = b[1];
    // the 2 x 2 triangle R = [[r00, r01], [0, r11]]: its SVD (singular values, right vectors), threshold rcond * smax
    double t = r00 * r00 + r01 * r01 + r11 * r11;
    double det = r00 * r11;
    double disc = std::sqrt(std::max(0.0, (t * t) / 4 - det * det));
    double s1sq = t / 2 + disc, s2sq = std::max(0.0, t / 2 - disc);
    double s1 = std::sqrt(s1sq), s2 = s1 > 0 ? std::fabs(det) / s1 : 0.0;
    (void)s2sq;
    double cutoff = std::numeric_limits<double>::epsilon() * static_cast<double>(rows) * s1;
    if (s1 == 0) return {0.0, 0.0};
    if (s2 > cutoff) {
        // full rank: back substitution
        double x1 = c1 / r11;
        double x0 = (c0 - r01 * x1) / r00;
        return {x0, x1};
    }
    // rank one: the minimum-norm solution along R's first right singular vector (of R^T R's top eigenvector)
    double m00 = r00 * r00, m01 = r00 * r01, m11 = r01 * r01 + r11 * r11;
    double vx, vy;
    if (std::fabs(m01) > 0) {
        vx = s1sq - m11;
        vy = m01;
    } else if (m00 >= m11) {
        vx = 1, vy = 0;
    } else {
        vx = 0, vy = 1;
    }
    double vn = std::hypot(vx, vy);
    vx /= vn, vy /= vn;
    // x = v * (u^T c) / s1 with u = R v / s1
    double ux = (r00 * vx + r01 * vy) / s1, uy = (r11 * vy) / s1;
    double k = (ux * c0 + uy * c1) / s1;
    return {vx * k, vy * k};
}

int py_round(double v) { return static_cast<int>(std::nearbyint(v)); }    // round(): half to even

int16_t clamp16(int64_t v) { return static_cast<int16_t>(v < -32768 ? -32768 : v > 32767 ? 32767 : v); }

int64_t nibbles(int64_t samples) { return samples / 14 * 16 + (samples % 14 ? samples % 14 + 2 : 0); }

void put_be32(std::string& d, uint32_t v) {
    for (int i = 3; i >= 0; --i) d += static_cast<char>(v >> (8 * i));
}
void put_be16(std::string& d, uint32_t v) {
    d += static_cast<char>(v >> 8);
    d += static_cast<char>(v);
}

} // namespace

// ---------------------------------------------------------------------------------------------------- dsp.py

std::vector<std::pair<int, int>> coefficients(const std::vector<int16_t>& samples) {
    const size_t n = 8;
    std::vector<double> x(samples.begin(), samples.end());
    if (x.size() < 3) return std::vector<std::pair<int, int>>(n, {0, 0});
    size_t frames = x.size() / 14;
    std::vector<std::pair<double, double>> preds;
    std::vector<double> weights;
    for (size_t f = 0; f < frames; ++f) {
        size_t s = f * 14;
        double y[14], h1[14], h2[14], sq[14];
        for (size_t i = 0; i < 14; ++i) {
            y[i] = x[s + i];
            h1[i] = s + i >= 1 ? x[s + i - 1] : 0.0;
            h2[i] = s + i >= 2 ? x[s + i - 2] : 0.0;
            sq[i] = y[i] * y[i];
        }
        double e = 0.0 + pairwise(sq, 14);
        if (e < 1e3) continue;
        auto [a, b] = lstsq2(h1, h2, y, 14);
        preds.emplace_back(std::clamp(a, -1.99, 1.99), std::clamp(b, -1.99, 1.99));
        weights.push_back(e);
    }
    const double base[8][2] = {{0.0, 0.0}, {1.0, 0.0}, {1.9, -0.95}, {1.5, -0.6}, {1.75, -0.8}, {0.9, 0.0},
                               {1.95, -0.98}, {1.2, -0.3}};
    std::vector<std::pair<double, double>> cent;
    for (const auto& b : base) cent.emplace_back(b[0], b[1]);
    if (preds.size() >= n) {
        double total = np_sum(weights);
        std::vector<double> w(weights.size());
        for (size_t i = 0; i < w.size(); ++i) w[i] = weights[i] / total;
        std::vector<size_t> lab(preds.size());
        for (int iter = 0; iter < 20; ++iter) {
            for (size_t i = 0; i < preds.size(); ++i) {
                size_t best = 0;
                double bd = 0;
                for (size_t k = 0; k < n; ++k) {
                    double dx = preds[i].first - cent[k].first, dy = preds[i].second - cent[k].second;
                    double d = 0.0 + (dx * dx);
                    d = d + (dy * dy);
                    if (k == 0 || d < bd) best = k, bd = d;
                }
                lab[i] = best;
            }
            for (size_t k = 0; k < n; ++k) {
                double sx = 0.0, sy = 0.0;
                std::vector<double> wm;
                bool any = false;
                for (size_t i = 0; i < preds.size(); ++i)
                    if (lab[i] == k) {
                        if (!any) {
                            sx = preds[i].first * w[i];
                            sy = preds[i].second * w[i];
                        } else {
                            sx += preds[i].first * w[i];
                            sy += preds[i].second * w[i];
                        }
                        any = true;
                        wm.push_back(w[i]);
                    }
                if (any) {
                    double ws = np_sum(wm);
                    cent[k] = {sx / ws, sy / ws};
                }
            }
        }
    }
    std::vector<std::pair<int, int>> out;
    for (const auto& [a, b] : cent)
        out.emplace_back(std::clamp(py_round(a * 2048), -32768, 32767), std::clamp(py_round(b * 2048), -32768, 32767));
    return out;
}

std::string encode(const std::vector<int16_t>& x, const std::vector<std::pair<int, int>>& coefs) {
    size_t frames = (x.size() + 13) / 14;
    std::vector<int64_t> pad(frames * 14, 0);
    for (size_t i = 0; i < x.size(); ++i) pad[i] = x[i];
    // each frame's predictor from its residual with the original samples as history
    std::vector<std::vector<int64_t>> peak(coefs.size(), std::vector<int64_t>(frames, 0));
    for (size_t k = 0; k < coefs.size(); ++k)
        for (size_t i = 0; i < pad.size(); ++i) {
            int64_t h1 = i >= 1 ? pad[i - 1] : 0, h2 = i >= 2 ? pad[i - 2] : 0;
            int64_t res = pad[i] * 2048 - (coefs[k].first * h1 + coefs[k].second * h2);
            peak[k][i / 14] = std::max(peak[k][i / 14], res < 0 ? -res : res);
        }
    std::string out;
    int64_t y1 = 0, y2 = 0;
    for (size_t f = 0; f < frames; ++f) {
        size_t k = 0;
        for (size_t c = 1; c < coefs.size(); ++c)
            if (peak[c][f] < peak[k][f]) k = c;
        int64_t c1 = coefs[k].first, c2 = coefs[k].second;
        int scale0 = 0;
        int64_t p = peak[k][f] >> 11;
        while (scale0 < 12 && (p >> scale0) > 7) ++scale0;
        bool have = false;
        int64_t best_err = 0, best_y1 = 0, best_y2 = 0;
        int best_scale = 0;
        std::vector<int> best_codes;
        for (int scale : {scale0, std::min(scale0 + 1, 12)}) {
            int64_t a1 = y1, a2 = y2, err = 0;
            std::vector<int> codes;
            for (size_t i = 0; i < 14; ++i) {
                int64_t s = pad[f * 14 + i];
                int64_t pred = c1 * a1 + c2 * a2;
                double q = static_cast<double>((s << 11) - pred) / static_cast<double>(int64_t(2048) << scale);
                int64_t code = q >= 0 ? static_cast<int64_t>(q + 0.5) : -static_cast<int64_t>(-q + 0.5);
                code = code < -8 ? -8 : code > 7 ? 7 : code;
                int64_t v = clamp16((((code * (int64_t(1) << scale)) * 2048) + pred + 1024) >> 11);
                err += (v - s) * (v - s);
                codes.push_back(static_cast<int>(code & 15));
                a2 = a1;
                a1 = v;
            }
            if (!have || err < best_err) {
                have = true;
                best_err = err, best_scale = scale, best_codes = codes, best_y1 = a1, best_y2 = a2;
            }
        }
        y1 = best_y1, y2 = best_y2;
        out += static_cast<char>(k << 4 | best_scale);
        for (size_t i = 0; i < 14; i += 2) out += static_cast<char>(best_codes[i] << 4 | best_codes[i + 1]);
    }
    return out;
}

std::string idsp(const std::vector<std::vector<int16_t>>& channels, int rate) {
    int64_t n = static_cast<int64_t>(channels[0].size());
    std::vector<std::string> encoded, headers;
    for (const auto& x : channels) {
        auto coefs = coefficients(x);
        std::string data = encode(x, coefs);
        std::string h;
        put_be32(h, static_cast<uint32_t>(n));
        put_be32(h, static_cast<uint32_t>(nibbles(n)));
        put_be32(h, static_cast<uint32_t>(rate));
        put_be16(h, 0);
        put_be16(h, 0);
        put_be32(h, 2);
        put_be32(h, static_cast<uint32_t>(nibbles(n) - 1));
        put_be32(h, 2);
        for (const auto& [a, b] : coefs) {
            put_be16(h, static_cast<uint16_t>(a));
            put_be16(h, static_cast<uint16_t>(b));
        }
        put_be16(h, 0);
        put_be16(h, data.empty() ? 0 : static_cast<unsigned char>(data[0]));
        for (int i = 0; i < 5; ++i) put_be16(h, 0);
        h.resize(std::max<size_t>(h.size(), 0x60), '\0');
        encoded.push_back(data);
        headers.push_back(h);
    }
    size_t size = encoded[0].size();
    std::string head = "IDSP";
    for (uint32_t v : {0u, static_cast<uint32_t>(channels.size()), static_cast<uint32_t>(rate), static_cast<uint32_t>(n),
                       0u, 0u, 16u, 0x40u, 0x60u, static_cast<uint32_t>(0x40 + 0x60 * channels.size()),
                       static_cast<uint32_t>(size)})
        put_be32(head, v);
    head.resize(std::max<size_t>(head.size(), 0x40), '\0');
    std::string body;
    for (size_t o = 0; o < size; o += 16)
        for (const std::string& data : encoded) {
            std::string part = slice(data, o, o + 16);
            part.resize(std::max<size_t>(part.size(), 16), '\0');
            body += part;
        }
    std::string out = head;
    for (const std::string& h : headers) out += h;
    return out + body;
}

std::string wave(const std::vector<std::vector<int16_t>>& channels, int rate) {
    std::string data;
    size_t n = channels.size(), len = channels.empty() ? 0 : channels[0].size();
    for (size_t i = 0; i < len; ++i)
        for (size_t c = 0; c < n; ++c) {
            uint16_t v = static_cast<uint16_t>(channels[c][i]);
            data += static_cast<char>(v & 255);
            data += static_cast<char>(v >> 8);
        }
    auto le16 = [](uint32_t v) { return std::string{static_cast<char>(v & 255), static_cast<char>(v >> 8 & 255)}; };
    std::string fmt = le16(1) + le16(static_cast<uint32_t>(n)) + le32_bytes(static_cast<uint32_t>(rate)) +
                      le32_bytes(static_cast<uint32_t>(rate * 2 * n)) + le16(static_cast<uint32_t>(2 * n)) + le16(16);
    std::string body = "WAVEfmt " + le32_bytes(static_cast<uint32_t>(fmt.size())) + fmt + "data" +
                       le32_bytes(static_cast<uint32_t>(data.size())) + data;
    return "RIFF" + le32_bytes(static_cast<uint32_t>(body.size())) + body;
}

std::optional<Clip> read_wave(const std::string& d) {
    if (d.size() < 12 || d.compare(0, 4, "RIFF") != 0 || d.compare(8, 4, "WAVE") != 0) return std::nullopt;
    size_t pos = 12;
    int channels = 0, rate = 0, width = 0;
    std::optional<std::string> data;
    while (pos + 8 <= d.size()) {
        std::string tag = d.substr(pos, 4);
        uint32_t size = le32(d, pos + 4);
        std::string body = slice(d, pos + 8, pos + 8 + size);
        if (tag == "fmt ") {
            if (body.size() < 16) return std::nullopt;
            unsigned format = static_cast<unsigned char>(body[0]) | static_cast<unsigned char>(body[1]) << 8;
            if (format != 1) return std::nullopt;
            channels = static_cast<unsigned char>(body[2]) | static_cast<unsigned char>(body[3]) << 8;
            rate = static_cast<int>(le32(body, 4));
            width = (static_cast<unsigned char>(body[14]) | static_cast<unsigned char>(body[15]) << 8) / 8;
        } else if (tag == "data") {
            data = body;
            break;
        }
        pos += 8 + size + (size & 1);
    }
    if (!data || channels <= 0 || width != 2) return std::nullopt;
    Clip c;
    c.rate = rate;
    size_t frames = data->size() / (2 * channels);
    c.channels.assign(channels, std::vector<int16_t>(frames));
    for (size_t i = 0; i < frames; ++i)
        for (int ch = 0; ch < channels; ++ch) {
            size_t at = (i * channels + ch) * 2;
            c.channels[ch][i] = static_cast<int16_t>(static_cast<unsigned char>((*data)[at]) |
                                                     static_cast<unsigned char>((*data)[at + 1]) << 8);
        }
    return c;
}

// ---------------------------------------------------------------------------------------------------- voice.py

std::vector<std::vector<int16_t>> resample(const std::vector<std::vector<int16_t>>& a, int rate, int to) {
    if (rate == to) return a;
    size_t len = a[0].size();
    // n = int(round(len * to / rate)): Python's true division, then round half to even
    double q = static_cast<double>(len) * static_cast<double>(to);
    q = q / static_cast<double>(rate);
    size_t n = static_cast<size_t>(std::nearbyint(q));
    // x = np.linspace(0, len - 1, n)
    std::vector<double> x(n);
    double delta = static_cast<double>(len) - 1;
    if (n > 1) {
        double step = delta / static_cast<double>(n - 1);
        for (size_t i = 0; i < n; ++i) x[i] = step == 0 ? static_cast<double>(i) / static_cast<double>(n - 1) * delta
                                                        : static_cast<double>(i) * step;
        x[n - 1] = delta;
    } else if (n == 1) {
        x[0] = 0.0 * delta;
    }
    std::vector<std::vector<int16_t>> out;
    for (const auto& ch : a) {
        std::vector<int16_t> r(n);
        // np.interp(x, arange(len), ch)
        for (size_t i = 0; i < n; ++i) {
            double xv = x[i], v;
            if (std::isnan(xv)) {
                v = xv;
            } else if (xv < 0) {
                v = ch[0];
            } else if (xv >= static_cast<double>(len - 1)) {
                v = xv == static_cast<double>(len - 1) ? ch[len - 1] : ch[len - 1];
            } else {
                size_t j = static_cast<size_t>(xv);       // (xp = 0, 1, ...: the j with xp[j] <= x < xp[j + 1])
                if (static_cast<double>(j) == xv) {
                    v = ch[j];
                } else {
                    double slope = (static_cast<double>(ch[j + 1]) - static_cast<double>(ch[j])) / 1.0;
                    v = slope * (xv - static_cast<double>(j)) + static_cast<double>(ch[j]);
                }
            }
            r[i] = static_cast<int16_t>(std::nearbyint(v));
        }
        out.push_back(std::move(r));
    }
    return out;
}

namespace {

std::vector<std::vector<int16_t>> fit_channels(const std::vector<std::vector<int16_t>>& a, size_t channels) {
    if (a.size() == channels) return a;
    if (channels == 1) {
        std::vector<int16_t> m(a[0].size());
        for (size_t i = 0; i < m.size(); ++i) {
            double s = 0.0;
            for (size_t c = 0; c < a.size(); ++c) s = c ? s + static_cast<double>(a[c][i]) : static_cast<double>(a[c][i]);
            m[i] = static_cast<int16_t>(std::nearbyint(s / static_cast<double>(a.size())));
        }
        return {m};
    }
    return std::vector<std::vector<int16_t>>(channels, a[0]);
}

} // namespace

std::optional<std::string> name_call(const Clip& clip, const std::string& data, const std::string& donor,
                                     const std::string& code) {
    Bank bank(data);
    std::map<std::string, size_t> names;
    for (size_t i = 0; i < bank.size(); ++i)
        if (auto n = bank.name(i)) names[*n] = i;      // (the last of a name, as a dict keeps it)
    // (a tone without a name is None in Python's dict: not one of these)
    auto it = names.find("sel_syvo_name_" + donor);
    if (it == names.end() || bank.links(it->second).empty()) return std::nullopt;
    size_t link = it->second;
    std::string entry = bank.renamed(link, "sel_syvo_name_" + code);
    std::map<std::tuple<uint32_t, uint32_t, bool>, std::tuple<std::string, uint32_t, uint32_t, uint32_t>> made;
    for (auto [offset, k] : bank.links(link)) {
        auto [rate, channels, samples] = bank.format(k);
        (void)samples;
        bool is_idsp = bank.audio(k) && bank.audio(k)->compare(0, 4, "IDSP") == 0 && bank.audio(k)->size() >= 4;
        auto key = std::make_tuple(rate, channels, is_idsp);
        if (!made.count(key)) {
            auto a = fit_channels(resample(clip.channels, clip.rate, static_cast<int>(rate)), channels);
            std::string sound = is_idsp ? idsp(a, static_cast<int>(rate)) : wave(a, static_cast<int>(rate));
            made[key] = {sound, rate, channels, static_cast<uint32_t>(a[0].size())};
        }
        auto [sound, r, ch, n] = made[key];
        std::string name = *bank.name(k);
        for (size_t at = 0; (at = name.find("_" + donor, at)) != std::string::npos; at += code.size() + 1)
            name.replace(at, donor.size() + 1, "_" + code);
        size_t added = bank.append(bank.renamed(k, name), sound);
        bank.replace(added, sound, r, ch, n);
        put_le32(entry, offset, static_cast<uint32_t>(added));
    }
    bank.append(entry, std::nullopt);
    return bank.write();
}

} // namespace fighters::voice
