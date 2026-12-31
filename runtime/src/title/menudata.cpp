#include "title/menudata.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace cafe::title::menudata {
namespace {

struct Element {
    uint32_t tag = 0;
    std::vector<uint8_t> text;
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> attributes; // the name's number, the text
    std::vector<Element> children;
};

constexpr size_t kHeader = 16, kRoots = 16;
constexpr uint32_t kMaxDepth = 64;

uint32_t be32(const uint8_t* p) { return uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]; }
void put_be32(uint8_t* p, uint32_t x) {
    for (int i = 0; i < 4; ++i) p[i] = static_cast<uint8_t>(x >> (24 - 8 * i));
}
void append_be32(std::vector<uint8_t>& out, uint32_t x) {
    out.resize(out.size() + 4);
    put_be32(&out[out.size() - 4], x);
}

struct Reader {
    const std::vector<uint8_t>& d;
    size_t at;
    bool ok = true;

    uint32_t u32() {
        if (at + 4 > d.size()) {
            ok = false;
            return 0;
        }
        at += 4;
        return be32(&d[at - 4]);
    }
    std::vector<uint8_t> text() {
        const uint32_t n = u32();
        if (!ok || n > d.size() - at) {
            ok = false;
            return {};
        }
        std::vector<uint8_t> t(d.begin() + static_cast<ptrdiff_t>(at), d.begin() + static_cast<ptrdiff_t>(at + n));
        at += (n + 3) & ~size_t{3};
        return t;
    }
    bool element(Element& e, uint32_t depth) {
        if (depth > kMaxDepth) return false;
        e.tag = u32();
        e.text = text();
        const uint32_t attributes = u32();
        for (uint32_t i = 0; ok && i < attributes; ++i) {
            const uint32_t id = u32();
            e.attributes.emplace_back(id, text());
        }
        const uint32_t children = u32();
        for (uint32_t i = 0; ok && i < children; ++i) {
            e.children.emplace_back();
            if (!element(e.children.back(), depth + 1)) return false;
        }
        return ok;
    }
};

void write_text(std::vector<uint8_t>& out, const std::vector<uint8_t>& t) {
    append_be32(out, static_cast<uint32_t>(t.size()));
    out.insert(out.end(), t.begin(), t.end());
    out.resize(out.size() + (-t.size() & 3));
}

void write(std::vector<uint8_t>& out, const Element& e) {
    append_be32(out, e.tag);
    write_text(out, e.text);
    append_be32(out, static_cast<uint32_t>(e.attributes.size()));
    for (const auto& [id, value] : e.attributes) {
        append_be32(out, id);
        write_text(out, value);
    }
    append_be32(out, static_cast<uint32_t>(e.children.size()));
    for (const Element& child : e.children) write(out, child);
}

// A name table's number for `name` (a count, then {offset, length with the
// zero, number} each, then the names).
std::optional<uint32_t> number_of(const std::vector<uint8_t>& d, uint32_t table, std::string_view name) {
    if (table > d.size() || d.size() - table < 4) return std::nullopt;
    const uint32_t count = be32(&d[table]);
    if (count > (d.size() - table - 4) / 12) return std::nullopt;
    const size_t names = table + 4 + size_t{12} * count;
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* entry = &d[table + 4 + size_t{12} * i];
        const uint32_t offset = be32(entry), length = be32(entry + 4);
        if (length != name.size() + 1 || offset > d.size() - names || length > d.size() - names - offset) continue;
        if (std::memcmp(&d[names + offset], name.data(), name.size()) == 0) return be32(entry + 8);
    }
    return std::nullopt;
}

struct Names {
    uint32_t menu_item, static_text, on_load; // tags
    uint32_t name, text, text_id;             // attributes
};

std::string_view as_text(const std::vector<uint8_t>& value) {
    std::string_view v(reinterpret_cast<const char*>(value.data()), value.size());
    return v.substr(0, v.find('\0'));
}

std::string_view name_of(const Element& e, const Names& n) {
    for (const auto& [id, value] : e.attributes) {
        if (id == n.name) return as_text(value);
    }
    return {};
}

Element* find(Element& e, std::string_view name, const Names& n) {
    if (name_of(e, n) == name) return &e;
    for (Element& child : e.children) {
        if (Element* found = find(child, name, n)) return found;
    }
    return nullptr;
}

// The place of the child named `name`, or -1.
ptrdiff_t place_of(const Element& parent, std::string_view name, const Names& n) {
    for (size_t i = 0; i < parent.children.size(); ++i) {
        if (name_of(parent.children[i], n) == name) return static_cast<ptrdiff_t>(i);
    }
    return -1;
}

void set_attribute(Element& e, uint32_t id, std::string_view value) {
    std::vector<uint8_t> text(value.begin(), value.end());
    text.push_back(0);
    for (auto& [a, v] : e.attributes) {
        if (a == id) {
            v = std::move(text);
            return;
        }
    }
    e.attributes.emplace_back(id, std::move(text));
}

void remove_attribute(Element& e, uint32_t id) {
    std::erase_if(e.attributes, [&](const auto& a) { return a.first == id; });
}

// The Offline menu's OnLoad script fills two arrays with the rows' icons
// (small and large), one append a row in the rows' order: `02 02 00 VV`
// (load the value VV) and `43 01 02` (append it). The row at `place` gets
// the icons of the row before it (an append more in each array after that
// row's), the code its new size, and so does the word after it that holds
// the code's size less one (at +66 in the script's tables, after the code).
constexpr size_t kAppend = 7, kRows = 8, kCodeSize = 8, kCode = 12, kLastByte = 66;
// (OPTIONS' OnLoad script is of the same kind, with five rows.)

bool is_append(const std::vector<uint8_t>& s, size_t at) {
    return at + kAppend <= s.size() && s[at] == 0x02 && s[at + 1] == 0x02 && s[at + 2] == 0x00 && s[at + 4] == 0x43 &&
           s[at + 5] == 0x01 && s[at + 6] == 0x02;
}

bool grow_icon_arrays(std::vector<uint8_t>& script, size_t place, size_t rows = kRows) {
    if (script.size() < kCode || std::memcmp(script.data(), "xtal", 4) != 0) return false;
    const uint32_t size = be32(&script[kCodeSize]);
    if (size == 0 || size > script.size() - kCode || script.size() - kCode - size < kLastByte + 4) return false;
    const size_t end = kCode + size, last = end + kLastByte;
    if (be32(&script[last]) != size - 1) return false;
    std::vector<size_t> runs; // the arrays' first appends
    for (size_t at = kCode; at + kAppend <= end;) {
        size_t n = 0;
        while (at + (n + 1) * kAppend <= end && is_append(script, at + n * kAppend)) ++n;
        if (n == 0) {
            ++at;
            continue;
        }
        if (n != rows) return false;
        runs.push_back(at);
        at += n * kAppend;
    }
    if (runs.size() != 2 || place == 0 || place > rows) return false;
    for (size_t r = runs.size(); r-- > 0;) { // the later array first: the earlier one's places stay
        const size_t row = runs[r] + (place - 1) * kAppend;
        const std::vector<uint8_t> append(script.begin() + static_cast<ptrdiff_t>(row),
                                          script.begin() + static_cast<ptrdiff_t>(row + kAppend));
        script.insert(script.begin() + static_cast<ptrdiff_t>(row + kAppend), append.begin(), append.end());
    }
    const uint32_t grown = size + 2 * kAppend;
    put_be32(&script[kCodeSize], grown);
    put_be32(&script[last + 2 * kAppend], grown - 1);
    return true;
}

// The frame's statics StaticMode002-01..08 (descriptions) or
// StaticValueMode002-01..08 (values) get one more at `place`: a copy of the
// one before it, the later ones renamed a number on.
bool add_static(Element& frame, std::string_view prefix, size_t place, const char* text, const Names& n,
                size_t rows = kRows) {
    const auto name = [&](size_t i) { return std::string(prefix) + std::to_string(i); };
    std::vector<size_t> places;
    for (size_t i = 1; i <= rows; ++i) {
        const ptrdiff_t p = place_of(frame, name(i), n);
        if (p < 0 || frame.children[p].tag != n.static_text || (!places.empty() && static_cast<size_t>(p) <= places.back())) {
            return false;
        }
        places.push_back(static_cast<size_t>(p));
    }
    Element added = frame.children[places[place - 1]];
    if (text) {
        set_attribute(added, n.text, text);
        remove_attribute(added, n.text_id);
    }
    set_attribute(added, n.name, name(place + 1));
    for (size_t i = place; i < rows; ++i) set_attribute(frame.children[places[i]], n.name, name(i + 2));
    frame.children.insert(frame.children.begin() + static_cast<ptrdiff_t>(places[place - 1] + 1), std::move(added));
    return true;
}

constexpr const char* kFrame = "FrameMode002-01";
constexpr const char* kGhostRow = "MenuItemMode002-02";
// (one-on-one fights against ghosts, one after another)
constexpr language::Text kDescription = {
    "Battle against a series of ghost characters one-on-one. ",
    "Des duels en 1 contre 1, un fant\xC3\xB4me apr\xC3\xA8s l'autre. ",
    "Duelle 1 gegen 1, ein Geist nach dem anderen. ",
    "Duelli 1 contro 1, un fantasma dopo l'altro. ",
    "Duelos 1 contra 1, un fantasma tras otro. ",
    "\xD0\x9F\xD0\xBE\xD0\xB5\xD0\xB4\xD0\xB8\xD0\xBD\xD0\xBA\xD0\xB8 1 \xD0\xBD\xD0\xB0 1 \xD1\x81 \xD0\xBF\xD1\x80\xD0\xB8\xD0\xB7\xD1\x80\xD0\xB0\xD0\xBA\xD0\xB0\xD0\xBC\xD0\xB8, \xD0\xBE\xD0\xB4\xD0\xB8\xD0\xBD \xD0\xB7\xD0\xB0 \xD0\xB4\xD1\x80\xD1\x83\xD0\xB3\xD0\xB8\xD0\xBC. ",
    "Walki 1 na 1 z duchami, jeden po drugim. "};

} // namespace

std::optional<std::vector<uint8_t>> add_solo_ghost_row(const std::vector<uint8_t>& file, language::Place place) {
    if (file.size() < kHeader + 4 || std::memcmp(file.data(), "BX01", 4) != 0) return std::nullopt;
    const uint32_t tags = be32(&file[8]), attributes = be32(&file[12]);
    if (tags > file.size() || attributes < tags || attributes > file.size()) return std::nullopt;
    const auto number = [&](uint32_t table, std::string_view name) { return number_of(file, table, name); };
    const auto menu_item = number(tags, "menuitemtext"), static_text = number(tags, "statictext"),
               on_load = number(tags, "OnLoad"), name = number(attributes, "name"), text = number(attributes, "text"),
               text_id = number(attributes, "textid");
    if (!menu_item || !static_text || !on_load || !name || !text || !text_id) return std::nullopt;
    const Names n{*menu_item, *static_text, *on_load, *name, *text, *text_id};

    Reader reader{file, kRoots};
    const uint32_t count = reader.u32();
    std::vector<Element> roots(reader.ok && count <= file.size() / 16 ? count : 0);
    for (Element& root : roots) {
        if (!reader.element(root, 0)) return std::nullopt;
    }
    if (roots.empty() || reader.at != tags) return std::nullopt;

    Element* frame = nullptr;
    for (Element& root : roots) {
        if (!frame) frame = find(root, kFrame, n);
    }
    Element* menu = frame ? find(*frame, kOfflineMenu, n) : nullptr;
    if (!menu || find(*frame, kSoloGhostRow, n)) return std::nullopt;
    const ptrdiff_t ghost = place_of(*menu, kGhostRow, n);
    if (ghost < 0 || menu->children[ghost].tag != n.menu_item) return std::nullopt;
    size_t rows = 0, rows_before = 0, scripts = 0;
    for (size_t i = 0; i < menu->children.size(); ++i) {
        rows += menu->children[i].tag == n.menu_item;
        rows_before += menu->children[i].tag == n.menu_item && static_cast<ptrdiff_t>(i) < ghost;
        scripts += menu->children[i].tag == n.on_load;
    }
    if (rows != kRows || rows_before + 1 != kSoloGhostPlace || scripts != 1) return std::nullopt;

    for (Element& child : menu->children) {
        if (child.tag == n.on_load && !grow_icon_arrays(child.text, kSoloGhostPlace)) return std::nullopt;
    }
    Element row = menu->children[ghost];
    set_attribute(row, n.name, kSoloGhostRow);
    set_attribute(row, n.text, language::in(kSoloGhostLabel, place));
    remove_attribute(row, n.text_id);
    menu->children.insert(menu->children.begin() + ghost + 1, std::move(row));
    // (the menu may be one of the frame's children, which move as these are added)
    menu = nullptr;
    const std::string description(language::in(kDescription, place));
    if (!add_static(*frame, "StaticMode002-0", kSoloGhostPlace, description.c_str(), n) ||
        !add_static(*frame, "StaticValueMode002-0", kSoloGhostPlace, nullptr, n)) {
        return std::nullopt;
    }

    std::vector<uint8_t> out(file.begin(), file.begin() + kHeader);
    append_be32(out, count);
    for (const Element& root : roots) write(out, root);
    const uint32_t moved = static_cast<uint32_t>(out.size());
    out.insert(out.end(), file.begin() + tags, file.end());
    put_be32(&out[8], moved);
    put_be32(&out[12], moved + (attributes - tags));
    return out;
}

namespace {

// A menus' file read into its elements, and written again (the name tables as they were).
struct File {
    std::vector<Element> roots;
    uint32_t tags = 0, attributes = 0;
};

std::optional<File> read_file(const std::vector<uint8_t>& file) {
    if (file.size() < kHeader + 4 || std::memcmp(file.data(), "BX01", 4) != 0) return std::nullopt;
    File f;
    f.tags = be32(&file[8]);
    f.attributes = be32(&file[12]);
    if (f.tags > file.size() || f.attributes < f.tags || f.attributes > file.size()) return std::nullopt;
    Reader reader{file, kRoots};
    const uint32_t count = reader.u32();
    f.roots.resize(reader.ok && count <= file.size() / 16 ? count : 0);
    for (Element& root : f.roots) {
        if (!reader.element(root, 0)) return std::nullopt;
    }
    if (f.roots.empty() || reader.at != f.tags) return std::nullopt;
    return f;
}

std::vector<uint8_t> write_file(const std::vector<uint8_t>& file, const File& f) {
    std::vector<uint8_t> out(file.begin(), file.begin() + kHeader);
    append_be32(out, static_cast<uint32_t>(f.roots.size()));
    for (const Element& root : f.roots) write(out, root);
    const uint32_t moved = static_cast<uint32_t>(out.size());
    out.insert(out.end(), file.begin() + f.tags, file.end());
    put_be32(&out[8], moved);
    put_be32(&out[12], moved + (f.attributes - f.tags));
    return out;
}

Element* find_named(Element& e, std::string_view name, uint32_t name_attribute) {
    for (const auto& [id, value] : e.attributes) {
        if (id == name_attribute && as_text(value) == name) return &e;
    }
    for (Element& child : e.children) {
        if (Element* found = find_named(child, name, name_attribute)) return found;
    }
    return nullptr;
}

void set_text(Element& e, std::string_view text) {
    e.text.assign(text.begin(), text.end());
    e.text.push_back(0);
}

} // namespace

std::optional<std::vector<uint8_t>> with_cursor_script(
    const std::vector<uint8_t>& file, const std::function<std::optional<std::string>(std::string_view)>& edit) {
    auto f = read_file(file);
    const auto name = f ? number_of(file, f->attributes, "name") : std::nullopt;
    const auto script = f ? number_of(file, f->tags, "script") : std::nullopt;
    if (!name || !script) return std::nullopt;
    Element* interface = nullptr;
    for (Element& root : f->roots) {
        if (!interface) interface = find_named(root, kSelectInterface, *name);
    }
    Element* cursor = interface ? find_named(*interface, kCursorScript, *name) : nullptr;
    if (!cursor || cursor->tag != *script) return std::nullopt;
    const auto changed = edit(as_text(cursor->text));
    if (!changed) return std::nullopt;
    set_text(*cursor, *changed);
    return write_file(file, *f);
}

std::optional<std::vector<uint8_t>> with_select_handlers(const std::vector<uint8_t>& file,
                                                         const std::array<std::string, 4>& sources) {
    static constexpr const char* kHandlers[4] = {"OnLeft", "OnRight", "OnUp", "OnDown"};
    auto f = read_file(file);
    const auto name = f ? number_of(file, f->attributes, "name") : std::nullopt;
    if (!name) return std::nullopt;
    Element* frame = nullptr;
    for (Element& root : f->roots) {
        if (!frame) frame = find_named(root, kSelectFrame, *name);
    }
    Element* menu = frame ? find_named(*frame, kSelectMenu, *name) : nullptr;
    if (!menu) return std::nullopt;
    for (size_t i = 0; i < 4; ++i) {
        const auto tag = number_of(file, f->tags, kHandlers[i]);
        Element* handler = nullptr;
        size_t count = 0;
        for (Element& child : menu->children) {
            if (tag && child.tag == *tag) {
                handler = &child;
                ++count;
            }
        }
        // (the title's handler: one, a compiled script)
        if (count != 1 || handler->text.size() < 4 || std::memcmp(handler->text.data(), "xtal", 4) != 0) {
            return std::nullopt;
        }
        set_text(*handler, sources[i]);
    }
    return write_file(file, *f);
}

namespace {

constexpr const char* kOptionsFrame = "FrameMode007-01";
constexpr const char* kOptionsMenu = "MenuMode007-01";
constexpr const char* kGraphicsOptionsRow = "MenuItemMode007-06";
constexpr const char* kCopyrightRow = "MenuItemMode007-05";
constexpr const char* kDisplayRow = "MenuItemMode007-04";
constexpr size_t kOptionsRows = 5, kGraphicsPlace = 4; // OPTIONS' rows; the new one's place (COPYRIGHT's before)
constexpr const char* kGameOptionsFrame = "FrameMode007-01-01"; // (GRAPHICS is made after it)
constexpr const char* kGraphicsFrame = "FrameMode007-06-01";
constexpr const char* kGraphicsMenu = "MenuMode007-06-01";
constexpr const char* kDisplayFrame = "FrameMode007-04-01";
constexpr const char* kDisplayMenu = "MenuMode007-04-01";
constexpr const char* kDisplayDefault = "MenuItemMode007-04-03";

std::string in_quotes(const std::string& s) { return "\"" + s + "\""; }

// Tells the port (graphics_menu.cpp).
std::string report(const char* what, SettingsScreen screen) {
    return "lib::MenuDebugPrint( " + in_quotes(kSettingsReport + std::string(what) + " " + std::to_string(static_cast<int>(screen))) +
           " );\n";
}

// Leaves the bars and goes to another frame, as the title's rows do.
std::string go_to(const char* bars, const char* frame) {
    return "lib::MenuLumenMoviePlayFromLabel( 0, " + in_quotes(bars) + ", \"mc_menu_bar_L_out\" );\n"
           "lib::MenuDelaySwitchFrame( 12, " + in_quotes(frame) + " );\n";
}

struct Script {
    const char* event;
    std::string source;
};

// What the scripts of a frame of settings go by: its names, and which of its `rows` rows have a value, which of
// those are the port's, and which are confirmed.
struct Screen {
    SettingsScreen screen;
    std::string menu, icon, description; // (the description's without the row's number, from 1)
    std::string small_icons, large_icons;
    size_t rows = 0;
    std::vector<size_t> values, own, confirmed;
};

// "the chosen row is one of `rows`"
std::string chosen(const Screen& s, const std::vector<size_t>& rows) {
    std::string text;
    for (const size_t row : rows) {
        text += (text.empty() ? "" : " || ") + ("lib::MenuContainerGetCursor( " + in_quotes(s.menu)) + " ) == " + std::to_string(row);
    }
    return text;
}

// The frame's OnTick. The numbers are the title's texts for the keys at the bottom: Select, Change, Confirm, Back.
std::string tick(const Screen& s) {
    return "lib::MenuLumenSetOrderZ( 3, -200.0 );\n"
           "lib::MenuStageSetVisible( false, true, 3 );\n"
           "lib::WindowPrintKeyInfo( lib::KEYINFOPAD_UD, 2, 348 );\n"
           "if ( " + chosen(s, s.values) + " ) {\nlib::WindowPrintKeyInfo( lib::KEYINFOPAD_LR, 2, 574 );\n}\n"
           "lib::WindowPrintKeyInfo( lib::KEYINFOPAD_OK, 2, 349 );\n"
           "lib::WindowPrintKeyInfo( lib::KEYINFOPAD_CANCEL, 2, 350 );\n" + report("tick", s.screen) + "return false;\n";
}

std::string lost_focus(const Screen& s) {
    return "lib::MenuStageSetVisible( true, false, 3 );\n" + report("close", s.screen) + "return false;\n";
}

// The menu's scripts, but for up's and down's: the row's icon and description follow the cursor (`at_once`: without
// their movement), and the sounds. (The port makes its own rows' sound for left and right: there may be nothing to
// change.)
std::vector<Script> menu_scripts(const Screen& s) {
    const auto icons = [&](const char* icon) {
        std::string list = "[ ";
        for (size_t i = 0; i < s.rows; ++i) list += (i ? ", " : "") + in_quotes(icon);
        return list + " ]";
    };
    const auto cursor = [&](const char* at_once) {
        return "global::IFMainMenuL_Cursor( " + in_quotes(s.menu) + ", " + in_quotes(s.icon) + ", " + in_quotes(s.description) +
               ", global::" + s.small_icons + ", global::" + s.large_icons + ", " + at_once + " );\n";
    };
    std::vector<size_t> title;
    for (const size_t row : s.values) {
        if (std::find(s.own.begin(), s.own.end(), row) == s.own.end()) title.push_back(row);
    }
    std::string side;
    if (!title.empty()) side += "if ( " + chosen(s, title) + " ) {\nlib::MenuSoundKeyOn( lib::SoundIdMenuCursor );\n}\n";
    side += "return false;\n";
    std::string enter = "if ( " + chosen(s, s.confirmed) + " ) {\nlib::MenuSoundKeyOn( lib::SoundIdMenuDecide );\n}\n";
    enter += "if ( " + chosen(s, {s.rows - 1}) + " ) {\n" + report("default", s.screen) + "}\nreturn false;\n";
    return {{"OnLoad", "global::" + s.small_icons + " : " + icons("icon_s_046") + ";\nglobal::" + s.large_icons + " : " +
                           icons("icon_L_07") + ";\nreturn false;\n"},
            {"OnFocus", "lib::MenuLumenMoviePlayFromFrame( 0, \"rmc_menu_bar_S\", 0 );\n" + cursor("true") +
                            report("open", s.screen) + "return false;\n"},
            {"OnTrigger", cursor("false") + "return false;\n"},
            {"OnLeft", side},
            {"OnRight", side},
            {"OnEnter", enter}};
}

} // namespace

std::string setting_label(SettingsScreen screen, size_t row) {
    if (screen == SettingsScreen::kDisplay) return "MenuItemMode007-04-" + std::to_string(10 + row);
    return "MenuItemMode007-06-01-" + std::to_string(10 + row);
}
std::string setting_value(SettingsScreen screen, size_t row) { return "SelectValue" + setting_label(screen, row); }
std::string setting_description(SettingsScreen screen, size_t row) {
    // (Numbered by the row's place in its menu: the cursor's script counts so.)
    if (screen == SettingsScreen::kDisplay) return "StaticMode007-04-0" + std::to_string(kOwnDisplayRows + row);
    return "StaticMode007_06_" + std::to_string(row + 1);
}

bool has_graphics_menu(const std::vector<uint8_t>& file) {
    const std::string_view frame = kGraphicsFrame; // (its name, among the file's strings)
    return std::search(file.begin(), file.end(), frame.begin(), frame.end()) != file.end();
}

std::optional<std::vector<uint8_t>> add_graphics_menu(const std::vector<uint8_t>& file, const SettingsMenu& settings) {
    auto f = read_file(file);
    if (!f || settings.graphics.size() < 2 || settings.graphics.size() > kMaxSettingRows || settings.display.empty() ||
        settings.display.size() + kOwnDisplayRows > 9) {
        return std::nullopt;
    }
    const auto tag = [&](std::string_view name) { return number_of(file, f->tags, name); };
    const auto attribute = [&](std::string_view name) { return number_of(file, f->attributes, name); };
    const auto item = tag("menuitemtext"), static_text = tag("statictext"), on_load = tag("OnLoad"),
               on_enter = tag("OnEnter"), select = tag("selectvalue"), choice = tag("selectvalueitem"),
               name = attribute("name"), text = attribute("text"), text_id = attribute("textid"),
               value = attribute("value"), standard = attribute("default");
    if (!item || !static_text || !on_load || !on_enter || !select || !choice || !name || !text || !text_id || !value ||
        !standard) {
        return std::nullopt;
    }
    const Names n{*item, *static_text, *on_load, *name, *text, *text_id};
    // A label or description: the port's own text, or one of the title's by its number.
    const auto put_text = [&](Element& e, const std::string& own) {
        if (own.starts_with('#')) {
            set_attribute(e, *text_id, own.substr(1));
        } else {
            set_attribute(e, *text, own);
            remove_attribute(e, *text_id);
        }
    };

    Element* parent = nullptr;
    ptrdiff_t place = -1;
    for (Element& root : f->roots) {
        if (find(root, kGraphicsFrame, n)) return std::nullopt;
        if (!parent && (place = place_of(root, kGameOptionsFrame, n)) >= 0) parent = &root;
    }
    if (!parent) return std::nullopt;

    // What the rows are made after: GAME OPTIONS' elements.
    const Element like = parent->children[place];
    const ptrdiff_t menu_place = place_of(like, "MenuMode007-01-01", n);
    if (menu_place < 0) return std::nullopt;
    const Element& menu_like = like.children[menu_place];
    const auto child = [&](const Element& of, const char* called) -> const Element* {
        const ptrdiff_t p = place_of(of, called, n);
        return p < 0 ? nullptr : &of.children[p];
    };
    const Element *row_like = child(menu_like, "MenuItemMode007-01-04"), // (a row without scripts of its own)
        *value_like = child(like, "SelectValueMenuItemMode007-01-04"), *line_like = child(like, "StaticMode007-01-01"),
                  *icon_like = child(like, "StaticIconMode007-01"), *telop_like = child(like, "StaticTelopMode007-01");
    const Element* no_value_like = child(like, "StaticTextMenuItemMode007-01-06"); // DEFAULT's: nothing, where values are
    if (!row_like || !value_like || !line_like || !icon_like || !telop_like || !no_value_like || !row_like->children.empty() ||
        value_like->children.empty() || value_like->children[0].tag != *choice) {
        return std::nullopt;
    }
    const auto with_scripts = [&](Element& e, const std::vector<Script>& sources) {
        for (const Script& script : sources) {
            const auto event = tag(script.event);
            Element* handler = nullptr;
            for (Element& c : e.children) {
                if (!event || c.tag != *event) continue;
                if (handler) return false;
                handler = &c;
            }
            if (!handler) return false;
            set_text(*handler, script.source);
        }
        return true;
    };
    struct Rows {
        std::vector<Element> rows, values, lines;
    };
    const auto make_rows = [&](SettingsScreen screen, const std::vector<SettingRow>& settings_rows) {
        Rows made;
        for (size_t i = 0; i < settings_rows.size(); ++i) {
            const SettingRow& setting = settings_rows[i];
            Element row = *row_like;
            set_attribute(row, *name, setting_label(screen, i));
            put_text(row, setting.label);
            if (setting.values.empty()) {
                remove_attribute(row, *value);
            } else {
                set_attribute(row, *value, setting_value(screen, i));
                Element list = *value_like;
                set_attribute(list, *name, setting_value(screen, i));
                Element choice_like = list.children[0];
                remove_attribute(choice_like, *text_id);
                remove_attribute(choice_like, *standard);
                list.children.assign(setting.values.size(), choice_like);
                for (size_t v = 0; v < setting.values.size(); ++v) {
                    Element& c = list.children[v];
                    if (setting.values[v].starts_with('#')) set_attribute(c, *text_id, setting.values[v].substr(1));
                    else set_text(c, setting.values[v]);
                    if (v == setting.standard) set_attribute(c, *standard, "true");
                }
                made.values.push_back(std::move(list));
            }
            made.rows.push_back(std::move(row));
            Element line = *line_like;
            set_attribute(line, *name, setting_description(screen, i));
            put_text(line, setting.description);
            made.lines.push_back(std::move(line));
        }
        return made;
    };
    const auto insert = [](std::vector<Element>& into, ptrdiff_t at, std::vector<Element>& from) {
        into.insert(into.begin() + at, std::make_move_iterator(from.begin()), std::make_move_iterator(from.end()));
    };

    // GRAPHICS.
    Element graphics = like;
    {
        Screen s{SettingsScreen::kGraphics, kGraphicsMenu, "StaticIconMode007_06", "StaticMode007_06_",
                 "Mode007_06_icon_S_array", "Mode007_06_icon_L_array", settings.graphics.size(), {}, {}, {}};
        for (size_t i = 0; i < s.rows; ++i) (settings.graphics[i].values.empty() ? s.confirmed : s.own).push_back(i);
        if (s.confirmed != std::vector<size_t>{s.rows - 1}) return std::nullopt;
        s.values = s.own;
        // Up and down sound where the cursor moves; at the menu's ends (it goes round) only for a key pressed anew.
        const auto step = [&](const char* at_end) {
            return "if ( !lib::" + std::string(at_end) + "( " + in_quotes(s.menu) + " ) || lib::MenuMenuKeyTrig() != 0 ) {\n"
                   "lib::MenuSoundKeyOn( lib::SoundIdMenuCursor );\n}\nreturn false;\n";
        };
        // (Not before the chosen row's bar is there.)
        const std::string ready = "if ( !lib::MenuLumenIsInstanced( 0, \"amc_menu_bar_sentaku\" ) ) return true;\n";
        std::vector<Script> of_menu = menu_scripts(s);
        of_menu.push_back({"OnUp", step("MenuContainerIsFocusTop")});
        of_menu.push_back({"OnDown", step("MenuContainerIsFocusBottom")});
        Element& menu = graphics.children[menu_place];
        set_attribute(graphics, *name, kGraphicsFrame);
        set_attribute(menu, *name, kGraphicsMenu);
        if (!with_scripts(menu, of_menu) ||
            !with_scripts(graphics,
                          {{"OnFocus", "lib::MenuLumenMoviePlayFromFrame( 0, \"rmc_menu_bar_L\", 0 );\n"
                                       "lib::MenuSetTickCount( 0, " + in_quotes(s.menu) + " );\n"
                                       "lib::MenuLumenRequest( 3, \"lumen_main_menu_bg.lm\", \"lumen_main_menu_bg.nut\", "
                                       "0, 0, false );\n"
                                       "lib::MenuIFLumenMoviePlayFromLabel( \"bg_all\", \"option_bg\", false );\n"
                                       "lib::MenuIFLumenSetMovieVisible( \"rmc_icon_menu_L\", false );\n"
                                       "lib::MenuTelopSetTargetEntity( \"StaticTelopMode007_06\" );\nreturn false;\n"},
                           {"OnLostFocus", lost_focus(s)},
                           {"OnEnter", ready + "return false;\n"},
                           {"OnCancel", ready + go_to("rmc_menu_bar_L", kOptionsFrame) +
                                            "lib::MenuSoundKeyOn( lib::SoundIdMenuCancel );\nreturn true;\n"},
                           {"OnTick", tick(s)}})) {
            return std::nullopt;
        }
        Rows made = make_rows(s.screen, settings.graphics);
        made.lines.insert(made.lines.begin(), *no_value_like);
        set_attribute(made.lines.front(), *name, "StaticText" + setting_label(s.screen, s.confirmed.front()));
        made.lines.push_back(*icon_like);
        set_attribute(made.lines.back(), *name, s.icon);
        made.lines.push_back(*telop_like);
        set_attribute(made.lines.back(), *name, "StaticTelopMode007_06");
        std::erase_if(menu.children, [&](const Element& e) { return e.tag == *item; });
        insert(menu.children, 0, made.rows);
        std::erase_if(graphics.children, [&](const Element& e) { return e.tag == *select || e.tag == *static_text; });
        insert(graphics.children, static_cast<ptrdiff_t>(graphics.children.size()), made.values);
        insert(graphics.children, static_cast<ptrdiff_t>(graphics.children.size()), made.lines);
    }

    // DISPLAY SETTINGS' rows, between its three settings and DEFAULT. (The values take their places in their order in
    // the file, as do the descriptions, which the cursor's script finds by their number.)
    {
        const ptrdiff_t at = place_of(*parent, kDisplayFrame, n);
        if (at < 0) return std::nullopt;
        Element& display = parent->children[at];
        const ptrdiff_t display_menu = place_of(display, kDisplayMenu, n);
        if (display_menu < 0) return std::nullopt;
        Element& menu = display.children[display_menu];
        const size_t own = settings.display.size();
        Screen s{SettingsScreen::kDisplay, kDisplayMenu, "StaticIcon007-04", "StaticMode007-04-0",
                 "MenuMode007_04_icon_S_array", "MenuMode007_04_icon_L_array", kOwnDisplayRows + own, {}, {}, {}};
        s.confirmed = {0, s.rows - 1}; // HUD SETTING and DEFAULT
        s.values = {1, 2};             // MOTION BLUR and PLAY STYLE
        for (size_t i = 0; i < own; ++i) {
            if (settings.display[i].values.empty()) return std::nullopt;
            s.own.push_back(kOwnDisplayRows - 1 + i);
            s.values.push_back(s.own.back());
        }
        const auto items = std::count_if(menu.children.begin(), menu.children.end(), [&](const Element& e) { return e.tag == *item; });
        const ptrdiff_t last = place_of(menu, kDisplayDefault, n);
        const ptrdiff_t last_value = place_of(display, "SelectValueMenuItemMode007-04-04", n);
        if (items != static_cast<ptrdiff_t>(kOwnDisplayRows) || last < 0 || last_value < 0 ||
            !with_scripts(menu, menu_scripts(s)) || !with_scripts(display, {{"OnLostFocus", lost_focus(s)}, {"OnTick", tick(s)}})) {
            return std::nullopt;
        }
        Rows made = make_rows(s.screen, settings.display);
        insert(menu.children, last, made.rows);
        insert(display.children, last_value + 1, made.values);
        const ptrdiff_t standard_line = place_of(display, "StaticMode007-04-04", n);
        if (standard_line < 0) return std::nullopt;
        set_attribute(display.children[standard_line], *name, s.description + std::to_string(s.rows));
        insert(display.children, standard_line, made.lines);
    }

    // GRAPHICS' row in OPTIONS: DISPLAY SETTINGS' over again, below it.
    const ptrdiff_t options_place = place_of(*parent, kOptionsFrame, n);
    if (options_place < 0) return std::nullopt;
    Element& options = parent->children[options_place];
    const ptrdiff_t options_menu = place_of(options, kOptionsMenu, n);
    if (options_menu < 0) return std::nullopt;
    Element& list = options.children[options_menu];
    const ptrdiff_t display = place_of(list, kDisplayRow, n), copyright = place_of(list, kCopyrightRow, n);
    size_t count = 0, loads = 0;
    for (Element& c : list.children) {
        count += c.tag == *item;
        if (c.tag != *on_load) continue;
        ++loads;
        if (!grow_icon_arrays(c.text, kGraphicsPlace, kOptionsRows)) return std::nullopt;
    }
    if (count != kOptionsRows || loads != 1 || display < 0 || copyright != display + 1) return std::nullopt;
    Element row = list.children[display];
    if (row.children.size() != 1 || row.children[0].tag != *on_enter) return std::nullopt;
    set_attribute(row, *name, kGraphicsOptionsRow);
    put_text(row, settings.label);
    set_text(row.children[0], go_to("rmc_menu_bar_S", kGraphicsFrame) + "return false;\n");
    list.children.insert(list.children.begin() + copyright, std::move(row));
    if (!add_static(options, "StaticMode007-0", kGraphicsPlace, settings.description.c_str(), n, kOptionsRows) ||
        !add_static(options, "StaticValueMode007-0", kGraphicsPlace, nullptr, n, kOptionsRows)) {
        return std::nullopt;
    }
    parent->children.insert(parent->children.begin() + place + 1, std::move(graphics));
    return write_file(file, *f);
}

namespace {

constexpr const char* kCustomizeFrame = "FrameMode004-01";
constexpr const char* kCustomizeMenu = "MenuMode004-01";
constexpr const char* kTouchSelectRow = "MenuItemMode004-08";
constexpr std::string_view kTouchSelectFrame = "FrameCustomizeEasyInput"; // (what it opens)

} // namespace

std::optional<std::vector<uint8_t>> remove_touch_select_row(const std::vector<uint8_t>& file) {
    auto f = read_file(file);
    if (!f) return std::nullopt;
    const auto item = number_of(file, f->tags, "menuitemtext"), on_enter = number_of(file, f->tags, "OnEnter"),
               name = number_of(file, f->attributes, "name"), visible = number_of(file, f->attributes, "visible"),
               focusable = number_of(file, f->attributes, "focusable");
    if (!item || !on_enter || !name || !visible || !focusable) return std::nullopt;
    Element* frame = nullptr;
    for (Element& root : f->roots) {
        if (!frame) frame = find_named(root, kCustomizeFrame, *name);
    }
    Element* menu = frame ? find_named(*frame, kCustomizeMenu, *name) : nullptr;
    if (!menu) return std::nullopt;
    // It has to be the last row: a later one's icon, description and value go by its place.
    const auto row = std::find_if(menu->children.rbegin(), menu->children.rend(), [&](const Element& e) { return e.tag == *item; });
    if (row == menu->children.rend() || find_named(*row, kTouchSelectRow, *name) != &*row || row->children.size() != 1 ||
        row->children[0].tag != *on_enter) {
        return std::nullopt;
    }
    const std::vector<uint8_t>& script = row->children[0].text; // (compiled: the frame's name is among its strings)
    if (std::search(script.begin(), script.end(), kTouchSelectFrame.begin(), kTouchSelectFrame.end()) == script.end()) {
        return std::nullopt;
    }
    menu->children.erase(std::next(row).base());
    for (const char* line : {"StaticMode004-08", "StaticValueMode004-08"}) {
        Element* e = find_named(*frame, line, *name);
        if (!e) return std::nullopt;
        set_attribute(*e, *visible, "false");
        set_attribute(*e, *focusable, "false");
    }
    return write_file(file, *f);
}

} // namespace cafe::title::menudata
