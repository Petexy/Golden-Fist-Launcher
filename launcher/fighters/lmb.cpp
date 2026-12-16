// LMB layouts (see lmb.h).

#include "lmb.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace fighters::lmb {

namespace {

uint32_t u32(const std::string& d, size_t at) {
    if (at + 4 > d.size()) throw std::runtime_error("unpack_from requires a buffer of more bytes (LMB)");
    const auto* p = reinterpret_cast<const uint8_t*>(d.data()) + at;
    return static_cast<uint32_t>(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3];
}
uint16_t u16(const std::string& d, size_t at) {
    if (at + 2 > d.size()) throw std::runtime_error("unpack_from requires a buffer of more bytes (LMB)");
    const auto* p = reinterpret_cast<const uint8_t*>(d.data()) + at;
    return static_cast<uint16_t>(p[0] << 8 | p[1]);
}
float f32(const std::string& d, size_t at) {
    uint32_t v = u32(d, at);
    float f;
    std::memcpy(&f, &v, 4);
    return f;
}

void put32(std::string& o, int64_t v) {
    if (v < -2147483648LL || v > 0xFFFFFFFFLL) throw std::runtime_error("LMB value out of range: " + std::to_string(v));
    uint32_t u = static_cast<uint32_t>(v);
    char b[4] = {static_cast<char>(u >> 24), static_cast<char>(u >> 16), static_cast<char>(u >> 8),
                 static_cast<char>(u)};
    o.append(b, 4);
}
void put_u32(std::string& o, int64_t v) {
    if (v < 0 || v > 0xFFFFFFFFLL) throw std::runtime_error("LMB value out of range: " + std::to_string(v));
    put32(o, v);
}
void put_i32(std::string& o, int64_t v) {
    if (v < -2147483648LL || v > 2147483647LL) throw std::runtime_error("LMB value out of range");
    put32(o, v);
}
void put_u16(std::string& o, int64_t v) {
    if (v < 0 || v > 0xFFFF) throw std::runtime_error("LMB value out of range: " + std::to_string(v));
    o += static_cast<char>(v >> 8);
    o += static_cast<char>(v);
}
void put_i16(std::string& o, int64_t v) {
    if (v < -32768 || v > 32767) throw std::runtime_error("LMB value out of range: " + std::to_string(v));
    put_u16(o, v & 0xFFFF);
}
void put_f32(std::string& o, double v) {
    float f = static_cast<float>(v);
    uint32_t u;
    std::memcpy(&u, &f, 4);
    put32(o, u);
}

std::string tag(uint32_t t, const std::string& payload) {
    std::string o;
    put_u32(o, t);
    put_u32(o, static_cast<int64_t>(payload.size() / 4));
    return o + payload;
}

std::string pad4(std::string b) {
    b.append((4 - b.size() % 4) % 4, '\0');
    return b;
}

// Records.FORMATS: per field, 'H' (u16), 'f' (float32) or 'I' (u32)
const char* record_format(uint32_t t) {
    switch (t) {
    case T_COLORS: return "HHHH";
    case T_MATRICES: return "ffffff";
    case T_POSITIONS: return "ff";
    case T_BOUNDS: return "ffff";
    case T_ATLASES: return "IIff";
    default: return nullptr;
    }
}

size_t record_size(const char* fmt) {
    size_t n = 0;
    for (const char* c = fmt; *c; ++c) n += *c == 'H' ? 2 : 4;
    return n;
}

bool is_word_table(uint32_t t) {
    return t == 0xF008 || t == 0xF009 || t == 0xF00A || t == 0x000A || t == 0xF00B || t == T_PROPS || t == T_COUNTS;
}

std::unique_ptr<Child> decode_child(uint32_t t, const std::string& p) {
    auto c = std::make_unique<Child>();
    if (t == T_PLACE) {
        if (p.size() != 48) throw std::runtime_error("unpack requires a buffer of 48 bytes (LMB place)");
        c->kind = Child::PLACE;
        c->chr = u32(p, 0), c->pid = u32(p, 4), c->unk2 = u32(p, 8), c->name = u32(p, 12);
        c->mode = u16(p, 16), c->blend = u16(p, 18), c->depth = u16(p, 20), c->unk5 = u16(p, 22);
        c->placed = u16(p, 24), c->unk6 = u16(p, 26), c->posflags = u16(p, 28);
        c->posid = static_cast<int16_t>(u16(p, 30));
        c->cmul = static_cast<int32_t>(u32(p, 32)), c->cadd = static_cast<int32_t>(u32(p, 36));
        c->unk10 = u32(p, 40), c->unk11 = u32(p, 44);
    } else if (t == T_REMOVE) {
        if (p.size() != 8) throw std::runtime_error("unpack requires a buffer of 8 bytes (LMB remove)");
        c->kind = Child::REMOVE;
        c->unk0 = u32(p, 0), c->depth = u16(p, 4), c->unk1 = u16(p, 6);
    } else if (t == T_ACTION) {
        if (p.size() != 8) throw std::runtime_error("unpack requires a buffer of 8 bytes (LMB action)");
        c->kind = Child::ACTION;
        c->action = u32(p, 0), c->unk = u32(p, 4);
    } else {
        c->kind = Child::RAW;
        c->type = t, c->payload = p;
    }
    return c;
}

std::string encode_child(const Child& c) {
    std::string p;
    switch (c.kind) {
    case Child::PLACE:
        put_u32(p, c.chr), put_u32(p, c.pid), put_u32(p, c.unk2), put_u32(p, c.name);
        put_u16(p, c.mode), put_u16(p, c.blend), put_u16(p, c.depth), put_u16(p, c.unk5), put_u16(p, c.placed);
        put_u16(p, c.unk6), put_u16(p, c.posflags), put_i16(p, c.posid), put_i32(p, c.cmul), put_i32(p, c.cadd);
        put_u32(p, c.unk10), put_u32(p, c.unk11);
        return tag(T_PLACE, p);
    case Child::REMOVE:
        put_u32(p, c.unk0), put_u16(p, c.depth), put_u16(p, c.unk1);
        return tag(T_REMOVE, p);
    case Child::ACTION:
        put_u32(p, c.action), put_u32(p, c.unk);
        return tag(T_ACTION, p);
    default:
        return tag(c.type, c.payload);
    }
}

std::string encode_graphic(const Graphic& g) {
    std::string p;
    if (!g.atlas) throw std::runtime_error("LMB graphic without its atlas");
    put_u32(p, *g.atlas), put_u16(p, g.fill), put_u16(p, static_cast<int64_t>(g.verts.size()));
    put_u32(p, static_cast<int64_t>(g.indices.size()));
    for (const auto& v : g.verts)
        for (double x : v) put_f32(p, x);
    std::string idx;
    for (int64_t i : g.indices) put_u16(idx, i);
    return tag(T_GRAPHIC, p + pad4(idx));
}

std::string encode_item(const Item& x) {
    std::string p;
    switch (x.kind) {
    case Item::RAW: return tag(x.type, x.payload);
    case Item::WORDS:
        for (int64_t w : x.words) put_u32(p, w);
        return tag(x.type, p);
    case Item::SYMBOLS:
        put_u32(p, static_cast<int64_t>(x.strings.size()));
        for (const std::string& s : x.strings) {
            put_u32(p, static_cast<int64_t>(s.size()));
            p += s;
            p.append(((s.size() + 4) & ~size_t(3)) - s.size(), '\0');
        }
        return tag(x.type, p);
    case Item::ACTIONS:
        put_u32(p, static_cast<int64_t>(x.strings.size()));
        for (const std::string& s : x.strings) {
            put_u32(p, static_cast<int64_t>(s.size()));
            p += pad4(s);
        }
        return tag(x.type, p);
    case Item::RECORDS: {
        const char* fmt = record_format(x.type);
        put_u32(p, static_cast<int64_t>(x.records.size()));
        for (const auto& r : x.records) {
            for (size_t k = 0; fmt[k]; ++k) {
                if (fmt[k] == 'f') {
                    put_f32(p, r.at(k));
                } else {
                    double v = r.at(k);
                    if (v != static_cast<double>(static_cast<int64_t>(v)))
                        throw std::runtime_error("required argument is not an integer (LMB record)");
                    if (fmt[k] == 'H') put_u16(p, static_cast<int64_t>(v));
                    else put_u32(p, static_cast<int64_t>(v));
                }
            }
        }
        return tag(x.type, p);
    }
    case Item::SHAPE: {
        const Shape& s = x.shape;
        put_u32(p, s.id), put_u32(p, s.unk1), put_u32(p, s.bounds), put_u32(p, s.unk3);
        put_u32(p, static_cast<int64_t>(s.graphics.size()));
        std::string out = tag(T_SHAPE, p);
        for (const Graphic& g : s.graphics) out += encode_graphic(g);
        return out;
    }
    case Item::SPRITE: {
        const Sprite& s = x.sprite;
        put_u32(p, s.id), put_u32(p, s.unk1), put_u32(p, s.unk2), put_u32(p, static_cast<int64_t>(s.labels.size()));
        put_u32(p, static_cast<int64_t>(s.frames.size())), put_u32(p, static_cast<int64_t>(s.keyframes.size()));
        put_u16(p, s.depths), put_u16(p, s.unk6);
        std::string out = tag(T_SPRITE, p);
        for (const Label& l : s.labels) {
            std::string q;
            put_u32(q, l.name), put_u32(q, l.frame), put_u32(q, l.unk);
            out += tag(T_LABEL, q);
        }
        for (const auto* list : {&s.frames, &s.keyframes})
            for (const auto& f : *list) {
                std::string q;
                put_u32(q, f->index), put_u32(q, static_cast<int64_t>(f->children.size()));
                out += tag(f->key ? T_KEYFRAME : T_FRAME, q);
                for (const auto& c : f->children) out += encode_child(*c);
            }
        return out;
    }
    }
    return {};
}

} // namespace

std::array<double, 4> Graphic::uv_box() const {
    double u0 = verts.at(0)[2], v0 = verts[0][3], u1 = u0, v1 = v0;
    for (const auto& v : verts) u0 = std::min(u0, v[2]), v0 = std::min(v0, v[3]), u1 = std::max(u1, v[2]),
                                v1 = std::max(v1, v[3]);
    return {u0, v0, u1, v1};
}

std::array<double, 4> Graphic::xy_box() const {
    double x0 = verts.at(0)[0], y0 = verts[0][1], x1 = x0, y1 = y0;
    for (const auto& v : verts) x0 = std::min(x0, v[0]), y0 = std::min(y0, v[1]), x1 = std::max(x1, v[0]),
                                y1 = std::max(y1, v[1]);
    return {x0, y0, x1, y1};
}

Frame* Sprite::frame(int64_t index, bool key) const {
    for (const auto& f : key ? keyframes : frames)
        if (f->index == index) return f.get();
    return nullptr;
}

void Sprite::each_child(const std::function<void(Frame&, Child&)>& fn) const {
    for (const auto* list : {&frames, &keyframes})
        for (const auto& f : *list)
            for (const auto& c : f->children) fn(*f, *c);
}

std::unique_ptr<Child> copy_child(const Child& c) { return std::make_unique<Child>(c); }

Lmb Lmb::read(const std::string& d) {
    if (d.compare(0, 4, std::string("LMB\0", 4)) != 0) throw std::runtime_error("not an LMB layout");
    Lmb self;
    self.header_ = d.substr(0, 0x40);
    std::vector<std::pair<uint32_t, std::string>> tags;
    size_t p = 0x40;
    while (true) {
        uint32_t t = u32(d, p), n = u32(d, p + 4);
        tags.emplace_back(t, d.substr(std::min(p + 8, d.size()), 4 * static_cast<size_t>(n)));
        p += 8 + 4 * static_cast<size_t>(n);
        if (t == T_END) break;
    }
    self.trailer_ = p < d.size() ? d.substr(p) : std::string();
    size_t i = 0;
    while (i < tags.size()) {
        auto [t, pl] = tags[i];
        ++i;
        auto item = std::make_unique<Item>();
        item->type = t;
        if (t == T_SYMBOLS || t == T_ACTIONS) {
            item->kind = t == T_SYMBOLS ? Item::SYMBOLS : Item::ACTIONS;
            uint32_t n = u32(pl, 0);
            size_t q = 4;
            for (uint32_t k = 0; k < n; ++k) {
                uint32_t ln = u32(pl, q);
                item->strings.push_back(pl.substr(std::min(q + 4, pl.size()), ln));
                q += 4 + (t == T_SYMBOLS ? ((ln + 4) & ~3u) : ((ln + 3) & ~3u));
            }
            if (q != pl.size())
                throw std::runtime_error(std::string(t == T_SYMBOLS ? "LMB symbol table" : "LMB action table") +
                                         ": bytes left");
        } else if (const char* fmt = record_format(t)) {
            item->kind = Item::RECORDS;
            size_t size = record_size(fmt);
            uint32_t n = u32(pl, 0);
            if (4 + n * size != pl.size()) throw std::runtime_error("LMB table: size does not match its count");
            for (uint32_t k = 0; k < n; ++k) {
                std::vector<double> r;
                size_t q = 4 + k * size;
                for (const char* c = fmt; *c; ++c) {
                    if (*c == 'H') r.push_back(u16(pl, q)), q += 2;
                    else if (*c == 'I') r.push_back(u32(pl, q)), q += 4;
                    else r.push_back(f32(pl, q)), q += 4;
                }
                item->records.push_back(std::move(r));
            }
        } else if (is_word_table(t)) {
            item->kind = Item::WORDS;
            for (size_t q = 0; q + 4 <= pl.size(); q += 4) item->words.push_back(u32(pl, q));
        } else if (t == T_SHAPE) {
            if (pl.size() != 20) throw std::runtime_error("unpack requires a buffer of 20 bytes (LMB shape)");
            item->kind = Item::SHAPE;
            Shape& s = item->shape;
            s.id = u32(pl, 0), s.unk1 = u32(pl, 4), s.bounds = u32(pl, 8), s.unk3 = u32(pl, 12);
            uint32_t ng = u32(pl, 16);
            for (uint32_t k = 0; k < ng; ++k) {
                if (i + k >= tags.size()) throw std::runtime_error("LMB shape: graphics missing");
                const std::string& g = tags[i + k].second;
                Graphic gr;
                gr.atlas = u32(g, 0), gr.fill = u16(g, 4);
                uint16_t nv = u16(g, 6);
                uint32_t ni = u32(g, 8);
                for (uint16_t v = 0; v < nv; ++v)
                    gr.verts.push_back({f32(g, 12 + 16 * v), f32(g, 16 + 16 * v), f32(g, 20 + 16 * v),
                                        f32(g, 24 + 16 * v)});
                for (uint32_t v = 0; v < ni; ++v) gr.indices.push_back(u16(g, 12 + 16 * nv + 2 * v));
                s.graphics.push_back(std::move(gr));
            }
            i += ng;
        } else if (t == T_SPRITE) {
            if (pl.size() != 28) throw std::runtime_error("unpack requires a buffer of 28 bytes (LMB sprite)");
            item->kind = Item::SPRITE;
            Sprite& sp = item->sprite;
            sp.id = u32(pl, 0), sp.unk1 = u32(pl, 4), sp.unk2 = u32(pl, 8);
            uint32_t nl = u32(pl, 12), nf = u32(pl, 16), nk = u32(pl, 20);
            sp.depths = u16(pl, 24), sp.unk6 = u16(pl, 26);
            for (uint32_t k = 0; k < nl; ++k, ++i) {
                if (i >= tags.size()) throw std::runtime_error("LMB sprite: labels missing");
                const std::string& l = tags[i].second;
                if (l.size() != 12) throw std::runtime_error("unpack requires a buffer of 12 bytes (LMB label)");
                sp.labels.push_back({u32(l, 0), u32(l, 4), u32(l, 8)});
            }
            for (int pass = 0; pass < 2; ++pass) {
                bool key = pass == 1;
                for (uint32_t k = 0; k < (key ? nk : nf); ++k) {
                    if (i >= tags.size()) throw std::runtime_error("LMB sprite: frames missing");
                    auto [ft, fp] = tags[i];
                    if (ft != (key ? T_KEYFRAME : T_FRAME))
                        throw std::runtime_error("LMB sprite: a tag where a frame should be");
                    if (fp.size() != 8) throw std::runtime_error("unpack requires a buffer of 8 bytes (LMB frame)");
                    auto f = std::make_unique<Frame>();
                    f->index = u32(fp, 0), f->key = key;
                    uint32_t nc = u32(fp, 4);
                    for (uint32_t c = 0; c < nc; ++c) {
                        if (i + 1 + c >= tags.size()) throw std::runtime_error("LMB frame: children missing");
                        f->children.push_back(decode_child(tags[i + 1 + c].first, tags[i + 1 + c].second));
                    }
                    i += 1 + nc;
                    (key ? sp.keyframes : sp.frames).push_back(std::move(f));
                }
            }
        } else {
            item->kind = Item::RAW;
            item->payload = pl;
        }
        self.items_.push_back(std::move(item));
    }
    return self;
}

std::string Lmb::write() const {
    std::string body;
    for (const auto& x : items_) body += encode_item(*x);
    std::string h = header_;
    uint32_t size = static_cast<uint32_t>(0x40 + body.size() + trailer_.size());
    for (int k = 0; k < 4; ++k) h[0x1C + k] = static_cast<char>(size >> (24 - 8 * k));
    return h + body + trailer_;
}

Item& Lmb::table(uint32_t t) {
    for (auto& x : items_)
        if (x->kind != Item::SHAPE && x->kind != Item::SPRITE && x->type == t) return *x;
    throw std::runtime_error("LMB has no table");
}

std::vector<std::string>& Lmb::symbols() { return table(T_SYMBOLS).strings; }

std::vector<Shape*> Lmb::shapes() const {
    std::vector<Shape*> out;
    for (const auto& x : items_)
        if (x->kind == Item::SHAPE) out.push_back(&x->shape);
    return out;
}

std::vector<Sprite*> Lmb::sprites() const {
    std::vector<Sprite*> out;
    for (const auto& x : items_)
        if (x->kind == Item::SPRITE) out.push_back(&x->sprite);
    return out;
}

void Lmb::index_chars() {
    if (chars_ok_) return;
    chars_.clear(), other_.clear();
    for (const auto& x : items_) {
        if (x->kind == Item::SHAPE) chars_.emplace(x->shape.id, x.get());
        else if (x->kind == Item::SPRITE) chars_.emplace(x->sprite.id, x.get());
        else if (x->kind == Item::RAW && x->type == 0x0007) other_.insert(u32(x->payload, 0));
    }
    chars_ok_ = true;
}

Shape* Lmb::shape(int64_t cid) {
    index_chars();
    auto it = chars_.find(cid);
    return it != chars_.end() && it->second->kind == Item::SHAPE ? &it->second->shape : nullptr;
}

Sprite* Lmb::sprite(int64_t cid) {
    index_chars();
    auto it = chars_.find(cid);
    return it != chars_.end() && it->second->kind == Item::SPRITE ? &it->second->sprite : nullptr;
}

bool Lmb::has_char(int64_t cid) {
    index_chars();
    return chars_.count(cid) != 0;
}

int64_t Lmb::symbol(const std::string& name, bool add) {
    std::vector<std::string>& s = symbols();
    for (; symbols_seen_ < s.size(); ++symbols_seen_) symbol_at_.emplace(s[symbols_seen_], symbols_seen_);
    auto it = symbol_at_.find(name);
    if (it != symbol_at_.end()) return it->second;
    if (!add) throw std::out_of_range(name);
    s.push_back(name);
    return static_cast<int64_t>(s.size()) - 1;
}

bool Lmb::has_symbol(const std::string& name) {
    std::vector<std::string>& s = symbols();
    for (; symbols_seen_ < s.size(); ++symbols_seen_) symbol_at_.emplace(s[symbols_seen_], symbols_seen_);
    return symbol_at_.count(name) != 0;
}

Labels Lmb::labels_of(const Sprite& sprite) {
    const std::vector<std::string>& s = symbols();
    Labels out;
    for (const Label& l : sprite.labels) {
        const std::string& name = s.at(static_cast<size_t>(l.name));
        auto it = out.at.find(name);
        if (it == out.at.end()) {
            out.at.emplace(name, out.items.size());
            out.items.emplace_back(name, l.frame);
        } else {
            out.items[it->second].second = l.frame;
        }
    }
    return out;
}

std::set<int64_t> Lmb::used_ids() {
    index_chars();
    std::set<int64_t> out = other_;
    for (const auto& [id, _] : chars_) out.insert(id);
    return out;
}

std::vector<int64_t> Lmb::free_ids() {
    std::set<int64_t> used = used_ids();
    std::vector<int64_t> out;
    for (int64_t i = 1; i < props().at(3); ++i)
        if (!used.count(i)) out.push_back(i);
    return out;
}

int64_t Lmb::next_placement_id() {
    if (!next_pid_) {
        int64_t m = -1;
        for (Sprite* sp : sprites())
            sp->each_child([&](Frame&, Child& c) {
                if (c.kind == Child::PLACE && c.pid != NO_ID) m = std::max(m, c.pid);
            });
        next_pid_ = m + 1;
    }
    return *next_pid_;
}

void Lmb::placed(int64_t next_pid) {
    if (next_pid_) next_pid_ = std::max(*next_pid_, next_pid);
}

std::vector<Hit> Lmb::find_named(const std::string& name) {
    std::vector<std::string>& s = symbols();
    for (; symbols_seen_ < s.size(); ++symbols_seen_) symbol_at_.emplace(s[symbols_seen_], symbols_seen_);
    auto it = symbol_at_.find(name);
    if (it == symbol_at_.end()) return {};
    int64_t k = it->second;
    std::vector<Hit> out;
    for (Sprite* sp : sprites())
        sp->each_child([&](Frame& f, Child& c) {
            if (c.kind == Child::PLACE && c.mode == MODE_PLACE && c.name == k) out.push_back({sp, &f, &c});
        });
    return out;
}

size_t Lmb::add_record(uint32_t t, std::vector<double> rec) {
    auto& tab = table(t).records;
    tab.push_back(std::move(rec));
    return tab.size() - 1;
}

int64_t Lmb::add_atlas(int w, int h, const std::string& name) {
    auto& at = atlases();
    int64_t aid = 0;
    if (!at.empty()) {
        double m = at[0][0];
        for (const auto& a : at) m = std::max(m, a[0]);
        aid = static_cast<int64_t>(m) + 1;
    }
    int64_t k = symbol(name);
    atlases().push_back({static_cast<double>(aid), static_cast<double>(k), static_cast<double>(w),
                         static_cast<double>(h)});
    return aid;
}

void Lmb::insert_char(std::unique_ptr<Item> obj) {
    int64_t id = obj->kind == Item::SHAPE ? obj->shape.id : obj->sprite.id;
    if (used_ids().count(id)) throw std::runtime_error("LMB character id is taken");
    std::vector<size_t> same;
    for (size_t k = 0; k < items_.size(); ++k)
        if (items_[k]->kind == obj->kind) same.push_back(k);
    if (same.empty()) throw std::runtime_error("LMB has no character of that kind");
    size_t pos = same.back() + 1;
    for (size_t k : same) {
        int64_t other = items_[k]->kind == Item::SHAPE ? items_[k]->shape.id : items_[k]->sprite.id;
        if (other > id) {
            pos = k;
            break;
        }
    }
    bool sprite = obj->kind == Item::SPRITE;
    if (sprite) {
        int64_t m = 0;
        obj->sprite.each_child([&](Frame&, Child& c) {
            if (c.kind == Child::PLACE && c.pid != NO_ID) m = std::max(m, c.pid + 1);
        });
        placed(m);
    }
    Item* raw = obj.get();
    items_.insert(items_.begin() + static_cast<std::ptrdiff_t>(pos), std::move(obj));
    if (chars_ok_) chars_.emplace(id, raw);
    counts().at(sprite ? 2 : 0) += 1;
}

int64_t Lmb::take_id(std::optional<int64_t> below, int64_t above) {
    for (int64_t i : free_ids())
        if (i > above && (!below || i < *below)) return i;
    throw std::runtime_error("LMB has no free character id");
}

Shape& Lmb::add_shape(int64_t cid, std::vector<Graphic> graphics) {
    std::array<double, 4> b = graphics.at(0).xy_box();
    for (const Graphic& g : graphics) {
        auto x = g.xy_box();
        b[0] = std::min(b[0], x[0]), b[1] = std::min(b[1], x[1]), b[2] = std::max(b[2], x[2]),
        b[3] = std::max(b[3], x[3]);
    }
    auto item = std::make_unique<Item>();
    item->kind = Item::SHAPE, item->type = T_SHAPE;
    item->shape.id = cid;
    item->shape.bounds = static_cast<int64_t>(add_record(T_BOUNDS, {b[0], b[1], b[2], b[3]}));
    item->shape.graphics = std::move(graphics);
    Shape* s = &item->shape;
    insert_char(std::move(item));
    return *s;
}

void Lmb::fix_depths() {
    auto& p = props();
    int64_t need = 0;
    bool any = false;
    for (Sprite* sp : sprites()) need = any ? std::max(need, sp->depths) : sp->depths, any = true;
    need -= 1;
    if ((p.at(6) >> 16) < need) p[6] = (need << 16) | (p[6] & 0xFFFF);
}

void Lmb::insert_depth(Sprite& sprite, int64_t at) {
    sprite.each_child([&](Frame&, Child& c) {
        if ((c.kind == Child::PLACE || c.kind == Child::REMOVE) && c.depth >= at) c.depth += 1;
    });
    sprite.depths += 1;
    fix_depths();
}

std::vector<std::unique_ptr<Child>> Lmb::renumber(const std::vector<std::unique_ptr<Child>>& children,
                                                  std::map<int64_t, int64_t>& pid_map) {
    std::vector<std::unique_ptr<Child>> out;
    for (const auto& c0 : children) {
        auto c = copy_child(*c0);
        if (c->kind == Child::PLACE && c->pid != NO_ID) {
            if (!pid_map.count(c->pid)) pid_map[c->pid] = renumber_next_++;
            c->pid = pid_map[c->pid];
        }
        out.push_back(std::move(c));
    }
    return out;
}

Sprite& Lmb::clone_sprite(int64_t src_id, int64_t new_id, const std::map<int64_t, int64_t>& char_map) {
    Sprite* src = sprite(src_id);
    if (!src) throw std::runtime_error("LMB: no sprite to clone");
    renumber_next_ = next_placement_id();
    std::map<int64_t, int64_t> pid_map;
    auto item = std::make_unique<Item>();
    item->kind = Item::SPRITE, item->type = T_SPRITE;
    Sprite& sp = item->sprite;
    for (const auto* list : {&src->frames, &src->keyframes})
        for (const auto& f : *list) {
            auto nf = std::make_unique<Frame>();
            nf->index = f->index, nf->key = f->key;
            nf->children = renumber(f->children, pid_map);
            for (auto& c : nf->children)
                if (c->kind == Child::PLACE && char_map.count(c->chr)) c->chr = char_map.at(c->chr);
            (nf->key ? sp.keyframes : sp.frames).push_back(std::move(nf));
        }
    sp.id = new_id, sp.depths = src->depths, sp.labels = src->labels;
    sp.unk1 = src->unk1, sp.unk2 = src->unk2, sp.unk6 = src->unk6;
    Sprite* made = &sp;
    insert_char(std::move(item));
    fix_depths();
    placed(renumber_next_);
    return *made;
}

size_t Lmb::clone_depth(Sprite& sprite, int64_t src_depth, int64_t dst_depth, std::optional<int64_t> chr,
                        const std::string& name, const Edit& matrix_fn, const Edit& position_fn) {
    renumber_next_ = next_placement_id();
    std::optional<int64_t> name_k;
    if (!name.empty()) name_k = symbol(name);
    std::map<int64_t, int64_t> pid_map;
    size_t added = 0;
    for (auto* list : {&sprite.frames, &sprite.keyframes})
        for (auto& f : *list) {
            std::vector<std::unique_ptr<Child>> made;
            for (const auto& c : f->children) {
                if (c->kind == Child::REMOVE && c->depth == src_depth) {
                    auto d = copy_child(*c);
                    d->depth = dst_depth;
                    made.push_back(std::move(d));
                } else if (c->kind == Child::PLACE && c->depth == src_depth) {
                    std::vector<std::unique_ptr<Child>> one;
                    one.push_back(copy_child(*c));
                    auto d = std::move(renumber(one, pid_map)[0]);
                    d->depth = dst_depth;
                    if (chr && c->chr != 0) d->chr = *chr;
                    if (name_k && c->name != 0) d->name = *name_k;
                    auto pick = [](std::vector<std::vector<double>>& t, int64_t at) {
                        int64_t n = static_cast<int64_t>(t.size());
                        int64_t k = at < 0 ? at + n : at;
                        if (k < 0 || k >= n) throw std::runtime_error("LMB: list index out of range");
                        return t[static_cast<size_t>(k)];
                    };
                    if (c->posflags == POS_MATRIX && matrix_fn)
                        d->posid = static_cast<int64_t>(add_record(T_MATRICES, matrix_fn(pick(matrices(), c->posid))));
                    else if (c->posflags == POS_POSITION && position_fn)
                        d->posid =
                            static_cast<int64_t>(add_record(T_POSITIONS, position_fn(pick(positions(), c->posid))));
                    made.push_back(std::move(d));
                }
            }
            added += made.size();
            for (auto& d : made) f->children.push_back(std::move(d));
        }
    placed(renumber_next_);
    sprite.depths = std::max(sprite.depths, dst_depth + 1);
    fix_depths();
    return added;
}

std::pair<int64_t, int64_t> Lmb::label_span(const Sprite& sprite, const std::string& name) {
    Labels labels = labels_of(sprite);
    int64_t start = labels[name];
    std::optional<int64_t> later;
    for (const auto& [_, f] : labels.items)
        if (f > start) later = later ? std::min(*later, f) : f;
    if (later) return {start, *later};
    int64_t m = start;
    for (const auto& f : sprite.frames) m = std::max(m, f->index);
    return {start, m + 1};
}

int64_t Lmb::add_label_like(Sprite& sprite, const std::string& ref_label, const std::string& new_label,
                            const std::map<int64_t, int64_t>& char_map) {
    Labels labels = labels_of(sprite);
    if (labels.has(new_label)) return labels[new_label];
    auto [start, end] = label_span(sprite, ref_label);
    int64_t index = -1;
    for (const auto* list : {&sprite.frames, &sprite.keyframes})
        for (const auto& f : *list) index = std::max(index, f->index);
    index += 1;
    int64_t next_pid = next_placement_id();
    std::map<int64_t, int64_t> pid_map;
    std::vector<std::pair<bool, Frame*>> refs;
    for (const auto& f : sprite.frames)
        if (start <= f->index && f->index < end) refs.emplace_back(false, f.get());
    if (Frame* key = sprite.frame(start, true)) refs.emplace_back(true, key);
    for (auto [is_key, ref] : refs) {
        auto nf = std::make_unique<Frame>();
        nf->index = index + ref->index - start, nf->key = is_key;
        for (const auto& c0 : ref->children) {
            auto c = copy_child(*c0);
            if (c->kind == Child::PLACE && char_map.count(c->chr)) {
                c->chr = char_map.at(c->chr);
                if (c->pid != NO_ID) {
                    if (!pid_map.count(c->pid)) pid_map[c->pid] = next_pid++;
                    c->pid = pid_map[c->pid];
                }
            }
            nf->children.push_back(std::move(c));
        }
        (is_key ? sprite.keyframes : sprite.frames).push_back(std::move(nf));
    }
    placed(next_pid);
    sprite.labels.push_back({symbol(new_label), index, 0});
    return index;
}

std::vector<std::string> symbols_of(const std::string& d) {
    if (d.compare(0, 4, std::string("LMB\0", 4)) != 0) throw std::runtime_error("not an LMB layout");
    size_t p = 0x40;
    while (true) {
        uint32_t t = u32(d, p), n = u32(d, p + 4);
        if (t == T_SYMBOLS) {
            std::string pl = d.substr(p + 8, 4 * static_cast<size_t>(n));
            std::vector<std::string> out;
            uint32_t count = u32(pl, 0);
            size_t q = 4;
            for (uint32_t k = 0; k < count; ++k) {
                uint32_t ln = u32(pl, q);
                out.push_back(pl.substr(q + 4, ln));
                q += 4 + ((ln + 4) & ~3u);
            }
            return out;
        }
        if (t == T_END) throw std::runtime_error("LMB has no symbol table");
        p += 8 + 4 * static_cast<size_t>(n);
    }
}

} // namespace fighters::lmb
