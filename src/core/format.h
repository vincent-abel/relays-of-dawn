// printf-style formatting into a std::string, for the short texts of the HUD and the notices.
#pragma once

#include <cstdarg>
#include <cstdio>
#include <string>

// On MinGW, GCC takes "printf" to mean the old msvcrt format, without %zu; the UCRT runtime the game is
// built against has the standard one, which GCC names "gnu_printf" (clang only knows "printf").
#if defined(__MINGW32__) && !defined(__clang__)
#define WX_PRINTF_FORMAT gnu_printf
#else
#define WX_PRINTF_FORMAT printf
#endif

namespace wx {

#if defined(__GNUC__)
__attribute__((format(WX_PRINTF_FORMAT, 1, 2)))
#endif
inline std::string fmt(const char* format, ...) {
    char buf[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buf, sizeof buf, format, args);
    va_end(args);
    return buf;
}

}  // namespace wx
