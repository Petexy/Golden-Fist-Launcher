#pragma once

// New words in the lettering of the title's pictures, made from its own
// pictures as the title runs: a word the title shows as a picture (a mode's
// banner, a plate) becomes other words that look drawn by the same hand.
//
// Chrome lettering (the select screen's mode banners, the special modes'
// plates: bright metal letters in a black edge and a soft shadow) is cut
// from the pictures themselves. A picture's letters are found by the word
// it shows (its letters' faces, eroded until they part into that many),
// the new word is set from them, and the black edge and shadow around it
// are drawn again as the original's are: alpha by distance from the faces,
// measured on the picture replaced. Letters no picture has are made from
// others: W from two V, Ż from Z and the dot of a Ü.
//
// Coloured lettering (a fire-coloured title, glowing titles) takes the
// replaced picture's colours by row and by depth inside a letter, and its
// glow by distance, over letter shapes from the chrome pictures or from one
// of the title's fonts.

#include "title/font.h"
#include "title/image.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cafe::title::lettering {

// ------------------------------------------------------------------ layouts

// A part of a texture.
struct Rect {
    uint32_t x = 0, y = 0, width = 0, height = 0;
};

// Where a shape of a 2D layout (a Lumen "LMB" file, big-endian: tags of
// {type, size in words, payload} from 0x40; F007 the atlases {id, name,
// width, height}; F022 a shape {id, 0, bounds, 0, graphics}, followed by
// its F024 graphics {atlas, fill, vertices, indices, then x y u v per
// vertex}) takes its picture from: its atlas (the number of the texture in
// the NTP3 file that goes with the layout) and the part of it its first
// graphic's texture coordinates span. By the shape's id; none if the file
// is not such a layout.
struct ShapePicture {
    uint32_t atlas = 0;
    uint32_t atlas_width = 0, atlas_height = 0;
    Rect rect;
};
std::optional<std::map<uint32_t, ShapePicture>> shape_pictures(const std::vector<uint8_t>& lmb);

// ------------------------------------------------------------------ letters

// A letter cut from a picture: its face and black edge (premultiplied
// RGBA, 0 to 1; nothing elsewhere), which of its pixels are its face, and
// the rows of the capitals' top and bottom of the picture it came from.
struct Glyph {
    uint32_t width = 0, height = 0;
    std::vector<float> rgba;
    std::vector<uint8_t> face;
    int top = 0, bottom = 0;
    int cap() const { return bottom - top; }
};

// The pixels of a chrome picture that are letters' faces: bright and opaque.
std::vector<uint8_t> chrome_faces(const Rgba& picture);

// The letters of a chrome picture showing `count` letters: each face
// pixel's letter, left to right from 1; 0 elsewhere. None when the faces do
// not part into that many.
std::optional<std::vector<uint16_t>> letters_of(const Rgba& picture, size_t count);

class Letters {
public:
    // Adds the letters of `picture`, which shows `text` (in capitals; its
    // spaces are not letters). False (nothing added) when they cannot be
    // told apart.
    bool add(const Rgba& picture, std::u32string_view text);
    // The letter as one whose capitals are `cap` pixels high has it (made
    // from the nearest in size); none if no picture has it. W and Ż are made
    // when no picture has them (Ż's dot `dot_stretch` times as wide).
    std::optional<Glyph> find(char32_t c, double cap, double dot_stretch = 1.0) const;
    bool has(char32_t c) const;
    size_t size() const { return glyphs_.size(); }

private:
    std::optional<Glyph> nearest(char32_t c, double cap) const;
    std::multimap<char32_t, Glyph> glyphs_;
};

// ------------------------------------------------------------------ words

enum class Align { kCentre, kLeft, kRight };

// How the new words were fitted: their letters' height and width, of the
// original's.
struct Fit {
    double scale = 1, condense = 1;
};

// `english` (a chrome picture) with `word` in its letters instead: as high
// as its capitals and on their baseline, condensed to fit (as far as
// `min_condense`, then smaller), aligned to where its letters were. None if
// a letter is missing or the picture has no letters.
std::optional<Rgba> chrome_word(const Rgba& english, std::u32string_view word, const Letters& letters, Align align,
                                Fit* fit = nullptr, double min_condense = 0.7);

// `english` (letters coloured by row, opaque, in a glow) with `word` in the
// shapes of the chrome letters, in its colours. None as chrome_word's.
std::optional<Rgba> coloured_word(const Rgba& english, std::u32string_view word, const Letters& letters,
                                  Fit* fit = nullptr, double min_condense = 0.64);

// A font to draw coloured lines with: one of the title's (its glyphs white
// inside a black edge), its letters slanted by `slant` pixels to the right
// per row above the baseline (drawn upright), `heavier` of its pixels
// heavier all round and `wider` more across (thicker stems, the dot of an i
// kept apart), `closer` pixels closer to each other.
struct LineFont {
    font::Metrics metrics;
    Rgba texture;
    double slant = 0, heavier = 0, wider = 0, closer = 0;
};

// `english` (lines of coloured letters, as coloured_word's) with `lines`
// instead, each on an original line's baseline as high as its capitals,
// aligned to where its letters were. None if the font lacks H or the
// picture has fewer lines.
std::optional<Rgba> coloured_lines(const Rgba& english, const std::vector<std::u32string>& lines, const LineFont& font,
                                   Align align, Fit* fit = nullptr, double min_condense = 0.8);

// The words in two lines, as even as can be, no line ending in a word of one
// letter (Polish puts those on the next line). One line for one word.
std::vector<std::u32string> two_lines(std::u32string_view words);

// ------------------------------------------------------------------ texts

std::u32string utf32(std::string_view utf8);
// Latin letters (with those of Western European languages and Polish) in
// capitals; with only the first a capital.
std::u32string upper(std::u32string_view text);
std::u32string capitalised(std::u32string_view text);
// The letters of a text: its code points but spaces, line breaks and
// markup.
size_t letter_count(std::u32string_view text);

} // namespace cafe::title::lettering
