// Compilers other than MSVC (clang of the Android NDK: the Android game; gcc/clang on Linux): the MSVC names the code
// uses, mapped to their POSIX equivalents. Force-included (-include) by CMakeLists.txt when the compiler is not MSVC.
#pragma once
#if !defined(_MSC_VER)
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _fseeki64 fseeko
#define _ftelli64 ftello
#define strtok_s strtok_r
#define _strdup strdup
#define _atoi64 atoll
#define _strtoui64 strtoull
#include <stdlib.h>
#include <time.h>
// (lote 3, Linux) MSVC's localtime_s(dst, src): POSIX's localtime_r(src, dst); 0 on success
static inline int re_localtime_s_(struct tm* dst, const time_t* src) { return localtime_r(src, dst) ? 0 : 22; }
#define localtime_s re_localtime_s_
// MSVC's _putenv copies its "NAME=value"; POSIX's putenv keeps the pointer: a copy given to it (a few bytes, once)
static inline int re_putenv_(const char* s) { return putenv(strdup(s)); }
#define _putenv re_putenv_
#define _putenv_s(name, value) setenv((name), (value), 1)

static inline int re_strcpy_s_(char* dst, size_t cap, const char* src) {
    if (!dst || !cap) return 22;
    snprintf(dst, cap, "%s", src ? src : "");
    return 0;
}
#define strcpy_s re_strcpy_s_

// __declspec(thread), __declspec(align(n)), __declspec(noinline), __declspec(noreturn)
#define __declspec(x) RE_DECLSPEC_##x
#define RE_DECLSPEC_thread __thread
#define RE_DECLSPEC_noinline __attribute__((noinline))
#define RE_DECLSPEC_noreturn __attribute__((noreturn))
#define RE_DECLSPEC_dllimport
#define RE_DECLSPEC_dllexport __attribute__((visibility("default")))
#define RE_DECLSPEC_align(n) __attribute__((aligned(n)))
#endif

#if defined(__ANDROID__) && !defined(RE_NO_VK_RENAME)
// Android's libvulkan exports the Vulkan 1.1 core only: the 1.2 functions the app calls directly come through
// vkGetDeviceProcAddr (vkctx.c). Defined before <vulkan/vulkan.h> is read, so its prototype is renamed too.
#define vkGetBufferDeviceAddress re_vkGetBufferDeviceAddress
#define vkCmdBeginRendering re_vkCmdBeginRendering
#define vkCmdEndRendering re_vkCmdEndRendering
#define vkCmdPipelineBarrier2 re_vkCmdPipelineBarrier2
#define vkCmdWriteTimestamp2 re_vkCmdWriteTimestamp2
#define vkQueueSubmit2 re_vkQueueSubmit2
#define vkWaitSemaphores re_vkWaitSemaphores
#define vkGetSemaphoreCounterValue re_vkGetSemaphoreCounterValue
#define vkCmdDrawIndexedIndirectCount re_vkCmdDrawIndexedIndirectCount
#endif
