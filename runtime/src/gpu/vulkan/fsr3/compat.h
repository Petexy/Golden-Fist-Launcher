// Force-included (-include) into AMD's FidelityFX SDK 1.1.4 sources (runtime/third_party/fidelityfx-sdk-1.1.4) when
// they are built into the game as its built-in FSR 3.1: AMD writes them for MSVC on Windows. This supplies what
// GCC and Clang (Linux) and llvm-mingw's Clang (Windows) lack, so AMD's files stay as they are (the few lines that
// had to change are in runtime/third_party/fidelityfx-sdk-1.1.4.patch).
#pragma once

#ifdef __cplusplus
#include <bit>      // std::popcount (ffx_util.h)
#include <cmath>    // log2, floor (ffx_vk.cpp)
#include <cstdarg>
#include <cstdio>
#include <cstdlib>  // malloc, free (ffx_provider.h)
#include <cstring>  // memset, memcpy, strlen (ffx_provider.h, ffx_breadcrumbs_list.h)
#include <cwchar>
#include <locale>   // std::wstring_convert (ffx_vk.cpp, off Windows)
#include <mutex>    // std::mutex, std::lock_guard (ffx_vk.cpp; libc++ does not bring it in)
#include <codecvt>
#include <utility>  // std::forward (ffx_provider.h)
#else
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#endif

// The five entry points are linked in, not exported from a DLL (ffx_api.h, patched to leave a definition made here
// alone), and renamed by the build (runtime/fsr3.cmake) so they never meet AMD's own in amd_fidelityfx_*.dll.
#define FFX_API_ENTRY

// The context's opaque storage: AMD sizes it for Windows, where wchar_t has 2 bytes; with 4 (Linux) the context's
// pass names alone outgrow it (ffx_fsr3upscaler.h, patched to take this). 1 MiB, from the heap.
#define FFX_FSR3UPSCALER_CONTEXT_SIZE (1024 * 256)
#define FFX_FRAMEINTERPOLATION_CONTEXT_SIZE (1024 * 256)  // (frame generation's two, the same)
#define FFX_OPTICALFLOW_CONTEXT_SIZE (1024 * 256)

// How many dispatches of an effect may be on the GPU at once, one more (ffx_types.h, patched to take this): the
// backend destroys a dispatch's image views that many less one later. AMD's 4 are a frame and a half of frame
// generation, whose interpolation counts twice a frame.
#define FFX_MAX_QUEUED_FRAMES (8)

#ifndef _countof
#define _countof(array) (sizeof(array) / sizeof((array)[0]))
#endif

#if !defined(_WIN32) && defined(__cplusplus)
// MSVC's bounds-checked string functions, as AMD's code calls them. Copies that do not fit are cut and still end in
// a zero, which is all the SDK needs of them (names of resources and passes).
inline int wcscpy_s(wchar_t* destination, size_t size, const wchar_t* source) {
    if (destination == nullptr || size == 0) return 22;  // EINVAL
    size_t i = 0;
    for (; source != nullptr && source[i] != 0 && i + 1 < size; ++i) destination[i] = source[i];
    destination[i] = 0;
    return 0;
}
template <size_t N> inline int wcscpy_s(wchar_t (&destination)[N], const wchar_t* source) {
    return wcscpy_s(destination, N, source);
}
inline int strcpy_s(char* destination, size_t size, const char* source) {
    if (destination == nullptr || size == 0) return 22;
    size_t i = 0;
    for (; source != nullptr && source[i] != 0 && i + 1 < size; ++i) destination[i] = source[i];
    destination[i] = 0;
    return 0;
}
template <size_t N> inline int strcpy_s(char (&destination)[N], const char* source) {
    return strcpy_s(destination, N, source);
}
// Wide to narrow, at most `count` characters; the SDK's names are ASCII, anything else becomes '?'.
inline int wcstombs_s(size_t* converted, char* destination, size_t size, const wchar_t* source, size_t count) {
    if (destination == nullptr || size == 0) return 22;
    size_t i = 0;
    for (; source != nullptr && source[i] != 0 && i < count && i + 1 < size; ++i)
        destination[i] = (source[i] > 0 && source[i] < 0x80) ? static_cast<char>(source[i]) : '?';
    destination[i] = 0;
    if (converted != nullptr) *converted = i + 1;
    return 0;
}
#define sprintf_s snprintf
#define swprintf_s swprintf
#endif
