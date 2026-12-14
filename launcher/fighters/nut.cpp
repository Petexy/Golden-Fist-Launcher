// NUT texture containers (see nut.h).

#include "nut.h"

#include "archive.h"
#include "bc.h"

#include <stdexcept>

namespace fighters::nut {

namespace {

using game::be16;
using game::be32;

std::string slice(const std::string& d, size_t a, size_t b) {
    a = std::min(a, d.size());
    b = std::min(std::max(a, b), d.size());
    return d.substr(a, b - a);
}

void put32(std::string& out, uint32_t v) { out += game::be32_bytes(v); }
void put16(std::string& out, uint32_t v) {
    out += static_cast<char>(v >> 8);
    out += static_cast<char>(v);
}

} // namespace

Nut read(const std::string& d) {
    if (d.compare(0, 4, "NTP3") != 0) throw std::runtime_error("not a NUT texture container");
    Nut n;
    n.version = be16(d, 4);
    uint16_t count = be16(d, 6);
    size_t p = 0x10;
    for (int i = 0; i < count; ++i) {
        Texture t;
        uint32_t total = be32(d, p), dsize = be32(d, p + 8);
        t.pal = be32(d, p + 4);
        uint16_t hsize = be16(d, p + 12);
        t.z0 = be16(d, p + 14);
        if (p + 0x18 > d.size()) throw std::runtime_error("unpack_from requires a buffer");
        t.b10 = static_cast<uint8_t>(d[p + 0x10]);
        int mips = static_cast<uint8_t>(d[p + 0x11]);
        t.b12 = static_cast<uint8_t>(d[p + 0x12]);
        t.fmt = static_cast<uint8_t>(d[p + 0x13]);
        t.w = be16(d, p + 0x14), t.h = be16(d, p + 0x16);
        size_t q = p + 0x30;
        std::vector<uint32_t> sizes;
        if (mips > 1) {
            for (int m = 0; m < mips; ++m) sizes.push_back(be32(d, q + 4 * m));
            q += (4 * mips + 15) & ~15;
        } else {
            sizes.push_back(dsize);
        }
        t.ext = slice(d, q, p + hsize);
        size_t g = t.ext->find("GIDX");
        if (g != std::string::npos) t.gidx = be32(*t.ext, g + 8);
        std::string data = slice(d, p + hsize, p + hsize + dsize);
        size_t o = 0;
        for (uint32_t s : sizes) {
            t.mips.push_back(slice(data, o, o + s));
            o += s;
        }
        t.tail = slice(data, o, data.size());
        t.r18 = slice(d, p + 0x18, p + 0x30);
        t.total_extra = total - hsize - dsize;
        n.textures.push_back(std::move(t));
        p += total;
    }
    n.trailer = slice(d, p, d.size());
    return n;
}

std::string write(const std::vector<Texture>& textures) {
    Nut n;
    n.textures = textures;
    return write(n);
}

std::string write(const Nut& nut) {
    std::string out = "NTP3";
    put16(out, nut.version);
    put16(out, static_cast<uint32_t>(nut.textures.size()));
    out.append(8, '\0');
    for (size_t k = 0; k < nut.textures.size(); ++k) {
        const Texture& t = nut.textures[k];
        size_t n = t.mips.size();
        std::string mt;
        if (n > 1) {
            for (const std::string& m : t.mips) put32(mt, static_cast<uint32_t>(m.size()));
            mt.append((16 - mt.size() % 16) % 16, '\0');
        }
        std::string ext;
        if (t.ext) {
            ext = *t.ext;
        } else {
            ext = std::string("eXt\0", 4);
            put32(ext, 0x20), put32(ext, 0x10), put32(ext, 0);
            ext += "GIDX";
            put32(ext, 0x10), put32(ext, t.gidx.value_or(0)), put32(ext, 0);
        }
        size_t hsize = 0x30 + mt.size() + ext.size();
        std::string data;
        for (const std::string& m : t.mips) data += m;
        data += t.tail;
        size_t extra = t.total_extra;
        if (k + 1 < nut.textures.size()) extra += (16 - (hsize + data.size() + extra) % 16) % 16;
        size_t total = hsize + data.size() + extra;
        put32(out, static_cast<uint32_t>(total));
        put32(out, t.pal);
        put32(out, static_cast<uint32_t>(data.size() - t.tail.size()));
        put16(out, static_cast<uint32_t>(hsize));
        put16(out, t.z0);
        out += static_cast<char>(t.b10);
        out += static_cast<char>(n);
        out += static_cast<char>(t.b12);
        out += static_cast<char>(t.fmt);
        put16(out, static_cast<uint32_t>(t.w));
        put16(out, static_cast<uint32_t>(t.h));
        out += t.r18 + mt + ext + data + std::string(extra, '\0');
    }
    return out + nut.trailer;
}

image::Bytes decode(const Texture& t) {
    if (t.mips.empty()) throw std::runtime_error("texture without data");
    return bc::decode(t.fmt, t.mips[0], t.w, t.h);
}

Texture make_bc3(const image::Bytes& picture, uint32_t gidx) {
    Texture t;
    t.fmt = 2, t.w = picture.w, t.h = picture.h, t.gidx = gidx;
    t.mips.push_back(bc::encode_bc3(picture));
    return t;
}

} // namespace fighters::nut
