#pragma once

// TTT2's 2D layouts: Namco "Lumen" LMB files (data007), read, edited and written back byte for byte as
// tools/characters/ttt2char/ttt2/lmb.py does (see its description of the format). The tables' floats are kept as the
// Python keeps them (doubles, widened from the file's float32, edited in double, written back as float32).

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace fighters::lmb {

inline constexpr uint32_t T_SYMBOLS = 0xF001, T_COLORS = 0xF002, T_MATRICES = 0xF003, T_POSITIONS = 0xF103,
                          T_BOUNDS = 0xF004, T_ACTIONS = 0xF005, T_ATLASES = 0xF007, T_PROPS = 0xF00C,
                          T_COUNTS = 0xF00D, T_SHAPE = 0xF022, T_GRAPHIC = 0xF024, T_SPRITE = 0x0027,
                          T_LABEL = 0x002B, T_FRAME = 0x0001, T_KEYFRAME = 0xF105, T_PLACE = 0x0004,
                          T_REMOVE = 0x0005, T_ACTION = 0x000C, T_END = 0xFF00;
inline constexpr int MODE_PLACE = 1, MODE_MOVE = 2, MODE_REPLACE = 3;
inline constexpr int POS_MATRIX = 0x0000, POS_POSITION = 0x8000, POS_NONE = 0xFFFF;
inline constexpr int64_t NO_ID = 0xFFFFFFFF;

struct Graphic {
    std::optional<int64_t> atlas;            // (none: a new page's, set once the page is made)
    int64_t fill = 0x41;
    std::vector<std::array<double, 4>> verts; // x, y, u, v
    std::vector<int64_t> indices;
    std::array<double, 4> uv_box() const;     // u0, v0, u1, v1
    std::array<double, 4> xy_box() const;
};

struct Child {
    enum Kind { PLACE, REMOVE, ACTION, RAW } kind = RAW;
    // place: its 16 fields (lmb.Place.FIELDS); remove: depth, unk0, unk1; action: action, unk; raw: type, payload
    int64_t chr = 0, pid = NO_ID, unk2 = 0, name = 0, mode = MODE_PLACE, blend = 0, depth = 0, unk5 = 0, placed = 0,
            unk6 = 0, posflags = POS_NONE, posid = -1, cmul = -1, cadd = -1, unk10 = 0, unk11 = 0;
    int64_t unk0 = 0, unk1 = 0, action = 0, unk = 0;
    uint32_t type = 0;
    std::string payload;
};

struct Frame {
    int64_t index = 0;
    std::vector<std::unique_ptr<Child>> children;
    bool key = false;
};

struct Label {
    int64_t name = 0, frame = 0, unk = 0;
};

struct Item;

struct Sprite {
    int64_t id = 0, depths = 0, unk1 = 0, unk2 = 0, unk6 = 0;
    std::vector<Label> labels;
    std::vector<std::unique_ptr<Frame>> frames, keyframes;
    Frame* frame(int64_t index, bool key = false) const;
    // (frame, child) of its frames, then its keyframes
    void each_child(const std::function<void(Frame&, Child&)>& fn) const;
};

struct Shape {
    int64_t id = 0, bounds = 0, unk1 = 0, unk3 = 0;
    std::vector<Graphic> graphics;
};

struct Item {
    enum Kind { RAW, WORDS, SYMBOLS, RECORDS, ACTIONS, SHAPE, SPRITE } kind = RAW;
    uint32_t type = 0;
    std::string payload;                       // raw
    std::vector<int64_t> words;                // words
    std::vector<std::string> strings;          // symbols (latin-1 bytes), actions
    std::vector<std::vector<double>> records;  // records
    Shape shape;
    Sprite sprite;
};

// lmb.Lmb.labels_of: {label name: frame}, as a Python dict makes it (a name's first place, its last frame).
struct Labels {
    std::vector<std::pair<std::string, int64_t>> items;
    std::map<std::string, size_t> at;
    bool has(const std::string& name) const { return at.count(name) != 0; }
    int64_t operator[](const std::string& name) const { return items[at.at(name)].second; }
};

struct Hit {
    Sprite* sprite;
    Frame* frame;
    Child* place;
};

class Lmb {
public:
    static Lmb read(const std::string& d);         // std::runtime_error: not an LMB layout
    std::string write() const;

    std::vector<std::string>& symbols();
    std::vector<std::vector<double>>& matrices() { return table(T_MATRICES).records; }
    std::vector<std::vector<double>>& positions() { return table(T_POSITIONS).records; }
    std::vector<std::vector<double>>& atlases() { return table(T_ATLASES).records; }
    std::vector<int64_t>& props() { return table(T_PROPS).words; }
    std::vector<int64_t>& counts() { return table(T_COUNTS).words; }
    std::vector<Shape*> shapes() const;
    std::vector<Sprite*> sprites() const;
    Shape* shape(int64_t cid);                     // char(cid) when it is a shape
    Sprite* sprite(int64_t cid);                   // ... a sprite
    bool has_char(int64_t cid);

    int64_t symbol(const std::string& name, bool add = true);
    bool has_symbol(const std::string& name);
    Labels labels_of(const Sprite& sprite);
    std::set<int64_t> used_ids();
    std::vector<int64_t> free_ids();
    int64_t next_placement_id();
    std::vector<Hit> find_named(const std::string& name);

    size_t add_record(uint32_t t, std::vector<double> rec);
    int64_t add_atlas(int w, int h, const std::string& name = "");
    int64_t take_id(std::optional<int64_t> below = std::nullopt, int64_t above = 0);
    Shape& add_shape(int64_t cid, std::vector<Graphic> graphics);
    void fix_depths();
    void insert_depth(Sprite& sprite, int64_t at);
    Sprite& clone_sprite(int64_t src_id, int64_t new_id, const std::map<int64_t, int64_t>& char_map);
    using Edit = std::function<std::vector<double>(std::vector<double>)>;
    size_t clone_depth(Sprite& sprite, int64_t src_depth, int64_t dst_depth, std::optional<int64_t> chr,
                       const std::string& name, const Edit& matrix_fn, const Edit& position_fn);
    std::pair<int64_t, int64_t> label_span(const Sprite& sprite, const std::string& name);
    int64_t add_label_like(Sprite& sprite, const std::string& ref_label, const std::string& new_label,
                           const std::map<int64_t, int64_t>& char_map);

private:
    Item& table(uint32_t t);
    void index_chars();
    void insert_char(std::unique_ptr<Item> obj);
    void placed(int64_t next_pid);
    std::vector<std::unique_ptr<Child>> renumber(const std::vector<std::unique_ptr<Child>>& children,
                                                 std::map<int64_t, int64_t>& pid_map);

    std::string header_, trailer_;
    std::vector<std::unique_ptr<Item>> items_;
    // indexes (made again when items are added otherwise than by the edits)
    bool chars_ok_ = false;
    std::map<int64_t, Item*> chars_;
    std::set<int64_t> other_;
    std::map<std::string, int64_t> symbol_at_;
    size_t symbols_seen_ = 0;
    std::optional<int64_t> next_pid_;
    int64_t renumber_next_ = 0;
};

std::unique_ptr<Child> copy_child(const Child& c);
// lmb.symbols_of: the symbol table alone.
std::vector<std::string> symbols_of(const std::string& d);

} // namespace fighters::lmb
