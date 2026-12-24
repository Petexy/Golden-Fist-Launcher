// When the upscaler's and the generated frames' history starts again (gpu/vulkan/camera_cut.h).
#include "gpu/vulkan/camera_cut.h"
#include <cassert>
using namespace cafe::gpu::vk;

int main() {
    const auto step = [](double x, double y, double z, double turn = 0, double zoom = 0) {
        return CameraStep{{x, y, z}, turn, zoom, true};
    };
    const CameraStep none, still = step(0, 0, 0);

    // A fight's camera, and one starting to move.
    assert(!camera_cut(still, still));
    assert(!camera_cut(none, step(20, 0, 5, 4)));
    assert(!camera_cut(still, step(100, 0, 0)));

    // A jerky flight (from an intro): each step unlike the one before.
    assert(!camera_cut(step(-71, -46, -70), step(314, -50, -75)));
    assert(!camera_cut(step(-22, -40, -25), step(-262, -26, 124, 1)));
    assert(!camera_cut(none, step(204, 0, 0, 1.4)));

    // A flight that gets faster than any fight's camera, turning as it goes, and slows down again.
    double length = 100;
    CameraStep last = step(length, 0, 0, 1);
    for (int i = 1; i < 60; ++i) {
        length += i < 30 ? 30 : -30;
        const double a = i * 0.05;
        const CameraStep now = step(length * std::cos(a), 0, length * std::sin(a), 8);
        assert(!camera_cut(last, now));
        last = now;
    }

    // Cuts: from a standing camera, within a flight, back the way it came, by the turn or the zoom alone.
    assert(camera_cut(still, step(160, 0, 0, 10)));
    assert(camera_cut(still, step(600, 0, 0)));
    assert(camera_cut(still, step(4000, 100, 2000)));
    assert(camera_cut(step(240, 0, 0), step(982, 0, 0)));
    assert(camera_cut(step(700, 0, 0), step(-700, 0, 0)));
    assert(camera_cut(step(10, 0, 0), step(10, 0, 0, 25)));
    assert(camera_cut(step(10, 0, 0), step(10, 0, 0, 0, 0.3)));

    // A hit's camera, near the fighters from one frame to the next (the title's blur is left out over it), and
    // the steps of a side step and of a fall from a balcony, which keep theirs.
    assert(camera_cut(still, step(1221, 0, 0, 6.2)));
    assert(camera_cut(still, step(573, 0, 0, 1.5)));
    assert(!camera_cut(step(121, 0, 0, 1.6), step(134, 0, 0, 1.8)));
    assert(!camera_cut(step(152, 0, 0, 0.3), step(154, 0, 0, 0.3)));

    // A flight at full speed right after a cut: one more cut, then it goes on.
    assert(camera_cut(step(12678, 0, 0), step(900, 0, 0)));
    assert(!camera_cut(step(900, 0, 0), step(950, 0, 0)));
    assert(camera_cut(none, step(900, 0, 0)));
    return 0;
}
