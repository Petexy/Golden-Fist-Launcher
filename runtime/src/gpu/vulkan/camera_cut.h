// Whether the picture jumped to another view between two frames (upscale_motion.cpp):
// what was there before the jump is no history of what is there now.
// (Apart from the renderer so that a test can name each case.)
#pragma once

#include <cmath>

namespace cafe::gpu::vk {

// The camera's step from one frame to the next.
struct CameraStep {
    double move[3] = {}; // world units (cm)
    double turn = 0;     // degrees (the camera's, or the stage's under it if that is more)
    double zoom = 0;     // the change of the projection's scale over what it was
    bool known = false;

    double distance() const { return std::sqrt(move[0] * move[0] + move[1] * move[1] + move[2] * move[2]); }
};

// A step longer than this, turned or zoomed further, may be a cut. In a fight
// the camera moves up to about 20 units a frame and turns up to about 4
// degrees. But it flies through intros and the menus' stadium with 150 to 400
// units a frame, some of the flights jerky, and now and then with up to 1000.
inline constexpr double kCutMove = 150, kCutTurn = 20, kCutZoom = 0.2;
// A step up to this length that hardly turns is no cut, whatever came before:
// a cut to another view (1000 units and more, seen) also turns, or goes
// further, and this near most of the picture is still there.
inline constexpr double kFlightMove = 500, kFlightTurn = 5;

// `last`: the step before it, from the frame before that one. A longer
// flight's steps go on from one frame to the next, somewhat longer or shorter;
// a cut is like neither the step before it nor the one after. The first step
// of such a flight, right after a cut, counts as one more cut: its history is
// a single picture.
inline bool camera_cut(const CameraStep& last, const CameraStep& now) {
    if (now.turn > kCutTurn || now.zoom > kCutZoom) return true;
    const double length = now.distance();
    if (length <= kCutMove || (length <= kFlightMove && now.turn <= kFlightTurn)) return false;
    if (!last.known) return true;
    CameraStep change;
    for (int i = 0; i < 3; ++i) change.move[i] = now.move[i] - last.move[i];
    return change.distance() > 0.4 * std::fmin(length, last.distance());
}

} // namespace cafe::gpu::vk
