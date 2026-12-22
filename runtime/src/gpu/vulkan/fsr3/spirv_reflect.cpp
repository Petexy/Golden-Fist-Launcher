#include "spirv_reflect.h"

#include <algorithm>
#include <cstring>
#include <unordered_map>
#include <unordered_set>

namespace cafe::gpu::vk::fsr3 {
namespace {

// The SPIR-V numbers read here (the SPIR-V specification, "Binary Form").
enum : uint32_t {
    kMagic = 0x07230203u,
    kOpSourceContinued = 2,
    kOpSource = 3,
    kOpSourceExtension = 4,
    kOpName = 5,
    kOpMemberName = 6,
    kOpString = 7,
    kOpExtension = 10,
    kOpExtInstImport = 11,
    kOpMemoryModel = 14,
    kOpExecutionModeId = 331,
    kOpEntryPoint = 15,
    kOpExecutionMode = 16,
    kOpCapability = 17,
    kOpTypeImage = 25,
    kOpTypeSampler = 26,
    kOpTypeSampledImage = 27,
    kOpTypeArray = 28,
    kOpTypeRuntimeArray = 29,
    kOpTypeStruct = 30,
    kOpTypePointer = 32,
    kOpConstant = 43,
    kOpVariable = 59,
    kOpDecorate = 71,
    kOpMemberDecorate = 72,
    kOpTypeAccelerationStructure = 5341,
    kExecutionModelGLCompute = 5,
    kExecutionModeLocalSize = 17,
    kDecorationBlock = 2,
    kDecorationBufferBlock = 3,
    kDecorationNonWritable = 24,
    kDecorationBinding = 33,
    kDecorationDescriptorSet = 34,
    kStorageUniformConstant = 0,
    kStorageUniform = 2,
    kStorageBuffer = 12,
    kDimBuffer = 5,
};

std::string literal_string(const uint32_t* words, size_t count) {
    std::string s;
    for (size_t i = 0; i < count; ++i)
        for (int b = 0; b < 4; ++b) {
            const char c = static_cast<char>((words[i] >> (8 * b)) & 0xff);
            if (c == 0) return s;
            s.push_back(c);
        }
    return s;
}

struct Type {
    uint32_t op = 0;
    std::vector<uint32_t> operands; // the words after the result id
};

} // namespace

bool reflect_spirv(const uint32_t* words, size_t count, SpirvReflection& out, std::string& why) {
    out = SpirvReflection{};
    if (words == nullptr || count < 5 || words[0] != kMagic) {
        why = "not SPIR-V";
        return false;
    }
    std::unordered_map<uint32_t, std::string> names;
    std::unordered_map<uint32_t, Type> types;
    std::unordered_map<uint32_t, uint32_t> constants;
    std::unordered_map<uint32_t, uint32_t> bindings, sets;
    std::unordered_set<uint32_t> blocks, buffer_blocks, non_writable;
    std::unordered_map<uint32_t, std::pair<size_t, size_t>> struct_non_writable; // members marked, members
    struct Variable { uint32_t id, pointer_type, storage; };
    std::vector<Variable> variables;
    uint32_t entry = 0;

    for (size_t at = 5; at < count;) {
        const uint32_t op = words[at] & 0xffffu, length = words[at] >> 16;
        if (length == 0 || at + length > count) {
            why = "damaged SPIR-V";
            return false;
        }
        const uint32_t* w = words + at + 1;
        const size_t n = length - 1;
        switch (op) {
        case kOpName:
            if (n >= 2) names[w[0]] = literal_string(w + 1, n - 1);
            break;
        case kOpEntryPoint:
            if (n >= 3 && w[0] == kExecutionModelGLCompute && entry == 0) {
                entry = w[1];
                out.entry_point = literal_string(w + 2, n - 2);
            }
            break;
        case kOpExecutionMode:
            if (n >= 5 && w[1] == kExecutionModeLocalSize) {
                out.local_size[0] = w[2];
                out.local_size[1] = w[3];
                out.local_size[2] = w[4];
            }
            break;
        case kOpCapability:
            if (n >= 1) out.capabilities.push_back(w[0]);
            break;
        case kOpTypeImage: case kOpTypeSampler: case kOpTypeSampledImage: case kOpTypeArray:
        case kOpTypeRuntimeArray: case kOpTypeStruct: case kOpTypePointer: case kOpTypeAccelerationStructure:
            if (n >= 1) {
                Type& t = types[w[0]];
                t.op = op;
                t.operands.assign(w + 1, w + n);
                if (op == kOpTypeStruct) struct_non_writable[w[0]].second = n - 1;
            }
            break;
        case kOpConstant:
            if (n >= 3) constants[w[1]] = w[2];
            break;
        case kOpVariable:
            if (n >= 3) variables.push_back({w[1], w[0], w[2]});
            break;
        case kOpDecorate:
            if (n >= 2) {
                if (w[1] == kDecorationBinding && n >= 3) bindings[w[0]] = w[2];
                else if (w[1] == kDecorationDescriptorSet && n >= 3) sets[w[0]] = w[2];
                else if (w[1] == kDecorationBlock) blocks.insert(w[0]);
                else if (w[1] == kDecorationBufferBlock) buffer_blocks.insert(w[0]);
                else if (w[1] == kDecorationNonWritable) non_writable.insert(w[0]);
            }
            break;
        case kOpMemberDecorate:
            if (n >= 3 && w[2] == kDecorationNonWritable) struct_non_writable[w[0]].first++;
            break;
        default:
            break;
        }
        at += length;
    }
    if (entry == 0) {
        why = "no compute entry point";
        return false;
    }

    for (const Variable& v : variables) {
        if (v.storage != kStorageUniformConstant && v.storage != kStorageUniform && v.storage != kStorageBuffer)
            continue;
        auto pointer = types.find(v.pointer_type);
        if (pointer == types.end() || pointer->second.op != kOpTypePointer || pointer->second.operands.size() < 2)
            continue;
        uint32_t type = pointer->second.operands[1];
        uint32_t elements = 1;
        auto t = types.find(type);
        if (t != types.end() && (t->second.op == kOpTypeArray || t->second.op == kOpTypeRuntimeArray)) {
            if (t->second.op == kOpTypeRuntimeArray) {
                why = "a runtime array of descriptors";
                return false;
            }
            auto length = constants.find(t->second.operands.at(1));
            elements = length != constants.end() ? length->second : 1;
            type = t->second.operands.at(0);
            t = types.find(type);
        }
        if (t == types.end()) continue;
        if (!bindings.count(v.id)) continue; // not a descriptor (e.g. push constants)

        SpirvBinding b;
        b.name = names.count(v.id) ? names[v.id] : std::string();
        b.binding = bindings[v.id];
        b.set = sets.count(v.id) ? sets[v.id] : 0;
        b.count = elements;
        const Type& ty = t->second;
        if (ty.op == kOpTypeImage) {
            // operands: sampled type, dim, depth, arrayed, ms, sampled (1 sampled, 2 storage), format
            if (ty.operands.size() < 6 || ty.operands[1] == kDimBuffer) {
                why = "texel buffer " + b.name;
                return false;
            }
            (ty.operands[5] == 2 ? out.storage_textures : out.sampled_textures).push_back(b);
        } else if (ty.op == kOpTypeSampler) {
            out.samplers.push_back(b);
        } else if (ty.op == kOpTypeStruct) {
            if (b.name.empty()) b.name = names.count(type) ? names[type] : std::string();
            const bool storage = v.storage == kStorageBuffer || buffer_blocks.count(type);
            if (!storage) {
                out.constant_buffers.push_back(b);
            } else {
                const auto members = struct_non_writable[type];
                const bool read_only = non_writable.count(v.id) || (members.second > 0 && members.first >= members.second);
                (read_only ? out.read_buffers : out.storage_buffers).push_back(b);
            }
        } else {
            why = "unsupported descriptor " + b.name;
            return false;
        }
    }
    for (auto* list : {&out.constant_buffers, &out.sampled_textures, &out.storage_textures, &out.read_buffers,
                       &out.storage_buffers, &out.samplers})
        std::sort(list->begin(), list->end(), [](const SpirvBinding& a, const SpirvBinding& b) {
            return a.set != b.set ? a.set < b.set : a.binding < b.binding;
        });
    return true;
}

bool name_descriptors(std::vector<uint32_t>& code, const SpirvReflection& named, std::string& why) {
    if (code.size() < 5 || code[0] != kMagic) {
        why = "not SPIR-V";
        return false;
    }
    std::unordered_map<uint64_t, std::string> by_slot;  // set << 32 | binding
    for (const auto* list : {&named.constant_buffers, &named.sampled_textures, &named.storage_textures,
                             &named.read_buffers, &named.storage_buffers, &named.samplers})
        for (const SpirvBinding& b : *list) by_slot[uint64_t(b.set) << 32 | b.binding] = b.name;

    std::unordered_map<uint32_t, uint32_t> bindings, sets;
    std::unordered_set<uint32_t> has_name, variables;
    size_t insert_at = 0;
    bool in_header = true;
    for (size_t at = 5; at < code.size();) {
        const uint32_t op = code[at] & 0xffffu, length = code[at] >> 16;
        if (length == 0 || at + length > code.size()) {
            why = "damaged SPIR-V";
            return false;
        }
        const uint32_t* w = code.data() + at + 1;
        switch (op) {
        case kOpName: has_name.insert(w[0]); break;
        case kOpDecorate:
            if (length >= 4 && w[1] == kDecorationBinding) bindings[w[0]] = w[2];
            else if (length >= 4 && w[1] == kDecorationDescriptorSet) sets[w[0]] = w[2];
            break;
        case kOpVariable:
            if (length >= 4) variables.insert(w[1]);
            break;
        default: break;
        }
        // (Capabilities, extensions, imports, memory model, entry points, execution modes, then the debug section's
        // sources and names: new names go after the last of these.)
        if (in_header) {
            switch (op) {
            case kOpCapability: case kOpExtension: case kOpExtInstImport: case kOpMemoryModel: case kOpEntryPoint:
            case kOpExecutionMode: case kOpExecutionModeId: case kOpString: case kOpSourceExtension: case kOpSource:
            case kOpSourceContinued: case kOpName: case kOpMemberName:
                insert_at = at + length;
                break;
            default: in_header = false; break;
            }
        }
        at += length;
    }
    if (insert_at == 0) {
        why = "no module header";
        return false;
    }
    std::vector<std::pair<uint32_t, uint32_t>> descriptors(bindings.begin(), bindings.end());  // id, binding
    std::sort(descriptors.begin(), descriptors.end());  // (the same bytes every time)
    std::vector<uint32_t> names;
    for (const auto& [id, binding] : descriptors) {
        if (!variables.count(id) || has_name.count(id)) continue;
        const uint32_t set = sets.count(id) ? sets[id] : 0;
        auto found = by_slot.find(uint64_t(set) << 32 | binding);
        if (found == by_slot.end() || found->second.empty()) {
            why = "no name for set " + std::to_string(set) + " binding " + std::to_string(binding);
            return false;
        }
        const std::string& name = found->second;
        const size_t string_words = name.size() / 4 + 1;  // with its zero, padded with zeros
        names.push_back(uint32_t(2 + string_words) << 16 | kOpName);
        names.push_back(id);
        const size_t start = names.size();
        names.resize(start + string_words, 0);
        std::memcpy(names.data() + start, name.data(), name.size());
    }
    code.insert(code.begin() + static_cast<std::ptrdiff_t>(insert_at), names.begin(), names.end());
    return true;
}

} // namespace cafe::gpu::vk::fsr3
