#pragma once

// A stage's own fireworks as light sources.
//
// The title draws a burst as a few still meshes, added to the picture, whose
// texture is a long strip that slides past them with the stage's clock: the
// burst opens, falls and goes dark as its part of the strip passes. Nothing
// else times it, so what a burst gives at any moment follows from the clock
// alone. Its mesh also grows and shrinks slowly by a scale wave of the
// stage's placement list, counted in frames.
//
// read() finds the bursts in the stage's own files, in the player's copy of
// the game, and adds up once what each one's meshes show at every sixtieth of
// a second of its strip. at() then looks up one moment: the bursts that burn,
// and nothing between them. No timing, count or limit of our own. read()
// takes seconds: beside the title's own loading, not in a frame.

#include "gpu/stage_files.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace cafe::gpu::fireworks {

using stage::Vec3;
using stage::Wave;
struct Texture;

// One burst as it burns now. Lengths in millimetres, as the stage's.
struct Light {
    uint32_t burst = 0;  // its number in the show: its stored layer
    Vec3 colour{};       // the light it throws on a surface square to it at `from`, in the picture's
                         // brightness (1 = white of the drawn scene) times steradians, times the strength
    Vec3 place{};        // the middle of what glows
    Vec3 direction{};    // from `from` to it, length 1
    float radius = 0;    // how far the glow spreads round its middle (root mean square)
};

// A point of a burst's glow, for tracing its stored layer.
struct Point {
    Vec3 place{};
    float share = 0; // of the burst's light over its whole strip; all the points of a burst: 1
};

// What the title counts its scale waves by: the stage's own frames, from its
// loading on. They go with the clock, slower in a slow replay and not at all
// in a pause, but do not start again when the clock does (after the intro,
// at a new round, for a replay). Fed with every frame drawn.
class StageFrames {
public:
    // `clock`: the stage's, as Show::at takes it; `fight_frame`: the fight's
    // frames so far, over all its rounds (0 before it). A fight that starts
    // again is a new stage, and so is a clock set back before the fight (a
    // menu's scene has a clock too).
    double step(double clock, uint32_t fight_frame);

private:
    // How many frames of the stage come before its clock starts, and before
    // the fight's first frame. While a splash hides the stage no clock is
    // seen: then the fight's count helps.
    static constexpr double kBeforeClock = 110, kBeforeFight = 127;
    double frames_ = 0, clock_ = 0;
    uint32_t fight_frame_ = 0;
    bool started_ = false;
};

class Show {
public:
    // `entries`: the files of one stage as the title's archive holds them,
    // in its order. `from`: where the light is measured (the middle of the
    // fight, at chest height). None if the stage has no fireworks or a file
    // is damaged.
    static std::optional<Show> read(std::span<const std::vector<uint8_t>> entries, const Vec3& from);

    size_t size() const { return bursts_.size(); }
    // Seconds after which a burst's strip starts again.
    double period(size_t burst) const { return bursts_[burst].period; }
    const std::vector<Point>& points(size_t burst) const { return bursts_[burst].points; }

    // The bursts that burn at the stage's clock (seconds: the fourth row's
    // third number of the title's vertex block 8) and after so many of its
    // frames (StageFrames; they only size a burst). `strength` is the stage's
    // one number. A burst below `kDark` of its own peak is out.
    void at(double clock, double stage_frames, float strength, std::vector<Light>& out) const;

    static constexpr float kDark = 0.004f;

private:
    struct Moment {
        Vec3 power{};  // colour x square metres seen from `from_`, unscaled
        Vec3 middle{}; // from the burst's origin, unscaled
        float radius = 0;
    };
    struct Burst {
        double period = 0; // seconds
        Vec3 origin{};
        Wave wave;
        float peak = 0;
        std::vector<Moment> moments; // evenly over the strip, the first again at the end
        std::vector<Point> points;
    };
    static std::optional<Burst> read_burst(std::span<const stage::Part> parts, const stage::Placement& put,
                                           const std::map<uint32_t, Texture>& textures, const Vec3& from);
    std::vector<Burst> bursts_;
    Vec3 from_{};
};

} // namespace cafe::gpu::fireworks
