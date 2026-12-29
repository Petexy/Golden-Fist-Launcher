#pragma once

// The light of a stage's room that stands still, traced on the player's own
// card from the stage as its files have it (gpu/room_scene.h): which lamps
// reach each triangle, how much of each arrives at every point on it, what
// walls and floor throw on, the same for the stage's fireworks, and the light
// in the air. What comes out is the RoomLight that ray_light.cpp draws with.
//
// It runs on a thread of its own beside the game's drawing: the work goes to
// the card in small pieces (a few ms each, measured and fitted to the card),
// on a queue of its own where the device has one, so no frame waits for it.
// Nothing here touches the renderer; whatever fails (memory, a refused
// structure, a lost device) ends the work with a reason and no light.

#include "gpu/room_scene.h"

#include <vulkan/vulkan.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace cafe::gpu::vk {

// How closely the points lie, in mm.
struct RoomPoints {
    float middle[3] = {0, 8000, -1000}; // of where the fight is
    float near = 13500;                 // that far from there: `step`, else 2.5 times that
    float step = 50;
    float low[3] = {-16000, -1e9f, -16000}, high[3] = {16000, 16500, 14000}; // the room; what reaches out of it: `far_step`
    float far_step = 1500;
    float corners = 1e9f; // so far from there and further: a triangle's corners alone
    float finer = 3; // so much finer where the edge of a small lamp's shadow lies
};

struct TracerSettings {
    RoomPoints points;
    float burst_middle[3] = {0, 8300, -2900}; // where a burst's light counts as 1 (fireworks::Show's place)
    float piece_ms = 4; // of the card's time at a go
    // Somebody plays while it runs (asked before each piece): one piece at a
    // time then, and a smaller one. A piece holds the game's pictures up
    // whatever queue it is on, and more pieces than one hold them up longest.
    std::function<bool()> beside_play;
    static constexpr float kBesidePlay = 2; // ms
    float pause = 0;    // and so much of it left to the game after each (0.5: half as long again)
    float rays = 1;     // of the usual number: less on a slow device, or for a test's sake
    uint32_t usual_points = UINT32_MAX; // for a slow device: with more than these (a stage of very many small triangles) that many fewer rays, down to a quarter
    float coarser = 1;  // so much further apart lie the points (the caller has put it into `points`)
    bool say_times = false;
    uint32_t refuse = 0; // the so many-th memory it asks for is not given (a test)
};

struct TracerDevice {
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE; // with ray queries, structures, buffer addresses, synchronization2, non-uniform picture numbers
    uint32_t family = 0;              // of the queue `submit` gives work to: compute at least
    // From the tracer's thread; what guards the queue is the caller's.
    std::function<VkResult(VkCommandBuffer, VkFence)> submit;
};

class RoomTracer {
public:
    explicit RoomTracer(TracerDevice device);
    ~RoomTracer(); // (its work has ended: stop() and join the thread first)
    RoomTracer(const RoomTracer&) = delete;
    RoomTracer& operator=(const RoomTracer&) = delete;

    // The passes, compiled: takes the processor a while, the card nothing. Any
    // thread; trace() does it if it was not done.
    bool prepare(std::string& why);
    // False and `why`: no light, `out` is of no use. Blocks until it is done.
    bool trace(const RoomScene& scene, const TracerSettings& settings, RoomLight& out, std::string& why);
    // From any thread: trace() gives up at its next piece.
    void stop() { stopping_ = true; }

    struct Time {
        std::string what;
        double card = 0, whole = 0; // ms
        uint32_t pieces = 0;
        double longest = 0; // a piece's
    };
    const std::vector<Time>& times() const { return times_; } // of the last trace

private:
    struct Work;
    struct Passes;
    TracerDevice device_;
    std::unique_ptr<Passes> passes_;
    std::vector<Time> times_;
    std::atomic<bool> stopping_{false};
};

// ---- what the processor does of it (no card needed; tested so)

// A triangle's grid of points and its lamps, as the shaders read them.
struct RoomGrid {
    uint32_t first = 0, steps = 0, start = 0, before = UINT32_MAX;
};
uint32_t light_word(const float* c); // a light as RGB9E5; none: 0
// Whether a scene may be traced: every index inside its table, every number one, the triangles in their order.
bool scene_sound(const RoomScene& scene, std::string& why);
// The grids of all triangles (those in `finer` that much finer) and how many points they have. False: too many.
bool lay_points(const RoomScene& scene, const RoomPoints& points, const std::vector<uint8_t>& finer, std::vector<RoomGrid>& grids, uint32_t& count);
// Whether the first lamp is on every triangle's list, reached or not: the sun, for a few rays may miss the patch of it
// that falls through leaves; and an opening as large as a house, where there is no sun: of a wall in the rock it may
// light one corner.
bool first_lamp_everywhere(const RoomScene& scene);
// Whether what falls on its other side comes through it for the rays that gather light: a leaf. Not a lamp's glass:
// what comes out through that is in the lamp's own numbers.
bool hands_light_on(const RoomScene::Material& material);
// Up to eight lamps a triangle by what each gives (`reached`: triangle x lamp; what is kept is set to 0 there).
// `shares`: each kept one's part of all; `sums`: all.
void choose_lamps(uint32_t lamps, std::vector<float>& reached, std::vector<uint32_t>& listed, std::vector<float>& shares, std::vector<float>& sums);
// Triangles so far off that they have light at their corners alone share it with those they meet there, if those lie much
// the same way up: each had a few rays of its own, and the grain of those showed as a tone a triangle. (The rest holds
// the lamps past a triangle's eight too, which may be others next door: the weakest, so far off as good as none.)
void join_corners(const RoomScene& scene, const RoomPoints& points, const std::vector<RoomGrid>& grids, std::vector<uint32_t>& rest);
// The light of a place in the air is that of its cell's lamps, at most eight, and what the cell's corners hold of all
// others. A corner belongs to eight cells, whose lists differ: a lamp that one of them leaves out has to be in what the
// corner holds, and is then taken out of the others' lists there. So none is lost and none counts twice, and nothing
// jumps from cell to cell. `through`: corner x lamp, the share of each that gets there; it leaves with what the corners
// are to hold. `listed`: two words a cell; `seen`: 16 words a cell (RoomLight::air_seen).
void share_air(const uint32_t count[3], uint32_t lamps, std::vector<float>& through, const std::vector<uint32_t>& listed, std::vector<uint32_t>& seen);
// Which triangles have the edge of a small lamp's shadow on them. (`first_too`: the first is small as well, the sun.)
std::vector<uint8_t> shadow_edges(const std::vector<RoomGrid>& grids, const std::vector<uint32_t>& listed, const std::vector<float>& shares, const std::vector<float>& sums,
                                  const uint32_t* seen0, const uint32_t* seen1, bool first_too = false);

} // namespace cafe::gpu::vk
