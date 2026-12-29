#pragma once

// The GPU side of the port. A command processor thread executes the PM4
// command buffers GX2 submits, in order, against a Latte register file and
// hands draws, clears, copies and scan-outs to a rendering backend. A
// display clock flips finished frames at the TV refresh rate.
//
// Addresses in command buffers are guest (effective) addresses: the title
// never translates them itself, so the runtime has no physical address map.

#include <atomic>
#include <cstdint>

namespace cafe::gpu {

// Starts the command processor and the display clock. Idempotent.
void start();

// ------------------------------------------------------------- submission
// Queues `words` PM4 dwords at guest address `buffer` (big-endian, as GX2
// writes them). Returns the timestamp that retires once the GPU has
// executed them. Timestamps start at 1 and increase by one per submission.
uint64_t submit(uint32_t buffer, uint32_t words);
uint64_t last_submitted_timestamp();
uint64_t retired_timestamp();
// The submission the gpu thread is carrying out and for how long; 0 when it
// waits for commands (what is not retired then is the GPU's). Any thread.
struct AtWork {
    uint64_t timestamp;
    double seconds;
};
AtWork gpu_thread_at_work();
// Says so in the log, once each, when a submission has held the gpu thread
// for ten seconds (the display thread looks at every blank).
void report_slow_submission();
// Blocks the calling guest thread until `timestamp` has retired. Returns
// false if `timeout_ns` passed first.
bool wait_timestamp(uint64_t timestamp, uint64_t timeout_ns);

// The CPU wrote guest memory the GPU may hold a copy of (textures, shaders):
// GX2Invalidate with the CPU flag and DMA engine transfers. Takes effect
// before the next submission executes. Any thread.
void cpu_wrote(uint32_t address, uint32_t size);

// The CPU is about to read guest memory the GPU wrote (DCInvalidateRange):
// matters only where the GPU writes past the CPU's caches
// (vulkan/guest_caches.h). Any thread.
void cpu_reads(uint32_t address, uint32_t size);

// Render targets the title reads with the CPU, beyond those the backend
// copies to guest memory by itself (small ones at the title's size, as the
// stage's exposure): while `bytes` is above 0, colour targets at the
// title's size of up to that many bytes are copied to guest memory after
// the GPU writes them too (title/paint.cpp, while CUSTOMIZE > PAINT is
// open). Any thread.
void set_cpu_read_targets(uint32_t bytes);
uint32_t cpu_read_targets();

// The last token that came with the end of unseen draws (gx2::send_unseen).
uint32_t unseen_through();
// A picture of the select screen whose scene is unseen as a whole, and which is not shown: a fighter as he will stand there,
// so that his shaders are made while his art is still up (title/select_models.cpp). The last token of these whose shaders
// are all there.
constexpr uint32_t kUnseenSelect = 3; // (kHleUnseen's first word; 1 and 2: title/unseen.cpp)
std::atomic<uint32_t>& select_ready();

// The Wii U GamePad's own picture (its touch-screen panels in a fight, at
// the select screens and in CUSTOMIZE's menus) is not drawn: nothing shows
// it. Where the GamePad shows the TV's picture (the main menus, CUSTOMIZE >
// PAINT) that picture is the TV's anyway. set_gamepad_view(true) draws it all the same (title/paint.cpp
// while PAINT is open, where the title takes the touches; TTT2_GAMEPAD_VIEW=1
// always, for captures of it). Any thread.
void set_gamepad_view(bool wanted);
bool gamepad_view();

// The shape of the picture the renderer draws, width over height: 16:9, or
// the screen's when display.ini's `picture` fills a screen that is not
// 16:9 (the title's camera is then widened to it: title/wide_view.cpp).
// Set by the renderer, read on any thread.
void set_picture_aspect(float aspect);
float picture_aspect();

// GPU work the title's own timing is not to see: its clock samples (GX2Sample
// BottomGPUCycle, from two of which a frame it takes the GPU's share of the
// frame and from that its scene's width) stand still for `seconds`, for work
// recorded before the samples that follow. For neural rendering, whose time
// does not get shorter with a narrower scene. The command processor's thread.
void leave_untimed(double seconds);
// Or all of it, from here on until it is put off again: a frame's samples are
// all of one moment, and the title draws its scene as wide as it ever does.
void leave_frames_untimed(bool on);

// An upscaler makes the TV picture (FSR runs, or one of its debugging views
// stands in): the title then keeps the pass that says how the fighters move
// (title/fighter_vectors.cpp). Set by the renderer, read on any thread.
void set_upscaling(bool on);
bool upscaling();

// The title draws its 3D scene on a screen whose 2D layer begins with a
// background over the whole picture (the character select's, with the
// models of title/select_models.cpp): that background goes behind the scene
// (gpu/vulkan/backdrop.cpp). Said for each such frame as the title draws it,
// a frame or two before the renderer does, and good for as many; any thread.
void put_models_before_background();
bool models_before_background();
void models_before_background_swap(); // the renderer's, at each swap

// The fighters' heads of the frame being drawn, for neural rendering's run of
// their own (gpu/vulkan/nr_heads.h): the sphere the title tests hits on a
// head against (title/fighter_heads.cpp), in the world its cameras view.
// They come with the frame's commands (gx2/hooks.h: send_heads), as the
// title makes ready the frame, so that they are of the poses it draws. Only
// sent while the renderer wants them.
struct FighterHead {
    float x = 0, y = 0, z = 0;
    float high = 0, radius = 0; // the sphere's (an upright cylinder's) half height, its radius; 0: no such fighter
};
constexpr uint32_t kFighterHeads = 4;
void want_fighter_heads(bool on); // any thread
bool fighter_heads_wanted();
struct FighterHeads {
    FighterHead head[kFighterHeads];
    uint64_t count = 0; // how many times they came
};
FighterHeads& fighter_heads(); // the command processor's thread

// Whether the picture being drawn is the select screen's while it has fighters as models (title/select_light.cpp): a scene
// that is neither a fight nor an intro. The command processor's thread; it changes with a picture's end.
bool& select_screen();

// The clock the command processor samples for GPU timestamps, in CPU timer
// ticks (so GX2GPUTimeToCPUTime is the identity).
uint64_t clock();

// ---------------------------------------------------------------- display
struct SwapStatus {
    uint32_t swaps;      // swaps the CPU requested
    uint32_t flips;      // frames the display has shown
    uint64_t last_flip;  // system time of the last flip
    uint64_t last_vsync; // system time of the last vertical blank
};
SwapStatus swap_status();
void note_swap_requested();
// The battle frame (os::fight_frame) the title had run when it asked for the
// swap the command processor carries out now (tests: TTT2_CAPTURE_FIGHT).
void set_shown_fight_frame(uint32_t frame);
uint32_t shown_fight_frame();
// Called by the command processor when a swap command executes: the frame
// is complete and waits for the next vertical blank (or flips now with a
// swap interval of 0).
void frame_ready();
void wait_for_vsync();
void wait_for_flip();
// Vertical blanks from the host display (the presentation thread, when the
// display refreshes at a multiple of 60 Hz): the title's frames then keep
// step with the display's refreshes. `count` blanks passed since the last
// call (more than one after a stall). The display's own 59.94 Hz timer
// stands in whenever these stop for two frames; blanks it gave meanwhile
// count against the following calls' (up to four).
void host_vsync(uint32_t count = 1);
// The host's blanks restart without reporting the time they were missing
// (counted anew): the timer's blanks meanwhile stand.
void forget_timer_vsyncs();
// The host's blanks stop (presentation no longer follows the display): the
// timer stands in from its next period.
void host_vsync_stopped();
void set_swap_interval(uint32_t interval);
uint32_t swap_interval();

} // namespace cafe::gpu
