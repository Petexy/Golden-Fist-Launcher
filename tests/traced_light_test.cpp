// The traced light's parts that need no GPU: the title's old light taken out of its shaders and the new put in
// (latte/traced_light.h), and the room's file looked through before a shader may follow its numbers (gpu/room_light.h).
#include "gpu/deep_snow.h"
#include "gpu/room_light.h"
#include "latte/traced_light.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>

using namespace cafe::latte;
using cafe::gpu::RoomLight;

namespace {

bool has(const std::string& s, const char* what) { return s.find(what) != std::string::npos; }

// Shaders as the translator writes them, none of the title's.
std::string pixel(const std::string& textures, const std::string& body) {
    return "#version 460\n" + textures + "layout(location = 0) in vec4 v0;\nvoid main() {\n" + body +
           "            int tz = floatBitsToInt(mul_ni(intBitsToFloat(PV.x), intBitsToFloat(int(cbp8.v[10u].x))));\n}\n";
}
const std::string kInputs = "    R[0] = floatBitsToInt(v0);\n    R[1] = floatBitsToInt(v1);\n    R[2] = floatBitsToInt(v2);\n";

void stage() {
    const std::string whole = pixel("layout(binding = 32) uniform sampler2D tex0;\nlayout(binding = 33) uniform sampler2D tex1;\n"
                                    "layout(binding = 36) uniform samplerCube tex4;\nlayout(binding = 43) uniform sampler2D tex11;\n",
                                    kInputs +
                                        "            int tx = floatBitsToInt(intBitsToFloat(R[1].x) * intBitsToFloat(PSv));\n"
                                        "            R[3].x = tx;\n"
                                        "            ivec4 r = floatBitsToInt(texture(tex11, vec2(intBitsToFloat(R[3].x), intBitsToFloat(R[1].y))));\n"
                                        "            R[5].x = r.x;\n"
                                        "            ivec4 r = floatBitsToInt(texture(tex1, vec2(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y))));\n"
                                        "            R[4].x = r.x;\n            R[4].y = r.y;\n            R[4].z = r.z;\n"
                                        "            int tx = floatBitsToInt((intBitsToFloat(R[4].x)) * 2.0);\n"
                                        "            int ty = floatBitsToInt((intBitsToFloat(R[4].y)) * 2.0);\n"
                                        "            int tz = floatBitsToInt((intBitsToFloat(R[4].z)) * 2.0);\n"
                                        "            ivec4 r = floatBitsToInt(texture(tex0, vec2(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y))));\n"
                                        "            ivec4 r = floatBitsToInt(texture(tex4, cube_dir(vec2(intBitsToFloat(R[2].x), 0.0), 0.0)));\n");
    assert(lit_by(whole) == LitBy::kStage && multiplied_pictures(whole));
    std::string s = whole, why;
    assert(use_traced_light(s, {{1u, 0u}, 1}, why));
    assert(has(s, "R[0] = floatBitsToInt(tl_light(v0));") && !has(s, "R[0] = floatBitsToInt(v0);")); // the vertex light
    assert(has(s, "R[1] = floatBitsToInt(kTlOutside);"));                                            // beside slot 11's picture
    assert(has(s, "tl_half(texture(tex1, ") && !has(s, "floatBitsToInt(texture(tex1, "));            // the light map
    assert(has(s, "tl_mirrored(tl_first(cube_dir(") && !has(s, "texture(tex4, "));          // the mirror picture
    assert(has(s, "floatBitsToInt(texture(tex0, ") && has(s, "R[2] = floatBitsToInt(v2);"));         // and nothing else
    assert(has(s, "void main() {\n    tl_begin();"));
    // A picture thrown from there by a lamp is that lamp's; a shader without it has nothing of the kind.
    assert(has(s, "#define TL_THROWN\n") && s.find("uniform sampler2D tex11;") < s.find("vec3 tl_thrown(TlFrame f"));
    assert(!use_traced_light(s, {{1u, 0u}, 1}, why)); // once
    // A light map alone: the new light in its place.
    s = whole;
    assert(use_traced_light(s, {{0u, 0u}, 1}, why) && has(s, "tl_mapped(texture(tex1, ") && has(s, "tl_begin();"));
    // Three light maps in one picture, mixed by a normal map: all three go.
    const std::string where = "vec2(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y))));\n", normals = "layout(binding = 34) uniform sampler2D tex2;\n";
    std::string reads = kInputs + "            ivec4 r = floatBitsToInt(texture(tex2, " + where + "            R[8].x = r.x;\n            R[8].y = r.y;\n            R[8].z = r.z;\n";
    for (const char* reg : {"R[4]", "R[5]", "R[6]"}) {
        reads += std::string("            ivec4 r = floatBitsToInt(texture(tex1, ") + where;
        for (const char* c : {".x", ".y", ".z"}) reads += std::string("            ") + reg + c + " = r" + c + ";\n";
    }
    for (const char* c : {"x", "y", "z"}) {
        const std::string v = std::string("].") + c + ")";
        reads += std::string("            int t") + c + " = floatBitsToInt((intBitsToFloat(R[4" + v + " * intBitsToFloat(R[8].x) + intBitsToFloat(R[5" + v + " * intBitsToFloat(R[8].y) + intBitsToFloat(R[6" + v + " * intBitsToFloat(R[8].z)) * 2.0);\n";
    }
    reads += "            ivec4 r = floatBitsToInt(texture(tex0, " + where;
    const std::string pictures = "layout(binding = 32) uniform sampler2D tex0;\nlayout(binding = 33) uniform sampler2D tex1;\n", three = pixel(pictures + normals, reads);
    assert(multiplied_pictures(three) && !multiplied_pictures(pixel(pictures, reads))); // (without a normal map: something else)
    s = three;
    assert(use_traced_light(s, {{1u, 0u}, 1}, why) && !has(s, "floatBitsToInt(texture(tex1, ") && has(s, "tl_half(texture(tex1, ") && has(s, "floatBitsToInt(texture(tex2, "));
    // Water whose darkness is painted into its light map keeps it: alone in the new light's place, or left as it is beside the vertex light.
    LightDraw stream{{0u, 0u}, 1};
    stream.water = stream.painted = true;
    s = whole;
    assert(use_traced_light(s, stream, why) && has(s, "tl_dark(texture(tex1, ") && !has(s, "tl_mapped(texture(tex1, "));
    stream.vertex.colours = 1;
    s = whole;
    assert(use_traced_light(s, stream, why) && has(s, "floatBitsToInt(texture(tex1, ") && !has(s, "tl_half(texture(tex1, "));
    // A normal map is twice its number less one: no light map, whatever stands with it.
    std::string bumpy = whole;
    for (const char* c : {"x", "y", "z"}) {
        const std::string twice = std::string("(intBitsToFloat(R[4].") + c + ")) * 2.0)";
        bumpy.replace(bumpy.find(twice), twice.size(), twice.substr(0, twice.size() - 1) + " + (-1.0))");
    }
    assert(multiplied_pictures(whole) && !multiplied_pictures(bumpy));
    // The surface's own picture is doubled and the light map multiplies that: a light map where the stage's word says so.
    std::string ground = kInputs + "            ivec4 r = floatBitsToInt(texture(tex1, " + where + "            R[1].x = r.x;\n            R[1].y = r.y;\n            R[1].z = r.z;\n" +
                         "            ivec4 r = floatBitsToInt(texture(tex0, " + where + "            R[0].x = r.x;\n            R[0].y = r.y;\n            R[0].z = r.z;\n";
    const auto times = [&](const std::string& by, const std::string& after) {
        std::string t = ground;
        for (const std::string c : {"x", "y", "z"}) t += "            int t" + c + " = floatBitsToInt((intBitsToFloat(R[0]." + c + "))" + by + ");\n            R[0]." + c + " = t" + c + ";\n";
        for (const std::string c : {"x", "y", "z"}) t += "            int t" + c + " = floatBitsToInt(mul_ni(intBitsToFloat(R[0]." + c + "), intBitsToFloat(" + after + "." + c + ")));\n            R[2]." + c + " = t" + c + ";\n";
        return pixel(pictures, t);
    };
    const std::string village = times(" * 2.0", "R[1]");
    assert(multiplied_pictures(village, true) && !multiplied_pictures(village));
    assert(multiplied_pictures(whole, true) && multiplied_pictures(three, true) && !multiplied_pictures(bumpy, true));
    assert(!multiplied_pictures(times("", "R[1]"), true) && !multiplied_pictures(times(" * 2.0", "R[0]"), true)); // (not doubled; not by slot 1's)
    LightDraw plain{{0u, 0u}, 1};
    const uint64_t key = plain.key();
    plain.plain_maps = true;
    assert(plain.key() != key);
    s = village;
    assert(use_traced_light(s, plain, why) && has(s, "tl_mapped(texture(tex1, ") && has(s, "floatBitsToInt(texture(tex0, "));
    // What is shown to a power is so for red, green and blue each.
    s = whole;
    assert(use_traced_light(s, {{1u, 0u}, 1}, why) && has(s, "vec3 tl_shown(TlFrame f, vec3 e)"));
    // Haze: by the light at its place.
    s = whole;
    LightDraw haze{{1u, 0u}, -1, true};
    assert(use_traced_light(s, haze, why) && has(s, "kTlInTheAir = true;") && has(s, "tl_light(v0)") && haze.key() != LightDraw({1u, 0u}, -1).key());
    // Paint in the vertex light: another shader, which keeps the hue.
    s = whole;
    LightDraw painted{{1u, 0u}, 1};
    painted.painted = true;
    assert(use_traced_light(s, painted, why) && has(s, "kTlPainted = true;") && painted.key() != LightDraw({1u, 0u}, 1).key());
    // Outdoors. Water: what it mirrors goes with its waves.
    s = whole;
    LightDraw way{{1u, 0u}, 1};
    const uint64_t usual = way.key();
    way.water = true;
    assert(use_traced_light(s, way, why) && has(s, "kTlWater = true;") && has(s, "tl_mirrored(tl_first(cube_dir(") && way.key() != usual);
    // The title's own water mirrors by a small flat picture (slot 3): our ray's, laid over what the title makes of the water at its end.
    const std::string read = "floatBitsToInt(texture(tex3, vec2(intBitsToFloat(R[1].x), intBitsToFloat(R[1].y))));\n";
    const std::string rings = "layout(binding = 35) uniform sampler2D tex3;\nlayout(binding = 37) uniform sampler2D tex5;\n", pond = pixel(rings, kInputs + "            ivec4 r = " + read + "    o0 = vec4(1.0);\n");
    LightDraw lake{{1u, 0u}, -1};
    lake.water = true;
    s = pond;
    assert(use_traced_light(s, lake, why) && has(s, "ivec4 r = tl_flat_mirror(texture(tex3, vec2(intBitsToFloat(R[1].x), intBitsToFloat(R[1].y))), vec2(intBitsToFloat(R[1].x), intBitsToFloat(R[1].y)));") && has(s, "    o0.xyz = tl_on_water(o0.xyz, uintBitsToFloat(cbp8.v[10u].xyz));\n}") && has(s, "tl_begin();"));
    assert(has(s, "kTlLampsUnder = false;"));
    const uint64_t clear = lake.key();
    lake.lamps_under = true; // (lamps stand in it)
    s = pond;
    assert(use_traced_light(s, lake, why) && has(s, "kTlLampsUnder = true;") && has(s, "tl_flat_mirror(texture(tex3, ") && lake.key() != clear);
    s = pond;
    assert(use_traced_light(s, {{1u, 0u}, -1}, why) && !has(s, "tl_flat_mirror(texture")); // (not water)
    // Glass or a wet film before the room: a ray of its own where none was sent before; not water, whose ray was; not what is solid.
    LightDraw pane{{1u, 0u}, 1};
    s = whole;
    assert(use_traced_light(s, pane, why) && !has(s, "#define TL_PANE"));
    pane.laid = true;
    s = whole;
    assert(use_traced_light(s, pane, why) && has(s, "#define TL_PANE") && has(s, "return tl_look(f, p + 2.0 * d") && s.find("bool tl_look_room(") < s.find("vec3 tl_pane(vec3 way) {"));
    pane.water = pane.painted = true; // (painted water keeps its darkness: kTlWater in tl_light())
    s = whole;
    assert(use_traced_light(s, pane, why) && !has(s, "#define TL_PANE") && has(s, "kTlWater = true;") && has(s, "kTlPainted = true;"));
    // Ice reads the mirror picture twice: what is behind it gets a ray of its own, in the title's hue alone.
    s = whole;
    const std::string cube = "            ivec4 r = floatBitsToInt(texture(tex4, cube_dir(vec2(intBitsToFloat(R[2].x), 0.0), 0.0)));\n";
    s.insert(s.find(cube), cube);
    way = {{1u, 0u}, 1};
    assert(use_traced_light(s, way, why) && has(s, "#define TL_ICE") && has(s, "tl_pane(vec3 way) {") && has(s, "int(tl_ice(cbp8.v[10u].x))"));
    s = whole;
    assert(use_traced_light(s, way, why) && !has(s, "#define TL_ICE") && !has(s, "tl_ice("));
    // A bright room: worked out without its mirror and with it, what that adds put on as light.
    s = whole;
    s.insert(s.rfind('}'), "    o0 = vec4(1.0);\n");
    way = {{1u, 0u}, 1};
    const uint64_t dim = way.key();
    way.bright = true;
    assert(use_traced_light(s, way, why) && way.key() != dim && has(s, "#define TL_BRIGHT") && has(s, "void tl_title() {") && s.find("tl_begin();\n    tl_no_mirror = true;\n    tl_title();") > s.find("void tl_title() {"));
    // A crack laid over its floor mirrors nothing.
    way.laid = true;
    s = whole;
    s.insert(s.rfind('}'), "            R[9].x = int(cbp4.v[2u].x);\n    o0 = vec4(1.0);\n");
    assert(use_traced_light(s, way, why) && has(s, "#define TL_CRACK") && !has(s, "void tl_title() {"));
    // The far sea keeps the title's own picture, and the picture it mirrors.
    s = whole;
    way = {{0u, 0u}, -1};
    const uint64_t dark = way.key();
    way.own_look = true;
    assert(use_traced_light(s, way, why) && has(s, "floatBitsToInt(texture(tex4, ") && !has(s, "tl_begin();") && has(s, "kTlOutside);") && way.key() != dark);
    // What the title draws without any light: its picture has the new one, once.
    s = whole;
    way.own_look = false;
    way.plain = true;
    assert(use_traced_light(s, way, why) && has(s, "tl_plain(texture(tex0, ") && !has(s, "floatBitsToInt(texture(tex0, ") && has(s, "tl_begin();") && way.key() != dark);
    s = whole;
    s.replace(s.find("floatBitsToInt(texture(tex0, "), 29, "floatBitsToInt(texture(tex9, ");
    const std::string no_picture = s;
    assert(!use_traced_light(s, way, why) && s == no_picture);
    // Neither: it shines by itself, and only loses what falls on it.
    s = whole;
    assert(use_traced_light(s, {{0u, 0u}, -1}, why) && !has(s, "tl_begin();") && has(s, "floatBitsToInt(texture(tex1, ") && has(s, "kTlOutside);"));
    // Not to be understood: left as it was, whole.
    s = whole;
    s.insert(s.find("            int tz = floatBitsToInt(mul_ni"), "            R[6] = kc(8u, 4u);\n");
    const std::string before = s;
    assert(!use_traced_light(s, {{1u, 0u}, 1}, why) && s == before && !why.empty());
}

void fighters() {
    const std::string body = kInputs + "            int tx = floatBitsToInt(mul_ni(intBitsToFloat(R[1].x), intBitsToFloat(int(cbp8.v[0u].x))));\n"
                                       "            int ty = floatBitsToInt(mul_ni(intBitsToFloat(R[1].y), intBitsToFloat(int(cbp8.v[0u].y))) + intBitsToFloat(PV.x));\n"
                                       "            int tz = floatBitsToInt(mul_ni(intBitsToFloat(R[1].z), intBitsToFloat(int(cbp8.v[0u].z))) + intBitsToFloat(PV.y));\n"
                                       "            R[7].x = int(cbp8.v[4u].x);\n            R[7].y = int(cbp8.v[12u].x);\n";
    std::string s = pixel("", body), why;
    assert(lit_by(s) == LitBy::kPeople && use_traced_light(s, {}, why));
    assert(!has(s, "cbp8.v[0u]") && !has(s, "cbp8.v[4u]") && !has(s, "cbp8.v[12u]") && has(s, "int(tl_all.x)") && has(s, "cbp8.v[10u]"));
    // A still part of a stage outdoors with a key light of the title's: from its shadow's colour to its key's by its own relief.
    const std::string still = pixel("", body + "            R[7].z = int(cbp6.v[11u].z);\n");
    LightDraw stone;
    s = still;
    assert(use_traced_light(s, stone, why) && has(s, "kTlStands = false") && has(s, "int(tl_all.x)"));
    stone.stands = true;
    s = still;
    assert(use_traced_light(s, stone, why) && has(s, "kTlStands = true") && has(s, "R[7].x = int(tl_key.x);") && has(s, "R[7].y = int(tl_fill.x);") && has(s, "return uintBitsToFloat(cbp6.v[11u].z);") && stone.key() != LightDraw{}.key());
    stone.vertex.skinned = true; // (one of its people)
    s = still;
    assert(use_traced_light(s, stone, why) && has(s, "kTlStands = false"));
    const std::string fighter = pixel("", body + "            R[7].z = int(cbp8.v[5u].x);\n            R[7].w = int(cbp8.v[6u].x);\n");
    s = fighter;
    assert(lit_by(s) == LitBy::kFighter && use_traced_light(s, {{0u, 4u}, -1}, why));
    assert(has(s, "int(tl_key.x)") && has(s, "R[2] = floatBitsToInt(tl_ambient(v2));") && has(s, "R[7].y = int(uvec4(0u).x);") &&
           has(s, "R[7].z = int(uvec4(0u).x);") && has(s, "R[7].w = int(uvec4(0u).x);") && !has(s, "cbp8.v[5u]") && !has(s, "cbp8.v[6u]"));
    assert(has(s, "kTlFills = false") && has(s, "const vec4 tl_handed = vec4(-1.0);") && has(s, "return 0.3; }")); // (no fill's direction, no light from its vertices, no picture)
    // Glass has rays of its own.
    s = fighter;
    LightDraw lens{{0u, 4u}, -1};
    const uint64_t cloth = lens.key();
    assert(has(fighter, "R[7]") && use_traced_light(s, lens, why) && has(s, "kTlGlass = false;"));
    s = fighter;
    lens.glass = true;
    assert(use_traced_light(s, lens, why) && has(s, "kTlGlass = true;") && lens.key() != cloth);
    // With its fills' directions they carry the light from around and the other lamps; its picture says how light it is.
    s = pixel("layout(binding = 32) uniform sampler2D tex0;\n", body + "            R[7].z = int(cbp8.v[5u].x);\n            R[7].w = int(cbp8.v[6u].x);\n            R[8].x = int(cbp8.v[1u].x);\n"
                                                                    "            R[8].y = int(cbp8.v[2u].x);\n            ivec4 r = floatBitsToInt(texture(tex0, vec2(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y))));\n");
    LightDraw lit{{0u, 4u}, -1};
    lit.vertex.skinned = true;
    assert(use_traced_light(s, lit, why) && lit.key() != LightDraw({0u, 4u}, -1).key());
    assert(has(s, "int(tl_fill.x)") && has(s, "int(tl_other.x)") && has(s, "int(tl_fill_way.x)") && has(s, "int(tl_other_way.x)") && has(s, "kTlTwoFills = true") &&
           has(s, "layout(location = 28) in vec4 tl_handed;") && has(s, "texture(tex0, v2.xy, 2.0)"));
    assert(has(s, "vec3 n = v1.xyz")); // its smooth normal, by what meets the key light's direction
    // The strengths of highlight, rim and thin skin, which the title gives without asking its light.
    s = pixel("", body + "            R[7].z = int(cbp8.v[5u].x);\n            R[7].w = int(cbp8.v[6u].x);\n            R[8].x = int(cbp4.v[0u].x);\n"
                         "            R[8].y = int(cbp4.v[3u].y);\n            R[8].z = int(cbp6.v[16u].w);\n            R[9].z = int(cbp6.v[21u].y);\n");
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && has(s, "kTlGlints = false") && has(s, "int(tl_glint(cbp4.v[0u]).x)") && has(s, "int(tl_thin(cbp4.v[3u]).y)") && has(s, "int(tl_rim(cbp6.v[16u]).w)") &&
           has(s, "int(tl_no_dark(cbp6.v[21u]).y)"));
    // (With the way its highlight's light comes from: whichever light shines brightest there.)
    s = pixel("", body + "            R[7].z = int(cbp8.v[5u].x);\n            R[7].w = int(cbp8.v[6u].x);\n            R[8].x = int(cbp4.v[0u].x);\n"
                         "            R[8].y = int(cbp8.v[3u].y);\n");
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && has(s, "kTlGlints = true") && has(s, "int(tl_shine_way.y)") && !has(s, "cbp8.v[3u]"));
    // What it mirrors: worked out with nothing there, with white, and with what the ray found where that counts.
    const std::string mirrors = "layout(binding = 39) uniform samplerCube tex7;\nivec4 PV = ivec4(0);\nint PSv = 0;\n";
    const std::string read = "            ivec4 r = floatBitsToInt(texture(tex7, cube_dir(vec2(intBitsToFloat(R[2].x), 0.0), 0.0)));\n";
    const std::string both = "            R[7].z = int(cbp8.v[5u].x);\n            R[7].w = int(cbp8.v[6u].x);\n", colour = "    o0 = vec4(intBitsToFloat(r.x));\n";
    s = pixel(mirrors, body + both + read + colour);
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && has(s, "void tl_title() {\n    PV = ivec4(0);\n    PSv = 0;\n    R[0]") && has(s, "tl_there = tl_mirror(") && !has(s, "texture(tex7, "));
    // The painted highlight in a mirror cube's alpha, on an eye: what the mirror shows, never above 1 times the stage's number.
    assert(has(s, "vec4(tl_there, tl_highlight(tl_there))") && s.find("float tl_highlight(vec3 there)") < s.find("vec4(tl_there, tl_highlight("));
    assert(s.find("void main() {\n    tl_begin();\n    tl_title();") > s.find("void tl_title() {") && s.ends_with("    tl_title();\n    o0.xyz = tl_with_graze(o0.xyz, uintBitsToFloat(cbp8.v[10u].xyz));\n}\n"));
    assert(has(s, "const bool kTlGrazes = true;")); // (the wall behind a fighter in his intro: on top of the finished colour)
    assert(!use_traced_light(s, {{0u, 4u}, -1}, why)); // once
    // How wide a highlight is: an eye's by a number, skin's by its shine picture's alpha, cloth's and metal's by whichever
    // of the two another number says. The lamp it answers to is chosen by that very width. The painted highlight besides
    // is a lamp in the mirror: on an eye with a sharp edge, on metal with a soft one, on skin not at all (it was a pale
    // patch with a hard edge on every bare neck and leg).
    const std::string slots = "layout(binding = 32) uniform sampler2D tex0;\nlayout(binding = 34) uniform sampler2D tex2;\n" + mirrors;
    const std::string shines = both + "            R[8].x = int(cbp4.v[0u].x);\n            R[8].y = int(cbp8.v[3u].y);\n            R[8].z = int(cbp6.v[17u].w);\n            R[8].w = int(cbp6.v[22u].w);\n";
    const std::string shine = "            ivec4 r = floatBitsToInt(texture(tex2, vec2(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y))));\n";
    const std::string by_picture = "            int tw = floatBitsToInt((-intBitsToFloat(R[6].w)) + intBitsToFloat(int(0x3F8A3D71u)));\n";
    const std::string by_number = "            int tz = floatBitsToInt(mul_ni(intBitsToFloat(R[0].w), intBitsToFloat(int(0x41C80000u))) + (-intBitsToFloat(int(cbp4.v[0u].w))));\n";
    const std::string chosen = "            int ty = floatBitsToInt(mul_ni(intBitsToFloat(PV.z), intBitsToFloat(int(cbp4.v[6u].w))) + intBitsToFloat(int(cbp4.v[0u].w)));\n";
    const char* const seen = "float tl_highlight(vec3 there) { return min(tl_top(there), 1.0) / max(max(uintBitsToFloat(cbp6.v[17u].w), uintBitsToFloat(cbp6.v[22u].w)), 1.0); }";
    s = pixel(slots, body + shines + shine + by_number + read + colour);
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && has(s, "kTlGlints = true") && has(s, "float tl_gloss() { return clamp(uintBitsToFloat(cbp4.v[0u].w), 2.0, 40.0); }") && has(s, seen) && !has(s, "#define TL_SOFT_LAMPS\n"));
    s = pixel(slots, body + shines + shine + by_picture + read + colour);
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && has(s, "float tl_gloss() { return clamp((1.08 - texture(tex2, v2.xy).w) * 25.0, 2.0, 40.0); }") && has(s, "float tl_highlight(vec3 there) { return 0.0; }") && has(s, "#define TL_SOFT_LAMPS\n"));
    s = pixel(slots, body + shines + shine + by_picture + by_number + chosen + read + colour);
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && has(s, seen) && s.find("#define TL_SOFT_LAMPS\n") < s.find("vec3 tl_look(") &&
           has(s, "float tl_gloss() { return clamp(mix(uintBitsToFloat(cbp4.v[0u].w), (1.08 - texture(tex2, v2.xy).w) * 25.0, uintBitsToFloat(cbp4.v[6u].w)), 2.0, 40.0); }"));
    // (Its place not plain to see: by the number. One of the stage's people: as before.)
    s = pixel(slots, body + shines + shine + shine + by_picture + by_number + read + colour);
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && has(s, "float tl_gloss() { return clamp(uintBitsToFloat(cbp4.v[0u].w), 2.0, 40.0); }") && has(s, seen));
    s = pixel(slots, body + "            R[8].z = int(cbp6.v[17u].w);\n            R[8].w = int(cbp6.v[22u].w);\n" + shine + by_picture + read + colour);
    assert(lit_by(s) == LitBy::kPeople && use_traced_light(s, {}, why) && has(s, "float tl_gloss() { return 10.0; }") && has(s, seen) && !has(s, "#define TL_SOFT_LAMPS\n"));
    // (Two of them, or no colour that is known: its ray where the picture was read.)
    s = pixel(mirrors, body + both + read + read + colour);
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && !has(s, "tl_title") && has(s, "void main() {\n    tl_begin();\n"));
    s = pixel(mirrors, body + both + read);
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && !has(s, "tl_title") && has(s, "ivec4 tl_mirrored(vec3 way) {\n    if (tl_hidden"));
    s = fighter; // (hair: no ambient light of its own)
    assert(use_traced_light(s, {}, why) && has(s, "R[7].y = int(uvec4(floatBitsToUint(tl_soft), 0u).x);"));
    // A liquid on the skin: its colour and shine are lit as well, by the rows that hold them, all three together.
    const std::string rows = body + "            R[7].z = int(cbp8.v[5u].x);\n            R[7].w = int(cbp8.v[6u].x);\n            R[8].x = int(cbp4.v[21u].x);\n            R[8].y = int(cbp4.v[22u].w);\n";
    s = pixel("", rows + "            R[8].z = int(cbp4.v[19u].x);\n");
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && has(s, "int(tl_wet(cbp4.v[21u]).x)") && has(s, "int(tl_liquid(cbp4.v[22u]).w)"));
    // (One that mirrors as well: lit in each of the three times it is worked out.)
    s = pixel(mirrors, rows + "            R[8].z = int(cbp4.v[19u].x);\n" + read + colour);
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && s.find("int(tl_liquid(cbp4.v[22u]).w)") > s.find("void tl_title() {") && s.find("int(tl_liquid(cbp4.v[22u]).w)") < s.find("void main() {"));
    s = pixel("", rows);
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && !has(s, "int(tl_wet(") && has(s, "int(cbp4.v[22u].w)"));
    // A part with highlights of its own is no hair, though it has no ambient light (all of a fighter's parts on some stages).
    s = pixel("", body + "            R[7].z = int(cbp8.v[5u].x);\n            R[7].w = int(cbp8.v[6u].x);\n            R[8].x = int(cbp8.v[3u].x);\n            R[8].y = int(cbp4.v[0u].x);\n");
    assert(use_traced_light(s, {}, why) && has(s, "kTlHair = false") && !has(s, "cbp8.v[12u]"));
    assert((s = fighter, use_traced_light(s, {}, why)) && has(s, "kTlHair = true"));
    // Fur: the last factor of the key light, but for the rim's, is the strands' whole light. Read in place or moved first, in any order.
    const auto use = [](const char* c, const char* how) { return std::string("            int t = floatBitsToInt(") + how + "intBitsToFloat(int(cbp8.v[4u]." + c + "))"; };
    std::string lit_by_key, rim, strands, moved;
    for (const char* c : {"x", "y", "z"}) {
        lit_by_key += use(c, "mul_ni(") + ", intBitsToFloat(PV.w)));\n";
        rim += use(c, "") + " + 1.0);\n";
        strands += use(c, "mul_ni(") + ", intBitsToFloat(R[12].x)));\n";
        moved += std::string("            int ty = int(cbp8.v[4u].") + c + ");\n";
    }
    const std::string fur = kInputs + "            int tx = int(cbp8.v[0u].x);\n            R[7].y = int(cbp8.v[12u].x);\n            R[7].z = int(cbp8.v[5u].x);\n            R[7].w = int(cbp8.v[6u].x);\n"
                                      "            R[8].x = int(cbp4.v[3u].w);\n            R[8].y = int(cbp4.v[4u].w);\n";
    const auto count_of = [](const std::string& t, const char* what) {
        int n = 0;
        for (size_t at = t.rfind("void main() {"); (at = t.find(what, at + 1)) != std::string::npos;) ++n;
        return n;
    };
    for (const std::string& uses : {lit_by_key + rim + strands, lit_by_key + strands + rim, lit_by_key + rim + moved}) {
        s = pixel("", fur + uses);
        assert(use_traced_light(s, {{0u, 4u}, -1}, why) && count_of(s, "int(tl_all.") == 3 && count_of(s, "int(tl_key.") == 6);
        assert(count_of(s, "int(tl_all.x)) + 1.0") == 0 && count_of(s, "int(tl_key.x))") >= 2);
    }
    s = pixel("", fur + "            R[8].z = int(cbp8.v[3u].x);\n" + lit_by_key + rim + strands); // (cloth that takes the key light as often)
    assert(use_traced_light(s, {{0u, 4u}, -1}, why) && count_of(s, "int(tl_all.") == 0);
    // Parts that shine by themselves: no light but slot 11's picture and the shadow.
    s = pixel("layout(binding = 43) uniform sampler2D tex11;\nlayout(binding = 45) uniform sampler2D tex13;\n",
              kInputs + "            int tx = floatBitsToInt(mul_ni(intBitsToFloat(R[1].x), intBitsToFloat(int(cbp8.v[0u].x))));\n"
                        "            ivec4 r = floatBitsToInt(texture(tex11, vec2(intBitsToFloat(R[1].x), intBitsToFloat(R[1].y))));\n"
                        "    o0 = vec4(1.0);\n");
    const std::string lamp = s;
    LightDraw wings;
    assert(lit_by(s) == LitBy::kGlowing && lit_by(s, wings) == LitBy::kGlowing && use_traced_light(s, wings, why));
    assert(!has(s, "tl_begin") && !has(s, "tl_glowing") && has(s, "kTlOutside);")); // a small lamp shines whatever falls on it
    wings.wide = true;
    s = lamp;
    assert(use_traced_light(s, wings, why) && wings.key() != LightDraw{}.key());
    assert(has(s, "vec4 tl_ask(") && has(s, "tl_begin();") && has(s, "o0.xyz *= tl_glowing(o0.xyz);\n}") && has(s, "kTlOutside);") && has(s, "kTlHair = false") && !has(s, "cbp8.v[0u]"));
    // One with a mirror: its glow is dimmed before the mirror's weight in the pixel is asked.
    s = lamp;
    s.replace(s.find("layout("), 0, "layout(binding = 39) uniform samplerCube tex7;\nivec4 PV = ivec4(0);\n");
    s.replace(s.find("    o0 = "), 0, "            ivec4 r2 = floatBitsToInt(texture(tex7, cube_dir(vec2(intBitsToFloat(R[2].x), 0.0), 0.0)));\n");
    assert(use_traced_light(s, wings, why) && s.find("o0.xyz *= tl_glowing(o0.xyz);\n}") > s.find("void tl_title() {") && s.find("o0.xyz *= tl_glowing(o0.xyz);\n}") < s.find("void main() {"));
    // The same where a stage throws no picture: no light at all is asked. A fighter's by the vertices the GPU wrote and by its haze.
    const std::string plain = pixel("layout(binding = 32) uniform sampler2D tex0;\n",
                                    kInputs + "            ivec4 r = floatBitsToInt(texture(tex0, vec2(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y))));\n"
                                              "            int ty = floatBitsToInt(abs(intBitsToFloat(R[1].x)) * intBitsToFloat(int(0x3E4CCCCDu)));\n    o0 = vec4(1.0);\n");
    assert(lit_by(plain) == LitBy::kStage && lit_by(plain, wings) == LitBy::kStage);
    wings.vertex.skinned = true;
    assert(lit_by(plain, wings) == LitBy::kGlowing && (s = plain, use_traced_light(s, wings, why)) && has(s, "o0.xyz *= tl_glowing(o0.xyz);\n}"));
    wings.wide = false;
    assert(lit_by(plain, wings) == LitBy::kStage);
    wings.wide = true;
    wings.vertex.colours = 1; // (a thing of the stage that sways: its light is in its vertices)
    assert(lit_by(plain, wings) == LitBy::kStage);
    s = "#version 460\nvoid main() {\n}\n";
    assert(lit_by(s) == LitBy::kNothing && !use_traced_light(s, {}, why)); // a menu's
}

void vertices() {
    const auto fetch = [](const char* f, const char* to) {
        return std::string("        ivec4 f = ") + f + ";\n        " + to + ".x = f.x;\n        " + to + ".y = f.y;\n        " + to + ".z = f.z;\n        " + to + ".w = f.w;\n";
    };
    const std::string halves = "ivec4(uvec4(floatBitsToUint(unpackHalf2x16(w.x)), floatBitsToUint(unpackHalf2x16(w.y))))";
    const std::string out = "vec4(intBitsToFloat(R[1].x), intBitsToFloat(R[1].y), intBitsToFloat(R[1].z), intBitsToFloat(R[1].w));\n";
    std::string s = "void main() {\n" + fetch("ivec4(w)", "R[2]") + fetch(halves.c_str(), "R[1]") +
                    "            int tx = floatBitsToInt(mul_ni(intBitsToFloat(R[2].x), intBitsToFloat(int(cbv8.v[6u].x))));\n            R[3].x = tx;\n"
                    "    v0 = " + out + "    v1 = vec4(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y), intBitsToFloat(R[2].z), intBitsToFloat(R[2].w));\n"
                    "    v2 = vec4(intBitsToFloat(R[3].x), intBitsToFloat(R[3].x), intBitsToFloat(R[3].x), intBitsToFloat(R[3].x));\n}\n";
    VertexLight l = vertex_light(s);
    assert(l.colours == 1u && l.ambient == 4u);
    // (A picture's place with a number of that light left in its third part: no light. One jacket's shader has it.)
    s.replace(s.find("    v2 = "), 0, "    v3 = vec4(intBitsToFloat(R[2].x), intBitsToFloat(R[2].y), intBitsToFloat(R[3].x), intBitsToFloat(R[3].x));\n");
    l = vertex_light(s);
    assert(l.colours == 1u && l.ambient == 4u);
    // Turned by a matrix: no colour.
    s = "void main() {\n" + fetch(halves.c_str(), "R[1]") + "            int tx = floatBitsToInt(mul_ni(intBitsToFloat(R[1].x), intBitsToFloat(int(cbv2.v[0u].x))));\n            R[1].x = tx;\n    v0 = " + out + "}\n";
    l = vertex_light(s);
    assert(l.colours == 0u && l.ambient == 0u && !l.skinned);
    // One that reads what the GPU wrote hands on the light at its vertices.
    s = "#version 460\nlayout(buffer_reference) readonly buffer GuestWords { uint w[]; };\nvoid main() {\n            w = uvec4(p.w[i], p.w[i + 1u], p.w[i + 2u], p.w[i + 3u]);\n        }\n" +
        fetch("ivec4(w)", "R[1]") + "}\n";
    assert(vertex_light(s).skinned && hand_on_light(s) && has(s, "layout(location = 28) out vec4 tl_handed;") && s.ends_with("vec4(-1.0);\n}\n"));
    assert(!vertex_light(s).skinned && !hand_on_light(s)); // once
    s = "void main() {\n            w = uvec4(p.w[i], p.w[i + 1u], p.w[i + 2u], p.w[i + 3u]);\n        w = swap32(w);\n" + fetch("ivec4(w)", "R[1]") + "}\n";
    assert(!vertex_light(s).skinned); // the title's own file
}

RoomLight small_room() {
    RoomLight r;
    r.vertices.resize(3);
    r.vertices[1].place[0] = r.vertices[2].place[2] = 100;
    RoomLight::Triangle t{};
    t.corner[1] = 1;
    t.corner[2] = 2;
    t.steps = 2 | 3 << 16;
    t.lamps[0] = 0xFFFFFF00u;
    t.lamps[1] = ~0u;
    r.triangles = {t};
    RoomLight::Mesh m{};
    m.test = 7;
    m.bumps = m.mask = -1;
    r.meshes = {m};
    RoomLight::Lamp l{};
    l.cones = 1;
    r.lamps = {l};
    r.bulbs = {0, 0, 0, 0};
    r.rest.resize(12);
    r.seen[0].resize(12);
    r.seen[1].resize(12);
    r.grid[0] = r.grid[1] = r.grid[2] = 2;
    r.grid_step[0] = r.grid_step[1] = r.grid_step[2] = 750;
    r.air.resize(8 * 36);
    r.air_lamps.assign(16, ~0u);
    r.air_seen.assign(8 * 16, ~0u);
    r.pictures = {{1, 1, {1, 2, 3, 4}}};
    return r;
}

void rooms() {
    std::string why;
    { // the title's settings change with a break: told once, in that picture, and not where a stage says nothing of them
        RoomLight::Told told;
        assert(!told.changed(16.3f, 16.3f, 16) && !told.changed(16.299995f, 16.3f, 16) && told.changed(16, 16.3f, 16));
        assert(!told.changed(16, 16, 16.3f)); // (the other state is the one that is there now)
        assert(!told.changed(16, 16.3f, 16)); // (the marks said it is whole again before they changed back: they stay right)
        assert(told.changed(16.3f, 16, 16.3f) && !told.changed(16, 0, 0) && !told.changed(10, 16, 10.5f));
    }
    assert(small_room().sound(why));
    const auto broken = [&](auto change) {
        RoomLight r = small_room();
        change(r);
        why.clear();
        return !r.sound(why) && !why.empty();
    };
    assert(broken([](RoomLight& r) { r.triangles[0].corner[2] = 3; }));
    assert(broken([](RoomLight& r) { r.triangles[0].mesh = 1; }));
    assert(broken([](RoomLight& r) { r.triangles[0].first = 1; }));  // its points run past the table
    assert(broken([](RoomLight& r) { r.triangles[0].start = 4; }));  // so do its back's
    assert(broken([](RoomLight& r) { r.triangles[0].start = 3; }));
    assert(broken([](RoomLight& r) { r.triangles[0].lamps[1] = 0x01FFFFFFu; }));
    assert(broken([](RoomLight& r) { r.air_lamps[7] = 0x05FFFFFFu; }));
    assert(broken([](RoomLight& r) { r.air.pop_back(); }));
    assert(broken([](RoomLight& r) { r.air_seen.pop_back(); }));
    assert(broken([](RoomLight& r) { r.meshes[0].picture = 1; }));
    assert(broken([](RoomLight& r) { r.meshes[0].bumps_wrap = 9; }));
    assert(broken([](RoomLight& r) { r.lamps[0].cones = 5; }));
    assert(broken([](RoomLight& r) { r.vertices[2].place[1] = std::numeric_limits<float>::quiet_NaN(); }));
    assert(broken([](RoomLight& r) { r.seen[1].pop_back(); }));
    assert(broken([](RoomLight& r) { r.grid_step[1] = 0; }));
    assert(broken([](RoomLight& r) { r.beams = {1}; }));      // no such lamp
    assert(broken([](RoomLight& r) { r.bursts = 1; }));       // and nothing of it
    assert(broken([](RoomLight& r) { r.bursts = 9; }));
    assert(!broken([](RoomLight& r) {
        r.bursts = 8;
        r.burst_seen.resize(24);
        r.burst_air.resize(8 * 36);
        r.beams = {0};
    }));
    { // a triangle's colour is its picture's mean there
        RoomLight r = small_room();
        r.pictures = {{16, 8, std::vector<uint8_t>(16 * 8 * 4, 255)}};
        for (int y = 0; y < 8; ++y) std::fill_n(&r.pictures[0].pixels[static_cast<size_t>(y) * 64], 32, uint8_t{0});
        for (auto& v : r.vertices) v.u = 1.25f, v.v = 0.5f; // (repeats: the left, black half)
        assert(r.sound(why));
        r.mean_colours();
        const uint32_t black = r.triangles[0].colour;
        for (auto& v : r.vertices) v.u = -0.25f;
        r.mean_colours();
        const uint32_t white = r.triangles[0].colour;
        assert((black & 0x7FFFFFF) == 0 && (white & 511) * std::ldexp(1.0, static_cast<int>(white >> 27) - 24) == 1.0);
    }
    { // the joint of two pieces: end face against end face, no light between them
        RoomLight r = small_room();
        r.vertices.clear(), r.triangles.clear();
        r.meshes.resize(4, r.meshes[0]);
        const auto sheet = [&](uint32_t mesh, float x, bool turned) { // 1 m square of two triangles, across x
            const uint32_t v = static_cast<uint32_t>(r.vertices.size());
            for (int k = 0; k < 4; ++k) {
                RoomLight::Vertex& o = r.vertices.emplace_back();
                o.place[0] = x, o.place[1] = k & 1 ? 1000.0f : 0.0f, o.place[2] = k & 2 ? 1000.0f : 0.0f;
            }
            for (const auto& c : {std::array<uint32_t, 3>{0, 1, 2}, std::array<uint32_t, 3>{1, 3, 2}}) {
                RoomLight::Triangle& t = r.triangles.emplace_back();
                t.corner[0] = v + c[0], t.corner[1] = v + c[turned ? 2 : 1], t.corner[2] = v + c[turned ? 1 : 2];
                t.mesh = mesh, t.steps = 1 | 1 << 16, t.lamps[0] = t.lamps[1] = ~0u;
                t.first = static_cast<uint32_t>(r.triangles.size() - 1) * 4;
            }
        };
        sheet(0, 0, false), sheet(1, 0.5f, true); // one against the other
        sheet(2, 500, false), sheet(3, 500, false); // both look the same way
        r.rest.assign(32, 0), r.seen[0].assign(32, 0), r.seen[1].assign(32, 0);
        const auto joints = [&] {
            r.mark_joints();
            uint32_t bits = 0;
            for (size_t i = 0; i < r.triangles.size(); ++i) bits |= (r.triangles[i].start & RoomLight::kJoint ? 1u : 0u) << i;
            return bits;
        };
        assert(r.sound(why) && joints() == 0x0F);
        r.rest[0] = 256u | 16u << 27; // a little light at the rim of one: they stay together
        assert(joints() == 0x0F);
        for (int t = 0; t < 4; ++t) r.seen[1][static_cast<size_t>(t) * 4] = 255; // a banner with two sides, lit
        assert(joints() == 0);
        for (auto& w : r.seen[1]) w = 0;
        r.rest[0] = 0;
        for (size_t v = 4; v < 8; ++v) r.vertices[v].place[1] *= 0.5f; // it covers half: the other half is seen
        assert(joints() == 0x0C);
    }
    // A file that is none, and one cut short.
    RoomLight r;
    uint32_t head[24] = {};
    assert(!cafe::gpu::parse_room_light(reinterpret_cast<const uint8_t*>(head), sizeof(head), r, why));
    head[0] = 0x4D524C54u;
    head[1] = 2;
    head[2] = 1000;
    assert(!cafe::gpu::parse_room_light(reinterpret_cast<const uint8_t*>(head), sizeof(head), r, why) && why == "cut short");
    head[2] = 0xFFFFFFFFu;
    assert(!cafe::gpu::parse_room_light(reinterpret_cast<const uint8_t*>(head), sizeof(head), r, why) && why == "too large");
}

// What the title leaves out of its picture is not in ours: a wall between its camera and the fighters.
void left_out() {
    using cafe::gpu::ShownMeshes;
    RoomLight r;
    const auto mesh = [&](uint32_t indices, float x, float z, float start) { // a sheet 2 m wide and 1 m high across the way
        const uint32_t first = static_cast<uint32_t>(r.vertices.size());
        for (int k = 0; k < 3; ++k) {
            RoomLight::Vertex& v = r.vertices.emplace_back();
            v.place[0] = x + (k == 1 ? 1000.0f : -1000.0f), v.place[1] = k == 2 ? 1500.0f : 500.0f, v.place[2] = z;
        }
        RoomLight::Triangle& t = r.triangles.emplace_back();
        for (uint32_t k = 0; k < 3; ++k) t.corner[k] = first + k;
        t.mesh = static_cast<uint32_t>(r.meshes.size());
        r.meshes.emplace_back();
        r.drawn.push_back({indices, {start, 0, 0}, {x - 1000, 500, z}});
    };
    mesh(100, 0, -2000, 7);     // 0: between the camera and the others
    mesh(200, 0, -10000, 1);    // 1 and 2: two of the same make
    mesh(200, 3000, -10000, 1);
    mesh(300, 0, 5000, 2);      // 3: behind the camera
    mesh(400, 40000, -9000, 3); // 4: beside the picture
    const ShownMeshes::View view{{0, 1000, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 0.47f, 0.26f, 50};
    ShownMeshes shown(r);
    const auto draw = [&](uint32_t m, float off = 0) {
        const RoomLight::Drawn& d = r.drawn[m];
        const float at[3] = {d.at[0] + off, d.at[1], d.at[2]};
        shown.drew(d.indices, d.start, at);
    };
    const auto out = [&] {
        uint32_t bits = 0;
        for (uint32_t m = 0; m < 5; ++m) bits |= (shown.left_out(m) ? 1u : 0u) << m;
        return bits;
    };
    assert(out() == 0 && shown.left_out() == 0);
    draw(0), draw(1), draw(2), shown.next(view);
    assert(out() == 0); // what is not in view need not be drawn
    draw(1), draw(2), shown.next(view);
    assert(out() == 1 && shown.left_out() == 1); // the wall
    draw(0), draw(1, 10), shown.next(view);
    assert(out() == 4); // it is back, and one of the two alike is gone
    draw(0), draw(1), draw(2, 500), shown.next(view);
    assert(out() == 0); // one of them moves: nobody knows which
    shown.next(view);
    assert(out() == 7);
    shown.forget();
    assert(out() == 0 && shown.left_out() == 0);
    // What this state alone has, when it is gone: missed though in view, and not for being in the way.
    const float here[3] = {0, 1000, -4000}, beyond[3] = {3000, 1000, -15000};
    assert(!shown.gone(view, here)); // (no mark: nothing of it is this state's alone)
    r.marks = {{200, {1, 0, 0}}, {300, {2, 0, 0}, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}, {}, false}};
    ShownMeshes marked(r);
    marked.drew(200, r.drawn[1].start, r.drawn[1].at), marked.next(view);
    assert(!marked.gone(view, here)); // one of the two is still there
    marked.next(view);
    assert(marked.gone(view, here) && !marked.gone(view, beyond)); // (the fight is behind it: it may be hidden for the camera)
    ShownMeshes::View away = view;
    away.back[2] = -1;
    marked.next(away);
    assert(!marked.gone(away, here)); // not in view
    // A draw with as many indices of another make says nothing; a room from a file knows no draws.
    const float start[3] = {9, 0, 0};
    shown.drew(100, start, r.drawn[0].at), draw(1), draw(2), shown.next(view);
    assert(out() == 1);
    r.drawn.clear();
    ShownMeshes none(r);
    none.next(view);
    assert(none.left_out() == 0 && !none.left_out(0));
}

// Where a thrown picture comes from: 15 m over the floor, 1 m to the side, straight down.
void thrown() {
    const float m[4][4] = {{4, 0, 0, 0}, {-0.5f, -0.5f, 0, -1}, {0, 5, 0, 0}, {-4000 + 7500, 7500, 0, 15000}};
    float at[3] = {};
    assert(cafe::gpu::RoomLight::thrown_from(m, at));
    assert(std::abs(at[0] - 1000) < 1 && std::abs(at[1] - 15000) < 1 && std::abs(at[2]) < 1);
    const float x = 1000 * m[0][0] + m[3][0], w = m[3][3]; // (the floor right under it: the picture's middle)
    assert(std::abs(x / w - 0.5f) < 1e-3f);
    float flat[4][4] = {}, other[4][4];
    assert(!cafe::gpu::RoomLight::thrown_from(flat, at));
    std::memcpy(other, m, sizeof(m));
    other[1][3] = -30; // no distance
    assert(!cafe::gpu::RoomLight::thrown_from(other, at));
    other[1][3] = std::nanf("");
    assert(!cafe::gpu::RoomLight::thrown_from(other, at));
}

// What rides past is parked in the room: it is known, and in view or not, where it is now.
void rides() {
    using cafe::gpu::ShownMeshes;
    RoomLight r;
    for (int k = 0; k < 3; ++k) {
        RoomLight::Vertex& v = r.vertices.emplace_back();
        v.place[0] = k == 1 ? 1000.0f : -1000.0f, v.place[1] = RoomLight::Ride::kParked + (k == 2 ? 1500.0f : 500.0f), v.place[2] = -5000;
    }
    r.triangles.push_back({{0, 1, 2}, 0, 0, 0, 0, {}, 0, {}});
    r.meshes.emplace_back();
    r.drawn.push_back({100, {1, 0, 0}, {-1000, RoomLight::Ride::kParked + 500, -5000}});
    const ShownMeshes::View view{{0, 1000, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 0.47f, 0.26f, 50};
    ShownMeshes shown(r);
    const float by[3] = {0, -RoomLight::Ride::kParked - 300, 0}, start[3] = {1, 0, 0}, at[3] = {-1000, 200, -5000}, gone[3] = {0, -RoomLight::Ride::kParked + 60000, 0};
    shown.rode(by), shown.drew(100, start, at), shown.next(view);
    assert(!shown.left_out(0));
    shown.rode(by), shown.next(view);
    assert(shown.left_out(0));
    shown.rode(gone), shown.next(view); // (past the picture's edge)
    assert(!shown.left_out(0));
}

// The port's deep snow: its blocks known by their draws, their shape for the rays, its plain shader lit.
void snow() {
    namespace deep = cafe::gpu::deep_snow;
    float world[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, -4500, 120, 7500, 1};
    assert(deep::block(4, 48, world) && deep::block(446, 48, world));
    assert(!deep::block(4, 40, world) && !deep::block(6, 48, world)); // a picture on the screen
    world[12] = -4400;
    assert(!deep::block(4, 48, world));
    world[12] = -4500, world[0] = 0.9f;
    assert(!deep::block(4, 48, world));
    // Two cells beside each other, 200 mm wide, the edge between them pushed down by 100: as a strip, high byte first.
    const float x[] = {0, 0, 200, 200, 400, 400}, z[] = {0, 200, 0, 200, 0, 200}, y[] = {0, 0, -100, -100, 0, 0};
    std::vector<uint8_t> bytes(6 * deep::kStride);
    for (size_t v = 0; v < 6; ++v) {
        for (const auto& [at, value] : {std::pair{0, x[v]}, std::pair{4, y[v]}, std::pair{8, z[v]}}) {
            const uint32_t w = __builtin_bswap32(std::bit_cast<uint32_t>(value));
            std::memcpy(&bytes[v * deep::kStride + static_cast<size_t>(at)], &w, 4);
        }
    }
    const std::vector<float> out = deep::shaped(bytes.data(), 6, {0, 1, 2, 2, 1, 3, 2, 3, 4, 4, 3, 5});
    assert(out.size() == 48 && out[2 * 8] == 200 && out[2 * 8 + 1] == -100);
    assert(std::fabs(out[4] - 0.4472f) < 1e-3f && std::fabs(out[5] - 0.8944f) < 1e-3f);            // the slope at the left edge
    assert(std::fabs(out[2 * 8 + 5] - 1) < 0.02f && std::fabs(out[4 * 8 + 4] + 0.4472f) < 1e-3f); // even at the bottom; the other slope
    // Ground that repeats and mirrors has a ray of its own for that.
    const std::string ice = pixel("layout(binding = 36) uniform samplerCube tex4;\n", kInputs + "            ivec4 r = floatBitsToInt(texture(tex4, cube_dir(vec2(intBitsToFloat(R[2].x), 0.0), 0.0)));\n");
    for (const bool tile : {false, true}) {
        LightDraw one({1u, 0u}, -1);
        one.tile = tile;
        std::string s = ice, why;
        assert(use_traced_light(s, one, why) && has(s, "#define TL_PANE") == tile);
    }
    // Its shader is one of the menus', and no part of the scene but for this.
    const std::string plain = "#version 460\nlayout(binding = 32) uniform sampler2D tex0;\nlayout(location = 0) in vec4 v0;\nvoid main() {\n    R[0] = floatBitsToInt(v0);\n}\n";
    LightDraw draw;
    std::string s = plain, why;
    assert(!use_traced_light(s, draw, why) && s == plain);
    const uint64_t key = draw.key();
    draw.vertex = {1u, 0u};
    draw.snow = draw.laid = true;
    assert(draw.key() != key && lit_by(plain, draw) == LitBy::kStage);
    assert(use_traced_light(s, draw, why) && has(s, "R[0] = floatBitsToInt(tl_snow(v0));") && has(s, "tl_begin();") && has(s, "kTlLaid = true;"));
}

} // namespace

int main() {
    snow();
    left_out();
    rides();
    stage();
    fighters();
    vertices();
    thrown();
    rooms();
    return 0;
}
