#pragma once
// Fighters' detail (display.ini `fighter_detail`): `reduced`, an added fighter's drawn model with fewer vertices.
// (`standard` draws its pack's files as they are, `improved` the ones of title/improved_models.h.)
//
// What an added fighter costs: the GPU skins every vertex of a fighter's drawn model each frame (stream-out
// draws, 80 bytes a vertex) and the shadow, reflection, scene and motion-blur passes read every one of them
// again. A Tekken 7 or 8 fighter's outfit, face and hair are 2-4 times the vertices of the game's own fighters
// (Kazumi + Master Raven 73k a frame, Asuka + Law 21k; Clive + Miary Zo 108k), its summons and weapons skinned
// too while out of sight (collapsed, or Kazumi's tiger below the floor: the title's skinning loop takes every
// polygon of a model, with no test this could use); its textures, draws and the CPU's share of it are close to a
// stock fighter's (measured: local notes). So "reduced" takes off each added fighter's drawn model the vertices that
// can go without changing its shape (within 1 mm), towards a stock fighter's count.
//
// What is reduced, per body (the pack's code, and each of its outfits): the model files its default costume
// draws (`<code>.nud` without the donor's bare-body cuts `*_O_OBJ`, which a default costume never draws, and the
// own parts parts/model/900.nud and 901.nud, the upper and lower body), all together, so the seams between head,
// upper and lower body stay closed. The decimator is the importer's (tools/characters/ttt2char/convert/decimate.c:
// quadric edge collapses that keep seams, borders, cards and the folds of the joints; decimate.py says why), the
// preparation its generic path (decimate.py's decimate() without a definition's classes): points welded, a
// primitive's wedges, part weights (what each part gives up against the body: face 0.7 but never below the larger
// of 3,000 vertices and half its own (a stock face is about 2,400), hair 0.85, beard 0.7, fingers 0.5, eyelids and
// eyes nothing: the blink and the look stay), the TTT2 skeleton's elbows, knees, shoulders, hips, wrists, ankles,
// waist and neck bent for the folds' rule. And a bound in mm, both ways: no point removed lies more than 1 mm from
// the triangles that stand for it, and no changed triangle more than 1 mm from its own polygon's first surface
// (decimate.c's surface rule), at rest and in two test poses in which every bone turns (the joints by their own
// angles, every other bone 45 degrees: a cloth or hair chain lies flat at rest, and the first round 3 took half of
// Master Raven's ribbon rows, which then could not bend), and no texture sliding along the surface by more than
// 1 mm either (an alpha-tested hair card's strands are its texture: Clive's fringe moved over his eye in the
// intro's close-up), so a reduced model keeps its shape and its look where the budget cannot be reached; no rule
// is relaxed to reach it (round 2 relaxed four of them: Tekken 8 fighters became "skeletons", their skin crushed to
// boxes, cloth shrunk to holes, triangles turned into spikes). A collapse keeps a vertex as it is (position,
// normals, UVs, colour, skin): every vertex written is one of the file's own. A 2P colour layer (a polygon 1 mm off
// another's surface: model.py's LAYER_OFFSET) follows its polygon: the triangles it covers keep the layer's own
// vertices as wedges of their own, so its border stays a seam and it is rebuilt over the same triangles.
//
// Nothing of the gameplay changes: bones, animations, moves, hit lines and hurt spheres come from the skeleton
// and the moveset, which stay as they are; only how many vertices draw a mesh.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace cafe::title::fighter_detail {

namespace fs = std::filesystem;

// The drawn vertices (2P colour layers' included) a reduced body is brought towards: about a stock fighter's
// (measured as the stream-out of Practice mirror matches: Kuma 7.9k, Law 9.2k, Asuka 12.0k, Devil Jin 13.8k, Jack-6
// 14.8k, Yoshimitsu 15.4k), as far as the 1 mm bound lets it (which stops every added fighter first: Miary Zo 48.2k
// -> 47.1k, Kazumi 24.8k -> 22.9k). Its summons hidden at rest are not counted (they are reduced at the same rate);
// a body with no more than this is left as it is (Gon: 3.9k).
inline constexpr size_t kBudget = 13000;

struct Options {
    size_t budget = kBudget;
    // Bones (indices in the body's skeleton) whose meshes are out only while summoned: a polygon skinned to them
    // and their children alone is not counted in the budget (summon_bones).
    std::vector<int> summon_bones;
};

// The summons' bones of a pack (its character.ini `weapons` with a summon number not in `rest_summons`), as indices
// in the skeleton `bon`.
std::vector<int> summon_bones(const fs::path& pack, const std::vector<uint8_t>& bon);

// The files a body's default costume draws, by their path in the pack: `<body>.nud`, and for the pack's own code
// parts/model/900.nud and 901.nud where they are.
std::vector<std::string> drawn_files(const fs::path& pack, const std::string& body, bool own);

// NUD files in, the same files with fewer vertices out ({path: bytes}); `bon` the body's skeleton (BONE). Empty
// when nothing was reduced (too few vertices, a file this does not read); `log` says what was done.
std::map<std::string, std::vector<uint8_t>> reduce(const std::map<std::string, std::vector<uint8_t>>& files,
                                                   const std::vector<uint8_t>& bon, const std::string& body,
                                                   const Options& options, std::string* log);

// One of a body's drawn files reduced: from the cache ($XDG_CACHE_HOME/ttt2/fighters, a folder per body named by
// its files' names, sizes and times), or made with the body's other drawn files and kept there; nullopt when it is
// left as it is. Thread-safe; a body is made once.
std::optional<std::vector<uint8_t>> reduced_file(const fs::path& pack, const std::string& body, bool own,
                                                 const std::string& name);

// The bodies' reductions made in a thread of low priority, in order (the cache's are only looked up), so that
// the first match with a fighter need not wait for its own. `first` runs in that thread before them.
struct Body {
    fs::path pack;
    std::string body;
    bool own = true;
};
void prepare_in_background(std::vector<Body> bodies, std::function<void()> first = {});

// Whether added fighters are drawn reduced: the player's choice (display.ini fighter_detail, TTT2_FIGHTER_DETAIL) as
// it was at the start, then at the last take_choice. Any thread.
bool on();
// Whether they are drawn from their improved models (title/improved_models.h): the player's choice at the start, for as
// long as the game runs, since the archives' index has the size of every file from then on, and the title's graphics
// heap its own. Any thread.
bool improved();
// on() goes by the player's choice as it is now (host::display::chosen()). -> whether that changed it. A choice to or
// from the improved models changes nothing until the next start: a game started with them keeps them, one started
// without them keeps what it draws. (The models follow with title/roster.h's fighter_detail_settings, which calls this.)
bool take_choice();

// `ttt2 --reduce-fighters PACKS [OUT]`: every pack's bodies reduced (not cached), what was done and how long it took
// said; with OUT, the files written to OUT/<code>/<path> (checks and timings; the game does it as it needs them).
int command_line(int argc, char** argv);

} // namespace cafe::title::fighter_detail
