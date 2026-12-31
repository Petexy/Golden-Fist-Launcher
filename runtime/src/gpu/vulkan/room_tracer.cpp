#include "gpu/vulkan/room_tracer.h"

#include "gpu/vulkan/room_tracer_shaders.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <thread>

namespace cafe::gpu::vk {
namespace {

using namespace tracer_text;

struct Failed {
    std::string why;
};

void ok(VkResult r, const char* what) {
    if (r != VK_SUCCESS) throw Failed{std::string(what) + " (" + std::to_string(static_cast<int>(r)) + ")"};
}

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

struct Address {
    uint32_t low = 0, high = 0;
};

// (kHead's Block.)
struct Block {
    Address vertices, triangles, materials, lamps, bulbs, grids, listed, owners, reached, others, next, now, seen[2], before[3];
    Address burst_places, burst_direct, burst_next, burst_now, air, air_bursts, unused;
    float night[4], air_at[4], air_step[4];
    uint32_t air_count[4], first[4], many[4], more[4];
    float burst_middle[4], burst_left[8], sky[4], ride[4];
};
static_assert(sizeof(Block) == 24 * 8 + 12 * 16);

struct Job {
    Address block;
    uint32_t first, count, rays, turn;
};

enum Flags : uint32_t { kSky = 1, kShines = 2, kLampPart = 4, kCut = 8, kBlended = 16, kBacksHidden = 32, kPainted = 64, kCloth = 128, kLid = 256, kUnderLid = 512, kCurtain = 1024, kWater = 2048, kThin = 4096, kClear = 8192, kHole = 1 << 14, kWall = 1 << 15, kBed = 1 << 16, kPulses = 1u << 31 };
constexpr uint32_t kLidOf = 17; // from here on: whose lid it is, the model's number + 1 (of a stage's models none is near 32766; a field of tiles, 0xFFFE, has the last)
constexpr uint32_t kPulseShift = 28; // (which burst: three bits; a lid has its number there, and is none)

constexpr uint32_t kSomeRays = 4;     // to each lamp but the first
constexpr uint32_t kReachedRays = 16; // of a triangle to a lamp
constexpr uint32_t kBurstRays = 8;
constexpr uint32_t kTurns = 3, kThrownRays[kTurns] = {8, 16, 32}; // (what one turn finds is evened out before the next takes it up)
constexpr uint32_t kEvenOver = 4;                                 // points
constexpr float kBulb = 190;                                      // mm, where the scene has none
constexpr VkDeviceSize kStaging = 32u << 20;

constexpr VkBufferUsageFlags kUse = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
constexpr VkMemoryPropertyFlags kHost = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;

uint16_t half(float v) { // (to the nearest; no NaN comes here)
    const uint16_t sign = v < 0 ? 0x8000 : 0;
    v = std::fabs(v);
    if (!(v < 65504.0f)) return sign | 0x7BFF;
    if (v < 6.103515625e-5f) return sign | static_cast<uint16_t>(std::lrint(v * 16777216.0f));
    int e;
    const float m = std::frexp(v, &e); // [.5, 1)
    const long bits = std::lrint(m * 2048.0f) - 1024 + (static_cast<long>(e + 14) << 10);
    return sign | static_cast<uint16_t>(bits);
}

} // namespace

// ------------------------------------------------------------ the passes

struct RoomTracer::Passes {
    enum Which { kReachedPass, kSeenPass, kBurstsPass, kThrownPass, kEvenPass, kAirLampsPass, kAirPass, kAirBurstsPass, kCount };
    VkDevice device;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkSampler samplers[9] = {};
    VkPipeline pipelines[kCount] = {};

    explicit Passes(VkDevice d) : device(d) {}
    ~Passes() {
        for (const VkPipeline p : pipelines) vkDestroyPipeline(device, p, nullptr);
        for (const VkSampler s : samplers) vkDestroySampler(device, s, nullptr);
        vkDestroyPipelineLayout(device, layout, nullptr);
        vkDestroyDescriptorSetLayout(device, set_layout, nullptr);
    }
    void make();
};

void RoomTracer::Passes::make() {
    for (int i = 0; i < 9; ++i) {
        constexpr VkSamplerAddressMode modes[3] = {VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
        VkSamplerCreateInfo ci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        ci.magFilter = ci.minFilter = VK_FILTER_LINEAR;
        ci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        ci.addressModeU = modes[i % 3];
        ci.addressModeV = modes[i / 3];
        ci.maxLod = 1;
        ok(vkCreateSampler(device, &ci, nullptr, &samplers[i]), "no sampler");
    }
    const VkDescriptorSetLayoutBinding bindings[3] = {{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kPictures, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
                                                      {1, VK_DESCRIPTOR_TYPE_SAMPLER, 9, VK_SHADER_STAGE_COMPUTE_BIT, samplers},
                                                      {2, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo sci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    sci.bindingCount = 3;
    sci.pBindings = bindings;
    ok(vkCreateDescriptorSetLayout(device, &sci, nullptr, &set_layout), "no descriptor layout");
    const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(Job)};
    VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    lci.setLayoutCount = 1;
    lci.pSetLayouts = &set_layout;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &push;
    ok(vkCreatePipelineLayout(device, &lci, nullptr, &layout), "no pipeline layout");

    std::string head(kHead);
    head.insert(head.find('\n') + 1, "#define PICTURES " + std::to_string(kPictures) + "u\n#define BURST_PLACES " + std::to_string(kBurstPlaces) + "\n#define LAST_TURN " +
                                         std::to_string(kTurns - 1) + "u\n");
    const std::string_view texts[kCount] = {kReached, kSeen, kBursts, kThrown, kEven, kAirLamps, kAir, kAirBursts};
    std::string wrong[kCount];
    std::atomic<int> next{0};
    // (A few at a time: a ray query's program takes the compiler a while.)
    const auto some = [&] {
        const shaderc_compiler_t compiler = shaderc_compiler_initialize();
        for (int i = next++; i < kCount; i = next++) {
            const std::string text = head + std::string(texts[i]);
            shaderc_compile_options_t options = shaderc_compile_options_initialize();
            shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
            shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler, text.data(), text.size(), shaderc_compute_shader, "room", "main", options);
            shaderc_compile_options_release(options);
            if (shaderc_result_get_compilation_status(result) == shaderc_compilation_status_success) {
                VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
                mci.codeSize = shaderc_result_get_length(result);
                mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
                VkShaderModule module = VK_NULL_HANDLE;
                VkResult r = vkCreateShaderModule(device, &mci, nullptr, &module);
                if (r == VK_SUCCESS) {
                    VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
                    cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
                    cpi.layout = layout;
                    r = vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cpi, nullptr, &pipelines[i]);
                    vkDestroyShaderModule(device, module, nullptr);
                }
                if (r != VK_SUCCESS) wrong[i] = "a pass is refused (" + std::to_string(static_cast<int>(r)) + ")";
            } else {
                wrong[i] = "pass " + std::to_string(i) + " does not compile: " + shaderc_result_get_error_message(result);
            }
            shaderc_result_release(result);
        }
        shaderc_compiler_release(compiler);
    };
    std::thread others[2];
    for (std::thread& t : others) t = std::thread(some);
    some();
    for (std::thread& t : others) t.join();
    for (const std::string& w : wrong) {
        if (!w.empty()) throw Failed{w};
    }
}

// ----------------------------------------------------------- one room's work

struct RoomTracer::Work {
    struct Store {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkDeviceAddress address = 0;
        VkDeviceSize size = 0;
        uint8_t* mapped = nullptr;
    };

    RoomTracer& tracer;
    const TracerSettings& settings;
    VkDevice device;
    VkPhysicalDeviceMemoryProperties memory{};
    VkCommandPool pool = VK_NULL_HANDLE;
    // Two pieces under way at a time, so that the card need not wait for the next.
    struct Piece {
        VkCommandBuffer commands = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        bool busy = false;
        double given = 0; // when
        uint32_t count = 0;
    } pieces[2];
    VkQueryPool stamps = VK_NULL_HANDLE;
    double tick = 0; // ms, 0: the queue has no clock
    std::vector<std::pair<VkBuffer, VkDeviceMemory>> stores; // (a Store only names one of them)
    Store staging, structure_stores[3];
    std::vector<VkImage> images;
    std::vector<VkImageView> views;
    VkDeviceMemory image_memory = VK_NULL_HANDLE;
    VkAccelerationStructureKHR structures[3] = {};
    PFN_vkDestroyAccelerationStructureKHR destroy_structure = nullptr;
    VkDescriptorPool sets = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkDeviceAddress block_address = 0;
    uint32_t asked = 0; // for memory

    Work(RoomTracer& t, const TracerSettings& s) : tracer(t), settings(s), device(t.device_.device) {
        vkGetPhysicalDeviceMemoryProperties(t.device_.physical, &memory);
        VkCommandPoolCreateInfo pci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pci.queueFamilyIndex = t.device_.family;
        ok(vkCreateCommandPool(device, &pci, nullptr, &pool), "no command pool");
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        const VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        for (Piece& p : pieces) {
            ok(vkAllocateCommandBuffers(device, &ai, &p.commands), "no command buffer");
            ok(vkCreateFence(device, &fci, nullptr, &p.fence), "no fence");
        }
        uint32_t n = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(t.device_.physical, &n, nullptr);
        std::vector<VkQueueFamilyProperties> families(n);
        vkGetPhysicalDeviceQueueFamilyProperties(t.device_.physical, &n, families.data());
        VkPhysicalDeviceProperties properties;
        vkGetPhysicalDeviceProperties(t.device_.physical, &properties);
        if (t.device_.family < n && families[t.device_.family].timestampValidBits == 64) {
            VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
            qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
            qci.queryCount = 4;
            ok(vkCreateQueryPool(device, &qci, nullptr, &stamps), "no clock");
            tick = static_cast<double>(properties.limits.timestampPeriod) * 1e-6;
        }
        destroy_structure = reinterpret_cast<PFN_vkDestroyAccelerationStructureKHR>(vkGetDeviceProcAddr(device, "vkDestroyAccelerationStructureKHR"));
    }
    Work(const Work&) = delete;
    ~Work() {
        for (const Piece& p : pieces) { // (given up in the middle: the last ones may still run)
            if (p.busy) vkWaitForFences(device, 1, &p.fence, VK_TRUE, 10'000'000'000);
        }
        for (const VkAccelerationStructureKHR s : structures) {
            if (s != VK_NULL_HANDLE) destroy_structure(device, s, nullptr);
        }
        vkDestroyDescriptorPool(device, sets, nullptr);
        for (const VkImageView v : views) vkDestroyImageView(device, v, nullptr);
        for (const VkImage i : images) vkDestroyImage(device, i, nullptr);
        vkFreeMemory(device, image_memory, nullptr);
        for (const auto& [buffer, held] : stores) {
            vkDestroyBuffer(device, buffer, nullptr);
            vkFreeMemory(device, held, nullptr);
        }
        vkDestroyQueryPool(device, stamps, nullptr);
        for (const Piece& p : pieces) vkDestroyFence(device, p.fence, nullptr);
        vkDestroyCommandPool(device, pool, nullptr);
    }

    // ---- memory
    uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags rather) const {
        for (const VkMemoryPropertyFlags flags : {want | rather, want}) {
            for (uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
                if ((bits >> i & 1) != 0 && (memory.memoryTypes[i].propertyFlags & flags) == flags) return i;
            }
        }
        throw Failed{"no memory of the kind"};
    }
    void make(Store& s, VkDeviceSize size, VkBufferUsageFlags usage = kUse, bool host = false) {
        let_go(s);
        if (settings.refuse != 0 && ++asked == settings.refuse) throw Failed{"no memory (a test)"};
        s.size = std::max<VkDeviceSize>(size, 256);
        VkBufferCreateInfo bci{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bci.size = s.size;
        bci.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
        ok(vkCreateBuffer(device, &bci, nullptr, &s.buffer), "no buffer");
        stores.push_back({s.buffer, VK_NULL_HANDLE});
        VkMemoryRequirements need;
        vkGetBufferMemoryRequirements(device, s.buffer, &need);
        VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
        flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
        VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        mai.pNext = &flags;
        mai.allocationSize = need.size;
        mai.memoryTypeIndex = host ? memory_type(need.memoryTypeBits, kHost, VK_MEMORY_PROPERTY_HOST_CACHED_BIT)
                                   : memory_type(need.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        ok(vkAllocateMemory(device, &mai, nullptr, &s.memory), "no memory");
        stores.back().second = s.memory;
        ok(vkBindBufferMemory(device, s.buffer, s.memory, 0), "no memory");
        if (host) ok(vkMapMemory(device, s.memory, 0, VK_WHOLE_SIZE, 0, reinterpret_cast<void**>(&s.mapped)), "no memory in reach");
        VkBufferDeviceAddressInfo ai{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO};
        ai.buffer = s.buffer;
        s.address = vkGetBufferDeviceAddress(device, &ai);
    }
    void let_go(Store& s) {
        if (s.buffer == VK_NULL_HANDLE) return;
        std::erase_if(stores, [&](const auto& held) { return held.first == s.buffer; });
        vkDestroyBuffer(device, s.buffer, nullptr);
        vkFreeMemory(device, s.memory, nullptr);
        s = {};
    }

    // ---- the card's time
    // One piece, recorded and given to the queue.
    template <typename Record>
    void give(Piece& p, const Record& record) {
        if (tracer.stopping_) throw Failed{"stopped"};
        const uint32_t stamp = &p == &pieces[0] ? 0 : 2;
        const VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, nullptr, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, nullptr};
        ok(vkBeginCommandBuffer(p.commands, &begin), "no commands");
        if (tick > 0) {
            vkCmdResetQueryPool(p.commands, stamps, stamp, 2);
            vkCmdWriteTimestamp2(p.commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, stamps, stamp);
        }
        record(p.commands);
        between(p.commands);
        if (tick > 0) vkCmdWriteTimestamp2(p.commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, stamps, stamp + 1);
        ok(vkEndCommandBuffer(p.commands), "no commands");
        p.given = now_ms();
        ok(tracer.device_.submit(p.commands, p.fence), "the queue took no work");
        p.busy = true;
    }
    // Waits for it: its ms on the card.
    double take(Piece& p) {
        VkResult r = VK_TIMEOUT;
        while (r == VK_TIMEOUT) r = vkWaitForFences(device, 1, &p.fence, VK_TRUE, 1'000'000'000);
        p.busy = false;
        ok(r, "the device is lost");
        ok(vkResetFences(device, 1, &p.fence), "no fence");
        double ms = now_ms() - p.given;
        if (tick > 0) {
            uint64_t t[2] = {};
            if (vkGetQueryPoolResults(device, stamps, &p == &pieces[0] ? 0 : 2, 2, sizeof(t), t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
                ms = static_cast<double>(t[1] - t[0]) * tick;
            }
        }
        Time& time = tracer.times_.back();
        time.card += ms;
        ++time.pieces;
        time.longest = std::max(time.longest, ms);
        if (settings.pause > 0) std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(ms * static_cast<double>(settings.pause)));
        return ms;
    }
    template <typename Record>
    void run(const Record& record) {
        give(pieces[0], record);
        take(pieces[0]);
    }
    // All memory written so far, for all that comes (the processor's reading too).
    static void between(VkCommandBuffer commands) {
        VkMemoryBarrier2 b{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
        b.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
        b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_2_HOST_BIT;
        b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT | VK_ACCESS_2_HOST_READ_BIT;
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.memoryBarrierCount = 1;
        d.pMemoryBarriers = &b;
        vkCmdPipelineBarrier2(commands, &d);
    }
    // `all` items of a pass, as many at a go as the card does in a piece's time.
    void spread(Passes::Which which, uint32_t all, uint32_t in_group, uint32_t rays, uint32_t turn = 0, uint32_t at_once = UINT32_MAX) {
        const Passes& p = *tracer.passes_;
        const uint32_t least = in_group == 1 ? 16 : 64 * 16, most = std::max(least, std::min(65535 * in_group, at_once));
        uint32_t count = in_group == 1 ? 64 : 4096;
        double pace = 0; // items a ms
        const auto took = [&](Piece& piece) {
            if (piece.busy) pace = piece.count / std::max(take(piece), 0.02);
        };
        for (uint32_t at = 0, i = 0; at < all; ++i) {
            const bool gently = settings.beside_play && settings.beside_play();
            Piece& piece = pieces[i % 2];
            if (gently || settings.pause > 0) took(pieces[(i + 1) % 2]);
            took(piece);
            if (pace > 0) count = static_cast<uint32_t>(std::clamp(pace * static_cast<double>(gently ? std::min(settings.piece_ms, TracerSettings::kBesidePlay) : settings.piece_ms), static_cast<double>(least), std::min(static_cast<double>(most), 4.0 * count)));
            count = (count + in_group - 1) / in_group * in_group;
            piece.count = std::min(count, all - at);
            const Job job{to(block_address), at, piece.count, rays, turn};
            give(piece, [&](VkCommandBuffer c) {
                vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.pipelines[which]);
                vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, 0, 1, &set, 0, nullptr);
                vkCmdPushConstants(c, p.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(job), &job);
                vkCmdDispatch(c, (job.count + in_group - 1) / in_group, 1, 1);
            });
            at += job.count;
        }
        for (Piece& piece : pieces) took(piece);
    }
    static Address to(VkDeviceAddress a) { return {static_cast<uint32_t>(a), static_cast<uint32_t>(a >> 32)}; }
    float fewer_still = 1; // (for the many points there are)
    void count_rays(uint32_t points) { fewer_still = std::clamp(static_cast<float>(settings.usual_points) / static_cast<float>(points), 0.25f, 1.0f); }
    uint32_t fewer(uint32_t rays) const { return std::max(1u, static_cast<uint32_t>(std::lround(static_cast<float>(rays) * std::min(settings.rays, 1.0f) * fewer_still))); }

    // ---- to the card and back
    void put(const Store& s, const void* data, VkDeviceSize bytes) {
        for (VkDeviceSize at = 0; at < bytes; at += kStaging) {
            const VkBufferCopy part{0, at, std::min(kStaging, bytes - at)};
            std::memcpy(staging.mapped, static_cast<const uint8_t*>(data) + at, part.size);
            run([&](VkCommandBuffer c) { vkCmdCopyBuffer(c, staging.buffer, s.buffer, 1, &part); });
        }
    }
    void make_of(Store& s, const void* data, VkDeviceSize bytes, VkBufferUsageFlags more = 0) {
        make(s, bytes, kUse | more);
        put(s, data, bytes);
    }
    void get(const Store& s, void* data, VkDeviceSize bytes) {
        for (VkDeviceSize at = 0; at < bytes; at += kStaging) {
            const VkBufferCopy part{at, 0, std::min(kStaging, bytes - at)};
            run([&](VkCommandBuffer c) { vkCmdCopyBuffer(c, s.buffer, staging.buffer, 1, &part); });
            std::memcpy(static_cast<uint8_t*>(data) + at, staging.mapped, part.size);
        }
    }

    void step(const char* what) {
        end();
        tracer.times_.push_back({what, 0, now_ms(), 0, 0});
    }
    void end() {
        if (!tracer.times_.empty() && tracer.times_.back().whole > 1e6) tracer.times_.back().whole = now_ms() - tracer.times_.back().whole;
    }

    void pictures(const std::vector<RoomLight::Picture>& from);
    void build(const RoomScene& scene, const Store& places, const Store& corners);
    void bind();
    void all(const RoomScene& scene, RoomLight& out);
};

// The room's pictures, each with one smaller level (light thrown on asks that).
void RoomTracer::Work::pictures(const std::vector<RoomLight::Picture>& from) {
    static const RoomLight::Picture white{1, 1, {255, 255, 255, 255}};
    std::vector<const RoomLight::Picture*> list;
    for (const RoomLight::Picture& p : from) list.push_back(&p);
    if (list.empty()) list.push_back(&white);
    VkDeviceSize total = 0;
    uint32_t kinds = ~0u;
    std::vector<VkDeviceSize> at;
    for (const RoomLight::Picture* p : list) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = VK_FORMAT_R8G8B8A8_UNORM;
        ci.extent = {p->width, p->height, 1};
        ci.mipLevels = std::max(p->width, p->height) > 1 ? 2 : 1;
        ci.arrayLayers = 1;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        VkImage image;
        ok(vkCreateImage(device, &ci, nullptr, &image), "no picture");
        images.push_back(image);
        VkMemoryRequirements need;
        vkGetImageMemoryRequirements(device, image, &need);
        total = (total + need.alignment - 1) / need.alignment * need.alignment;
        at.push_back(total);
        total += need.size;
        kinds &= need.memoryTypeBits;
    }
    VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    mai.allocationSize = total;
    mai.memoryTypeIndex = memory_type(kinds, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
    ok(vkAllocateMemory(device, &mai, nullptr, &image_memory), "no memory for the pictures");
    const auto turn = [&](VkCommandBuffer commands, size_t first, size_t n, VkPipelineStageFlags2 stage) {
        std::vector<VkImageMemoryBarrier2> all_of;
        for (size_t i = first; i < first + n; ++i) {
            VkImageMemoryBarrier2 b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
            b.dstStageMask = stage;
            b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
            b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            b.image = images[i];
            b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
            all_of.push_back(b);
        }
        VkDependencyInfo d{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
        d.imageMemoryBarrierCount = static_cast<uint32_t>(all_of.size());
        d.pImageMemoryBarriers = all_of.data();
        vkCmdPipelineBarrier2(commands, &d);
    };
    for (size_t i = 0; i < list.size(); ++i) ok(vkBindImageMemory(device, images[i], image_memory, at[i]), "no memory for the pictures");
    // Several to a go, as the staging memory takes them; a large one alone in its own.
    std::vector<uint8_t> small;
    for (size_t i = 0; i < list.size();) {
        const size_t first = i;
        std::vector<std::pair<size_t, VkBufferImageCopy>> copies;
        VkDeviceSize used = 0;
        Store large;
        while (i < list.size()) {
            const RoomLight::Picture& p = *list[i];
            const uint32_t w = std::max(1u, p.width / 2), h = std::max(1u, p.height / 2);
            const bool two = std::max(p.width, p.height) > 1;
            const VkDeviceSize bytes = (VkDeviceSize{p.width} * p.height + (two ? VkDeviceSize{w} * h : 0)) * 4;
            uint8_t* to = staging.mapped + used;
            if (used + bytes > staging.size) {
                if (used != 0) break;
                make(large, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true);
                to = large.mapped;
            }
            std::memcpy(to, p.pixels.data(), p.pixels.size());
            VkBufferImageCopy copy{};
            copy.bufferOffset = used;
            copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            copy.imageExtent = {p.width, p.height, 1};
            copies.push_back({i, copy});
            if (two) {
                small.resize(size_t{w} * h * 4);
                for (uint32_t y = 0; y < h; ++y) {
                    const uint8_t* const a = &p.pixels[size_t{std::min(2 * y, p.height - 1)} * p.width * 4];
                    const uint8_t* const b = &p.pixels[size_t{std::min(2 * y + 1, p.height - 1)} * p.width * 4];
                    for (uint32_t x = 0; x < w; ++x) {
                        const uint32_t l = std::min(2 * x, p.width - 1) * 4, r = std::min(2 * x + 1, p.width - 1) * 4;
                        for (uint32_t c = 0; c < 4; ++c) small[(size_t{y} * w + x) * 4 + c] = static_cast<uint8_t>((a[l + c] + a[r + c] + b[l + c] + b[r + c] + 2) / 4);
                    }
                }
                std::memcpy(to + p.pixels.size(), small.data(), small.size());
                copy.bufferOffset = used + p.pixels.size();
                copy.imageSubresource.mipLevel = 1;
                copy.imageExtent = {w, h, 1};
                copies.push_back({i, copy});
            }
            used += bytes;
            ++i;
            if (large.buffer != VK_NULL_HANDLE) break;
        }
        run([&](VkCommandBuffer c) {
            turn(c, first, i - first, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT);
            for (const auto& [which, copy] : copies) {
                vkCmdCopyBufferToImage(c, large.buffer != VK_NULL_HANDLE ? large.buffer : staging.buffer, images[which], VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
            }
        });
        if (large.buffer != VK_NULL_HANDLE) let_go(large);
    }
    for (const VkImage image : images) {
        VkImageViewCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        ci.image = image;
        ci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ci.format = VK_FORMAT_R8G8B8A8_UNORM;
        ci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, 1};
        VkImageView view;
        ok(vkCreateImageView(device, &ci, nullptr, &view), "no picture");
        views.push_back(view);
    }
}

// Two structures (the room; what glows, which no lamp's ray asks) and the one over them.
void RoomTracer::Work::build(const RoomScene& scene, const Store& places, const Store& corners) {
    const auto need = [&](const char* name) {
        const PFN_vkVoidFunction f = vkGetDeviceProcAddr(device, name);
        if (f == nullptr) throw Failed{"the device builds no structures"};
        return f;
    };
    const auto sizes = reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(need("vkGetAccelerationStructureBuildSizesKHR"));
    const auto create = reinterpret_cast<PFN_vkCreateAccelerationStructureKHR>(need("vkCreateAccelerationStructureKHR"));
    const auto address = reinterpret_cast<PFN_vkGetAccelerationStructureDeviceAddressKHR>(need("vkGetAccelerationStructureDeviceAddressKHR"));
    const auto record = reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(need("vkCmdBuildAccelerationStructuresKHR"));
    Store scratch, instances;
    make(instances, 2 * sizeof(VkAccelerationStructureInstanceKHR), VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true);
    const uint32_t counts[2][2] = {{scene.room_solid, scene.room_cut}, {scene.glow_solid, scene.glow_cut}};
    const uint32_t firsts[2][2] = {{0, scene.room_solid}, {scene.room_solid + scene.room_cut, scene.room_solid + scene.room_cut + scene.glow_solid}};
    for (int i = 0; i < 3; ++i) {
        VkAccelerationStructureGeometryKHR g[2]{};
        VkAccelerationStructureBuildRangeInfoKHR ranges[2]{};
        uint32_t numbers[2] = {2, 0};
        VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
        info.type = i == 2 ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
        info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
        info.geometryCount = i == 2 ? 1 : 2;
        info.pGeometries = g;
        for (uint32_t k = 0; k < info.geometryCount; ++k) {
            g[k].sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR;
            if (i == 2) {
                g[k].geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
                g[k].geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
                g[k].geometry.instances.data.deviceAddress = instances.address;
                ranges[k].primitiveCount = 2;
                continue;
            }
            g[k].geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
            g[k].flags = k == 0 ? VK_GEOMETRY_OPAQUE_BIT_KHR : VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;
            auto& t = g[k].geometry.triangles;
            t = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
            t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
            t.vertexData.deviceAddress = places.address;
            t.vertexStride = 48;
            t.maxVertex = static_cast<uint32_t>(scene.vertices.size()) - 1;
            t.indexType = VK_INDEX_TYPE_UINT32;
            t.indexData.deviceAddress = corners.address;
            numbers[k] = counts[i][k];
            ranges[k].primitiveCount = counts[i][k];
            ranges[k].primitiveOffset = firsts[i][k] * 12;
        }
        VkAccelerationStructureBuildSizesInfoKHR size{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
        sizes(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, numbers, &size);
        make(structure_stores[i], size.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
        make(scratch, size.buildScratchSize + 1024);
        VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
        ci.buffer = structure_stores[i].buffer;
        ci.size = size.accelerationStructureSize;
        ci.type = info.type;
        ok(create(device, &ci, nullptr, &structures[i]), "no structure");
        info.dstAccelerationStructure = structures[i];
        info.scratchData.deviceAddress = (scratch.address + 1023) / 1024 * 1024;
        const VkAccelerationStructureBuildRangeInfoKHR* const all_ranges = ranges;
        run([&](VkCommandBuffer c) { record(c, 1, &info, &all_ranges); });
        if (i < 2) {
            VkAccelerationStructureInstanceKHR one{};
            one.transform.matrix[0][0] = one.transform.matrix[1][1] = one.transform.matrix[2][2] = 1;
            one.mask = i == 0 ? 1 : 8;
            one.instanceCustomIndex = static_cast<uint32_t>(i) & 0xFFFFFF;
            one.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
            VkAccelerationStructureDeviceAddressInfoKHR ai{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR};
            ai.accelerationStructure = structures[i];
            one.accelerationStructureReference = address(device, &ai);
            std::memcpy(instances.mapped + static_cast<size_t>(i) * sizeof(one), &one, sizeof(one));
        }
    }
    let_go(scratch);
    let_go(instances);
}

void RoomTracer::Work::bind() {
    const VkDescriptorPoolSize kinds[3] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, kPictures}, {VK_DESCRIPTOR_TYPE_SAMPLER, 9}, {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1}};
    VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pci.maxSets = 1;
    pci.poolSizeCount = 3;
    pci.pPoolSizes = kinds;
    ok(vkCreateDescriptorPool(device, &pci, nullptr, &sets), "no descriptors");
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = sets;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &tracer.passes_->set_layout;
    ok(vkAllocateDescriptorSets(device, &ai, &set), "no descriptors");
    std::vector<VkDescriptorImageInfo> all_of(kPictures);
    for (uint32_t i = 0; i < kPictures; ++i) all_of[i] = {VK_NULL_HANDLE, views[i < views.size() ? i : 0], VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSetAccelerationStructureKHR top{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
    top.accelerationStructureCount = 1;
    top.pAccelerationStructures = &structures[2];
    VkWriteDescriptorSet writes[2]{};
    for (VkWriteDescriptorSet& w : writes) {
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = set;
    }
    writes[0].descriptorCount = kPictures;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    writes[0].pImageInfo = all_of.data();
    writes[1].pNext = &top;
    writes[1].dstBinding = 2;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
}

void RoomTracer::Work::all(const RoomScene& scene, RoomLight& out) {
    step("the stage to the card");
    make(staging, kStaging, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, true);
    const uint32_t lamps = static_cast<uint32_t>(scene.lamps.size()), triangles = static_cast<uint32_t>(scene.triangles.size()), bursts = static_cast<uint32_t>(scene.bursts.size());
    const uint32_t cells = scene.air.count[0] * scene.air.count[1] * scene.air.count[2];
    constexpr VkBufferUsageFlags kBuilt = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR;
    Block b{};
    Store vertices, corners, faces, materials, lamp_rows, bulbs, block, places;
    {
        std::vector<float> rows;
        rows.reserve(scene.vertices.size() * 12);
        for (const RoomScene::Vertex& v : scene.vertices) {
            const float row[12] = {v.place[0], v.place[1], v.place[2], v.uv[0], v.normal[0], v.normal[1], v.normal[2], v.uv[1], v.colour[0], v.colour[1], v.colour[2], v.colour[3]};
            rows.insert(rows.end(), row, row + 12);
        }
        make_of(vertices, rows.data(), rows.size() * 4, kBuilt);
        std::vector<uint32_t> three, four;
        for (const RoomScene::Triangle& t : scene.triangles) {
            three.insert(three.end(), t.corner, t.corner + 3);
            four.insert(four.end(), {t.corner[0], t.corner[1], t.corner[2], t.material});
        }
        make_of(corners, three.data(), three.size() * 4, kBuilt);
        make_of(faces, four.data(), four.size() * 4);
        struct Row {
            uint32_t flags, test;
            int32_t picture;
            uint32_t wrap;
            float limit, alpha, glow;
            uint32_t throws; // (its light where it shines, 0: its picture's)
        };
        std::vector<Row> m;
        // (A wall that stands against others: under lids and a lid itself, and all of its model with it. A sheet that is a lid alone, in a model that stays, is none.)
        std::vector<bool> stays;
        for (const RoomScene::Material& f : scene.materials) {
            if (f.model >= stays.size() && f.model < 0xFFFF) stays.resize(f.model + 1);
            if ((f.mesh.flags & RoomLight::kLid) == 0 && f.model < stays.size()) stays[f.model] = true;
        }
        for (const RoomScene::Material& f : scene.materials) {
            uint32_t flags = (f.mesh.flags & RoomLight::kPainted) != 0 ? kPainted : 0;
            if ((f.mesh.flags & RoomLight::kWater) != 0) flags |= kWater;
            flags |= f.mesh.flags & (RoomLight::kSky | RoomLight::kShines | RoomLight::kLampPart);
            static_assert(kSky == uint32_t{RoomLight::kSky} && kShines == uint32_t{RoomLight::kShines} && kLampPart == uint32_t{RoomLight::kLampPart});
            if ((f.mesh.flags & RoomLight::kCloth) != 0) flags |= kCloth;
            if (hands_light_on(f)) flags |= kThin;
            if ((f.mesh.flags & RoomLight::kClear) != 0) flags |= kClear;
            if ((f.mesh.flags & RoomLight::kLid) != 0) flags |= kLid | std::min(f.model + 1, 0x7FFFu) << kLidOf; // (whose lid it is)
            if ((f.mesh.flags & RoomLight::kUnderLid) != 0) flags |= kUnderLid | ((f.mesh.flags & RoomLight::kLid) != 0 && f.model < stays.size() && !stays[f.model] ? kWall : 0);
            if ((f.mesh.flags & RoomLight::kBed) != 0) flags |= kBed;
            if (f.cut_out) flags |= kCut;
            if (f.blended) flags |= kBlended;
            if ((f.mesh.flags >> RoomLight::kLayerShift & 3) == 2) flags |= kHole;
            if ((f.mesh.flags >> RoomLight::kCullShift & 3) == 2) flags |= kBacksHidden | (scene.curtains ? kCurtain : 0);
            if (f.burst >= 0 && f.burst < 8 && (flags & kLid) == 0) flags |= kPulses | static_cast<uint32_t>(f.burst) << kPulseShift;
            m.push_back({flags, f.mesh.test, f.mesh.picture, static_cast<uint32_t>(f.mesh.picture_wrap), f.mesh.limit, f.mesh.alpha, f.mesh.glow, light_word(f.throws)});
        }
        make_of(materials, m.data(), m.size() * sizeof(Row));
        make_of(lamp_rows, scene.lamps.data(), scene.lamps.size() * sizeof(RoomLight::Lamp));
        std::vector<float> balls = scene.bulbs;
        for (size_t i = 3; i < balls.size(); i += 4) {
            if (!(balls[i] > 0)) balls[i] = kBulb;
        }
        make_of(bulbs, balls.data(), balls.size() * 4);
    }
    pictures(scene.pictures);
    build(scene, vertices, corners);
    let_go(corners);
    bind();
    make(block, sizeof(Block));
    block_address = block.address;
    b.vertices = to(vertices.address);
    b.triangles = to(faces.address);
    b.materials = to(materials.address);
    b.lamps = to(lamp_rows.address);
    b.bulbs = to(bulbs.address);
    std::memcpy(b.night, scene.night, 12);
    b.night[3] = scene.sky_picture ? std::clamp(scene.sky_colour, 0.01f, 1.0f) : 0.0f;
    if (scene.sky_picture) {
        const float grey = 0.2126f * scene.sky_low[0] + 0.7152f * scene.sky_low[1] + 0.0722f * scene.sky_low[2];
        for (int c = 0; c < 3; ++c) b.sky[c] = scene.night[c] * (grey + (scene.sky_low[c] - grey) * b.night[3]);
    }
    b.burst_middle[3] = scene.throws;
    if (scene.ride.period > 0) { // (the riding lamps stand last)
        b.ride[0] = scene.ride.period;
        b.ride[1] = RoomLight::Ride::kParked;
        while (b.ride[2] < static_cast<float>(lamps) && !RoomLight::Ride::parked(scene.lamps[static_cast<size_t>(b.ride[2])].place[1])) ++b.ride[2];
        b.ride[3] = static_cast<float>(lamps) - b.ride[2];
    }
    std::memcpy(b.air_at, scene.air.at, 12);
    std::memcpy(b.air_step, scene.air.step, 12);
    std::memcpy(b.air_count, scene.air.count, 12);
    b.air_count[3] = cells;
    b.first[1] = scene.room_solid;
    b.first[2] = scene.room_solid + scene.room_cut;
    b.first[3] = b.first[2] + scene.glow_solid;
    const uint32_t many[4] = {triangles, static_cast<uint32_t>(scene.vertices.size()), static_cast<uint32_t>(scene.materials.size()), lamps};
    std::memcpy(b.many, many, sizeof(many));
    b.more[1] = static_cast<uint32_t>(scene.bulbs.size() / 4);
    b.more[2] = bursts;
    if (bursts != 0) {
        // Each burst's places, as often as their share of its light says.
        std::vector<float> list(size_t{8} * kBurstPlaces * 4, 0.0f);
        for (uint32_t i = 0; i < bursts; ++i) {
            const std::vector<float>& p = scene.bursts[i].points;
            float sum = 0;
            for (size_t k = 3; k < p.size(); k += 4) sum += std::max(p[k], 0.0f);
            float so_far = 0;
            size_t k = 0;
            for (uint32_t j = 0; j < kBurstPlaces; ++j) {
                if (p.empty()) { // (its light is that of faces the rays meet: Material::burst)
                    list[(size_t{i} * kBurstPlaces + j) * 4 + 3] = -1;
                    continue;
                }
                const float at = (static_cast<float>(j) + 0.5f) / kBurstPlaces * sum;
                while (k + 4 < p.size() && so_far + std::max(p[k + 3], 0.0f) < at) so_far += std::max(p[k + 3], 0.0f), k += 4;
                std::memcpy(&list[(size_t{i} * kBurstPlaces + j) * 4], &p[k], 12);
                list[(size_t{i} * kBurstPlaces + j) * 4 + 3] = scene.bursts[i].from;
            }
            b.burst_left[i] = scene.bursts[i].seen;
        }
        make_of(places, list.data(), list.size() * 4);
        b.burst_places = to(places.address);
        std::memcpy(b.burst_middle, settings.burst_middle, 12);
    }
    const auto tell = [&] { put(block, &b, sizeof(b)); };

    step("points laid");
    Store grid_rows, listed_rows, reached, owners, others, next, now, seen[2], before[3];
    std::vector<RoomGrid> grids;
    uint32_t points = 0;
    if (!lay_points(scene, settings.points, {}, grids, points)) throw Failed{"too many points, or none"};
    count_rays(points);
    make_of(grid_rows, grids.data(), grids.size() * sizeof(RoomGrid));
    b.grids = to(grid_rows.address);
    make(reached, VkDeviceSize{std::max(triangles, cells)} * lamps * 4);
    b.reached = to(reached.address);
    b.more[0] = points;
    tell();
    step("which lamps reach which triangle");
    spread(Passes::kReachedPass, triangles * lamps, 64, fewer(kReachedRays));
    std::vector<float> gives(size_t{triangles} * lamps), shares, sums;
    std::vector<uint32_t> listed;
    get(reached, gives.data(), gives.size() * 4);
    step("each triangle's lamps chosen");
    for (uint32_t t = 0; first_lamp_everywhere(scene) && t < triangles; ++t) {
        if (grids[t].steps != 0) gives[size_t{t} * lamps] = std::max(gives[size_t{t} * lamps], 2e-3f);
    }
    choose_lamps(lamps, gives, listed, shares, sums);
    std::vector<uint8_t> more_lamps(triangles, 0);
    for (uint32_t t = 0; t < triangles; ++t) {
        const float* const e = &gives[size_t{t} * lamps];
        more_lamps[t] = std::any_of(e, e + lamps, [](float x) { return x > 0; });
    }
    put(reached, gives.data(), gives.size() * 4);
    make_of(listed_rows, listed.data(), listed.size() * 4);
    b.listed = to(listed_rows.address);

    // What each point sees of its lamps; then again where a shadow's edge
    // lies, on finer points (the others keep what they have).
    const auto lay = [&] {
        for (uint32_t t = 0; t < triangles; ++t) grids[t].start |= more_lamps[t] != 0 ? 8u : 0u;
        put(grid_rows, grids.data(), grids.size() * sizeof(RoomGrid));
        std::vector<uint32_t> of(points);
        for (uint32_t t = 0; t < triangles; ++t) {
            if (grids[t].steps == 0) continue;
            const uint32_t n = ((grids[t].steps & 0xFFFF) + 1) * ((grids[t].steps >> 16) + 1) * ((grids[t].start & 4) != 0 ? 2 : 1);
            std::fill_n(of.begin() + grids[t].first, n, t);
        }
        make_of(owners, of.data(), of.size() * 4);
        make(others, VkDeviceSize{points} * 4);
        for (Store& s : seen) make(s, VkDeviceSize{points} * 4);
        b.owners = to(owners.address);
        b.others = to(others.address);
        for (int i = 0; i < 2; ++i) b.seen[i] = to(seen[i].address);
        b.more[0] = points;
        tell();
    };
    lay();
    step("what each point sees of its lamps");
    spread(Passes::kSeenPass, points, 64, fewer(kSomeRays));
    const uint32_t usual = points / std::max(tracer.times_.back().pieces, 1u); // (points in a piece)
    step("where shadows have their edges");
    if (settings.points.finer > 1) {
        std::vector<uint32_t> had[2];
        for (int i = 0; i < 2; ++i) {
            had[i].resize(points);
            get(seen[i], had[i].data(), size_t{points} * 4);
        }
        const std::vector<uint8_t> finer = shadow_edges(grids, listed, shares, sums, had[0].data(), had[1].data(), scene.sun);
        if (std::find(finer.begin(), finer.end(), 1) != finer.end()) {
            std::vector<RoomGrid> again;
            const uint32_t before_points = points;
            uint32_t more = 0;
            if (lay_points(scene, settings.points, finer, again, more)) {
                for (uint32_t t = 0; t < triangles; ++t) {
                    if (again[t].steps == grids[t].steps) again[t].before = grids[t].first;
                }
                grids = std::move(again);
                points = more;
                count_rays(points);
                Store* const from[3] = {&others, &seen[0], &seen[1]};
                for (int i = 0; i < 3; ++i) { // (what was found so far: kept under another name)
                    before[i] = *from[i];
                    *from[i] = {};
                    b.before[i] = to(before[i].address);
                }
                b.more[3] = before_points;
                lay();
                step("the same on finer points there"); // (between many that are only copied: no larger pieces for that)
                spread(Passes::kSeenPass, points, 64, fewer(kSomeRays), 0, 2 * usual);
                b.more[3] = 0;
                for (Store& s : before) let_go(s);
            }
        }
    }

    step("memory for the light thrown on");
    Store burst_direct, burst_next, burst_now;
    make(next, VkDeviceSize{points} * 4);
    make(now, VkDeviceSize{points} * 4);
    b.next = to(next.address);
    b.now = to(now.address);
    if (bursts != 0) {
        make(burst_direct, VkDeviceSize{points} * 16);
        make(burst_next, VkDeviceSize{points} * 16);
        make(burst_now, VkDeviceSize{points} * 8);
        b.burst_direct = to(burst_direct.address);
        b.burst_next = to(burst_next.address);
        b.burst_now = to(burst_now.address);
    }
    tell();
    if (bursts != 0) {
        step("the bursts' own light");
        spread(Passes::kBurstsPass, points, 64, fewer(kBurstRays));
    }
    for (uint32_t turn = 0; turn < kTurns; ++turn) {
        static constexpr const char* kNames[kTurns] = {"light thrown on: from what shines", "light thrown on: once", "light thrown on: twice"};
        step(kNames[turn]);
        spread(Passes::kThrownPass, points, 64, fewer(kThrownRays[turn]), turn);
        step("evened out");
        spread(Passes::kEvenPass, points, 64, kEvenOver, turn);
    }
    if (bursts != 0) {
        let_go(burst_direct);
        let_go(burst_next);
    }
    let_go(next);
    let_go(others);

    step("the lamps' light in the air");
    spread(Passes::kAirLampsPass, cells * lamps, 64, fewer(16));
    std::vector<float> through(size_t{cells} * lamps);
    get(reached, through.data(), through.size() * 4);
    // Each cell's lamps: the brightest at its corners, and how much of each gets to each corner.
    const auto brightness = [&](uint32_t l, uint32_t cell) {
        const uint32_t x = cell % scene.air.count[0], y = cell / scene.air.count[0] % scene.air.count[1], z = cell / (scene.air.count[0] * scene.air.count[1]);
        const float at[3] = {scene.air.at[0] + static_cast<float>(x) * scene.air.step[0], scene.air.at[1] + static_cast<float>(y) * scene.air.step[1],
                             scene.air.at[2] + static_cast<float>(z) * scene.air.step[2]};
        const RoomLight::Lamp& q = scene.lamps[l];
        float way[3], squared = 0, a = 0;
        for (int i = 0; i < 3; ++i) {
            way[i] = q.place[i] - at[i];
            squared += way[i] * way[i];
        }
        squared = std::max(squared, 1e-3f);
        for (int i = 0; i < 3; ++i) a -= way[i] / std::sqrt(squared) * q.way[i];
        float sum = 0;
        for (int k = 0; k < std::clamp(static_cast<int>(q.cones), 0, 4); ++k) {
            if (a <= q.cone[k][1]) continue;
            const float w = std::clamp((a - q.cone[k][1]) / std::max(1e-4f, q.cone[k][0] - q.cone[k][1]), 0.0f, 1.0f);
            sum += (0.2126f * q.colour[k][0] + 0.7152f * q.colour[k][1] + 0.0722f * q.colour[k][2]) * w * w * (3 - 2 * w);
        }
        return sum * (1e6f / std::max(squared, 1e5f) / 3.14159f);
    };
    std::vector<float> bright(through.size());
    for (uint32_t c = 0; c < cells; ++c) {
        for (uint32_t l = 0; l < lamps; ++l) {
            const size_t i = size_t{c} * lamps + l;
            bright[i] = through[i] > 0 ? through[i] * brightness(l, c) : 0.0f;
        }
    }
    out.air_lamps.assign(size_t{cells} * 2, UINT32_MAX);
    out.air_seen.assign(size_t{cells} * 16, 0);
    std::vector<std::pair<float, uint32_t>> order(lamps);
    const uint32_t row = scene.air.count[0], layer = row * scene.air.count[1];
    for (uint32_t z = 0; z + 1 < scene.air.count[2]; ++z) {
        for (uint32_t y = 0; y + 1 < scene.air.count[1]; ++y) {
            for (uint32_t x = 0; x + 1 < row; ++x) {
                const uint32_t cell = z * layer + y * row + x;
                const auto corner = [&](uint32_t k) { return cell + (k & 1) + (k >> 1 & 1) * row + (k >> 2) * layer; };
                float sum = 0;
                for (uint32_t l = 0; l < lamps; ++l) {
                    float most = 0;
                    for (uint32_t k = 0; k < 8; ++k) most = std::max(most, bright[size_t{corner(k)} * lamps + l]);
                    sum += most;
                    order[l] = {-most, l};
                }
                const uint32_t kept = std::min(lamps, 8u);
                std::partial_sort(order.begin(), order.begin() + kept, order.end());
                uint32_t n = 0;
                for (uint32_t k = 0; k < kept; ++k) {
                    if (!(-order[k].first > 0.02f * sum && -order[k].first > 1e-3f)) continue;
                    const uint32_t l = order[k].second, shift = 8 * (n & 3);
                    uint32_t& word = out.air_lamps[size_t{cell} * 2 + (n >> 2)];
                    word = (word & ~(255u << shift)) | l << shift;
                    for (uint32_t q = 0; q < 8; ++q) {
                        const float share = std::clamp(through[size_t{corner(q)} * lamps + l], 0.0f, 1.0f);
                        out.air_seen[size_t{cell} * 16 + n * 2 + (q >> 2)] |= static_cast<uint32_t>(std::lround(share * 255)) << (8 * (q & 3));
                    }
                    ++n;
                }
            }
        }
    }
    share_air(scene.air.count, lamps, through, out.air_lamps, out.air_seen);
    put(reached, through.data(), through.size() * 4);
    step("light in the air");
    Store air, air_bursts;
    make(air, VkDeviceSize{cells} * 144);
    b.air = to(air.address);
    if (bursts != 0) {
        make(air_bursts, VkDeviceSize{cells} * 288);
        b.air_bursts = to(air_bursts.address);
    }
    tell();
    spread(Passes::kAirPass, cells, 1, fewer(256));
    if (bursts != 0) spread(Passes::kAirBurstsPass, cells, 1, fewer(128));

    step("back from the card");
    out.rest.resize(points);
    get(now, out.rest.data(), size_t{points} * 4);
    join_corners(scene, settings.points, grids, out.rest);
    for (int i = 0; i < 2; ++i) {
        out.seen[i].resize(points);
        get(seen[i], out.seen[i].data(), size_t{points} * 4);
    }
    out.air.resize(size_t{cells} * 36);
    get(air, out.air.data(), out.air.size() * 4);
    out.bursts = bursts;
    if (bursts != 0) {
        out.burst_seen.resize(size_t{points} * 2);
        get(burst_now, out.burst_seen.data(), out.burst_seen.size() * 4);
        std::vector<float> all_of(size_t{cells} * 72);
        get(air_bursts, all_of.data(), all_of.size() * 4);
        out.burst_air.resize(size_t{cells} * 36);
        for (size_t i = 0; i < out.burst_air.size(); ++i) out.burst_air[i] = half(all_of[2 * i]) | static_cast<uint32_t>(half(all_of[2 * i + 1])) << 16;
    }

    step("the room put together");
    out.vertices.reserve(scene.vertices.size());
    for (const RoomScene::Vertex& v : scene.vertices) {
        RoomLight::Vertex o{};
        std::memcpy(o.place, v.place, 12);
        std::memcpy(o.normal, v.normal, 12);
        std::memcpy(o.tangent, v.tangent, 12);
        std::memcpy(o.across, v.across, 12);
        o.u = v.uv[0];
        o.v = v.uv[1];
        std::memcpy(o.colour, v.colour, 16);
        out.vertices.push_back(o);
    }
    out.triangles.reserve(triangles);
    for (uint32_t t = 0; t < triangles; ++t) {
        RoomLight::Triangle o{};
        std::memcpy(o.corner, scene.triangles[t].corner, 12);
        o.mesh = scene.triangles[t].material;
        o.first = grids[t].first;
        o.steps = grids[t].steps;
        o.start = grids[t].start & 7;
        o.lamps[0] = listed[size_t{t} * 2];
        o.lamps[1] = listed[size_t{t} * 2 + 1];
        out.triangles.push_back(o);
    }
    for (const RoomScene::Material& m : scene.materials) out.meshes.push_back(m.mesh);
    out.lamps = scene.lamps;
    out.bulbs = scene.bulbs;
    out.pictures = scene.pictures;
    std::memcpy(out.grid, scene.air.count, 12);
    std::memcpy(out.grid_at, scene.air.at, 12);
    std::memcpy(out.grid_step, scene.air.step, 12);
    out.beams = scene.beams;
    std::memcpy(out.gloss, scene.gloss, sizeof(out.gloss));
    out.added = scene.added;
    out.marks = scene.marks;
    out.settings = scene.settings;
    out.ride = scene.ride;
    out.shown = scene.shown;
    out.look = scene.look;
    out.eye = scene.eye;
    out.own_looks = scene.own_looks;
    out.loose = scene.loose;
    out.painted = scene.painted;
    out.plain = scene.plain;
    out.water = scene.water;
    out.small_looks = scene.small_looks;
    out.shades = scene.shades;
    out.under_water = scene.under_water;
    out.as_is = scene.as_is;
    out.small_painted = scene.small_painted;
    std::copy(scene.sky_low, scene.sky_low + 3, out.sky);
    out.field = scene.field;
    out.flares = scene.flares;
    out.pulses = scene.pulses;
    out.passings = scene.passings;
    out.outdoors = scene.outdoors;
    out.sight = scene.sight;
    out.hair = scene.hair;
    out.thrown = scene.thrown;
    out.deep_snow = scene.deep_snow;
    out.plain_maps = scene.plain_maps;
    out.backs = scene.backs;
    out.plain_mirrors = scene.plain_mirrors;
    out.bright_mirrors = scene.bright_mirrors;
    out.lamps_in_water = scene.lamps_in_water;
    out.sky_colour = scene.sky_colour;
    out.drawn = scene.drawn;
    out.strongest_leads = scene.strongest_leads;
    std::string why;
    if (!out.sound(why)) throw Failed{"what came out is not sound: " + why};
    out.mean_colours();
    if (!out.outdoors) out.mark_joints(); // (by day such a place is the inside of a stall, and its air would be the meadow's)
    end();
}

// ---------------------------------------------------------------- outside

RoomTracer::RoomTracer(TracerDevice device) : device_(std::move(device)) {}
RoomTracer::~RoomTracer() = default;

bool RoomTracer::prepare(std::string& why) {
    if (passes_ != nullptr) return true;
    auto made = std::make_unique<Passes>(device_.device);
    try {
        made->make();
    } catch (const Failed& f) {
        why = f.why;
        return false;
    }
    passes_ = std::move(made);
    return true;
}

bool RoomTracer::trace(const RoomScene& scene, const TracerSettings& settings, RoomLight& out, std::string& why) {
    out = {};
    times_.clear();
    if (!scene_sound(scene, why) || !prepare(why)) return false;
    try {
        Work work(*this, settings);
        work.all(scene, out);
    } catch (const Failed& f) {
        why = f.why;
        return false;
    } catch (const std::bad_alloc&) {
        why = "no memory";
        return false;
    }
    if (settings.say_times) {
        for (const Time& t : times_) {
            std::fprintf(stderr, "ttt2: GPU: traced light: %-36s %7.1f ms, the card %7.1f in %3u pieces, longest %.1f\n", t.what.c_str(), t.whole, t.card, t.pieces, t.longest);
        }
    }
    return true;
}

} // namespace cafe::gpu::vk
