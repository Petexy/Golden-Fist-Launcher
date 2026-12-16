#pragma once

// Android's performance hints for the renderer's frames (ADPF), and what the
// statistics say about the GPU's clock and the phone's heat.
//
// A phone's system sets the CPU's and the GPU's clocks from how busy they
// were; a game can also tell it how long each frame's work took against the
// time it has (a hint session: Android 13, the GPU's part from Android 15),
// so that the system raises them before frames come late. Phones without it
// answer no session, and nothing changes there.
//
// All on the renderer's own thread (the command processor's), once a frame.

#include <cstdint>
#include <string>

namespace cafe::android {

// A title frame's work done: when it started (CLOCK_MONOTONIC), the
// renderer's thread's CPU time in it, the GPU's time for it (0: not
// measured) and the time a frame has. The first call opens the session.
void frame_done(int64_t start_ns, int64_t cpu_ns, int64_t gpu_ns, int64_t target_ns);

// The GPU's clock now (Adreno's kgsl), for the statistics; read every 15th
// call.
void sample_gpu_clock();

// The statistics' lines since the last call ("" when there is nothing to
// say): the GPU's clock and its ceiling, the heat's headroom, the session.
std::string statistics();

} // namespace cafe::android
