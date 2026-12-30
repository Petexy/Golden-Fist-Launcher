#pragma once
// The improved models of an added fighter (display.ini `fighter_detail = improved`): a pack may hold, beside each
// body's files, the same files again with more of its own game's sharpness (larger textures, more vertices), in a
// folder `improved/` under the same paths: improved/<code>.nud and .nut, improved/parts/model/900.nud, improved/parts/
// texture/900.nut and 901's, an outfit's improved/<outfit>.nud and .nut and its halves' (904, 905 for the first
// outfit, 908 ..). The importer makes them (ttt2char/improved.py); a pack made before it did has no such folder, and
// its fighter is drawn from the plain files. A file that would be the plain one again is empty there (a Tekken 7
// fighter's models, 5 MB a body: only its textures get better).
//
// A body is taken from one side as a whole. A model finds its textures by their ids in its own texture file, and the
// head's, the upper and the lower body's models meet at seams made for each other: so its improved files are taken only
// when every model and texture file the pack has of it is there improved too.

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace cafe::title::improved_models {

namespace fs = std::filesystem;

inline constexpr const char* kFolder = "improved/";

// The body a pack's file is drawn with, of its own `code` and its `outfits` (as character.ini lists them): the code of
// `<code>.<anything>`; for parts/<kind>/900 and 901, the halves of its default costume, its own, and the outfits' for
// the next numbers, four for each; empty for any other file (another part, a sound bank, a picture), which has no
// improved one.
std::string body_of(const std::string& name, const std::string& code, const std::vector<std::string>& outfits);

// The pack's files to take from its improved/ folder: their path in the pack -> the improved file. An empty one, or one
// that the pack has no plain file of, is left out. `incomplete` gets the bodies with some improved files but not all.
std::map<std::string, fs::path> files(const fs::path& pack, const std::string& code,
                                      const std::vector<std::string>& outfits, std::vector<std::string>* incomplete = nullptr);

} // namespace cafe::title::improved_models
