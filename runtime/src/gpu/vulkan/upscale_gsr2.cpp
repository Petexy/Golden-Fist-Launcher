// Snapdragon GSR 2 (gsr2.h) as the upscaler: display.ini's upscaler gsr2, in
// FSR's place in the slot (upscale.cpp) with the jitter, the depth and the
// motion vectors FSR has. Two fragment passes: the vectors and the depth's
// edges at the render size; the picture into UpscaleFrame::output and, at the
// same time, into the history (two attachments of one pass: no copy). For
// phones and handhelds: about a third of FSR 3's time there.
//
//   TTT2_GSR2=own         each pixel with its own vector, not that of the nearest to the camera of 3 x 3
//                         (which takes a moving fighter's outline along: smooth, not in steps)
//   TTT2_GSR2=full        full floats
//   TTT2_GSR2=narrow      its filter as Qualcomm's sample sets it (kWidest)
//   TTT2_GSR2=fail        as if it could not be made: GSR 1 in its place

#include "gpu/vulkan/gsr2.h"
#include "gpu/vulkan/renderer.h"

#include "cafe/runtime.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cafe::gpu::vk {
namespace {

constexpr const char* kVertexShader = R"(#version 460
layout(location = 0) out vec2 at;
void main() {
    at = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(at * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr VkFormat kMotionFormat = VK_FORMAT_R16G16B16A16_SFLOAT, kOutputFormat = VK_FORMAT_R8G8B8A8_UNORM,
                   kHistoryFormat = VK_FORMAT_A2B10G10R10_UNORM_PACK32; // (as many bytes as the output)

// The stretch its filter is made for, at the most. As wide as Qualcomm's
// sample sets it for a stretch of 2, the filter's weight goes through zero
// between the scene's pixels: a grid of dots on fighters that move.
constexpr float kWidest = 1.3f;

} // namespace

struct Renderer::Upscale::Gsr2 {
    VkDescriptorSetLayout sets[2] = {};
    VkPipelineLayout layouts[2] = {};
    VkPipeline pipelines[2] = {};
    Image motion, history[2];
    uint32_t newest = 0;     // the history written last
    float widest = kWidest;
    uint32_t still = 0;      // title frames the camera has not moved
    // GPU time: a ring of three timestamps (before, between the passes, after).
    static constexpr uint32_t kTimed = 16;
    VkQueryPool queries = VK_NULL_HANDLE;
    bool query_written[kTimed] = {};
    uint32_t query_next = 0;
    double convert_ms = 0, upscale_ms = 0;
    uint64_t timed = 0;
};

bool Renderer::upscale_gsr2_start() {
    Upscale& u = upscale_;
    const auto ready = [&] {
        u.gsr2 = u.gsr2_made;
        u.gsr2->still = 0;
        std::fprintf(stderr, "ttt2: upscale: Snapdragon GSR 2, %ux%u -> %ux%u\n", render_w_, render_h_, picture_w_, picture_h_);
        return true;
    };
    if (u.gsr2_made != nullptr) return ready(); // (its pipelines know no size)
    const char* v = std::getenv("TTT2_GSR2");
    const std::string test = v != nullptr ? v : "";
    gsr2::Options options;
    options.half = test.find("full") == std::string::npos;
    options.dilate = test.find("own") == std::string::npos;
    std::vector<uint32_t> codes[2];
    for (const int pass : {0, 1}) {
        std::string why;
        codes[pass] = gsr2::fragment_code(pass == 0 ? gsr2::Pass::kConvert : gsr2::Pass::kUpscale, options, why);
        if (test == "fail") codes[pass].clear(), why = "TTT2_GSR2=fail";
        if (codes[pass].empty()) {
            std::fprintf(stderr, "ttt2: upscale: no Snapdragon GSR 2: %s (GSR 1 in its place)\n", why.c_str());
            return false;
        }
    }
    auto* g = new Upscale::Gsr2;
    g->widest = test.find("narrow") != std::string::npos ? 1000.0f : kWidest;
    const auto module = [&](const std::vector<uint32_t>& code) {
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = code.size() * 4;
        mci.pCode = code.data();
        VkShaderModule made = VK_NULL_HANDLE;
        VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &made));
        return made;
    };
    VkShaderModule vs;
    {
        shaderc_compilation_result_t r = shaderc_compile_into_spv(compiler_, kVertexShader, std::strlen(kVertexShader),
                                                                  shaderc_vertex_shader, "gsr2_vertex", "main", nullptr);
        if (shaderc_result_get_compilation_status(r) != shaderc_compilation_status_success) {
            fatal("Vulkan: GSR 2's vertex shader does not compile: %s", shaderc_result_get_error_message(r));
        }
        const uint32_t* words = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(r));
        vs = module({words, words + shaderc_result_get_length(r) / 4});
        shaderc_result_release(r);
    }
    for (int pass = 0; pass < 2; ++pass) {
        const uint32_t images = pass == 1 ? 3 : 2;
        VkDescriptorSetLayoutBinding bindings[4]{};
        for (uint32_t i = 0; i <= images; ++i) {
            bindings[i] = {i, i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1,
                           VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        }
        VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dli.flags = set_layout_flags();
        dli.bindingCount = images + 1;
        dli.pBindings = bindings;
        VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dli, nullptr, &g->sets[pass]));
        const VkPushConstantRange range{VK_SHADER_STAGE_FRAGMENT_BIT, 0, 2 * sizeof(float)};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.setLayoutCount = 1;
        pli.pSetLayouts = &g->sets[pass];
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &range;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &g->layouts[pass]));
        note_set_layout(g->layouts[pass], g->sets[pass]);

        const VkShaderModule fs = module(codes[pass]);
        const VkPipelineShaderStageCreateInfo stages[2] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr}};
        const VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState blend[2]{};
        blend[0].colorWriteMask = blend[1].colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                                            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        const uint32_t outputs = pass == 0 ? 1 : 2;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = outputs;
        cb.pAttachments = blend;
        const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynamic;
        const VkFormat formats[2] = {pass == 0 ? kMotionFormat : kOutputFormat, kHistoryFormat};
        VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
        ri.colorAttachmentCount = outputs;
        ri.pColorAttachmentFormats = formats;
        VkGraphicsPipelineCreateInfo gpi{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gpi.pNext = &ri;
        gpi.stageCount = 2;
        gpi.pStages = stages;
        gpi.pVertexInputState = &vi;
        gpi.pInputAssemblyState = &ia;
        gpi.pViewportState = &vp;
        gpi.pRasterizationState = &rs;
        gpi.pMultisampleState = &ms;
        gpi.pColorBlendState = &cb;
        gpi.pDynamicState = &dyn;
        gpi.layout = g->layouts[pass];
        VK_CHECK(vkCreateGraphicsPipelines(ctx_.device, pipeline_cache_, 1, &gpi, nullptr, &g->pipelines[pass]));
        vkDestroyShaderModule(ctx_.device, fs, nullptr);
    }
    vkDestroyShaderModule(ctx_.device, vs, nullptr);
    VkQueryPoolCreateInfo qci{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qci.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qci.queryCount = 3 * Upscale::Gsr2::kTimed;
    if (vkCreateQueryPool(ctx_.device, &qci, nullptr, &g->queries) != VK_SUCCESS) g->queries = VK_NULL_HANDLE;
    u.gsr2_made = g;
    return ready();
}

void Renderer::upscale_gsr2_stop() {
    Upscale::Gsr2& g = *upscale_.gsr2;
    for (Image* i : {&g.motion, &g.history[0], &g.history[1]}) {
        if (i->image != VK_NULL_HANDLE) destroy_image(*i);
    }
    upscale_.gsr2 = nullptr;
}

// The slot's frame into f.output, whole; false: it lacks something (the
// caller's bilinear stretch, and no history after it).
bool Renderer::upscale_gsr2(const UpscaleFrame& f) {
    Upscale& u = upscale_;
    Upscale::Gsr2& g = *u.gsr2;
    if (f.motion == nullptr || f.depth_view == VK_NULL_HANDLE || f.motion->width != f.render_size.width ||
        f.motion->height != f.render_size.height) {
        return false;
    }
    if (g.motion.image == VK_NULL_HANDLE || g.motion.width != f.render_size.width || g.motion.height != f.render_size.height) {
        if (g.motion.image != VK_NULL_HANDLE) {
            submit(true);
            destroy_image(g.motion);
        }
        g.motion = create_image(kMotionFormat, VK_IMAGE_ASPECT_COLOR_BIT, f.render_size.width, f.render_size.height, 1, 1,
                                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                VK_IMAGE_VIEW_TYPE_2D);
    }
    bool reset = f.reset || f.restart;
    if (g.history[0].image == VK_NULL_HANDLE || g.history[0].width != f.output_size.width || g.history[0].height != f.output_size.height) {
        if (g.history[0].image != VK_NULL_HANDLE) submit(true);
        for (Image& h : g.history) {
            if (h.image != VK_NULL_HANDLE) destroy_image(h);
            h = create_image(kHistoryFormat, VK_IMAGE_ASPECT_COLOR_BIT, f.output_size.width, f.output_size.height, 1, 1,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_VIEW_TYPE_2D);
        }
        reset = true;
    }
    if (reset) g.still = 0;
    else if (!f.extra) g.still = f.camera_still ? g.still + 1 : 0;

    const float rw = static_cast<float>(f.render_size.width), rh = static_cast<float>(f.render_size.height);
    const float ow = static_cast<float>(f.output_size.width), oh = static_cast<float>(f.output_size.height);
    gsr2::Params p{};
    p.render_size[0] = rw, p.render_size[1] = rh;
    p.output_size[0] = ow, p.output_size[1] = oh;
    p.render_size_rcp[0] = 1 / rw, p.render_size_rcp[1] = 1 / rh;
    p.output_size_rcp[0] = 1 / ow, p.output_size_rcp[1] = 1 / oh;
    p.jitter[0] = f.jitter[0], p.jitter[1] = f.jitter[1]; // (as FSR's: +x right, +y down)
    // (As Qualcomm's sample sets them; it stretches alike across and down,
    // the title's scene may be narrower: the two factors' mean.)
    const float area = ow * oh / (rw * rh);
    p.scale_ratio[0] = std::min(std::sqrt(area), g.widest);
    p.scale_ratio[1] = std::min(20.0f, area * area * area);
    p.camera_fov = std::tan((f.camera_fov_y > 0 ? f.camera_fov_y : 0.8f) / 2) * ow / oh;
    p.min_lerp_contribution = g.still > 5 ? 0.3f : 0.0f;
    p.reset = reset ? 1.0f : 0.0f;
    p.same_camera = f.camera_still ? 1 : 0;
    VkDeviceSize offset = 0;
    std::memcpy(upload(sizeof p, std::max<VkDeviceSize>(ctx_.properties.limits.minUniformBufferOffsetAlignment, 16), offset), &p,
                sizeof p);

    if (rendering_) end_rendering();
    barrier();
    const VkCommandBuffer c = cmd();
    uint32_t slot = UINT32_MAX;
    if (g.queries != VK_NULL_HANDLE) {
        slot = g.query_next;
        g.query_next = (g.query_next + 1) % Upscale::Gsr2::kTimed;
        if (g.query_written[slot]) {
            uint64_t ts[3];
            if (vkGetQueryPoolResults(ctx_.device, g.queries, 3 * slot, 3, sizeof ts, ts, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
                ts[1] >= ts[0] && ts[2] >= ts[1]) {
                const double tick = ctx_.properties.limits.timestampPeriod * 1e-6;
                g.convert_ms += static_cast<double>(ts[1] - ts[0]) * tick;
                g.upscale_ms += static_cast<double>(ts[2] - ts[1]) * tick;
                ++g.timed;
            }
        }
        vkCmdResetQueryPool(c, g.queries, 3 * slot, 3);
        vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, g.queries, 3 * slot);
        g.query_written[slot] = true;
    }
    const Image& last = g.history[g.newest];
    Image& next = g.history[g.newest ^ 1];
    for (int pass = 0; pass < 2; ++pass) {
        const VkExtent2D size = pass == 0 ? f.render_size : f.output_size;
        VkRenderingAttachmentInfo ca[2]{};
        for (int i = 0; i < 2; ++i) {
            ca[i].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            ca[i].imageView = pass == 0 ? g.motion.view : i == 0 ? f.output->view : next.view;
            ca[i].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            ca[i].loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
            ca[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        }
        VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
        info.renderArea = {{0, 0}, size};
        info.layerCount = 1;
        info.colorAttachmentCount = pass == 0 ? 1 : 2;
        info.pColorAttachments = ca;
        vkCmdBeginRendering(c, &info);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, g.pipelines[pass]);
        const VkViewport viewport{0, 0, static_cast<float>(size.width), static_cast<float>(size.height), 0, 1};
        const VkRect2D scissor{{0, 0}, size};
        vkCmdSetViewport(c, 0, 1, &viewport);
        vkCmdSetScissor(c, 0, 1, &scissor);
        const VkDescriptorBufferInfo buffer{ring_.buffer(), offset, sizeof p};
        const VkDescriptorImageInfo images[2][3] = {{{u.nearest, f.depth_view, VK_IMAGE_LAYOUT_GENERAL},
                                                     {u.nearest, f.motion->view, VK_IMAGE_LAYOUT_GENERAL}},
                                                    {{u.linear, last.view, VK_IMAGE_LAYOUT_GENERAL},
                                                     {u.nearest, g.motion.view, VK_IMAGE_LAYOUT_GENERAL},
                                                     {u.nearest, f.colour_view, VK_IMAGE_LAYOUT_GENERAL}}};
        const uint32_t count = pass == 1 ? 4 : 3;
        VkWriteDescriptorSet writes[4]{};
        for (uint32_t i = 0; i < count; ++i) {
            writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[i].dstBinding = i;
            writes[i].descriptorCount = 1;
            writes[i].descriptorType = i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            if (i == 0) writes[i].pBufferInfo = &buffer;
            else writes[i].pImageInfo = &images[pass][i - 1];
        }
        bind_descriptors(c, VK_PIPELINE_BIND_POINT_GRAPHICS, g.layouts[pass], count, writes);
        const float depth_scale[2] = {rw / static_cast<float>(f.depth->width), rh / static_cast<float>(f.depth->height)};
        vkCmdPushConstants(c, g.layouts[pass], VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof depth_scale, depth_scale);
        vkCmdDraw(c, 3, 1, 0, 0);
        vkCmdEndRendering(c);
        barrier();
        if (slot != UINT32_MAX) vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, g.queries, 3 * slot + 1 + pass);
    }
    g.newest ^= 1;
    bound_pipeline_ = nullptr; // (ours and its state are bound now)
    dynamic_valid_ = false;
    return true;
}

double Renderer::upscale_gsr2_ms() {
    Upscale::Gsr2& g = *upscale_.gsr2;
    const double n = g.timed != 0 ? static_cast<double>(g.timed) : 1.0;
    const double ms = (g.convert_ms + g.upscale_ms) / n;
    g.convert_ms = g.upscale_ms = 0;
    g.timed = 0;
    return ms;
}

} // namespace cafe::gpu::vk
