#pragma once

#include <cstdint>
#include <ctime>

namespace TXMS
{
// CLOCK_BOOTTIME keeps counting while the device sleeps, so a deadline anchored to it
// cannot be stretched by suspend (Part 17).
inline int64_t BootClockNowMs()
{
    timespec now{};
    clock_gettime(CLOCK_BOOTTIME, &now);
    return static_cast<int64_t>(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}
} // namespace TXMS
