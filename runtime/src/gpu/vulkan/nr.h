#pragma once

// Neural rendering, DLSS 5's (display.ini's dlss5; computers with a Radeon
// RX 9000 only): a plugin runs a network over the 3D picture of each frame,
// before the 2D layer (the HUD, the menus) is drawn over it. nr_plugin.h is
// the plugin's interface, plugins/nr the plugin, gpu/dlss5.h where the
// player's comes from and what is checked before it is loaded. Nothing of
// the network is in the game. When anything is missing or fails, at the start
// or in play, the game goes on without it, after one line saying why.
//
// Where it runs (upscale.cpp says how a frame of a 3D scene goes, and which
// draws are the scene's): on the scene's own picture before the title's post
// effects (motion blur, depth of field and glow, the composite's grading),
// which then work on the network's picture. In place on the colour target
// most of the frame's scene draws went into, at the first draw after them
// that samples it and is not one of the scene's (the motion blur's first
// pass in a fight; whichever post draw reads it first in a frame without
// one), before that draw's textures are bound, so a copy made for it is of
// the network's picture. Effects the title draws into the scene after its
// motion blur (a stage's mist and particles) come after the network too;
// the 10 s report counts them. A frame in which no draw read the scene's
// picture gets the network later, and so does every frame with
// TTT2_NR_AT=final: on the finished picture (the composite), right before
// the title's one quad that stretches it into the TV image. Once a frame,
// only in a frame that drew a scene, never in a replay (extra frames drawn
// again, Practice's view from above), and never twice on the same picture: a
// picture the title keeps showing without drawing it again (the pause
// menu's) keeps the network's result.
//
// With an upscaler (upscale.cpp) both places come before it: the network
// works on the picture at the render size, FSR upscales its answer. The
// scene is jittered then, the network's picture and history with it: its
// vectors get the difference of the two frames' jitter (motion_offset).
//
// Motion vectors and depth: the upscaler's (upscale_motion.cpp), made once a
// frame for whoever asks first; without an upscaler for the network alone.
// No history (frame.reset) across a cut (camera_cut.h), a change of the
// picture's size or place, or a frame it did not run in. The title's
// velocity pass is kept while the GPU is slow (title/fighter_vectors.cpp).
//
// The fighters' heads get a second run, enlarged in a picture of their own
// (nr_heads.h and nr_heads.cpp, with its settings: TTT2_NR_HEADS=0 without).
//
// The stage has a run of its own too, in another of the network's
// looks, on the finished picture (nr_scenery.cpp; TTT2_NR_STAGE=0 without).
//
// The frame rate: extra frames drawn again would each need a run and a
// history of their own, so with them chosen the game shows 60 frames a
// second (one line says so). Extra frames FSR generates (extra_frames =
// fsr) are made from the finished pictures and need nothing; where the
// generation rests or fails there are none instead of drawn ones.
//
// The title measures the GPU's time and draws its scene narrower when it is
// short (1280 to 640 pixels, stretched over the picture), which would take
// the fighters' faces from the network and save it nothing: its runs' time
// is left out of what the title sees (gpu::leave_untimed).
//
// The look: the picture's run at 480 rows whatever the scene's size (above
// them it costs more and shows little more), the heads' at 720, the stage's
// at 480 in every second frame, the larger of the two networks. Without an
// upscaler FSR 3 runs at the drawn size (Renderer's constructor): the
// network's answer is enlarged onto the picture, whose edges are what is
// left to smooth.
//
// Where the graphics card is too slow for that, nr_guard.h leaves parts out.
//
// Environment, for tests (each wins over the look):
//   TTT2_NR=1           the plugin and its files as named here, without the player's folder, its checks and the
//                       marker file; TTT2_NR=0: off whatever display.ini says
//   TTT2_NR_PLUGIN      the plugin
//   TTT2_NR_ROOT        the engine root (plugins/nr/tools/build_nr_root.py)
//   TTT2_NR_WEIGHTS     the network's model file; TTT2_NR_SMALL_WEIGHTS: the guard's smaller one
//   TTT2_NR_AT          where: scene (default: the 3D scene, before the title's post effects) or final (its
//                       finished picture)
//   TTT2_NR_ROWS        the picture's network's rows (default 480, never above the picture's)
//   TTT2_NR_INTENSITY   its strength, 0 to 2 (default 1)
//   TTT2_NR_MOTION=0    the network without motion vectors or depth (colour alone)
//   TTT2_NR_GUARD=0     no speed guard
//   TTT2_NR_PANEL=1     the test panel (gpu/nr_panel.h) on F10, the ray traced light's switch too (F9: at once);
//                       without it there is none
//   TTT2_NR_REST=1      loaded, but off until the test panel turns it on
//   TTT2_NR_SPLIT=1     the left half of the picture as it was without the network
//   TTT2_DLSS5_TEST_GPU, _DRIVER, _FAIL, _SLOW, _REFUSE: gpu/vulkan/nr.cpp
// (TTT2_UPSCALE_MV_DUMP and, with an upscaler, TTT2_UPSCALE_MV_DEBUG show the vectors.)
// What the plugin keeps: dlss5::cache_directory().

#include "gpu/vulkan/nr_plugin.h"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cafe::gpu::vk::nr {

// Display.ini's dlss5 (TTT2_DLSS5 over it), or TTT2_NR=1.
bool wanted();
// The player's way, with the folder of gpu/dlss5.h, and not the tests'.
bool players();
// `ttt2 --dlss5-prepare`: before the device is made, the player's way whatever the settings say; why it did not work.
void plugin_for_player();
const std::string& last_reason();
// The smaller network's model file; empty: there is none.
const std::string& small_weights();
// Context::init, once the GPU is chosen, before vkCreateDevice: loads the
// plugin, checks it, its files and the GPU, and has it add the extensions
// and features it needs to `info`. True when it did; false when anything
// was missing (one line logged), `info` possibly touched: the caller makes
// the device from its own copy then.
bool patch_device(VkInstance instance, VkPhysicalDevice physical, VkDeviceCreateInfo& info);
// The device could not be made with what the plugin added: made without it,
// the stage stays off.
void device_refused();
// Whether the device was made with what the plugin needs.
bool device_ready();
// The shown picture's shape (width over height), for instances made after.
void set_aspect(float aspect);
// Frees what patch_device's plugin handed out (the device made).
void unload();

// The plugin's work for the renderer: an instance of the network per
// picture size and format (the title changes the scene's width, the window
// the picture's shape), the last few kept.
class Stage {
public:
    // After the device exists: makes the instance for a first size. False:
    // off (logged).
    // `work`: the whole picture; or one made for a run of its own, the
    // heads' (nr_heads.h) or the stage's (nr_scenery.cpp), of that size and
    // shape, the network at its full size.
    enum class Work { Picture, Heads, Scenery };
    bool start(const ttt2_nr_host& host, uint32_t width, uint32_t height, VkFormat format, float timestamp_period,
               Work work = Work::Picture);
    bool on() const { return on_; }
    // Before record: the instance for that size, made if there is none
    // (after `idle`, which waits for the GPU, when the oldest has to go).
    // False if the plugin cannot (failed()).
    bool prepare(uint32_t width, uint32_t height, VkFormat format, const std::function<void()>& idle);
    // Records the network over `frame.colour` into `cb`, the renderer's
    // command buffer, outside a rendering pass (the instance prepare chose;
    // `frame_number`: the title frame, for its history). True if recorded.
    bool record(VkCommandBuffer cb, ttt2_nr_frame& frame, uint64_t frame_number);
    // The network's own controls, from the next run on, for the instances
    // there are and those made later (`style`: the picture's and heads'; the
    // stage's run keeps its own).
    void set_controls(float intensity, int style, float tone, float structure);
    // Another model file from the next prepare on (the speed guard's; `idle`
    // waits for the GPU: the instances there are go).
    void use_weights(const std::string& weights, const std::function<void()>& idle);
    // The instances there are go; the next prepare makes them anew.
    void forget(const std::function<void()>& idle);
    // Why the plugin failed, empty while it has not: nothing is recorded any more then.
    const std::string& failed() const { return failed_; }
    // Runs the GPU is known to have finished.
    uint64_t finished() const { return finished_; }
    // The network's GPU time a run, as last measured (seconds; 0 at first).
    double seconds() const { return last_ms_ * 1e-3; }
    // A picture already processed, shown again.
    void still() { ++stills_; }
    // The statistics' line (every ten seconds).
    void report();
    // Frees the instances (`idle` waits for the GPU first).
    void stop(const std::function<void()>& idle);

private:
    struct Instance {
        uint32_t width = 0, height = 0;
        VkFormat format = VK_FORMAT_UNDEFINED;
        ttt2_nr* state = nullptr;
        uint64_t used = 0;     // its last use, in uses_
    };
    ttt2_nr* make(uint32_t width, uint32_t height, VkFormat format, bool first);
    ttt2_nr_host host_{};
    bool on_ = false;
    Work work_ = Work::Picture;
    // (A slow GPU makes the title lower its scene width, through four or five
    // of them in turn: with three kept, each came back to a new build, a
    // fifth of a second each. About 0.2 GB apiece with the network at 720
    // rows, 0.4 GB at 1440.)
    static constexpr size_t kInstances = 6;
    std::vector<Instance> instances_;
    std::string failed_, weights_; // failed(); use_weights()
    std::optional<ttt2_nr_controls> controls_; // set_controls'
    int current_ = -1;     // prepare's choice
    int last_ = -1;        // the instance of the last run
    uint64_t last_frame_ = UINT64_MAX;
    uint64_t uses_ = 0;
    // The network's GPU time: a pair of timestamps a run, in a ring, read
    // back (without waiting) when the pair comes round again.
    static constexpr uint32_t kTimed = 8;
    VkQueryPool queries_ = VK_NULL_HANDLE;
    bool query_written_[kTimed] = {};
    uint32_t query_next_ = 0;
    float period_ = 1; // ns per tick
    uint64_t runs_ = 0, stills_ = 0, timed_ = 0, finished_ = 0;
    double gpu_ms_ = 0, gpu_max_ms_ = 0, last_ms_ = 0;
};

} // namespace cafe::gpu::vk::nr
