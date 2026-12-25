#include "gpu/stage_files.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace cafe::gpu::stage {
namespace {

constexpr uint32_t kMostMeshes = 1024, kMostParts = 4096, kMostTextures = 8, kMostNumbers = 64;
constexpr uint32_t kMostNodes = 255, kMostDepth = 20;
constexpr size_t npos = std::string_view::npos;

} // namespace

float Reader::f32(uint64_t at) const {
    const float f = std::bit_cast<float>(u32(at));
    if (std::isfinite(f)) return f;
    bad = true;
    return 0;
}

float Reader::f16(uint64_t at) const {
    const uint32_t h = u16(at), exponent = h >> 10 & 31, fraction = h & 1023, sign = (h & 0x8000) << 16;
    if (exponent == 31) {
        bad = true;
        return 0;
    }
    if (exponent == 0) return std::bit_cast<float>(sign | std::bit_cast<uint32_t>(static_cast<float>(fraction) * 0x1p-24f));
    return std::bit_cast<float>(sign | (exponent + 112) << 23 | fraction << 13);
}

bool Reader::tag(uint64_t at, std::string_view t) const {
    return at <= data.size() && t.size() <= data.size() - at && std::memcmp(data.data() + at, t.data(), t.size()) == 0;
}

std::string Reader::text(uint64_t at) const {
    std::string s;
    while (at < data.size() && data[at] != 0 && s.size() < 200) s += static_cast<char>(data[at++]);
    return s;
}

size_t Reader::find(std::string_view t, size_t from) const {
    const std::string_view all(reinterpret_cast<const char*>(data.data()), data.size());
    return all.find(t, from);
}

// ---------------------------------------------------------------- textures

std::map<uint32_t, Texture> find_textures(std::span<const File> files) {
    std::map<uint32_t, Texture> found;
    for (const File& file : files) {
        const Reader r{file};
        for (size_t pack = r.find("NTP3", 0); pack != npos;) {
            uint64_t at = pack + 16;
            for (uint32_t n = r.u16(pack + 6); n != 0 && r.holds(at, 48); --n) {
                const uint32_t total = r.u32(at), header = r.u16(at + 12);
                if (total < 48 || header < 48) break;
                // Its number stands at the end of its header.
                const uint64_t end = std::min<uint64_t>(at + header, file.size());
                for (uint64_t name = at + 48; name + 12 <= end; name += 4) {
                    if (!r.tag(name, "GIDX")) continue;
                    found.try_emplace(r.u32(name + 8), Texture{&file, at + header, r.u8(at + 0x13), r.u16(at + 0x14), r.u16(at + 0x16)});
                    break;
                }
                at += total;
            }
            pack = r.find("NTP3", static_cast<size_t>(std::min<uint64_t>(at, file.size())));
        }
    }
    return found;
}

bool readable(const Texture& t) {
    if (t.file == nullptr || (t.format > 2 && !plain(t.format)) || t.width == 0 || t.height == 0 || t.width > 4096 || t.height > 4096) return false;
    const uint64_t size = plain(t.format) ? uint64_t{t.width} * t.height * 4 : uint64_t{(t.width + 3) / 4} * ((t.height + 3) / 4) * block_size(t.format);
    return Reader{*t.file}.holds(t.at, size);
}

void decode_block(const uint8_t* block, uint32_t format, Block& out) {
    float alpha[16];
    if (format == 1) {
        for (int i = 0; i < 16; ++i) alpha[i] = static_cast<float>(block[i / 2] >> (4 * (i & 1)) & 15) / 15;
    } else if (format == 2) {
        const uint32_t a0 = block[0], a1 = block[1];
        float eight[8];
        for (int i = 0; i < 8; ++i) {
            const float a = i == 0 ? float(a0) : i == 1 ? float(a1)
                            : a0 > a1 ? float((8 - i) * a0 + (i - 1) * a1) / 7
                            : i < 6   ? float((6 - i) * a0 + (i - 1) * a1) / 5
                            : i == 6  ? 0.0f : 255.0f;
            eight[i] = a / 255;
        }
        uint64_t bits = 0;
        for (int i = 0; i < 6; ++i) bits |= uint64_t{block[2 + i]} << (8 * i);
        for (int i = 0; i < 16; ++i) alpha[i] = eight[bits >> (3 * i) & 7];
    }
    const uint8_t* const p = block + block_size(format) - 8;
    const uint32_t c[2] = {uint32_t{p[0]} | uint32_t{p[1]} << 8, uint32_t{p[2]} | uint32_t{p[3]} << 8};
    const uint32_t bits = uint32_t{p[4]} | uint32_t{p[5]} << 8 | uint32_t{p[6]} << 16 | uint32_t{p[7]} << 24;
    std::array<float, 4> colour[4];
    for (int i = 0; i < 2; ++i) colour[i] = {float(c[i] >> 11) / 31, float(c[i] >> 5 & 63) / 63, float(c[i] & 31) / 31, 1};
    const bool four = format != 0 || c[0] > c[1];
    for (int k = 0; k < 4; ++k) {
        colour[2][k] = four ? (2 * colour[0][k] + colour[1][k]) / 3 : (colour[0][k] + colour[1][k]) / 2;
        colour[3][k] = four ? (colour[0][k] + 2 * colour[1][k]) / 3 : 0;
    }
    for (int i = 0; i < 16; ++i) {
        out[i] = colour[bits >> (2 * i) & 3];
        if (format != 0) out[i][3] = alpha[i];
    }
}

// ------------------------------------------------------------------- models

namespace {

struct Frame { // where a model's tables lie
    uint64_t at = 0, indices = 0, vertices = 0, names = 0;
};

bool read_material(const Reader& r, const Frame& f, uint64_t offset, Material& m) {
    uint64_t q = f.at + offset;
    m.bits = r.u32(q);
    m.source = r.u16(q + 8) & 0xFF;
    m.target = r.u16(q + 12) & 0xF; // (some have 0xA0 with it: blended all the same)
    const uint32_t count = r.u16(q + 10), cull = r.u16(q + 18);
    if (r.u8(q + 14) != 0) {
        m.test = r.u8(q + 15) & 7;
        m.limit = static_cast<float>(r.u16(q + 16)) / 255;
    }
    m.cull = cull == 0x405 ? 2 : cull == 0x404 ? 1 : 0;
    if (count > kMostTextures) return false;
    q += 32;
    const auto wrap = [](uint32_t w) { return w == 2 ? 1u : w == 3 ? 2u : 0u; };
    for (uint32_t i = 0; i < count; ++i, q += 24) m.pictures.push_back({r.u32(q), wrap(r.u8(q + 12)) + 3 * wrap(r.u8(q + 13))});
    for (uint32_t i = 0; i < kMostNumbers && !r.bad; ++i) { // its named numbers
        const uint32_t size = r.u32(q), numbers = r.u8(q + 11);
        if (numbers != 0) {
            const std::string name = r.text(f.names + r.u32(q + 4));
            const auto take = [&](auto& to) {
                for (uint32_t k = 0; k < std::min<uint32_t>(numbers, static_cast<uint32_t>(to.size())); ++k) to[k] = r.f32(q + 16 + 4 * k);
            };
            if (name == "NU_vScrollPrm") take(m.scroll);
            if (name == "NU_vReg_01") take(m.shape);
            if (name == "NU_vReg_03") take(m.mirror);
        }
        if (size == 0) return !r.bad;
        if (size < 16) return false;
        q += size;
    }
    return false;
}

// Calls `part` with each draw's record; false when a record or `part` is not
// good.
template <typename Call>
bool each_part(const Reader& r, uint64_t at, Frame& f, Call part) {
    if (!r.tag(at, "NDP3") || !r.holds(at, 48)) return false;
    f.at = at;
    f.indices = at + r.u32(at + 16) + 0x30;
    f.vertices = f.indices + r.u32(at + 20);
    f.names = f.vertices + r.u32(at + 24) + r.u32(at + 28);
    const uint32_t meshes = r.u16(at + 10);
    if (meshes == 0 || meshes > kMostMeshes) return false;
    uint32_t parts = 0;
    for (uint32_t m = 0; m < meshes && !r.bad; ++m) {
        const uint64_t mesh = at + 0x30 + 48 * uint64_t{m};
        const uint32_t count = r.u16(mesh + 42);
        const uint64_t first = at + r.u32(mesh + 44);
        parts += count;
        if (parts > kMostParts) return false;
        for (uint32_t k = 0; k < count; ++k) {
            const uint64_t p = first + 48 * uint64_t{k};
            const uint32_t material = r.u32(p + 16);
            if (r.bad || material == 0 || !part(p, material)) return false;
        }
    }
    return !r.bad;
}

} // namespace

std::vector<Material> read_materials(const Reader& r, uint64_t at) {
    std::vector<Material> out;
    Frame f;
    const bool good = each_part(r, at, f, [&](uint64_t, uint32_t material) { return read_material(r, f, material, out.emplace_back()); });
    return good ? out : std::vector<Material>{};
}

std::vector<Known> read_known(const Reader& r, uint64_t at) {
    std::vector<Known> out;
    Frame f;
    const bool good = each_part(r, at, f, [&](uint64_t p, uint32_t) {
        Known& o = out.emplace_back();
        // (What a kind says: read_model. 0x10 and what is over it: with bones; its places stand in a table of their own then.)
        const uint32_t kind = r.u8(p + 14), look = r.u8(p + 15), sets = look >> 4, colour = look & 0xF, total = r.u16(p + 12);
        const uint64_t v = f.vertices + r.u32(p + 4);
        o.indices = r.u16(p + 32);
        o.strip = f.indices + r.u32(p);
        if (!r.holds(o.strip, uint64_t{o.indices} * 2)) return false;
        if (o.indices == 0 || total == 0 || (colour != 0 && colour != 2 && colour != 4) || sets > 4) return true;
        if (kind == 6 || kind == 7) {
            const uint32_t stride = (kind == 7 ? 36 : 20) + 2 * colour + 4 * sets, first = r.u16(o.strip);
            const uint64_t a = v + uint64_t{first < total ? first : 0} * stride;
            o.place = Vec3{r.f32(a), r.f32(a + 4), r.f32(a + 8)};
            o.good = true;
        } else if ((kind & 0xF0) != 0 && 2 * colour + 4 * sets != 0) {
            o.rows = v;
            o.stride = 2 * colour + 4 * sets;
            o.count = total;
            if (!r.holds(v, uint64_t{total} * o.stride)) return false;
            o.good = true;
        }
        return true;
    });
    return good && !r.bad ? out : std::vector<Known>{};
}

std::optional<std::vector<Part>> read_model(const Reader& r, uint64_t at) {
    std::vector<Part> parts;
    Frame f;
    const bool good = each_part(r, at, f, [&](uint64_t p, uint32_t material) {
        Part& part = parts.emplace_back();
        if (!read_material(r, f, material, part.material)) return false;
        // Not skinned; the place in whole floats, the rest in halves: the
        // normal (kind 7: two tangents more), the colour (or that in bytes), the coordinates.
        const uint32_t kind = r.u8(p + 14), look = r.u8(p + 15), sets = look >> 4, colour = look & 0xF;
        if ((kind != 6 && kind != 7) || (colour != 0 && colour != 2 && colour != 4) || sets > 4) return false;
        const uint32_t to_colour = kind == 7 ? 36 : 20, to_uv = to_colour + 2 * colour, stride = to_uv + 4 * sets;
        const uint32_t total = r.u16(p + 12);
        const uint64_t v = f.vertices + r.u32(p + 4);
        if (!r.holds(v, uint64_t{total} * stride)) return false;
        part.vertices.resize(total);
        for (uint32_t i = 0; i < total; ++i) {
            const uint64_t a = v + uint64_t{i} * stride;
            Vertex& x = part.vertices[i];
            for (int c = 0; c < 3; ++c) {
                x.place[c] = r.f32(a + 4 * c);
                x.normal[c] = r.f16(a + 12 + 2 * c);
                if (kind == 7) {
                    x.tangent[c] = r.f16(a + 20 + 2 * c);
                    x.across[c] = r.f16(a + 28 + 2 * c);
                }
            }
            for (int c = 0; c < 4 && colour == 4; ++c) x.colour[c] = r.f16(a + to_colour + 2 * c);
            for (int c = 0; c < 4 && colour == 2; ++c) x.colour[c] = static_cast<float>(r.u8(a + to_colour + c)) / 255.0f; // (four bytes)
            for (uint32_t s = 0; s < 2 && sets != 0; ++s) {
                const uint32_t set = std::min(s, sets - 1);
                x.uv[s] = {r.f16(a + to_uv + 4 * set), r.f16(a + to_uv + 2 + 4 * set)};
            }
        }
        const uint64_t strip = f.indices + r.u32(p);
        const uint32_t length = r.u16(p + 32);
        if (!r.holds(strip, uint64_t{length} * 2)) return false;
        part.indices = length;
        part.strip = strip;
        part.first = length != 0 ? r.u16(strip) : 0;
        uint32_t start = 0; // of the strip under way: 0xFFFF begins the next
        for (uint32_t i = 0; i < length; ++i) {
            const uint32_t last = r.u16(strip + 2 * uint64_t{i});
            if (last == 0xFFFF) {
                start = i + 1;
                continue;
            }
            if (last >= total) return false;
            if (i < start + 2) continue;
            std::array<uint32_t, 3> t{r.u16(strip + 2 * uint64_t{i - 2}), r.u16(strip + 2 * uint64_t{i - 1}), last};
            if ((i - start) & 1) std::swap(t[0], t[1]);
            if (t[0] != t[1] && t[1] != t[2] && t[0] != t[2]) part.triangles.push_back(t);
        }
        return true;
    });
    if (!good) return std::nullopt;
    return parts;
}

// ---------------------------------------------------------------- placement

Vec3 Matrix::turned(const Vec3& v) const {
    Vec3 o;
    for (int c = 0; c < 3; ++c) o[c] = v[0] * m[0][c] + v[1] * m[1][c] + v[2] * m[2][c];
    return o;
}

Vec3 Matrix::placed(const Vec3& v) const {
    Vec3 o = turned(v);
    for (int c = 0; c < 3; ++c) o[c] += m[3][c];
    return o;
}

float Wave::at(double frame) const {
    if (!(period > 0)) return 1;
    double turn = std::fmod((frame + static_cast<double>(offset)) / static_cast<double>(period), 1.0);
    if (turn < 0) turn += 1;
    return std::lerp(low, high, static_cast<float>(turn < 0.5 ? 2 * turn : 2 - 2 * turn));
}

namespace {

Matrix times(const Matrix& a, const Matrix& b) { // a, then b
    Matrix o;
    for (int i = 0; i < 4; ++i) {
        const Vec3 row = i < 3 ? b.turned({a.m[i][0], a.m[i][1], a.m[i][2]}) : b.placed({a.m[3][0], a.m[3][1], a.m[3][2]});
        for (int c = 0; c < 3; ++c) o.m[i][c] = row[c];
    }
    return o;
}

// A node's own matrix: its tracks' first keys.
Matrix first_matrix(const Reader& r, uint64_t node) {
    const auto first_key = [&](uint32_t track, float otherwise) {
        Vec3 v{otherwise, otherwise, otherwise};
        if (r.u16(node + track + 4) != 0) {
            const uint64_t key = node + r.u32(node + track);
            for (int c = 0; c < 3; ++c) v[c] = r.f32(key + 4 + 4 * c);
        }
        return v;
    };
    const Vec3 place = first_key(64, 0), turn = first_key(88, 0), size = first_key(112, 1);
    Matrix o;
    for (int axis = 0; axis < 3; ++axis) { // x, then y, then z
        const float c = std::cos(turn[axis]), s = std::sin(turn[axis]);
        const int a = (axis + 1) % 3, b = (axis + 2) % 3;
        for (int i = 0; i < 3; ++i) {
            float* const row = o.m[i];
            const float x = row[a], y = row[b];
            row[a] = x * c - y * s;
            row[b] = x * s + y * c;
        }
    }
    for (int i = 0; i < 3; ++i) {
        for (int c = 0; c < 3; ++c) o.m[i][c] *= size[i];
    }
    for (int c = 0; c < 3; ++c) o.m[3][c] = place[c];
    return o;
}

// The placements of the models a pack's lists name; the first of a name
// counts.
std::map<std::string, Placement> read_placements(const File& file) {
    std::map<std::string, Placement> out;
    const Reader all{file};
    for (size_t list = all.find("OELA", 0); list != npos; list = all.find("OELA", list + 4)) {
        const Reader r{all.data}; // (a damaged list does not spoil the others)
        const uint64_t base = list + r.u32(list + 56), names = list + r.u32(list + 104);
        const uint32_t count = std::min(r.u8(list + 124), kMostNodes);
        if (!r.holds(base, 88 * uint64_t{count})) continue;
        std::vector<int32_t> parent(count, -1);
        for (uint32_t e = 0; e < count; ++e) {
            const uint64_t record = base + 88 * uint64_t{e}, children = list + r.u32(record);
            const uint32_t n = r.u16(record + 74);
            if (n != 0 && !r.holds(children, 16 * uint64_t{n})) break;
            for (uint32_t i = 0; i < n; ++i) {
                const uint64_t child = (list + r.u32(children + 16 * uint64_t{i}) - base) / 88;
                if (child < count && child != e) parent[child] = static_cast<int32_t>(e);
            }
        }
        for (uint32_t e = 0; e < count && !r.bad; ++e) {
            const uint64_t record = base + 88 * uint64_t{e}, node = list + r.u32(record + 24);
            const std::string name = r.text(names + r.u32(record + 52));
            if (!name.ends_with(".nud") || out.contains(name)) continue;
            Placement p;
            p.matrix = first_matrix(r, node);
            uint32_t depth = 0;
            for (int32_t up = parent[e]; up >= 0 && depth < kMostDepth; up = parent[static_cast<uint32_t>(up)], ++depth) {
                p.matrix = times(p.matrix, first_matrix(r, list + r.u32(base + 88 * uint64_t(up) + 24)));
            }
            const Reader more{all.data}; // (most nodes have no wave: nothing or something else is there)
            const Wave wave{more.f32(node + 640), more.f32(node + 648), more.f32(node + 704), more.f32(node + 712)};
            if (!more.bad && wave.period > 0 && wave.low > 0 && wave.high >= wave.low && wave.high < 100) p.wave = wave;
            if (!r.bad) out.emplace(name, p);
        }
    }
    return out;
}

// The stage's list of its model files, "pack,number,name,...": by pack and
// number.
std::map<std::pair<uint32_t, uint32_t>, std::string> model_names(const File& file) {
    std::map<std::pair<uint32_t, uint32_t>, std::string> out;
    std::vector<std::string> fields(1);
    for (const uint8_t c : file) {
        if (c == ',') fields.emplace_back();
        else if (c >= ' ' && c < 127) fields.back() += static_cast<char>(c);
        else if (c != '\r' && c != '\n' && c != 0) return {};
    }
    const auto number = [](const std::string& s) -> std::optional<uint32_t> {
        if (s.empty() || s.size() > 4 || !std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; })) return std::nullopt;
        return static_cast<uint32_t>(std::stoul(s));
    };
    for (size_t i = 0; i + 2 < fields.size(); i += 3) {
        const auto pack = number(fields[i]), n = number(fields[i + 1]);
        if (pack && n) out.try_emplace({*pack, *n}, fields[i + 2]);
    }
    return out;
}

} // namespace

std::vector<Model> find_models(std::span<const File> files) {
    // The packs of models and of placements go in step. The list of their names
    // may leave a number out (Moai Excavation has no pack 0): the first pack is
    // that of the least number in it, and so on.
    const File* list = nullptr;
    std::vector<const File*> models, places;
    for (const File& file : files) {
        const Reader r{file};
        if (r.tag(0, "PCTB")) {
            if (r.tag(12, "ALOB")) places.push_back(&file);
            else if (r.find("NDP3", 0) != npos) models.push_back(&file);
        } else if (list == nullptr && file.size() > 4 && file[0] >= '0' && file[0] <= '9' && file[1] == ',' && file[2] == '0' && file[3] == ',') {
            const auto end = std::find(file.begin() + 4, file.end(), uint8_t{','});
            if (end - file.begin() > 8 && std::string(end - 4, end) == ".nud") list = &file; // (others name skeletons, pictures)
        }
    }
    std::vector<Model> out;
    if (list == nullptr) return out;
    const auto names = model_names(*list);
    std::vector<uint32_t> numbers; // the packs'
    for (const auto& [key, _] : names) {
        if (numbers.empty() || numbers.back() != key.first) numbers.push_back(key.first);
    }
    if (numbers.size() < models.size()) return out;
    for (uint32_t pack = 0; pack < models.size() && pack < places.size(); ++pack) {
        const Reader r{*models[pack]};
        const auto placed = read_placements(*places[pack]);
        uint32_t number = 0;
        for (size_t at = r.find("NDP3", 0); at != npos; ++number) {
            Model& m = out.emplace_back(Model{pack, number, models[pack], at, std::nullopt});
            const auto name = names.find({numbers[pack], number});
            const auto put = name != names.end() ? placed.find(name->second) : placed.end();
            if (put != placed.end()) m.placement = put->second;
            at = r.find("NDP3", at + std::max(r.u32(at + 4), 4u));
        }
    }
    return out;
}

} // namespace cafe::gpu::stage
