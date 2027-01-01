#pragma once
// The registered tag teams with an added fighter in them, kept by the port.
//
// The title keeps the player's ten teams (CUSTOMIZE > REGISTER TAG, PRESET TAG on the character select) in its
// profile, five bytes each: the two members' select ids, their costumes (0-4 a customization slot, 5-9 one of the
// default costumes) and 1 when there is a team. An added fighter's select id depends on the packs that are there, and
// a save with one of them stops an older build, or this one without the pack. So in memory a team holds the real
// ids, and on the disk the title's save has an empty team in its place, while the team itself is in a file of the
// port's, by the packs' CODES: `<save folder>/customize/tag_teams.txt`, a line per team:
//   <team 1-10> <member> <costume> <outfit> <member> <costume> <outfit>
// member: a pack's code, or #<select id> for one of the title's fighters. costume: the title's number. outfit: the
// code of an added fighter's outfit, or - .
#include "title/customize_store.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace cafe::title::tag_teams {
constexpr uint32_t kTeams = 10, kTeamSize = 5, kSlots = 5, kFirstCostume = 5;
constexpr uint32_t kTitleFighters = 59; // select ids 0-58
using Bytes = std::array<uint8_t, kTeamSize>;
constexpr Bytes kEmpty = {60, 60, 5, 5, 0}; // a team the player never made, as the title writes it

// An added fighter's costume in a team's byte: a slot's number or 5, the first outfit, as for the title's fighters;
// its other outfits (from 1) have the numbers after the title's 0-9.
constexpr uint32_t kFirstOutfit = 10;
constexpr uint8_t costume_of_outfit(uint32_t outfit) {
    return static_cast<uint8_t>(outfit == 0 ? kFirstCostume : kFirstOutfit + outfit);
}
constexpr uint32_t outfit_of_costume(uint32_t costume) { return costume > kFirstOutfit ? costume - kFirstOutfit : 0; }

struct Member {
    std::string who;    // a pack's code, or #<select id>
    uint8_t costume = kFirstCostume;
    std::string outfit; // an added fighter's outfit by its code; empty: the only one, or a slot
    bool operator==(const Member&) const = default;
};
struct Team {
    Member members[2];
    bool operator==(const Team&) const = default;
};
using Teams = std::array<std::optional<Team>, kTeams>;

inline std::filesystem::path file_of(const std::filesystem::path& save_root) {
    return save_root / "customize" / "tag_teams.txt";
}

inline bool valid_member(const Member& member) {
    if (!member.outfit.empty() && !customize_store::valid_code(member.outfit)) return false;
    if (member.who.empty() || member.who[0] != '#')
        return customize_store::valid_code(member.who) && (member.costume < kSlots || member.costume == kFirstCostume);
    const std::string number = member.who.substr(1);
    return !number.empty() && number.size() <= 2 && number.find_first_not_of("0123456789") == std::string::npos &&
           std::stoul(number) < kTitleFighters && member.costume < kFirstOutfit;
}

// The teams of a file's text; a line that is not a team is left out.
inline Teams parse(const std::string& text) {
    Teams teams;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        std::istringstream words(line);
        uint32_t row = 0, costume[2] = {};
        Team team;
        if (!(words >> row)) continue;
        for (uint32_t m = 0; m < 2; ++m) {
            words >> team.members[m].who >> costume[m] >> team.members[m].outfit;
            team.members[m].costume = static_cast<uint8_t>(costume[m] < 256 ? costume[m] : 255);
            if (team.members[m].outfit == "-") team.members[m].outfit.clear();
        }
        if (!words || row < 1 || row > kTeams || !valid_member(team.members[0]) || !valid_member(team.members[1]))
            continue;
        teams[row - 1] = team;
    }
    return teams;
}

inline std::string text_of(const Teams& teams) {
    std::ostringstream out;
    for (uint32_t row = 0; row < kTeams; ++row) {
        if (!teams[row]) continue;
        out << row + 1;
        for (const Member& m : teams[row]->members)
            out << ' ' << m.who << ' ' << uint32_t{m.costume} << ' ' << (m.outfit.empty() ? "-" : m.outfit);
        out << '\n';
    }
    return out.str();
}

inline Teams read(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream text;
    if (in) text << in.rdbuf();
    return parse(text.str());
}

// Writes the file whole or not at all: a temporary file beside it, then a rename over it.
inline bool write(const std::filesystem::path& file, const Teams& teams) {
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::filesystem::path temporary = file;
    temporary += ".tmp";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << text_of(teams);
        out.flush();
        if (!out) {
            out.close();
            std::filesystem::remove(temporary, ec);
            return false;
        }
    }
    std::filesystem::rename(temporary, file, ec);
    if (ec) {
        std::filesystem::remove(temporary, ec);
        return false;
    }
    return true;
}

// The two directions, for the title's ten teams at `bytes`. `Fighters` knows the packs of this run:
//   std::optional<Member> member(uint8_t id, uint8_t costume)   an added fighter's, none for any other id
//   std::optional<std::pair<uint8_t, uint8_t>> bytes(const Member&)   its id and costume, none: its pack is not there

// After the title has read its save: the kept teams into the places the save has empty. A team the save has (the
// player made it with a build that knew nothing of the file) stays, and so does a kept team one of whose fighters is
// not there: it is shown again when the pack is back.
template <class Fighters>
uint32_t put_in(const Teams& kept, uint8_t* bytes, const Fighters& fighters) {
    uint32_t count = 0;
    for (uint32_t row = 0; row < kTeams; ++row) {
        uint8_t* team = bytes + kTeamSize * row;
        if (!kept[row] || team[4] != 0) continue;
        std::optional<std::pair<uint8_t, uint8_t>> members[2];
        for (uint32_t m = 0; m < 2; ++m) {
            const Member& member = kept[row]->members[m];
            if (member.who[0] == '#')
                members[m] = {static_cast<uint8_t>(std::stoul(member.who.substr(1))), member.costume};
            else
                members[m] = fighters.bytes(member);
        }
        if (!members[0] || !members[1]) continue;
        for (uint32_t m = 0; m < 2; ++m) {
            team[m] = members[m]->first;
            team[2 + m] = members[m]->second;
        }
        team[4] = 1;
        ++count;
    }
    return count;
}

// As the title writes its save: `bytes` is the save's copy. A team with an added fighter goes to `kept` and is
// emptied in the copy; one of the title's fighters alone takes the place of a kept one; an empty one changes nothing
// (the title has no way to delete a team). True when `kept` has changed.
template <class Fighters>
bool take_out(Teams& kept, uint8_t* bytes, const Fighters& fighters) {
    const Teams before = kept;
    for (uint32_t row = 0; row < kTeams; ++row) {
        uint8_t* team = bytes + kTeamSize * row;
        if (team[4] == 0) continue;
        std::optional<Member> added[2] = {fighters.member(team[0], team[2]), fighters.member(team[1], team[3])};
        if (!added[0] && !added[1]) {
            kept[row].reset();
            continue;
        }
        Team made;
        for (uint32_t m = 0; m < 2; ++m)
            made.members[m] = added[m] ? *added[m] : Member{"#" + std::to_string(team[m]), team[2 + m], {}};
        kept[row] = made;
        for (uint32_t i = 0; i < kTeamSize; ++i) team[i] = kEmpty[i];
    }
    return kept != before;
}

// REGISTER TAG's costume panel has room for ten rows (a number and a label each) and shows four. A longer list, of a
// fighter with many outfits, is kept outside and the panel gets ten rows of it, from `offset` on, such that the
// title's own rules about the first row shown (its two arrows) give the same answer as for the whole list.
constexpr uint32_t kPanelRows = 10, kPanelShown = 4;
constexpr uint32_t panel_offset(uint32_t first, uint32_t count) {
    if (count <= kPanelRows || first < kPanelShown) return 0;
    const uint32_t most = count - kPanelRows, wanted = first - (kPanelShown - 1);
    return wanted < most ? wanted : most;
}
} // namespace cafe::title::tag_teams
