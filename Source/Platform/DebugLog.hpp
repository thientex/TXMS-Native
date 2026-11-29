#pragma once

#include "BuildConfig.hpp"

// Debug builds route TXMS_LOG to logcat. Production expands it to nothing, so neither the
// format strings nor the arguments reach the artifact (Part 18 compile-out check).
#if TXMS_DEBUG_BUILD

namespace TXMS::Debug
{
void Write(const char *format, ...) __attribute__((format(printf, 1, 2)));
}

#define TXMS_LOG(...) ::TXMS::Debug::Write(__VA_ARGS__)

#else

#define TXMS_LOG(...) ((void)0)

#endif
