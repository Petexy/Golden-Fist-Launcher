#pragma once

// The pictures CUSTOMIZE mode shows of an added fighter's own things: its character panels and its own outfit's
// pieces in the item lists. Pure functions over made-up data in tests/customize_pictures_test.cpp; the hooks are in
// title/roster.cpp.
//
// Character panels: the portraits of the loading and VS screens a player can choose for a customized fighter (the
// record keeps the number at +3264; 0: the usual picture with the red or blue frame). A title's fighter has three
// to six more, each a picture of another artist in a green frame: numbers ("variants") 1 to 8, whose texture keys
// are in five tables of {a, b} by UI position (sub_02391D40 loads them for the list, sub_06F033B0 picks the chosen
// one for the loading screen), listed in the order of the table at 0x1007128C. An added fighter's come from its own
// game (tools/characters art.py panel_files: `art/panel_1.nut` .. `art/panel_8.nut`, in the order they are listed).
//
// Item pictures: one texture container per title's fighter (a 128 x 128 picture per item; key table by select id at
// 0x10046124), found by the item's label. An added fighter is offered the items of one of the title's fighters,
// whose own outfit's pieces stand for its own: `art/items.nut` holds the added fighter's pictures of those, each
// with the number (GIDX) of the picture it stands in for.

#include <cstdint>
#include <cstring>
#include <iterator>
#include <optional>
#include <vector>

namespace cafe::title::customize_pictures {

constexpr uint32_t kPanels = 8; // besides the usual picture
struct PanelPlace {
    uint32_t variant; // the number a record keeps
    uint32_t key;     // the texture's key for UI position 0
};
// The places in the order the list shows them.
constexpr PanelPlace kPanelPlaces[kPanels] = {
    {1, 0x105293B4}, {4, 0x105293B8}, {2, 0x105291DC}, {5, 0x105291E0},
    {3, 0x1052958C}, {6, 0x10529590}, {7, 0x10529764}, {8, 0x10529768},
};

// The list of a fighter with `panels` panels of its own has the usual picture first. The variant at place `at`
// of it, or -1 past its end (as sub_0267ECD0 answers for a title's fighter).
constexpr int32_t panel_at(uint32_t panels, uint32_t at) {
    if (at == 0) return 0;
    return at <= panels && at <= kPanels ? static_cast<int32_t>(kPanelPlaces[at - 1].variant) : -1;
}

// The place of a variant in that list, or -1 (sub_0267EDD0).
constexpr int32_t place_of_panel(uint32_t panels, uint32_t variant) {
    if (variant == 0) return 0;
    for (uint32_t i = 0; i < kPanels && i < panels; ++i) {
        if (kPanelPlaces[i].variant == variant) return static_cast<int32_t>(i + 1);
    }
    return -1;
}

// A texture container ("NTP3", u16 count at 6, from 16 on the textures: u32 total size, u32, u32 data size, u16
// header size, .. u8 levels at 17, u8 format at 19, u16 width and height at 20, "GIDX", u32, u32 number in the header)
// with the pictures of `own` in place of those their numbers name; none if one does not fit there. The headers stay
// the container's, so its size does too.
inline std::optional<std::vector<uint8_t>> with_own_pictures(std::vector<uint8_t> container,
                                                             const std::vector<uint8_t>& own) {
    const auto be16 = [](const std::vector<uint8_t>& d, size_t at) { return uint32_t{d[at]} << 8 | d[at + 1]; };
    const auto be32 = [&](const std::vector<uint8_t>& d, size_t at) { return be16(d, at) << 16 | be16(d, at + 2); };
    // where each texture starts; empty if the bytes are no container
    const auto textures = [&](const std::vector<uint8_t>& d) {
        std::vector<size_t> at;
        if (d.size() < 16 || std::memcmp(d.data(), "NTP3", 4) != 0) return at;
        size_t p = 16;
        for (uint32_t i = 0, n = be16(d, 6); i < n; ++i) {
            if (p + 24 > d.size()) return std::vector<size_t>{};
            const size_t total = be32(d, p), data = be32(d, p + 8), header = be16(d, p + 12);
            if (header < 24 || total < header || data > total - header || total > d.size() - p) {
                return std::vector<size_t>{};
            }
            at.push_back(p);
            p += total;
        }
        return at;
    };
    const auto theirs = textures(container), ours = textures(own);
    if (theirs.empty() || ours.empty()) return std::nullopt;
    for (const size_t from : ours) {
        const size_t header = be16(own, from + 12), size = be32(own, from + 8);
        std::optional<uint32_t> number;
        for (size_t at = from + 24; at + 12 <= from + header && !number; at += 4) {
            if (std::memcmp(&own[at], "GIDX", 4) == 0) number = be32(own, at + 8);
        }
        if (!number || *number >= theirs.size()) return std::nullopt;
        const size_t to = theirs[*number];
        // (data size; levels, format; width, height)
        if (be32(container, to + 8) != size || std::memcmp(&container[to + 16], &own[from + 16], 8) != 0) {
            return std::nullopt;
        }
        std::memcpy(&container[to + be16(container, to + 12)], &own[from + header], size);
    }
    return container;
}

} // namespace cafe::title::customize_pictures
