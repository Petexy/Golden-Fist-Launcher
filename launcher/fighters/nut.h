#pragma once

// TTT2's NUT texture containers ("NTP3"), read and written as tools/characters/ttt2char/ttt2/nut.py does, byte for
// byte; and a new BC3 texture of one level from an RGBA picture (nut.make_texture(picture, gidx, fmt=2, mips=1)).

#include "image.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fighters::nut {

struct Texture {
    int fmt = 2, w = 0, h = 0;
    std::vector<std::string> mips;
    std::optional<uint32_t> gidx;
    // (what read() keeps to write it back as it was)
    uint32_t pal = 0, total_extra = 0;
    uint16_t z0 = 0;
    uint8_t b10 = 0, b12 = 0;
    std::string r18 = std::string(24, '\0');
    std::optional<std::string> ext;
    std::string tail;
};

struct Nut {
    uint16_t version = 0x0100;
    std::vector<Texture> textures;
    std::string trailer;
};

Nut read(const std::string& d);                   // std::runtime_error: not a NUT
std::string write(const Nut& nut);
std::string write(const std::vector<Texture>& textures);
image::Bytes decode(const Texture& t);            // its first level
Texture make_bc3(const image::Bytes& picture, uint32_t gidx);

} // namespace fighters::nut
