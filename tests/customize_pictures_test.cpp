#include "title/customize_pictures.h"

#include <cstdio>
#include <cstdlib>
#include <vector>

namespace pictures = cafe::title::customize_pictures;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

struct Texture {
    uint32_t number;
    uint8_t width; // (and height)
    std::vector<uint8_t> data;
    uint32_t spare = 0; // bytes of the header before the number
};

void put(std::vector<uint8_t>& d, uint32_t x, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) d.push_back(static_cast<uint8_t>(x >> (8 * i)));
}

// A made-up texture container (the title's layout: title/customize_pictures.h).
std::vector<uint8_t> container(const std::vector<Texture>& textures) {
    std::vector<uint8_t> d = {'N', 'T', 'P', '3', 1, 0};
    put(d, static_cast<uint32_t>(textures.size()), 2);
    d.resize(16);
    for (const Texture& t : textures) {
        const uint32_t header = 0x30 + t.spare + 16;
        put(d, header + static_cast<uint32_t>(t.data.size()), 4);
        put(d, 0, 4);
        put(d, static_cast<uint32_t>(t.data.size()), 4);
        put(d, header, 2);
        put(d, 0, 2);
        d.insert(d.end(), {0, 1, 0, 0, 0, t.width, 0, t.width});
        d.resize(d.size() + 24 + t.spare);
        d.insert(d.end(), {'G', 'I', 'D', 'X'});
        put(d, 16, 4);
        put(d, t.number, 4);
        put(d, 0, 4);
        d.insert(d.end(), t.data.begin(), t.data.end());
    }
    return d;
}

int main() {
    // The list: the usual picture, then the fighter's panels in the title's order of variants.
    check(pictures::panel_at(3, 0) == 0 && pictures::panel_at(3, 1) == 1 && pictures::panel_at(3, 2) == 4 &&
              pictures::panel_at(3, 3) == 2, "the first three panels");
    check(pictures::panel_at(3, 4) == -1 && pictures::panel_at(0, 1) == -1 && pictures::panel_at(8, 9) == -1,
          "past the list's end");
    check(pictures::panel_at(0, 0) == 0, "a fighter without panels has the usual picture");
    for (uint32_t n = 0; n <= pictures::kPanels; ++n) {
        for (uint32_t at = 0; at <= n; ++at) {
            const int32_t variant = pictures::panel_at(n, at);
            check(variant >= 0, "a panel at every place");
            check(pictures::place_of_panel(n, static_cast<uint32_t>(variant)) == static_cast<int32_t>(at),
                  "a panel's place and the panel at that place");
        }
    }
    check(pictures::place_of_panel(3, 5) == -1, "a panel the fighter does not have");

    // The item pictures: a texture replaces the one its number names, headers and sizes stay.
    const auto title = container({{70, 8, {1, 1, 1}}, {71, 8, {2, 2, 2}, 32}, {72, 8, {3, 3, 3}}});
    const auto expected = container({{70, 8, {1, 1, 1}}, {71, 8, {8, 8, 8}, 32}, {72, 8, {9, 9, 9}}});
    const auto own = container({{2, 8, {9, 9, 9}}, {1, 8, {8, 8, 8}}});
    const auto joined = pictures::with_own_pictures(title, own);
    check(joined && *joined == expected, "two pictures in place of the third and the second");
    check(!pictures::with_own_pictures(title, container({{3, 8, {9, 9, 9}}})), "a number past the container's end");
    check(!pictures::with_own_pictures(title, container({{1, 16, {9, 9, 9}}})), "a picture of another size");
    check(!pictures::with_own_pictures(title, container({{1, 8, {9, 9}}})), "a picture of another length");
    check(!pictures::with_own_pictures(title, {}) && !pictures::with_own_pictures({}, own), "no container");
    auto cut = own;
    cut.resize(cut.size() - 1);
    check(!pictures::with_own_pictures(title, cut), "a container cut short");
    std::puts("customize_pictures_test: ok");
    return 0;
}
