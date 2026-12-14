#pragma once

// The fighters the importer knows, as an import from a file needs them: tools/characters/ttt2char/characters' modules
// (generated/definitions.inc, which tools/characters/cpp_tables.py writes from them: the tests check it is current).

#include <string>
#include <string_view>
#include <vector>

namespace fighters {

struct Picture {
    const char* path;           // the object in its game ("" for none); its face: eyes' x, y, eyes-to-chin
    double x, y, chin;
    bool given() const { return path[0] != 0; }
};

struct Definition {
    const char* name;           // the importer's ("kazumi")
    const char* code;           // its pack's ("kzm")
    const char* full_name;      // NAME ("Kazumi Mishima")
    const char* short_name;     // SHORT_NAME ("KAZUMI"): its name on the 2D screens
    const char* donor;
    const char* game;           // "tekken7", "tekken8", "tekken3"
    int revision;               // pack.revision(d): character.ini's revision of a pack made now
    Picture bust, body, select; // ART (select: a Tekken 3 fighter's own framing for the big portrait, or none)
    const char* name_picture;   // ART['name']
    const char* sex;
    bool name_call_join;        // NAME_CALL_JOIN: its name call joined from TTT2's (namecall.made_call)
    // What launcher.py status says of them (status.h):
    long long dlc;              // the Steam app id of the DLC that has them (0: their game's own)
    int outfits;                // len(PRESETS): the outfits adding them can make
    bool own_moveset8;          // MOVESET_SOURCE 'tekken8': a Tekken 8 moveset of their own (importer.converts_tekken8)
    const char* look3ds_game;   // LOOK_3DS['game']: the 3DS game another look of theirs comes from; nullptr: none
};

const std::vector<Definition>& definitions();          // in CHARACTERS' order
const Definition* definition(std::string_view name);   // by the importer's name, or nullptr
const Definition* by_code(std::string_view code);
// fighterfile.display_of: the name without what is in brackets ("Kazumi Mishima").
std::string display_of(const Definition& d);
// pack.source_pictures: the objects of its game whose pictures shared/ is made from (bust, body, name).
std::vector<std::string> source_pictures(const Definition& d);
// pack.source_name: the file in a pack's source/ of an object's picture ('.../CS_CH_L_KZM' -> 'CS_CH_L_KZM.png').
std::string source_name(std::string_view path);
// characters.GAMES: the players' name of a game.
std::string game_name(std::string_view game);

} // namespace fighters
