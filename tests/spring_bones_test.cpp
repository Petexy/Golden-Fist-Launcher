// A fighter's springs with any number of swinging bones (title/spring_bones.h): made-up spring files.
#include "title/spring_bones.h"
#include <cassert>
#include <cstdint>
#include <tuple>
#include <vector>
using namespace cafe::title::spring_bones;
using File = std::vector<std::tuple<uint32_t, uint32_t, uint32_t>>; // (the bone's number, capsules, ties) an entry

static Widest with(Widest w, const File& f) {
    return widest(w, static_cast<uint32_t>(f.size()), [&](uint32_t i) { return f[i]; });
}

int main() {
    // The title's own count: right up to 251 bones, 256 too few from 252 on.
    const auto title = [](uint32_t bones) { return (bones + 4) & 0xFCu; };
    for (uint32_t bones = 1; bones <= kTitleMost; ++bones) assert(tables(bones, 0, {}).bones == title(bones) * kBone + kHead);
    assert(title(kTitleMost + 1) == 0 && tables(kTitleMost + 1, 0, {}).bones == 256 * kBone + kHead);
    // Room for every bone's record, and for its row of the last two tables, whatever the number.
    for (uint32_t bones = 1; bones < 2000; ++bones) {
        const auto t = tables(bones, 384 * 9 + 16, {7, 3});
        assert(t.bones >= bones * kBone + kHead && t.touched >= bones * 7 * kTouched && t.tied >= bones * 3 * kTied);
        assert(t.bones % 16 == 0 && t.size() == t.bones + t.capsules + t.touched + t.tied);
        assert(t.capsules == 384 * 9 + 16);
    }

    // The widest bone over all files, not their sum; no less than the title keeps for one.
    Widest w = with({}, {});
    assert(w.touched == 1 && w.tied == 6);
    w = with(w, {{400, 4, 1}, {401, 7, 2}, {402, 0, 0}});
    w = with(w, {{400, 6, 8}, {500, 1, 0}});
    assert(w.touched == 7 && w.tied == 8);
    // Two entries of one bone share its room.
    w = with(w, {{600, 5, 5}, {601, 1, 1}, {600, 4, 6}});
    assert(w.touched == 9 && w.tied == 11);
    // Four fighters of 600 bones are a small part of the 40 MiB the resource manager has at the least.
    assert(4 * uint64_t{tables(600, 384 * 64, {16, 8}).size()} < uint64_t{2} << 20);
    return 0;
}
