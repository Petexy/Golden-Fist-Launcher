// Stream-out without vertexPipelineStoresAndAtomics (Context::vertex_stores
// false: many phones' drivers; TTT2_GPU_FORCE=streamout elsewhere): a
// stream-out draw's writes made by a compute pass before the draw. Its
// vertex shader is translated as a compute shader that runs it once per
// vertex and instance and keeps only its stores
// (ShaderEnvironment::compute_stream_out); Latte writes each vertex's
// output at its index, so the order the invocations run in does not
// matter, as it does not for a vertex shader's stores.

#include "gpu/vulkan/renderer.h"

#include "latte/shader_abi.h"

#include <shaderc/shaderc.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cafe::gpu::vk {
namespace {

using namespace latte;

// The vertex stage's bindings of a draw (create_layout in draw.cpp), for a
// compute shader, and the push constants of its job (StreamOutJob).
VkPipelineLayout create_stream_out_layout(const Context& ctx, uint32_t textures, bool registers, uint32_t blocks,
                                          bool push, VkDescriptorSetLayout& set) {
    std::vector<VkDescriptorSetLayoutBinding> bindings;
    const auto add = [&](uint32_t binding, VkDescriptorType type) {
        bindings.push_back({binding, type, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr});
    };
    add(abi::kDrawConstantsBinding, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    if (registers) add(abi::kVsRegistersBinding, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    for (uint32_t bank = 0; bank < 16; ++bank) {
        if (blocks & (1u << bank)) add(abi::kVsBlockBinding + bank, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
    }
    for (uint32_t slot = 0; slot < abi::kTextureSlots; ++slot) {
        if (textures & (1u << slot)) add(abi::kVsTextureBinding + slot, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER);
    }
    VkDescriptorSetLayoutCreateInfo dci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dci.flags = push ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR : 0;
    dci.bindingCount = static_cast<uint32_t>(bindings.size());
    dci.pBindings = bindings.data();
    VK_CHECK(vkCreateDescriptorSetLayout(ctx.device, &dci, nullptr, &set));
    const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
    VkPipelineLayoutCreateInfo lci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    lci.setLayoutCount = 1;
    lci.pSetLayouts = &set;
    lci.pushConstantRangeCount = 1;
    lci.pPushConstantRanges = &range;
    VkPipelineLayout layout;
    VK_CHECK(vkCreatePipelineLayout(ctx.device, &lci, nullptr, &layout));
    return layout;
}

bool vertex_binding(uint32_t b) {
    return b == abi::kDrawConstantsBinding || b == abi::kVsRegistersBinding ||
           (b >= abi::kVsTextureBinding && b < abi::kVsTextureBinding + abi::kTextureSlots) ||
           (b >= abi::kVsBlockBinding && b < abi::kVsBlockBinding + 16);
}

// TTT2_GPU_AB's "so" frames: words written at a device address.
constexpr const char* kFillShader = R"(#version 460
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require
layout(local_size_x = 64) in;
layout(buffer_reference, std430, buffer_reference_align = 4) writeonly buffer Words { uint w[]; };
layout(push_constant) uniform Fill { uvec2 address; uint words; uint value; } fill;
void main() {
    uint i = gl_GlobalInvocationID.x + gl_GlobalInvocationID.y * gl_NumWorkGroups.x * 64u;
    if (i < fill.words) Words(fill.address).w[i] = fill.value;
}
)";

} // namespace

void Renderer::stream_out_dispatch(const ShaderModule* cs, uint32_t write_count, const VkWriteDescriptorSet* writes,
                                   VkDeviceAddress indices, uint32_t count, uint32_t instances) {
    if (count == 0 || instances == 0) return;
    const TranslatedShader& info = cs->info;
    const bool sets = draw_sets_ || !ctx_.push_descriptors;
    const uint64_t key = uint64_t{info.texture_mask} | (uint64_t{info.uses_registers} << 18) |
                         (uint64_t{info.block_mask} << 19) | (uint64_t{sets} << 35);
    auto [layout_it, fresh] = so_layouts_.try_emplace(key, VK_NULL_HANDLE);
    if (fresh) {
        VkDescriptorSetLayout set = VK_NULL_HANDLE;
        layout_it->second = create_stream_out_layout(ctx_, info.texture_mask, info.uses_registers, info.block_mask,
                                                     ctx_.push_descriptors && !sets, set);
        note_set_layout(layout_it->second, set, sets);
    }
    const VkPipelineLayout layout = layout_it->second;
    VkPipeline& pipeline = so_pipelines_[sets][cs];
    if (pipeline == VK_NULL_HANDLE) {
        VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT,
                     cs->module, "main", nullptr};
        cpi.layout = layout;
        VK_CHECK(vkCreateComputePipelines(ctx_.device, pipeline_cache_, 1, &cpi, nullptr, &pipeline));
    }
    // The draw's descriptors of the vertex stage (the pixel shader's are
    // not in this layout).
    VkWriteDescriptorSet own[64];
    uint32_t own_count = 0;
    for (uint32_t i = 0; i < write_count && own_count < std::size(own); ++i) {
        if (vertex_binding(writes[i].dstBinding)) own[own_count++] = writes[i];
    }
    end_rendering(); // (no dispatch within a rendering pass)
    const VkCommandBuffer c = cmd();
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    bind_descriptors(c, VK_PIPELINE_BIND_POINT_COMPUTE, layout, own_count, own, nullptr, sets);
    const uint32_t job[4] = {static_cast<uint32_t>(indices), static_cast<uint32_t>(indices >> 32), count,
                             indices != 0 ? 1u : 0u};
    vkCmdPushConstants(c, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof job, job);
    const uint32_t groups = (count + 63) / 64;
    const uint32_t most = ctx_.properties.limits.maxComputeWorkGroupCount[0];
    if (groups > most) {
        static bool told = false;
        if (!told) std::fprintf(stderr, "ttt2: gpu: stream-out by compute: a draw of %u vertices cut to %u\n", count, most * 64);
        told = true;
    }
    vkCmdDispatch(c, std::min(groups, most), std::min(instances, ctx_.properties.limits.maxComputeWorkGroupCount[1]), 1);
    profile_mark("stream-out by compute", count, instances, 0);
}

void Renderer::poison_stream_out(const latte::abi::DrawConstants& dc, uint8_t mask, const uint16_t* strides,
                                 uint32_t vertices) {
    if (fill_pipeline_ == VK_NULL_HANDLE) {
        shaderc_compile_options_t options = shaderc_compile_options_initialize();
        shaderc_compile_options_set_target_env(options, shaderc_target_env_vulkan, shaderc_env_version_vulkan_1_3);
        shaderc_compilation_result_t result = shaderc_compile_into_spv(compiler_, kFillShader, std::strlen(kFillShader),
                                                                       shaderc_compute_shader, "fill", "main", options);
        shaderc_compile_options_release(options);
        if (shaderc_result_get_compilation_status(result) != shaderc_compilation_status_success) {
            fatal("Vulkan: the fill shader does not compile: %s", shaderc_result_get_error_message(result));
        }
        VkShaderModuleCreateInfo mci{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
        mci.codeSize = shaderc_result_get_length(result);
        mci.pCode = reinterpret_cast<const uint32_t*>(shaderc_result_get_bytes(result));
        VkShaderModule module;
        VK_CHECK(vkCreateShaderModule(ctx_.device, &mci, nullptr, &module));
        shaderc_result_release(result);
        const VkPushConstantRange range{VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
        VkPipelineLayoutCreateInfo pli{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges = &range;
        VK_CHECK(vkCreatePipelineLayout(ctx_.device, &pli, nullptr, &fill_layout_));
        VkComputePipelineCreateInfo cpi{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
        cpi.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main",
                     nullptr};
        cpi.layout = fill_layout_;
        VK_CHECK(vkCreateComputePipelines(ctx_.device, VK_NULL_HANDLE, 1, &cpi, nullptr, &fill_pipeline_));
        vkDestroyShaderModule(ctx_.device, module, nullptr);
    }
    end_rendering();
    const VkCommandBuffer c = cmd();
    bool filled = false;
    for (uint32_t i = 0; i < 4; ++i) {
        if (!((mask >> i) & 1) || dc.so[i].size == 0 || strides[i] == 0) continue;
        const uint32_t words = static_cast<uint32_t>(std::min<uint64_t>(dc.so[i].size, uint64_t{vertices} * strides[i]) / 4);
        if (words == 0) continue;
        // (gstore's address: the word the buffer's first byte is in.)
        const VkDeviceAddress address = (dc.so[i].address_lo & ~3u) | uint64_t{dc.so[i].address_hi} << 32;
        const uint32_t job[4] = {static_cast<uint32_t>(address), static_cast<uint32_t>(address >> 32), words, 0xFFFFFFFFu};
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, fill_pipeline_);
        vkCmdPushConstants(c, fill_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof job, job);
        const uint32_t groups = (words + 63) / 64;
        const uint32_t gx = std::min(groups, 65535u);
        vkCmdDispatch(c, gx, (groups + gx - 1) / gx, 1);
        filled = true;
    }
    if (filled) barrier();
}

void Renderer::stream_out_check(const ShaderModule* cs, const latte::abi::DrawConstants& dc, uint8_t mask,
                                const uint16_t* strides, uint32_t vertices, uint32_t write_count,
                                const VkWriteDescriptorSet* writes, VkDeviceAddress indices, uint32_t count,
                                uint32_t instances) {
    abi::DrawConstants aside = dc;
    const size_t first = so_checks_.size();
    for (uint32_t i = 0; i < 4; ++i) {
        if (!((mask >> i) & 1) || dc.so[i].size == 0 || strides[i] == 0 || (dc.so[i].address_lo & 3) != 0) continue;
        const uint32_t bytes =
            static_cast<uint32_t>(std::min<uint64_t>(dc.so[i].size, uint64_t{vertices} * strides[i])) & ~3u;
        const VkDeviceAddress at = dc.so[i].address_lo | uint64_t{dc.so[i].address_hi} << 32;
        SoCheck k;
        // (Guest memory only: with shadows the output is in video memory.)
        if (bytes == 0 || bytes > ring_.chunk_size() / 4 || !guest_.guest_address(at, bytes, k.guest)) continue;
        k.bytes = bytes;
        k.stride = strides[i];
        k.draw = static_cast<uint32_t>(so_checks_.size());
        std::memset(upload(bytes, 16, k.computed), 0xFF, bytes); // (what it leaves out stays ones)
        upload(bytes, 16, k.left);
        k.turns = ring_turns_[k.computed / ring_.chunk_size()] + ring_turns_[k.left / ring_.chunk_size()];
        const VkDeviceAddress to = ring_.address() + k.computed;
        aside.so[i] = {static_cast<uint32_t>(to), static_cast<uint32_t>(to >> 32), bytes, 0};
        so_checks_.push_back(k);
    }
    if (so_checks_.size() == first) return;
    const VkDeviceSize align = std::max<VkDeviceSize>(ctx_.properties.limits.minUniformBufferOffsetAlignment, 16);
    VkDeviceSize offset = 0;
    std::memcpy(upload(sizeof(aside), align, offset), &aside, sizeof(aside));
    const VkDescriptorBufferInfo info{ring_.buffer(), offset, sizeof(aside)};
    VkWriteDescriptorSet own[64];
    const uint32_t n = std::min<uint32_t>(write_count, std::size(own));
    for (uint32_t i = 0; i < n; ++i) {
        own[i] = writes[i];
        if (own[i].dstBinding == abi::kDrawConstantsBinding) own[i].pBufferInfo = &info;
    }
    stream_out_dispatch(cs, n, own, indices, count, instances);
}

// After the draw: what its vertex shader wrote, next to compute's.
void Renderer::stream_out_check_copy() {
    end_rendering(); // (and a barrier: the draw's stores done)
    bool copied = false;
    for (SoCheck& k : so_checks_) {
        if (k.copied) continue;
        k.copied = true;
        VkBuffer buffer;
        VkDeviceSize offset;
        if (!guest_.locate(k.guest, k.bytes, buffer, offset)) continue;
        const VkBufferCopy region{offset, k.left, k.bytes};
        vkCmdCopyBuffer(cmd(), buffer, ring_.buffer(), 1, &region);
        copied = true;
    }
    if (copied) barrier();
}

void Renderer::stream_out_check_report() {
    uint64_t words = 0, same = 0, lost = 0, ones = 0, ulp_max = 0, near[4] = {};
    // (TTT2_SO_CHECK_DUMP=dir: both, per buffer, to files.)
    static const char* dump = std::getenv("TTT2_SO_CHECK_DUMP");
    static uint32_t round = 0;
    for (const SoCheck& k : so_checks_) {
        if (dump != nullptr && ring_turns_[k.computed / ring_.chunk_size()] + ring_turns_[k.left / ring_.chunk_size()] == k.turns) {
            for (const auto& [what, at] : {std::pair{"computed", k.computed}, std::pair{"left", k.left}}) {
                char name[512];
                std::snprintf(name, sizeof name, "%s/so_%03u_%03u_%08X_s%u_%s.bin", dump, round, k.draw, k.guest, k.stride, what);
                if (FILE* f = std::fopen(name, "wb")) {
                    std::fwrite(ring_.mapped() + at, 1, k.bytes, f);
                    std::fclose(f);
                }
            }
        }
        if (!k.copied || ring_turns_[k.computed / ring_.chunk_size()] + ring_turns_[k.left / ring_.chunk_size()] != k.turns) {
            ++lost; // (the ring came round: written over; or the draw was not made)
            continue;
        }
        const auto* a = reinterpret_cast<const uint32_t*>(ring_.mapped() + k.computed);
        const auto* b = reinterpret_cast<const uint32_t*>(ring_.mapped() + k.left);
        for (uint32_t i = 0; i < k.bytes / 4; ++i) {
            ++words;
            if (a[i] == b[i]) {
                ++same;
                continue;
            }
            if (a[i] == 0xFFFFFFFFu) ++ones; // (not written by compute)
            // Apart in units in the last place, as floats (ordered as integers).
            const auto ordered = [](uint32_t v) -> int64_t { return v & 0x80000000u ? -int64_t{v & 0x7FFFFFFFu} : int64_t{v}; };
            const uint64_t ulp = static_cast<uint64_t>(std::llabs(ordered(a[i]) - ordered(b[i])));
            ulp_max = std::max(ulp_max, ulp);
            ++near[ulp <= 1 ? 0 : ulp <= 4 ? 1 : ulp <= 64 ? 2 : 3];
        }
    }
    std::fprintf(stderr,
                 "ab: so-check: %zu buffers (%llu written over), %llu words: %llu the same, %llu apart (1 ulp %llu, 2-4 %llu, "
                 "5-64 %llu, more %llu; largest %llu ulp; left ones by compute %llu)\n",
                 so_checks_.size(), static_cast<unsigned long long>(lost), static_cast<unsigned long long>(words),
                 static_cast<unsigned long long>(same), static_cast<unsigned long long>(words - same),
                 static_cast<unsigned long long>(near[0]), static_cast<unsigned long long>(near[1]),
                 static_cast<unsigned long long>(near[2]), static_cast<unsigned long long>(near[3]),
                 static_cast<unsigned long long>(ulp_max), static_cast<unsigned long long>(ones));
    so_checks_.clear();
    ++round;
}

} // namespace cafe::gpu::vk
