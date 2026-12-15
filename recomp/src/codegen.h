#pragma once

#include "program.h"

#include <cstdint>
#include <set>
#include <string>

namespace cafe::recomp {

// The functions whose paired-single quantized loads and stores (psq_l,
// psq_st) are inline: the sound engine's mixing loops, on their own thread
// (a quarter of its time went to the calls). Elsewhere each is a call: inline
// at all 62,000 sites they made the code a tenth larger and the title's main
// thread slower, on x86-64 and on a phone.
inline const std::set<uint32_t> kInlinePsq = {0x091753CC, 0x09185384, 0x09186360, 0x0918699C};

struct EmitOptions {
    bool comments = true; // disassembly comment above each instruction
    bool mid_hooks = true; // calls to the runtime before the instructions of mid_hooks.h
    std::set<uint32_t> inline_psq = kInlinePsq; // function addresses (FunctionInfo::address)
};

// The name of the runtime function called before the instruction at `address`.
std::string mid_hook_name(uint32_t address);

// C++ definition of one entry (function start or alternate entry). Symbols it
// calls are added to `referenced` so the caller can declare them.
std::string emit_entry(const Program& program, const Entry& entry,
                       const EmitOptions& options,
                       std::set<std::string>& referenced);

} // namespace cafe::recomp
