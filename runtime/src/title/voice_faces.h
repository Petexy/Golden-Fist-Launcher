#pragma once
// The face that comes with a voice a pack adds to its fighter's voice list (character.ini `voice_faces`, beside
// `voice_extra`): `<tone>:<k>`, one for each voice that has a face of its own, e.g. `117:33`. A list entry's word +8
// is 0x4000 | k for voice face k, animation k + 1 of the face animations in the fighter's own moveset, which the
// title starts in the frame it says the voice (sub_07752F08). A voice with none here moves the mouth as the entry it
// is copied from does: the donor's last shout.
#include <charconv>
#include <cstdint>
#include <map>
#include <sstream>
#include <string>
#include <system_error>

namespace cafe::title::voice_faces {
// The title takes the low 12 bits of the word and adds one for the animation. (A number past the fighter's own
// animations is the resting face: sub_05C5CF64.)
constexpr uint32_t kFace = 0x4000, kLast = 0xFFE;

// The voices' faces by tone. What isn't two numbers with a colon between them, or no face the title can name, is left
// out: a pack's file may be older than this, or broken. The first one given for a tone counts.
inline std::map<uint32_t, uint32_t> parse(const std::string& value) {
    std::map<uint32_t, uint32_t> faces;
    std::istringstream items(value);
    for (std::string item; items >> item;) {
        uint32_t tone = 0, face = 0;
        const char* const end = item.data() + item.size();
        const auto first = std::from_chars(item.data(), end, tone);
        if (first.ec != std::errc{} || first.ptr == end || *first.ptr != ':') continue;
        const auto second = std::from_chars(first.ptr + 1, end, face);
        if (second.ec == std::errc{} && second.ptr == end && face <= kLast) faces.emplace(tone, face);
    }
    return faces;
}

// The list entry's word for a tone: its own face, else `copied`, what the entry it is a copy of has.
inline uint32_t word(const std::map<uint32_t, uint32_t>& faces, uint32_t tone, uint32_t copied) {
    const auto it = faces.find(tone);
    return it == faces.end() ? copied : kFace | it->second;
}
} // namespace cafe::title::voice_faces
