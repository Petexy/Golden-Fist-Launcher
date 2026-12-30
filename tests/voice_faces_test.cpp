// character.ini `voice_faces`: which face an added voice brings, and that nonsense in a pack's file changes nothing.
#include "title/voice_faces.h"

#include <cstdio>

using namespace cafe::title;

namespace {
int g_failures = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), ++g_failures;
}
} // namespace

int main() {
    constexpr uint32_t kCopied = 0x400A; // the donor's last shout's
    const auto faces = voice_faces::parse("117:33 118:34");
    check(faces.size() == 2, "both are read");
    check(voice_faces::word(faces, 117, kCopied) == 0x4021 && voice_faces::word(faces, 118, kCopied) == 0x4022,
          "a voice brings its own face");
    check(voice_faces::word(faces, 116, kCopied) == kCopied, "another voice keeps the face it was copied with");
    check(voice_faces::word(voice_faces::parse("5:0"), 5, kCopied) == 0x4000, "the first face of all");

    check(voice_faces::parse("").empty() && voice_faces::parse("  ").empty(), "nothing given");
    for (const char* broken : {"117", ":", "117:", ":33", "a:b", "117:b", "117:33x", "0x75:33", "-1:3", "1:-3", "117 :33",
                              "117:33:1", "1:4095", "1:16417", "1:99999999999", "99999999999:1", "1.5:3"})
        check(voice_faces::parse(broken).empty(), broken);
    const auto mixed = voice_faces::parse("nonsense 117:33 118: 119:9999\t120:2 117:40");
    check(mixed.size() == 2 && mixed.at(117) == 33 && mixed.at(120) == 2, "what is right counts, the first of a tone");
    check(voice_faces::parse("1:4094").at(1) == 0xFFE, "the last face the title can name");

    if (g_failures == 0) std::printf("ok\n");
    return g_failures != 0;
}
