#include "title/tag_teams.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace teams = cafe::title::tag_teams;
namespace fs = std::filesystem;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

// Two packs, "abc" (one outfit) and "xyz" (three), at the ids given.
struct Fighters {
    std::map<std::string, uint8_t> ids;
    static constexpr const char* kOutfits[3] = {"xya", "xyb", "xyc"};
    std::optional<teams::Member> member(uint8_t id, uint8_t costume) const {
        for (const auto& [code, own] : ids) {
            if (own != id) continue;
            if (costume < teams::kSlots) return teams::Member{code, costume, {}};
            return teams::Member{code, teams::kFirstCostume,
                                 code == "xyz" ? kOutfits[teams::outfit_of_costume(costume)] : ""};
        }
        return std::nullopt;
    }
    std::optional<std::pair<uint8_t, uint8_t>> bytes(const teams::Member& member) const {
        const auto it = ids.find(member.who);
        if (it == ids.end()) return std::nullopt;
        uint8_t costume = member.costume;
        for (uint32_t n = 0; n < 3 && costume >= teams::kFirstCostume; ++n)
            if (member.outfit == kOutfits[n]) costume = teams::costume_of_outfit(n);
        return std::pair{it->second, costume};
    }
};

using Save = std::array<uint8_t, teams::kTeams * teams::kTeamSize>;
Save empty_save() {
    Save save;
    for (uint32_t row = 0; row < teams::kTeams; ++row)
        std::memcpy(&save[row * teams::kTeamSize], teams::kEmpty.data(), teams::kTeamSize);
    return save;
}
void set(Save& save, uint32_t row, const teams::Bytes& team) {
    std::memcpy(&save[row * teams::kTeamSize], team.data(), teams::kTeamSize);
}
bool is(const Save& save, uint32_t row, const teams::Bytes& team) {
    return std::memcmp(&save[row * teams::kTeamSize], team.data(), teams::kTeamSize) == 0;
}

int main() {
    // costumes
    check(teams::costume_of_outfit(0) == 5 && teams::outfit_of_costume(5) == 0, "the first outfit is the title's 5");
    for (uint32_t n = 1; n < 20; ++n) {
        check(teams::costume_of_outfit(n) >= 10, "the others are beyond the title's costumes");
        check(teams::outfit_of_costume(teams::costume_of_outfit(n)) == n, "and come back");
    }
    for (uint32_t costume = 0; costume < 10; ++costume)
        check(teams::outfit_of_costume(costume) == 0, "a costume of the title's is no outfit");

    // a round over the disk, with the packs' places changed in between
    const Fighters before{{{"abc", 64}, {"xyz", 70}}}, after{{{"abc", 91}, {"xyz", 64}}}, fewer{{{"abc", 64}}};
    Save memory = empty_save();
    set(memory, 0, {64, 20, 5, 7, 1});  // added + stock
    set(memory, 3, {3, 4, 0, 5, 1});    // stock alone
    set(memory, 9, {70, 64, 12, 2, 1}); // two added: the third outfit, a slot
    Save disk = memory;
    teams::Teams kept;
    check(teams::take_out(kept, disk.data(), before), "teams with added fighters are kept");
    check(is(disk, 0, teams::kEmpty) && is(disk, 9, teams::kEmpty), "and are not in the title's save");
    check(is(disk, 3, {3, 4, 0, 5, 1}), "a stock team stays in it");
    check(is(memory, 0, {64, 20, 5, 7, 1}), "the profile is not touched");
    for (uint32_t row = 0; row < teams::kTeams; ++row)
        for (uint32_t m = 0; m < 2; ++m) check(disk[row * 5 + m] < 63, "no id of an added fighter on the disk");
    Save again = memory;
    check(!teams::take_out(kept, again.data(), before), "nothing new: no write");

    const fs::path root = fs::temp_directory_path() / ("tag_teams_test_" + std::to_string(std::rand()));
    const fs::path file = teams::file_of(root);
    check(teams::read(file) == teams::Teams{}, "no file: no teams");
    check(teams::write(file, kept) && !fs::exists(file.string() + ".tmp"), "written whole");
    check(teams::read(file) == kept, "read back");

    Save read = disk;
    check(teams::put_in(kept, read.data(), after) == 2, "both put back");
    check(is(read, 0, {91, 20, 5, 7, 1}), "with the id the pack has now");
    check(is(read, 9, {64, 91, 12, 2, 1}), "outfit and slot too");
    check(is(read, 3, {3, 4, 0, 5, 1}), "beside the stock team");

    // a pack that is gone: its team waits, and is not lost by a save
    read = disk;
    check(teams::put_in(kept, read.data(), fewer) == 1 && is(read, 9, teams::kEmpty), "a missing fighter's team waits");
    check(!teams::take_out(kept, read.data(), fewer) && kept[9], "and is kept over a save without it");
    // .. until another team is made in its place
    set(read, 9, {1, 2, 5, 5, 1});
    check(teams::take_out(kept, read.data(), fewer) && !kept[9] && kept[0], "a new stock team replaces it");
    // a team in the title's save goes before a kept one
    Save other = empty_save();
    set(other, 0, {8, 9, 5, 5, 1});
    teams::put_in(kept, other.data(), before);
    check(is(other, 0, {8, 9, 5, 5, 1}), "the save's own team stays");

    // lines that are no teams
    const teams::Teams odd = teams::parse("0 abc 5 - #3 5 -\n11 abc 5 - #3 5 -\n1 ../x 5 - #3 5 -\n2 abc 9 - #3 5 -\n"
                                          "3 #59 5 - abc 5 -\n4 abc 5 -\nhello\n5 abc 5 a/b #3 5 -\n6 #3 300 - abc 5 -\n"
                                          "7 abc 4 - #58 9 -\r\n");
    for (uint32_t row = 0; row < teams::kTeams; ++row) check(odd[row].has_value() == (row == 6), "only the good line");
    fs::remove_all(root);

    // The panel's part of a long list: the row shown first, and whether there is one above or below the four shown,
    // are the same as in the whole list.
    for (uint32_t count = 6; count <= 24; ++count) {
        for (uint32_t first = 0; first + teams::kPanelShown <= count; ++first) {
            const uint32_t offset = teams::panel_offset(first, count);
            const uint32_t there = std::min(count - offset, teams::kPanelRows), at = first - offset;
            check(offset <= first && at + teams::kPanelShown <= there, "the four rows are there");
            check((at > 0) == (first > 0), "the arrow up");
            check((at + teams::kPanelShown < there) == (first + teams::kPanelShown < count), "the arrow down");
        }
    }
    std::puts("tag teams: ok");
}
