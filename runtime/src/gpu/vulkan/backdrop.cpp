// A menu's background behind the 3D scene.
//
// The title lays its scene's picture into the TV image first, whole and
// opaque, and draws the 2D layer over it. The character select's movie
// begins with a background over the whole screen, which would hide the
// models standing there (title/select_models.cpp). So the draws of that
// background go into a picture of our own (the backdrop), and the next
// frame's scene begins with it: drawn over the scene's image where the title
// has just cleared it. All that follows is as over a stage: the title's own
// blending of hair and glow, traced light, upscalers, neural rendering, a
// picture wider than 16:9. The background is a frame late, which its slow
// drift does not show.
//
// The title does not show its scene's values as they are: the last pass of
// its post processing takes them times a factor (2 to 2.5) and adds a
// colour, by the settings of the room it drew last. The backdrop goes in
// with that taken back, so that it is shown as it was drawn.
//
// Once the scene is in the TV image, the backdrop goes over it again, itself,
// wherever the scene still holds nothing else: a scene rendered smaller
// would show it blurred, and an upscaler that remembers earlier pictures
// leaves a veil of the models that stood there over its dots.
//
// Which draws are the background's: the movie's first, a picture as large
// as the screen, and the particles over it, which add their light and come
// from one texture. What comes next, the first art or the dark band, is
// blended over; no art's own light is in that texture. What the title draws
// before the background, and so hides under it (a ghost battle's panel about
// the ranks, there before its time), goes into the backdrop with it.
//
// Extra frames (interpolate.cpp) draw the background again, a part of a
// frame earlier: each has a backdrop of its own, so that every picture shows
// it one whole frame late and none goes back.

#include "gpu/vulkan/renderer.h"

#include "gpu/gpu.h"
#include "gpu/latte.h"

#include "cafe/runtime.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>

#include <shaderc/shaderc.h>

namespace cafe::gpu::vk {
namespace {

using namespace latte;

constexpr const char* kVertexShader = R"(#version 460
layout(push_constant) uniform Part { vec4 rect; } part; // x, y, width, height, over the image's size
layout(location = 0) out vec2 at;
void main() {
    vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    at = part.rect.xy + p * part.rect.zw;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";
constexpr const char* kFragmentShader = R"(#version 460
layout(push_constant) uniform Shown { layout(offset = 16) vec4 back; } shown; // what to take away, the factor
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(location = 0) in vec2 at;
layout(location = 0) out vec4 colour;
void main() { colour = vec4(textureLod(picture, at, 0.0).rgb * shown.back.w - shown.back.rgb, 1.0); }
)";
// The backdrop where the scene's pixel there and those around it are all as
// they were filled (to less than a step of its 8 bits).
constexpr const char* kKeepShader = R"(#version 460
layout(push_constant) uniform Filled { layout(offset = 16) vec4 back; vec2 size; vec2 jitter; } filled;
layout(set = 0, binding = 0) uniform sampler2D picture;
layout(set = 0, binding = 1) uniform sampler2D scene;
layout(location = 0) in vec2 at;
layout(location = 0) out vec4 colour;
void main() {
    const ivec2 here = ivec2(floor(at * filled.size + filled.jitter));
    for (int i = 0; i < 9; ++i) {
        const ivec2 pixel = clamp(here + ivec2(i % 3 - 1, i / 3 - 1), ivec2(0), ivec2(filled.size) - 1);
        const vec3 was = textureLod(picture, (vec2(pixel) + 0.5 - filled.jitter) / filled.size, 0.0).rgb * filled.back.w - filled.back.rgb;
        if (any(greaterThan(abs(texelFetch(scene, pixel, 0).rgb - clamp(was, 0.0, 1.0)), vec3(0.75 / 255.0)))) discard;
    }
    colour = vec4(textureLod(picture, at, 0.0).rgb, 1.0);
}
)";

// The last pass's pixel shaders: the scene alone, with its glow, with the
// glow and what a fade needs. Each ends in (scene + a) * factor + colour.
constexpr uint64_t kLastPasses[] = {0x5D443AE7B52F95EF, 0xEFA5B3DCADFA3055, 0x6D07529269FF74E6};
constexpr uint32_t kSettings = 6, kColourRow = 13, kFactorRow = 15, kAddedRow = 16; // its constants (the first has no colour)

} // namespace

// A picture of the title's frame begins: the frame itself (0) or its n-th
// extra one (kPictures: another view of it, without a backdrop).
void Renderer::backdrop_begin(uint32_t picture) {
    Backdrop& b = backdrop_;
    b.picture = picture;
    b.step = Backdrop::kNotYet;
    b.scene = b.filled = false;
    b.from = b.into = nullptr;
    if (picture != 0) return;
    if (b.used_frame == 0 || frame_number_ - b.used_frame < kUnusedFrames) return;
    b.used_frame = 0;
    for (Target& t : b.pictures) {
        if (t.image.image == VK_NULL_HANDLE) continue;
        wait_value(t.used_value);
        destroy_image(t.image);
    }
}

// The pipeline that fills the scene (0) or keeps the background in the TV
// image (1), for images of this format.
VkPipeline Renderer::backdrop_pipeline(uint32_t which, VkFormat format) {
    Backdrop& b = backdrop_;
    VkPipeline& pipeline = b.pipelines[which];
    if (pipeline != VK_NULL_HANDLE && b.formats[which] == format) return pipeline;
    if (pipeline != VK_NULL_HANDLE) {
        submit(true);
        vkDestroyPipeline(ctx_.device, pipeline, nullptr);
    }
    b.formats[which] = format;
    if (b.layout == VK_NULL_HANDLE) {
        VkSamplerCreateInfo sci{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        sci.addressModeU = sci.addressModeV = sci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sci.magFilter = sci.minFilter = VK_FILTER_LINEAR;
        VK_CHECK(vkCreateSampler(ctx_.device, &sci, nullptr, &b.sampler));
        const VkDescriptorSetLayoutBinding bindings[2] = {
            {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
            {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        };
        VkDescriptorSetLayoutCreateInfo dli{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dli.flags = set_layout_flags();
        dli.bindingCount = 2;
        dli.pBindings = bindings;
        VkDescriptorSetLayout set = VK_NULL_HANDLE;
        VK_CHECK(vkCreateDescriptorSetLayout(ctx_.device, &dli, nullptr, &set));
        const VkPushConstantRange ranges[2] = {{VK_SHADER_STAGE_VERTEX_BIT, 0, 4 * sizeof(float)},
                                               {VK_SHADER_STAGE_FRAGMENT_BIT, 4 * sizeof(float), sizeof b.fill}};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.setLayoutCount = 1;
        pli.pSetLayouts = &set;
        pli.pushConstantRangeCount = 2;
        pli.pPushConstantRanges = ranges;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &b.layout));
        note_set_layout(b.layout, set);
    }
    const auto module = [&](const char* source, shaderc_shader_kind kind) {
        shaderc_compile_options_t options = shaderc_compile_options_initialize();
        shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
        shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler_, source, std::strlen(source), kind, "backdrop", "main", options);
        shaderc_compile_options_release(options);
        if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
            fatal("Vulkan: the backdrop's shader does not compile: %s", shaderc_result_get_error_message(result));
        }
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = shaderc_result_get_length(result);
        mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        VkShaderModule made = VK_NULL_HANDLE;
        VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &made));
        shaderc_result_release(result);
        return made;
    };
    const VkShaderModule vs = module(kVertexShader, shaderc_vertex_shader), fs = module(which == 0 ? kFragmentShader : kKeepShader, shaderc_fragment_shader);
    const VkPipelineShaderStageCreateInfo stages[2] = {
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vs, "main", nullptr},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fs, "main", nullptr},
    };
    const VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    vp.viewportCount = vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend{}; // (the fourth component stays as the title left it)
    blend.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1;
    cb.pAttachments = &blend;
    const VkDynamicState dynamic[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dyn{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dynamic;
    VkPipelineRenderingCreateInfo ri{VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &format;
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
    gpi.layout = b.layout;
    VK_CHECK(vkCreateGraphicsPipelines(ctx_.device, pipeline_cache_, 1, &gpi, nullptr, &pipeline));
    vkDestroyShaderModule(ctx_.device, vs, nullptr);
    vkDestroyShaderModule(ctx_.device, fs, nullptr);
    return pipeline;
}

// One of the two over `size` of an image, in a pass of its own; `rect` is
// the part of the backdrop it shows.
void Renderer::backdrop_pass(uint32_t which, const Target& into, VkExtent2D size, const float rect[4]) {
    Backdrop& b = backdrop_;
    const VkPipeline pipeline = backdrop_pipeline(which, into.image.format);
    if (rendering_) end_rendering();
    else barrier();
    const VkCommandBuffer c = cmd();
    VkRenderingAttachmentInfo ca{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    ca.imageView = into.image.view;
    ca.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
    ca.loadOp = which == 0 ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color = into.clear_color;
    VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
    info.renderArea = {{0, 0}, {into.image.width, into.image.height}};
    info.layerCount = 1;
    info.colorAttachmentCount = 1;
    info.pColorAttachments = &ca;
    vkCmdBeginRendering(c, &info);
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    const VkViewport viewport{0, 0, static_cast<float>(size.width), static_cast<float>(size.height), 0, 1};
    const VkRect2D scissor{{0, 0}, size};
    vkCmdSetViewport(c, 0, 1, &viewport);
    vkCmdSetScissor(c, 0, 1, &scissor);
    const VkDescriptorImageInfo images[2] = {{b.sampler, b.from->image.view, VK_IMAGE_LAYOUT_GENERAL},
                                             {b.sampler, b.into->image.view, VK_IMAGE_LAYOUT_GENERAL}};
    VkWriteDescriptorSet writes[2] = {{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}, {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET}};
    for (uint32_t i = 0; i < 2; ++i) {
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[i].pImageInfo = &images[i];
    }
    bind_descriptors(c, VK_PIPELINE_BIND_POINT_GRAPHICS, b.layout, which == 0 ? 1 : 2, writes); // (the scene is not read while it is filled)
    vkCmdPushConstants(c, b.layout, VK_SHADER_STAGE_VERTEX_BIT, 0, 4 * sizeof(float), rect);
    vkCmdPushConstants(c, b.layout, VK_SHADER_STAGE_FRAGMENT_BIT, 4 * sizeof(float), sizeof b.fill, &b.fill);
    vkCmdDraw(c, 3, 1, 0, 0);
    vkCmdEndRendering(c);
    barrier();
    bound_pipeline_ = nullptr; // (ours and its state are bound now)
    dynamic_valid_ = false;
}

// The title cleared the picture of its scene, `width` of its columns wide:
// the scene begins with the last frame's backdrop.
void Renderer::backdrop_scene(Target& scene, uint32_t width) {
    Backdrop& b = backdrop_;
    if (b.picture == 0) b.wanted = models_before_background();
    if (!b.wanted || b.picture >= Backdrop::kPictures) return;
    b.scene = true;
    // (An extra frame whose like was left out the frame before: this frame's own, just drawn.)
    const uint64_t frame = replaying_ ? frame_number_ - 1 : frame_number_;
    const Target* from = &b.pictures[b.picture];
    if (from->image.image == VK_NULL_HANDLE || from->written_frame + 1 != frame) from = &b.pictures[0];
    if (from->image.image == VK_NULL_HANDLE || (from->written_frame + 1 != frame && (b.picture == 0 || from->written_frame != frame))) return;
    const VkExtent2D size{std::min(scaled(width, scene.scale.x), scene.image.width), scene.image.height};
    b.from = from;
    b.into = &scene;
    for (uint32_t i = 0; i < 3; ++i) b.fill.back[i] = b.added[i] / b.factor;
    b.fill.back[3] = 1.0f / b.factor;
    b.fill.size[0] = static_cast<float>(size.width), b.fill.size[1] = static_cast<float>(size.height);
    // (Moved by the upscaler's jitter, as the scene's draws are.)
    for (uint32_t i = 0; i < 2; ++i) b.fill.jitter[i] = upscale_.jitter_on ? upscale_.jitter[i] : 0.0f;
    const float rect[4] = {-b.fill.jitter[0] / b.fill.size[0], -b.fill.jitter[1] / b.fill.size[1], 1.0f, 1.0f};
    backdrop_pass(0, scene, size, rect);
    scene.clear_aspect &= ~VK_IMAGE_ASPECT_COLOR_BIT;
    scene.written = stamp();
    b.filled = true;
    if (tracing()) std::fprintf(stderr, "trace: backdrop %u into 0x%08X, %ux%u\n", b.picture, scene.address, size.width, size.height);
}

// A draw into a picture of the scene's size, without depth: the last pass
// of its post processing says how its values are shown.
void Renderer::backdrop_shown(const Registers& regs, const abi::DrawConstants& dc) {
    uint64_t hash = 0;
    program(regs[reg::SQ_PGM_START_PS] << 8, regs[reg::SQ_PGM_START_PS + 4] << 3, hash);
    const auto known = std::find(std::begin(kLastPasses), std::end(kLastPasses), hash);
    if (known == std::end(kLastPasses)) return;
    constexpr uint32_t kBytes = (kAddedRow + 1) * 16;
    const abi::Buffer& settings = dc.ps_cb[kSettings];
    DeviceBytes at;
    if (settings.size < kBytes || !locate_bytes(settings.address_lo | uint64_t{settings.address_hi} << 32, kBytes, at) || at.host == nullptr) return;
    float rows[kAddedRow + 1][4];
    std::memcpy(rows, at.host, sizeof rows);
    const float factor = rows[kFactorRow][0];
    if (!(factor > 0.1f && factor < 32.0f)) return;
    Backdrop& b = backdrop_;
    b.factor = factor;
    for (uint32_t i = 0; i < 3; ++i) b.added[i] = rows[kAddedRow][0] * factor + (known == std::begin(kLastPasses) ? 0.0f : rows[kColourRow][i]);
    if (tracing()) std::fprintf(stderr, "trace: backdrop: the scene is shown times %g plus %g %g %g\n", static_cast<double>(factor), static_cast<double>(b.added[0]), static_cast<double>(b.added[1]), static_cast<double>(b.added[2]));
}

// A draw of the 2D layer into the TV image, after such a scene: the backdrop
// where it is one of the background's, else null.
const Target* Renderer::backdrop_draw(const Registers& regs, const Target& tv) {
    Backdrop& b = backdrop_;
    if (b.step == Backdrop::kOver) return nullptr;
    Target& own = b.pictures[b.picture];
    const uint32_t at = kResourceBase + resource::kPsTexture * resource::kWords * 4;
    const uint32_t texture = regs[at + 8];
    if (b.step == Backdrop::kNotYet) {
        b.step = Backdrop::kBefore;
        b.before = 0;
        b.used_frame = frame_number_;
        if (b.filled) backdrop_keep(const_cast<Target&>(tv)); // (before this picture's is drawn: it reads the last)
        if (own.image.image == VK_NULL_HANDLE || own.image.width != tv.image.width || own.image.height != tv.image.height ||
            own.image.format != tv.image.format) {
            if (own.image.image != VK_NULL_HANDLE) {
                submit(true); // (nothing recorded reads the old one any more)
                destroy_image(own.image);
            }
            own.image = create_image(tv.image.format, VK_IMAGE_ASPECT_COLOR_BIT, tv.image.width, tv.image.height, 1, 1,
                                     VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                                         VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                     VK_IMAGE_VIEW_TYPE_2D);
        }
        // To the draws it is the TV image (its address says so: boxed()).
        own.address = tv.address;
        own.end = tv.end;
        own.format = tv.format;
        own.pitch = tv.pitch;
        own.height = tv.height;
        own.tile_mode = tv.tile_mode;
        own.base_reg = tv.base_reg;
        own.scale = tv.scale;
        own.clear_aspect = VK_IMAGE_ASPECT_COLOR_BIT;
        own.clear_color = {{0, 0, 0, 1}};
        own.written_frame = replaying_ ? frame_number_ - 1 : frame_number_;
    }
    if (b.step == Backdrop::kBefore) {
        const uint32_t width = ((regs[at] >> 19) & 0x1FFF) + 1, height = (regs[at + 4] & 0x1FFF) + 1;
        if (width == 1280 && height == 720) {
            b.step = Backdrop::kPicture;
        } else if (++b.before > Backdrop::kMostBefore) { // (no background: nothing to put behind)
            b.step = Backdrop::kOver;
            return nullptr;
        }
    } else {
        const bool adds = ((regs[reg::CB_COLOR_CONTROL] >> 8) & 1) && ((regs[reg::CB_BLEND0_CONTROL] >> 8) & 0x1F) == 1; // (over ONE of what is there)
        if (!adds || (b.step == Backdrop::kPieces && texture != b.texture)) {
            b.step = Backdrop::kOver;
            if (!b.filled) backdrop_show(own, const_cast<Target&>(tv));
            return nullptr;
        }
        b.step = Backdrop::kPieces;
        b.texture = texture;
    }
    note_used(own);
    return &own;
}

// The scene is in the TV image: the backdrop itself where only that is seen.
void Renderer::backdrop_keep(Target& tv) {
    constexpr float kWhole[4] = {0, 0, 1, 1};
    change_target(tv);
    do_clear(tv);
    backdrop_pass(1, tv, {tv.image.width, tv.image.height}, kWhole);
    tv.written = stamp();
    note_target_written(&tv);
}

// The first frame of a scene, which had no backdrop to begin with: the
// background over it as the title has it, the models from the next one on.
void Renderer::backdrop_show(const Target& own, Target& tv) {
    change_target(tv);
    do_clear(tv);
    copy_image(own.image, tv.image);
    tv.written = stamp();
    note_target_written(&tv);
}

} // namespace cafe::gpu::vk
