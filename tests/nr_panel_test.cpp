// Neural rendering's test panel: its steps, its keys, the line it prints (gpu/nr_panel.h).
#include "gpu/nr_panel.h"
#include "gpu/overlay.h"
#include <cassert>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <thread>
using namespace cafe::gpu;
using namespace cafe::gpu::nr_panel;

int main() {
    const auto is = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    // Every number is a slider of twentieths, held at its ends.
    for (const Row row : {kStageStrength, kBody, kIntensity, kTone, kStructure, kSharpness}) {
        assert(slider(row));
        const float highest = row == kBody || row == kSharpness ? 1.0f : 2.0f;
        Values v = kDefaults;
        for (int i = 0; i < 60; ++i) change(v, row, false);
        assert(v[row] == 0);
        for (int i = 1; i <= 7; ++i) change(v, row, true), assert(is(v[row], 0.05f * static_cast<float>(i)));
        for (int i = 0; i < 60; ++i) change(v, row, true);
        assert(is(v[row], highest));
        v[row] = 0.33f; // (from the environment)
        change(v, row, true);
        assert(is(v[row], 0.35f));
        v[row] = 0.33f;
        change(v, row, false);
        assert(is(v[row], 0.3f));
    }
    // The line.
    Values v = kDefaults;
    assert(settings_of(v).empty());
    v[kHeads] = 0, v[kBody] = 0.7f, v[kStageEvery] = 1;
    assert(settings_of(v) == "HEADS=0 EVERY=1 BODY=0.70 ");
    v = kDefaults;
    v[kLook] = 2;
    assert(settings_of(v) == "STAGE=1 LOOK=daylight ");
    v[kStage] = 0;
    assert(settings_of(v) == "LOOK=daylight ");

    // Nothing before the renderer started it.
    toggle();
    assert(!open() && !ready());
    start(kDefaults, true);
    press(Key::kDown);
    assert(!open() && values() == kDefaults && !overlay::current().panel_quads);
    toggle();
    assert(open() && overlay::current().panel_quads && overlay::current().panel_atlas);
    // Down to the body's darkening, held to the left: one step at once, more after a while, none once let go.
    for (int i = kOn; i < kBody; ++i) press(Key::kDown), release(Key::kDown);
    press(Key::kLeft);
    assert(is(values()[kBody], 0.95f));
    tick();
    assert(is(values()[kBody], 0.95f));
    std::this_thread::sleep_for(std::chrono::milliseconds(400));
    tick();
    assert(is(values()[kBody], 0.90f));
    release(Key::kLeft);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    tick();
    assert(is(values()[kBody], 0.90f));
    // The look takes the stage's run with it, and brings it back.
    press(Key::kDown), press(Key::kRight);
    assert(values()[kLook] == 2 && values()[kStage] == 0);
    press(Key::kRight);
    assert(values()[kLook] == 0 && values()[kStage] == 1);
    // Up past the first row: the reset.
    for (int i = kOn; i <= kLook; ++i) press(Key::kUp);
    press(Key::kRight);
    assert(values() == kDefaults);
    close();
    assert(!open() && !overlay::current().panel_quads);
    // The ray traced light: no row and no key before the run has it, then the first row; its key works with the list closed.
    flip_rays();
    assert(!has_rays() && values()[kRays] == 1);
    start_rays();
    flip_rays();
    assert(has_rays() && values()[kRays] == 0 && settings_of(values()) == "RAYS=0 ");
    start(kDefaults, true); // (the network comes later: the switch stays as it is)
    assert(values()[kRays] == 0);
    toggle();
    press(Key::kRight);
    assert(values()[kRays] == 1);
    press(Key::kDown), press(Key::kRight);
    assert(values()[kOn] == 0 && values()[kRays] == 1);
    close();
    return 0;
}
