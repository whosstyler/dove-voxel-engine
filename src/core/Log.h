#pragma once
#include <cstdarg>
#include <cstdio>

// Thread-safe enough for diagnostics: each call is a single formatted write + flush.
inline void LogInfo(const char* fmt, ...)
{
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    std::fprintf(stdout, "%s\n", buf);
    std::fflush(stdout);
}

inline void LogError(const char* fmt, ...)
{
    char buf[4096];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    std::fprintf(stderr, "ERROR: %s\n", buf);
    std::fflush(stderr);
}
