// SPDX-License-Identifier: MIT
#pragma once
namespace ttt2nr {
#ifdef _WIN32
// Whether std::filesystem takes narrow strings for UTF-8 here (nr_paths_win.cpp): false when the compiler's library
// converts another way than the one this was written for.
bool narrow_paths_are_utf8();
#else
inline bool narrow_paths_are_utf8() { return true; }
#endif
}  // namespace ttt2nr
