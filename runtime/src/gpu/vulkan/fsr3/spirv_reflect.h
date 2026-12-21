#pragma once
// What a compute shader's SPIR-V binds, read from the module itself: the descriptor bindings of the built-in FSR
// 3.1's passes (shader_blobs.cpp), as AMD's shader compiler lists them beside its precompiled blobs.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace cafe::gpu::vk::fsr3 {

struct SpirvBinding {
    std::string name;   // the variable's name (a uniform block's instance name)
    uint32_t binding = 0;
    uint32_t set = 0;
    uint32_t count = 1; // array length
};

struct SpirvReflection {
    std::vector<SpirvBinding> constant_buffers;  // uniform blocks
    std::vector<SpirvBinding> sampled_textures;  // texture2D etc. (SRV)
    std::vector<SpirvBinding> storage_textures;  // image2D etc. (UAV)
    std::vector<SpirvBinding> read_buffers;      // storage buffers all read-only (SRV)
    std::vector<SpirvBinding> storage_buffers;   // other storage buffers (UAV)
    std::vector<SpirvBinding> samplers;
    std::vector<uint32_t> capabilities;          // OpCapability values
    std::string entry_point;                     // the GLCompute entry point's name
    uint32_t local_size[3] = {0, 0, 0};
};

// Each list sorted by binding. False, with why, for what is not a compute module or binds what the FSR backend
// cannot (texel buffers, combined image samplers, acceleration structures).
bool reflect_spirv(const uint32_t* words, size_t count, SpirvReflection& out, std::string& why);

// Gives the descriptors of `code` the names they have in `named`, the same shader built without optimisation:
// shaderc's optimiser drops every OpName, and AMD's backend binds FSR's resources by name. Matched by descriptor
// set and binding; OpName instructions are added where SPIR-V keeps them (debug section). False, with why, when a
// descriptor of `code` has no name in `named`.
bool name_descriptors(std::vector<uint32_t>& code, const SpirvReflection& named, std::string& why);

// SPIR-V capability numbers used in checks.
enum SpirvCapability : uint32_t {
    kSpirvFloat16 = 9,
    kSpirvInt16 = 22,
    kSpirvInt8 = 39,
    kSpirvStorageImageReadWithoutFormat = 55,
    kSpirvStorageImageWriteWithoutFormat = 56,
    kSpirvGroupNonUniform = 61,
    kSpirvStorageBuffer16BitAccess = 4433,
    kSpirvUniformAndStorageBuffer16BitAccess = 4434,
    kSpirvStoragePushConstant16 = 4435,
    kSpirvStorageInputOutput16 = 4436,
};

} // namespace cafe::gpu::vk::fsr3
