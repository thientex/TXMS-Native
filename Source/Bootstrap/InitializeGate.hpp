#pragma once

#include <atomic>
#include <cstdint>

namespace TXMS
{
enum class InitializeResult : uint8_t
{
    StartBootstrap,
    AlreadyStarted,
};

// Admits exactly one bootstrap per process no matter how many threads call Initialize
// concurrently. The call counter exists for diagnostics only.
class InitializeGate
{
public:
    InitializeResult Enter()
    {
        callCount_.fetch_add(1, std::memory_order_relaxed);
        bool expected = false;
        if (hasStarted_.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
            return InitializeResult::StartBootstrap;
        return InitializeResult::AlreadyStarted;
    }

    uint32_t CallCount() const
    {
        return callCount_.load(std::memory_order_relaxed);
    }

private:
    std::atomic<bool> hasStarted_{false};
    std::atomic<uint32_t> callCount_{0};
};
} // namespace TXMS
