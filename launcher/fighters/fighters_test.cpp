// The C++ file import on MADE-UP files written here (no game data in the repository): a file of fighters built as
// import_character.py --export builds one (a zip with packs/<code>/... and manifest.json), imported into a scratch
// characters folder (--no-shared: what all packs share needs the game), and the files it refuses.
#include "bc.h"
#include "fighter_file.h"
#include "fighters.h"
#include "image.h"
#include "lmb.h"
#include "nut.h"
#include "packs.h"
#include "pyjson.h"
#include "sha256.h"
#include "unicode.h"

#include <zlib.h>

#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace bc = fighters::bc;
namespace image = fighters::image;
namespace lmb = fighters::lmb;
namespace nut = fighters::nut;

namespace {

int g_failed = 0, g_checks = 0;
void check(bool ok, const char* what, int line) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(c) check((c), #c, __LINE__)

void le(std::string& s, uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) s += static_cast<char>(v >> (8 * i) & 255);
}

std::string deflate_raw(const std::string& data) {
    z_stream z{};
    deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
    std::string out(deflateBound(&z, data.size()) + 16, '\0');
    z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
    z.avail_in = static_cast<uInt>(data.size());
    z.next_out = reinterpret_cast<Bytef*>(out.data());
    z.avail_out = static_cast<uInt>(out.size());
    deflate(&z, Z_FINISH);
    out.resize(z.total_out);
    deflateEnd(&z);
    return out;
}

// A zip of these members (deflated, in order), as Python's zipfile writes one.
std::string zip(const std::vector<std::pair<std::string, std::string>>& members) {
    std::string body, central;
    for (const auto& [name, data] : members) {
        std::string packed = deflate_raw(data);
        uint32_t crc = static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(data.data()),
                                                   static_cast<uInt>(data.size())));
        uint64_t offset = body.size();
        std::string local = "PK\3\4";
        le(local, 20, 2), le(local, 0, 2), le(local, 8, 2), le(local, 0, 2), le(local, 0x21, 2);
        le(local, crc, 4), le(local, packed.size(), 4), le(local, data.size(), 4);
        le(local, name.size(), 2), le(local, 0, 2);
        body += local + name + packed;
        std::string cd = "PK\1\2";
        le(cd, 0x314, 2), le(cd, 20, 2), le(cd, 0, 2), le(cd, 8, 2), le(cd, 0, 2), le(cd, 0x21, 2);
        le(cd, crc, 4), le(cd, packed.size(), 4), le(cd, data.size(), 4);
        le(cd, name.size(), 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 2), le(cd, 0, 2);
        le(cd, 0100644u << 16, 4), le(cd, offset, 4);
        central += cd + name;
    }
    std::string end = "PK\5\6";
    le(end, 0, 2), le(end, 0, 2), le(end, members.size(), 2), le(end, members.size(), 2);
    le(end, central.size(), 4), le(end, body.size(), 4), le(end, 0, 2);
    return body + central + end;
}

std::string hex_sha(const std::string& d) {
    auto h = launcher::sha256(d);
    return launcher::hex(h.data(), h.size());
}

struct Fighter {
    std::string code, donor;
    int place, revision;
    std::map<std::string, std::string> files;
};

// A made-up pack of a fighter the importer knows (its code's files, its source pictures' names), at `place`.
Fighter made_up(const char* name, int place) {
    const fighters::Definition& d = *fighters::definition(name);
    Fighter f{d.code, d.donor, place, d.revision, {}};
    for (const char* end : fighters::packs::kFiles) f.files[f.code + end] = std::string("made up ") + end + f.code;
    for (const std::string& p : fighters::source_pictures(d)) f.files["source/" + fighters::source_name(p)] = "png?";
    f.files["art/portrait_1p.nut"] = std::string(3000, 'x') + "end";
    f.files["character.ini"] = "# made up\nformat = 1\ncode = " + f.code + "\ndonor = " + f.donor +
                               "\nsex = female\nslot = " + std::to_string(place) + "\nrevision = " +
                               std::to_string(d.revision) + "\n";
    return f;
}

std::string fighter_file(const std::vector<Fighter>& list, int version = 1, int pack_format = 1) {
    using fighters::pyjson::Value;
    std::vector<std::pair<std::string, std::string>> members;
    Value m = Value::object();
    m.set("kind", Value::string("golden-fist-fighters"));
    m.set("version", Value::integer(version));
    m.set("launcher", Value::string("0.10.0"));
    m.set("date", Value::string("2026-12-14"));
    m.set("pack_format", Value::integer(pack_format));
    m.set("size", Value::integer(0));
    Value fs_ = Value::array();
    for (const Fighter& f : list) {
        Value e = Value::object();
        e.set("code", Value::string(f.code));
        e.set("name", Value::string("x"));
        e.set("display", Value::string("X"));
        e.set("place", Value::integer(f.place));
        e.set("donor", Value::string(f.donor));
        e.set("format", Value::integer(pack_format));
        e.set("revision", Value::integer(f.revision));
        e.set("look", Value());
        e.set("outfits", Value::integer(0));
        e.set("stand_in", Value::string(""));
        e.set("without_subtitles", Value::boolean(false));
        e.set("subtitle_languages", Value::array());
        Value files = Value::object();
        for (const auto& [name, data] : f.files) {
            members.emplace_back("packs/" + f.code + "/" + name, data);
            files.set(name, Value::array({Value::integer(static_cast<int64_t>(data.size())), Value::string(hex_sha(data))}));
        }
        e.set("files", std::move(files));
        fs_.push(std::move(e));
    }
    m.set("fighters", std::move(fs_));
    members.emplace_back("manifest.json", fighters::pyjson::dumps(m, 1));
    return zip(members);
}

void write(const fs::path& p, const std::string& data) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << data;
}

std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
}

struct Run {
    int code;
    std::vector<std::string> lines;
    bool has(const std::string& line) const {
        for (const auto& l : lines)
            if (l == line) return true;
        return false;
    }
    bool starts(const std::string& prefix) const {
        for (const auto& l : lines)
            if (l.rfind(prefix, 0) == 0) return true;
        return false;
    }
};

Run import(const fs::path& file, const fs::path& out, std::vector<std::string> names = {},
           const std::atomic<bool>* stop = nullptr) {
    Run r;
    fighters::ImportOptions o;
    o.file = file;
    o.out = out;
    o.names = std::move(names);
    o.all = o.names.empty();
    o.no_shared = true;
    o.stop = stop;
    o.line = [&](const std::string& l) { r.lines.push_back(l); };
    r.code = fighters::import_file(o);
    return r;
}

void test_json() {
    using fighters::pyjson::loads;
    auto v = loads(R"({"a": 1, "b": 1.0, "a": 2, "c": [true, null, "é😀"], "d": NaN})");
    CHECK(v && v->is_object());
    CHECK(v->members().size() == 4 && v->members()[0].first == "a" && v->get("a")->as_int() == 2);
    CHECK(v->get("a")->is_int() && !v->get("b")->is_int());
    CHECK(v->get("c")->items()[2].str() == "\xC3\xA9\xF0\x9F\x98\x80");
    CHECK(!loads("01") && !loads("[1,]") && !loads("{\"a\" 1}") && !loads("\"\x01\""));
    CHECK(fighters::pyjson::dumps(*loads("{\"x\": [1, \"\xC3\xA9\"], \"y\": {}}")) == R"({"x": [1, "\u00e9"], "y": {}})");
    CHECK(fighters::pyjson::dumps(*loads(R"({"x": [1, 2], "y": []})"), 1) == "{\n \"x\": [\n  1,\n  2\n ],\n \"y\": []\n}");
    CHECK(fighters::pyjson::float_repr(0.1) == "0.1" && fighters::pyjson::float_repr(1e16) == "1e+16" &&
          fighters::pyjson::float_repr(123.0) == "123.0" && fighters::pyjson::float_repr(1.5e-5) == "1.5e-05");
    CHECK(fighters::pyjson::str_repr("it's") == "\"it's\"" && fighters::pyjson::str_repr("a\nb") == "'a\\nb'");
}

void test_unicode() {
    using namespace fighters::unicode;
    CHECK(printable(U'a') && !printable(U'\n') && !printable(0x200B) && printable(0x00E9) && !printable(0x00A0));
    CHECK(space(U' ') && space(0x00A0) && space(0x3000) && !space(U'a'));
    CHECK(plain_form(0x00E9) == U"e" && plain_form(0x2026) == U"..." && plain_form(0xAC00) == U"가");
    CHECK(!decode("\xC0\x80") && !decode("\xED\xA0\x80") && decode("\xF0\x9F\x98\x80"));
}

void test_import(const fs::path& root) {
    fs::path file = root / "one.fighters", out = root / "characters";
    fs::remove_all(out);
    Fighter k = made_up("kazumi", 0);
    write(file, fighter_file({k}));
    Run r = import(file, out);
    CHECK(r.code == 0);
    CHECK(r.has("@step fighter kazumi 1 1") && r.has("@added kazumi") && r.has("@done"));
    CHECK(r.has("Imported Kazumi Mishima."));
    bool same = true;
    for (const auto& [name, data] : k.files) same &= read(out / "kzm" / name) == data;
    CHECK(same);
    CHECK(!fs::exists(out / ".kzm.part") && !fs::exists(out / ".kzm.old"));
    // what launcher.py file says of it now: added, the same pack
    std::string said = fighters::describe_file(file, out);
    auto v = fighters::pyjson::loads(said);
    CHECK(v && v->get("error")->is_null() && v->get("fighters")->items().size() == 1);
    const auto& f = v->get("fighters")->items()[0];
    CHECK(f.get("name")->str() == "kazumi" && f.get("can")->as_bool() && f.get("installed")->as_bool() &&
          f.get("same")->as_bool() && !f.get("better")->as_bool());
    // imported again: replaced whole (a file the pack had that the file has not goes)
    write(out / "kzm" / "left_over.bin", "x");
    r = import(file, out);
    CHECK(r.code == 0 && !fs::exists(out / "kzm" / "left_over.bin"));
    // its improved models, a folder deeper than any other file of a pack
    Fighter sharper = k;
    for (const char* name : {"kzm.nud", "kzm.nut", "parts/model/900.nud", "parts/texture/900.nut"})
        sharper.files[std::string("improved/") + name] = std::string("sharper ") + name;
    sharper.files["improved/kzm.nud"].clear(); // (the plain one again: improved.py)
    write(root / "sharper.fighters", fighter_file({sharper}, 2));
    r = import(root / "sharper.fighters", out);
    CHECK(r.code == 0 && read(out / "kzm" / "improved/parts/model/900.nud") == "sharper parts/model/900.nud");
    CHECK(fs::is_regular_file(out / "kzm" / "improved/kzm.nud") && fs::is_empty(out / "kzm" / "improved/kzm.nud"));
    CHECK(fighters::packs::has_improved(out / "kzm", "kzm"));
    r = import(file, out);
    CHECK(r.code == 0 && !fighters::packs::has_improved(out / "kzm", "kzm"));
    // another fighter in the same place: refused, with why
    Fighter c = made_up("chloe", 0);
    write(root / "two.fighters", fighter_file({c}));
    r = import(root / "two.fighters", out);
    CHECK(r.code == 1 && r.starts("@skipped chloe Kazumi Mishima has the place") && r.starts("@error Kazumi Mishima"));
    CHECK(!fs::exists(out / "dnc"));
    // both changing places with each other: one group, in at once
    Fighter k1 = made_up("kazumi", 1);
    write(root / "swap.fighters", fighter_file({c, k1}));
    r = import(root / "swap.fighters", out);
    CHECK(r.code == 0 && r.has("@step fighter chloe 1 2") && r.has("@step fighter kazumi 2 2"));
    CHECK(read(out / "kzm" / "character.ini") == k1.files["character.ini"] && fs::exists(out / "dnc" / "dnc.nud"));
    // named fighters only; one not in the file
    r = import(root / "one.fighters", out, {"chloe"});
    CHECK(r.code == 1 && r.has("@skipped chloe it is not in the file") && r.has("@error it is not in the file"));
    // a newer pack here is kept
    write(out / "kzm" / "character.ini", "format = 1\ncode = kzm\ndonor = jun\nslot = 1\nrevision = 999\n");
    r = import(root / "swap.fighters", out, {"kazumi"});
    CHECK(r.code == 1 && r.has("@skipped kazumi Kazumi Mishima here is newer than the one in the file."));
}

void test_refused(const fs::path& root) {
    fs::path out = root / "refused";
    fs::remove_all(out);
    Fighter k = made_up("kazumi", 0);
    std::string good = fighter_file({k});
    auto refusal = [&](const std::string& data, std::string* kind) {
        write(root / "bad.fighters", data);
        try {
            fighters::FighterFile::open(root / "bad.fighters");
        } catch (const fighters::Refused& e) {
            *kind = e.kind();
            return std::string(e.what());
        }
        *kind = "";
        return std::string();
    };
    std::string kind, why;
    why = refusal(good.substr(0, good.size() - 30), &kind);
    CHECK(kind == "bad" && why == "bad.fighters is damaged, or was not made by Golden Fist Launcher (EOFError: it has "
                                  "no end). Copy it again, or export it again.");
    why = refusal("not a zip at all", &kind);
    CHECK(kind == "not_ours");
    why = refusal(fighter_file({k}, 3), &kind);
    CHECK(kind == "newer");
    why = refusal(fighter_file({k}, 1, 0), &kind);
    CHECK(kind == "older");
    Fighter extra = k;
    extra.files["../evil"] = "x";
    why = refusal(fighter_file({extra}), &kind);
    CHECK(kind == "bad" && why.find("(kzm: a file name no pack has)") != std::string::npos);
    Fighter deep = k;
    deep.files["parts/model/more/900.nud"] = "x";
    why = refusal(fighter_file({deep}), &kind);
    CHECK(kind == "bad" && why.find("(kzm: a file name no pack has)") != std::string::npos);
    Fighter missing = k;
    missing.files.erase("kzm.nut");
    why = refusal(fighter_file({missing}), &kind);
    CHECK(kind == "bad" && why.find("(kzm: kzm.nut is missing)") != std::string::npos);
    Fighter other = k;
    other.files["character.ini"] = "format = 1\ncode = kzm\ndonor = jun\nslot = 5\nrevision = 11\n";
    why = refusal(fighter_file({other}), &kind);
    CHECK(kind == "bad" && why.find("character.ini is another fighter's") != std::string::npos);
    // a member's bytes changed in the file: found while unpacking, nothing of it left
    std::string broken = good;
    size_t at = broken.find(std::string(3000, 'x').substr(0, 10));
    std::string packed = deflate_raw(std::string(3000, 'x') + "end");
    size_t p = broken.find(packed);
    CHECK(p != std::string::npos);
    broken[p + packed.size() / 2] ^= 0x55;
    (void)at;
    write(root / "broken.fighters", broken);
    Run r = import(root / "broken.fighters", out);
    CHECK(r.code == 1 && r.starts("@error broken.fighters is damaged"));
    CHECK(!fs::exists(out / "kzm") && !fs::exists(out / ".kzm.part"));
    // stopped: no pack, nothing beside it
    std::atomic<bool> stop{true};
    write(root / "one.fighters", good);
    r = import(root / "one.fighters", out, {}, &stop);
    CHECK(r.code == 143 && !fs::exists(out / "kzm") && !fs::exists(out / ".kzm.part"));
    // no file
    r = import(root / "none.fighters", out);
    CHECK(r.code == 1 && r.starts("@error There is no file "));
}

// ------------------------------------------------------------------------------------------- pictures and layouts
// Made-up pictures and a made-up layout; the digests are what the Python the C++ is ported from (bc.py, nut.py,
// Pillow's LANCZOS and GaussianBlur, art._resize, lmb.py) makes of the same input, byte for byte.

image::Bytes made_up_picture() {
    image::Bytes b;
    b.h = 8, b.w = 16;
    for (int y = 0; y < b.h; ++y)
        for (int x = 0; x < b.w; ++x) {
            b.px.push_back(static_cast<uint8_t>((x * 37 + y * 11) % 256));
            b.px.push_back(static_cast<uint8_t>((x * 5 + y * 71) % 256));
            b.px.push_back(static_cast<uint8_t>((x * y * 13) % 256));
            b.px.push_back(static_cast<uint8_t>(x < 12 ? 255 : (x * 40 + y * 9) % 256));
        }
    return b;
}

template <typename T> std::string bytes_of(const std::vector<T>& v) {
    return std::string(reinterpret_cast<const char*>(v.data()), v.size() * sizeof(T));
}

void test_pictures() {
    using launcher::sha256_hex;
    image::Bytes img = made_up_picture();
    auto png = image::read_png(image::write_png(img));
    CHECK(png && png->w == 16 && png->h == 8 && png->px == img.px);
    std::string enc = bc::encode_bc3(img);
    CHECK(sha256_hex(enc) == "e743802824ae8d8bbb0d5240311157d9aa744b2eda4fae3e56b71e77113483ce");
    CHECK(sha256_hex(bytes_of(bc::decode(2, enc, 16, 8).px)) ==
          "5e66c2449072683b7a69207d5014ce2d60bb3d725e2f7b9d57ce0f466a0c08ee");
    std::string file = nut::write(std::vector<nut::Texture>{nut::make_bc3(img, 0x12345678)});
    CHECK(sha256_hex(file) == "315c28d78aaf3c4e5791f3544883f0890847e32b342e73e3c2b9a701739fe8a2");
    CHECK(nut::write(nut::read(file)) == file);
    std::vector<float> plane;
    std::vector<uint8_t> grey;
    for (int y = 0; y < 7; ++y)
        for (int x = 0; x < 9; ++x) {
            plane.push_back(static_cast<float>((x * 53 + y * 29) % 256) / 255.0f);
            grey.push_back(static_cast<uint8_t>((x * 53 + y * 29) % 256));
        }
    const std::pair<std::pair<int, int>, const char*> sizes[] = {
        {{4, 5}, "589dc1c35070a5d359989c066c4d57e5f3806f50e2c13896bba3574202d75946"},
        {{13, 3}, "ccb438210994450e7f5941d3ed1a2100ab24b8b90ab4e7ad534ed21e10dedaf4"},
        {{8, 2}, "a8535e878b42011671b3187197cf97adcc8302067033f1f1da325db665ce229d"},     // (the vertical pass first)
        {{9, 12}, "19e365b92d011960be71b4caaa78127c7e8ecd29a7219290d590e6147062ecbf"}};
    for (const auto& [wh, digest] : sizes)
        CHECK(sha256_hex(bytes_of(image::lanczos(plane, 9, 7, wh.first, wh.second))) == digest);
    CHECK(sha256_hex(bytes_of(image::gaussian_blur(grey, 9, 7, 1.0f))) ==
          "3b7c5395006ab0198f6527cfa7bd413bd1527f97a97f9799bc7a016d92d85049");
    CHECK(sha256_hex(bytes_of(image::gaussian_blur(grey, 9, 7, 2.5f))) ==
          "c26255d291b88375f0fdb05ba0103c1167586f377ff7b9fb269ec52b18c12cdb");
    CHECK(sha256_hex(bytes_of(image::resized(image::to_float(img), 5, 3).px)) ==
          "897c8b22650e38db18145491ba62d1cd587252e6fa1a0372e33341631f961674");
}

void test_layout() {
    const char kLayout[] =
        "\x4c\x4d\x42\x00\x00\x00\x00\x10\x10\x01\x02\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x03\x78"
        "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
        "\x00\x00\xf0\x01\x00\x00\x00\x0c\x00\x00\x00\x04\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x06\x66\x61\x63\x65\x5f\x61\x00\x00"
        "\x00\x00\x00\x06\x61\x74\x6c\x61\x73\x30\x00\x00\x00\x00\x00\x04\x68\x65\x61\x64\x00\x00\x00\x00\x00\x00\xf0\x02\x00\x00\x00\x03"
        "\x00\x00\x00\x01\x01\x00\x00\x80\x00\x40\x01\x00\x00\x00\xf0\x03\x00\x00\x00\x07\x00\x00\x00\x01\x3f\x80\x00\x00\x00\x00\x00\x00"
        "\x00\x00\x00\x00\x3f\x80\x00\x00\x41\x48\x00\x00\xc0\x40\x00\x00\x00\x00\xf1\x03\x00\x00\x00\x03\x00\x00\x00\x01\x41\x28\x00\x00"
        "\xc0\x00\x00\x00\x00\x00\xf0\x04\x00\x00\x00\x05\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x00\x42\x00\x00\x00\x41\x80\x00\x00"
        "\x00\x00\xf0\x05\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\xf0\x07\x00\x00\x00\x05\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x02"
        "\x42\x80\x00\x00\x42\x80\x00\x00\x00\x00\xf0\x0c\x00\x00\x00\x0c\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x02\x00\x00\x00\x05"
        "\xff\xff\xff\xff\x00\x00\x00\x05\x00\x01\x00\x00\x42\x70\x00\x00\x44\xa0\x00\x00\x44\x34\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
        "\x00\x00\xf0\x0d\x00\x00\x00\x04\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x02\x00\x00\x00\x00\x00\x00\xf0\x22\x00\x00\x00\x05"
        "\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\xf0\x24\x00\x00\x00\x16\x00\x00\x00\x00"
        "\x00\x41\x00\x04\x00\x00\x00\x06\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x42\x00\x00\x00\x00\x00\x00\x00"
        "\x3f\x00\x00\x00\x00\x00\x00\x00\x42\x00\x00\x00\x41\x80\x00\x00\x3f\x00\x00\x00\x3e\x80\x00\x00\x00\x00\x00\x00\x41\x80\x00\x00"
        "\x00\x00\x00\x00\x3e\x80\x00\x00\x00\x00\x00\x01\x00\x02\x00\x00\x00\x02\x00\x03\x00\x00\x00\x27\x00\x00\x00\x07\x00\x00\x00\x02"
        "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x02\x00\x00\x00\x01\x00\x01\x00\x00\x00\x00\x00\x2b\x00\x00\x00\x03"
        "\x00\x00\x00\x01\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x02\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x04"
        "\x00\x00\x00\x0c\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x03\x00\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
        "\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\xff\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x02\x00\x00\x00\x01"
        "\x00\x00\x00\x01\x00\x00\x00\x04\x00\x00\x00\x0c\x00\x00\x00\x01\xff\xff\xff\xff\x00\x00\x00\x00\x00\x00\x00\x00\x00\x02\x00\x00"
        "\x00\x00\x00\x00\x00\x01\x00\x00\x80\x00\x00\x00\xff\xff\xff\xff\xff\xff\xff\xff\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\xf1\x05"
        "\x00\x00\x00\x02\x00\x00\x00\x01\x00\x00\x00\x01\x00\x00\x00\x04\x00\x00\x00\x0c\x00\x00\x00\x01\x00\x00\x00\x01\x00\x00\x00\x00"
        "\x00\x00\x00\x03\x00\x01\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x80\x00\x00\x00\xff\xff\xff\xff\xff\xff\xff\xff\x00\x00\x00\x00"
        "\x00\x00\x00\x00\x00\x00\x00\x27\x00\x00\x00\x07\x00\x00\x00\x05\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x02"
        "\x00\x00\x00\x00\x00\x01\x00\x00\x00\x00\x00\x01\x00\x00\x00\x02\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x04\x00\x00\x00\x0c"
        "\x00\x00\x00\x02\x00\x00\x00\x02\x00\x00\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
        "\xff\xff\xff\xff\xff\xff\xff\xff\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x02\x00\x00\x00\x01\x00\x00\x00\x01"
        "\x00\x00\x00\x05\x00\x00\x00\x02\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\xff\x00\x00\x00\x00\x00"
    ;
    std::string d(kLayout, sizeof kLayout - 1);
    lmb::Lmb lm = lmb::Lmb::read(d);
    CHECK(lm.write() == d);
    lmb::Sprite* sprite = lm.sprite(2);
    CHECK(sprite && lm.sprite(5) && lm.shape(1) && !lm.sprite(1));
    if (!sprite || !lm.sprite(5)) return;
    lmb::Labels labels = lm.labels_of(*sprite);
    CHECK(labels.has("face_a") && labels["face_a"] == 1 && lm.next_placement_id() == 3);
    CHECK((lm.free_ids() == std::vector<int64_t>{3, 4}));
    // the edits art.py makes, as lmbvec.py made them with lmb.py
    CHECK(lm.symbol("face_b") == 4);
    int64_t atlas = lm.add_atlas(32, 32, "atlas_b");
    int64_t cid = lm.take_id(5);
    CHECK(atlas == 1 && cid == 3);
    lmb::Graphic g;
    g.atlas = atlas;
    g.verts = {{0, 0, 0, 0}, {8, 0, 1, 0}, {8, 8, 1, 1}, {0, 8, 0, 1}};
    g.indices = {0, 1, 2, 0, 2, 3};
    lm.add_shape(cid, {g});
    CHECK(lm.add_label_like(*lm.sprite(2), "face_a", "face_b", {{1, cid}}) == 2);
    size_t added = lm.clone_depth(*lm.sprite(5), 0, 1, std::nullopt, "copy", [](std::vector<double> m) {
        return std::vector<double>{m[0] * 2, m[1], m[2], m[3] * 2, m[4] + 1, m[5]};
    }, nullptr);
    CHECK(added == 2);
    lm.fix_depths();
    std::string e = lm.write();
    CHECK(e.size() == 1340 &&
          launcher::sha256_hex(e) == "d722c4cd3501c89e19f40ce23bea626f6c565c5b7b3458f29dd13bdee8646941");
    CHECK((lm.label_span(*lm.sprite(2), "face_b") == std::pair<int64_t, int64_t>{2, 3}));
}

} // namespace

int main(int argc, char** argv) {
    fs::path root = (argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path()) / "ttt2_fighters_test";
    fs::remove_all(root);
    fs::create_directories(root);
    test_json();
    test_unicode();
    test_pictures();
    test_layout();
    test_import(root);
    test_refused(root);
    fs::remove_all(root);
    std::printf("%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
