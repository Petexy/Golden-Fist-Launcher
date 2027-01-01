#pragma once

// The colours CUSTOMIZE mode offers for an added fighter's own outfit. Pure functions over made-up data in
// tests/customize_colours_test.cpp; the hooks are in title/roster.cpp.
//
// A colour number is s << 11 | (row - 1) << 6 | (column - 1) of the title's colour grid (32 rows x 64 columns x 3
// colours, RGB f32 big-endian; a cell's first colour counts): the cell's colour with its HSV saturation times
// (s + 1) / 10 (sub_06321C7C). The mode's picker, its swatches and a record know colours by these numbers only, and an
// added fighter's own colours are none of them: the nearest one stands for each (244 colours of 24 fighters: 1.9 in CIE
// Lab off in the middle, 3.9 at 90 %, 8.8 at most), and where a record holds it the fighter's own colour is drawn.
//
// What a piece of the usual outfit can be recoloured in: the item's constructor (sub_02627B84) gives an item whose
// name says "default" the rows of a table in the program (362 x {u8 fighter, register, column, row, s} at 0x10862FB0)
// that are the list's fighter's and whose register the item's kind has: 31-35 head, 36-50 the three head accessories,
// 51-65 upper body, 66-80 lower body, 81-95 what is worn over them. An item has room for seven, which the constructor
// does not look at.

#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <vector>

namespace cafe::title::customize_colours {

constexpr uint32_t kRows = 32, kColumns = 64, kCellBytes = 36, kSteps = 10;
constexpr size_t kGridBytes = size_t{kRows} * kColumns * kCellBytes;
constexpr size_t kTableRows = 362, kRowBytes = 5;
constexpr uint32_t kItemColours = 7;
constexpr uint8_t kNobody = 0xFF;
struct Registers {
    uint32_t first, last;
};
constexpr Registers kItemRegisters[] = {{31, 35}, {36, 40}, {41, 45}, {46, 50}, {51, 65},
                                        {66, 80}, {81, 85}, {86, 90}, {91, 95}};

// The first colour of cell `cell` of a grid.
inline std::array<float, 3> cell_colour(const uint8_t* grid, uint32_t cell) {
    std::array<float, 3> out;
    for (uint32_t c = 0; c < 3; ++c) {
        const uint8_t* p = grid + size_t{kCellBytes} * cell + 4 * c;
        out[c] = std::bit_cast<float>(uint32_t{p[0]} << 24 | uint32_t{p[1]} << 16 | uint32_t{p[2]} << 8 | p[3]);
    }
    return out;
}

// The colour number nearest to `colour` (over 1 counts as 1: a cloth's texture may be darker than its colour).
inline uint32_t nearest_number(const uint8_t* grid, std::array<float, 3> colour) {
    for (float& c : colour) c = c < 0.0f ? 0.0f : c > 1.0f ? 1.0f : c;
    float least = std::numeric_limits<float>::max();
    uint32_t number = 0;
    for (uint32_t cell = 0; cell < kRows * kColumns; ++cell) {
        const auto own = cell_colour(grid, cell);
        const float value = own[0] > own[1] ? (own[0] > own[2] ? own[0] : own[2]) : own[1] > own[2] ? own[1] : own[2];
        for (uint32_t s = 0; s < kSteps; ++s) {
            const float share = static_cast<float>(s + 1) / kSteps;
            float away = 0.0f;
            for (uint32_t c = 0; c < 3; ++c) {
                const float d = value - share * (value - own[c]) - colour[c];
                away += d * d;
            }
            if (away < least) {
                least = away;
                number = s << 11 | cell;
            }
        }
    }
    return number;
}

// The program's table (kTableRows rows) with `colours` (register: number) as the rows of `fighter` in place of the
// table's own, at most kItemColours of a kind of item; the other rows are not of it, and not all there any more.
inline std::vector<uint8_t> with_defaults(std::vector<uint8_t> table, uint8_t fighter,
                                          const std::map<uint32_t, uint32_t>& colours) {
    for (size_t at = 0; at + kRowBytes <= table.size(); at += kRowBytes) {
        if (table[at] == fighter) table[at] = kNobody;
    }
    size_t at = 0;
    for (const auto [first, last] : kItemRegisters) {
        uint32_t n = 0;
        for (auto it = colours.lower_bound(first); it != colours.end() && it->first <= last; ++it) {
            if (n++ == kItemColours || at + kRowBytes > table.size()) break;
            const uint32_t number = it->second;
            const uint8_t row[kRowBytes] = {fighter, static_cast<uint8_t>(it->first),
                                            static_cast<uint8_t>((number & 63) + 1),
                                            static_cast<uint8_t>((number >> 6 & 31) + 1),
                                            static_cast<uint8_t>(number >> 11)};
            std::memcpy(&table[at], row, kRowBytes);
            at += kRowBytes;
        }
    }
    return table;
}

} // namespace cafe::title::customize_colours
