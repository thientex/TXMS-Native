#include "DebugLog.hpp"

#if TXMS_DEBUG_BUILD

#include <cstdarg>
#include <cstdio>

#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace TXMS::Debug
{
void Write(const char *format, ...)
{
    va_list arguments;
    va_start(arguments, format);
#if defined(__ANDROID__)
    __android_log_vprint(ANDROID_LOG_INFO, "TXMS", format, arguments);
#else
    std::vfprintf(stderr, format, arguments);
    std::fputc('\n', stderr);
#endif
    va_end(arguments);
}
} // namespace TXMS::Debug

#endif
