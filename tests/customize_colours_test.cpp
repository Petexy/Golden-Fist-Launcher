#include "title/customize_colours.h"

#include <bit>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

namespace colours = cafe::title::customize_colours;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

int main() {
    // A grid of one mid blue, a red in column 5 of row 3 and a white in the last cell.
    std::vector<uint8_t> grid(colours::kGridBytes);
    const auto set = [&](uint32_t cell, std::array<float, 3> colour) {
        for (uint32_t c = 0; c < 3; ++c) {
            const uint32_t bits = std::bit_cast<uint32_t>(colour[c]);
            for (uint32_t b = 0; b < 4; ++b)
                grid[colours::kCellBytes * cell + 4 * c + b] = static_cast<uint8_t>(bits >> (24 - 8 * b));
        }
    };
    for (uint32_t cell = 0; cell < colours::kRows * colours::kColumns; ++cell) set(cell, {0.1f, 0.2f, 0.5f});
    const uint32_t red = 2 * 64 + 4, white = 31 * 64 + 63;
    set(red, {0.8f, 0.0f, 0.0f});
    set(white, {1.0f, 1.0f, 1.0f});
    check(colours::cell_colour(grid.data(), red) == std::array<float, 3>{0.8f, 0.0f, 0.0f}, "a cell's colour");
    check(colours::nearest_number(grid.data(), {0.79f, 0.01f, 0.0f}) == (9u << 11 | red), "a cell's own colour: s 9");
    // (half its saturation: the value stays, the others come half way)
    check(colours::nearest_number(grid.data(), {0.8f, 0.4f, 0.4f}) == (4u << 11 | red), "a paler red: s 4");
    check((colours::nearest_number(grid.data(), {1.8f, 1.5f, 1.2f}) & 0x7FF) == white, "over 1 is 1");

    // The table: fighter 7's rows give way, others past the lent ones stay.
    std::vector<uint8_t> table;
    for (uint32_t i = 0; i < 40; ++i) {
        const uint8_t row[] = {static_cast<uint8_t>(i < 30 ? 1 : i < 35 ? 7 : 9), 51, 1, 2, 3};
        table.insert(table.end(), row, row + 5);
    }
    std::map<uint32_t, uint32_t> own = {{30, 1}, {33, 9u << 11 | red}, {96, 1}};
    for (uint32_t reg = 51; reg <= 60; ++reg) own[reg] = reg;
    own[66] = white;
    const auto lent = colours::with_defaults(table, 7, own);
    check(lent.size() == table.size(), "the table's size stays");
    std::map<uint32_t, std::vector<uint8_t>> rows;
    for (size_t at = 0; at < lent.size(); at += 5) {
        if (lent[at] == 7) rows[lent[at + 1]] = {lent.begin() + at + 2, lent.begin() + at + 5};
    }
    check(rows.size() == 1 + colours::kItemColours + 1, "one of the head, seven of the upper body, one of the lower");
    check(rows.count(57) && !rows.count(58) && !rows.count(30) && !rows.count(96), "an item has room for seven");
    check(rows[33] == std::vector<uint8_t>{5, 3, 9} && rows[66] == std::vector<uint8_t>{64, 32, 0},
          "a number as column, row and step, from 1");
    check(lent[5 * 36] == 9 && lent[5 * 32] == colours::kNobody, "the others' rows stay, the fighter's own are gone");
    check(colours::with_defaults(table, 7, {}).at(5 * 32) == colours::kNobody, "no colours: no rows");
    std::puts("ok");
    return 0;
}
