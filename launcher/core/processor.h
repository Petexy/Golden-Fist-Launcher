#pragma once

// The kinds of PC the launcher, its kit and the game program are built for. Each program is built for one of them
// and works with files of that one only (its updates, the libraries and compilers it finds). What depends on it is a
// parameter of the functions that look at it, this program's own by default, so that the tests check both on both.

namespace launcher {

enum class Processor { x86_64, aarch64 };

#if defined(__aarch64__) || defined(_M_ARM64)
inline constexpr Processor kProcessor = Processor::aarch64;
#else
inline constexpr Processor kProcessor = Processor::x86_64;
#endif

// The machine an ELF file is for (e_machine, the bytes 18 and 19, little-endian): 62 is x86-64, 183 AArch64.
constexpr unsigned elf_machine(Processor processor) { return processor == Processor::aarch64 ? 183 : 62; }

} // namespace launcher
