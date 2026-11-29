#include "BootstrapWatchdog.hpp"

#include <algorithm>
#include <chrono>

#include "../Platform/BootClock.hpp"
#include "../Platform/Process.hpp"

namespace TXMS
{
namespace
{
// condition_variable's clock can stop during suspend; recheck CLOCK_BOOTTIME after resume.
constexpr int64_t maxWatchdogWaitSliceMs = 1000;
}

BootstrapWatchdog::BootstrapWatchdog(int64_t deadlineAtMs)
    : deadlineAtMs_(deadlineAtMs), thread_([this] { Run(); })
{
}

BootstrapWatchdog::~BootstrapWatchdog()
{
    Stop();
}

bool BootstrapWatchdog::Complete()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (isComplete_)
            return true;
        if (isExpired_ || BootClockNowMs() >= deadlineAtMs_)
            return false;
        isComplete_ = true;
    }
    signal_.notify_one();
    thread_.join();
    return true;
}

void BootstrapWatchdog::Stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        isComplete_ = true;
    }
    signal_.notify_one();
    if (thread_.joinable())
        thread_.join();
}

void BootstrapWatchdog::Run()
{
    std::unique_lock<std::mutex> lock(mutex_);
    while (!isComplete_)
    {
        int64_t nowMs = BootClockNowMs();
        if (nowMs >= deadlineAtMs_)
        {
            isExpired_ = true;
            lock.unlock();
            TerminateProcess(TerminationReason::BootstrapDeadline);
        }
        int64_t waitMs = std::min(deadlineAtMs_ - nowMs, maxWatchdogWaitSliceMs);
        signal_.wait_for(lock, std::chrono::milliseconds(waitMs));
    }
}
} // namespace TXMS
