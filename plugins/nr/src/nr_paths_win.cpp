// SPDX-License-Identifier: MIT
// Windows: narrow paths are UTF-8 in this DLL, the engine's as well as ours.
//
// The engine takes std::filesystem's narrow strings for UTF-8, as GCC's library has them. llvm-mingw's (libc++) takes
// the PC's code page: in a user folder with a letter that is not in it, path::string() throws, and a file that is there
// "does not exist", which the engine would take for a missing optional shader. libc++ converts in two functions of its
// own; CMakeLists.txt has the linker give this DLL these two in their place (--wrap).
#include <cstddef>
#include <filesystem>
#include <string>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include "nr_paths_win.h"

// (std::__fs::filesystem::__char_to_wide(const string&, wchar_t*, size_t), __wide_to_char(const wstring&, char*, size_t):
// the size needed when there is no room given.)
extern "C" size_t __wrap__ZNSt3__14__fs10filesystem14__char_to_wideERKNS_12basic_stringIcNS_11char_traitsIcEENS_9allocatorIcEEEEPwy(
    const std::string& text, wchar_t* out, size_t room) {
    if (text.empty()) return 0;
    return size_t(MultiByteToWideChar(CP_UTF8, 0, text.data(), int(text.size()), out, out ? int(room) : 0));
}
extern "C" size_t __wrap__ZNSt3__14__fs10filesystem14__wide_to_charERKNS_12basic_stringIwNS_11char_traitsIwEENS_9allocatorIwEEEEPcy(
    const std::wstring& text, char* out, size_t room) {
    if (text.empty()) return 0;
    return size_t(WideCharToMultiByte(CP_UTF8, 0, text.data(), int(text.size()), out, out ? int(room) : 0, nullptr, nullptr));
}

namespace ttt2nr {

bool narrow_paths_are_utf8() {
    // (A letter no code page of Windows' has together with the other.)
    const std::string utf8 = "\xC5\xBC\xE6\xA0\xBC";
    try {
        const std::filesystem::path p(utf8);
        return p.native() == L"ż格" && p.string() == utf8;
    } catch (...) {
        return false;
    }
}

}  // namespace ttt2nr
