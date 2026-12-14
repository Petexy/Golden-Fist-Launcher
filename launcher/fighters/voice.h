#pragma once

// The select screen's announcer bank with the added fighters' name calls, as tools/characters/ttt2char/convert/
// voice.py's name_call makes it: TTT2's sound banks (ttt2/nus3bank.py), their audio as IDSP (DSP ADPCM, ttt2/dsp.py)
// or WAVE, a pack's name_call.wav resampled to the donor's tones' rate (voice._resample: np.interp, as numpy
// computes it).

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace fighters::voice {

inline constexpr const char* kSelectBank = "se_Slt_StartChar.nus3bank";

struct Clip {                                   // (name, rate, int16 [channels][samples])
    int rate = 0;
    std::vector<std::vector<int16_t>> channels;
};

// A 16-bit PCM WAVE file's samples (Python's wave module); none when it is not one.
std::optional<Clip> read_wave(const std::string& data);
std::string wave(const std::vector<std::vector<int16_t>>& channels, int rate);
std::string idsp(const std::vector<std::vector<int16_t>>& channels, int rate);

// voice.name_call: `bank` with the fighter's call (a copy of the donor's link tone and its tones), or none (no
// link tone of the donor). std::runtime_error: a bank that cannot be read.
std::optional<std::string> name_call(const Clip& clip, const std::string& bank, const std::string& donor,
                                     const std::string& code);

// (tests) dsp.coefficients and dsp.encode
std::vector<std::pair<int, int>> coefficients(const std::vector<int16_t>& x);
std::string encode(const std::vector<int16_t>& x, const std::vector<std::pair<int, int>>& coefs);
std::vector<std::vector<int16_t>> resample(const std::vector<std::vector<int16_t>>& a, int rate, int to);

} // namespace fighters::voice
