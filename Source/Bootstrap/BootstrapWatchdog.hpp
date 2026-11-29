#pragma once

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

namespace TXMS
{
// One process-bootstrap timer, independent of the worker's potentially blocking JNI/Binder calls.
class BootstrapWatchdog
{
public:
    explicit BootstrapWatchdog(int64_t deadlineAtMs);
    ~BootstrapWatchdog();

    BootstrapWatchdog(const BootstrapWatchdog &) = delete;
    BootstrapWatchdog &operator=(const BootstrapWatchdog &) = delete;

    // The first completion/expiry decision under mutex wins. A completion at the deadline
    // is too late even if the watchdog thread has not yet been scheduled.
    bool Complete();

private:
    void Run();
    void Stop();

    int64_t deadlineAtMs_;
    std::mutex mutex_;
    std::condition_variable signal_;
    bool isComplete_ = false;
    bool isExpired_ = false;
    std::thread thread_;
};
} // namespace TXMS
