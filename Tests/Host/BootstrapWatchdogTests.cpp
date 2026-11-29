#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>

#include <chrono>
#include <cstdio>
#include <thread>

#include "../../Source/Bootstrap/BootstrapWatchdog.hpp"
#include "../../Source/Platform/BootClock.hpp"
#include "../../Source/Platform/Process.hpp"

namespace
{
using namespace TXMS;
int failures = 0;

void Run(const char *name, int (*test)(), int expectedExit)
{
    pid_t child = fork();
    if (child == 0)
        _exit(test());
    if (child < 0)
    {
        std::fprintf(stderr, "FAIL %s: fork failed\n", name);
        ++failures;
        return;
    }

    // The parent enforces a separate limit so the regression itself cannot hang forever.
    auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    int status = 0;
    bool finished = false;
    while (std::chrono::steady_clock::now() < limit)
    {
        if (waitpid(child, &status, WNOHANG) == child)
        {
            finished = true;
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    if (!finished)
    {
        kill(child, SIGKILL);
        waitpid(child, &status, 0);
    }
    bool passed = finished && WIFEXITED(status) && WEXITSTATUS(status) == expectedExit;
    std::printf("%s %s\n", passed ? "PASS" : "FAIL", name);
    std::fflush(stdout);
    if (!passed)
    {
        std::fprintf(stderr, "expected exit=%d, wait status=%d, finished=%d\n",
                     expectedExit, status, finished);
        ++failures;
    }
}

int BlockedWorker()
{
    BootstrapWatchdog watchdog(BootClockNowMs() + 40);
    for (;;)
        pause();
}

int ReadyBeforeDeadline()
{
    BootstrapWatchdog watchdog(BootClockNowMs() + 200);
    if (!watchdog.Complete())
        return 1;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    return 0;
}

int ReadyAtDeadline()
{
    BootstrapWatchdog watchdog(BootClockNowMs());
    if (!watchdog.Complete())
        TerminateProcess(TerminationReason::BootstrapDeadline);
    return 1;
}

int RepeatedReadyAfterDeadline()
{
    BootstrapWatchdog watchdog(BootClockNowMs() + 200);
    if (!watchdog.Complete())
        return 1;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    return watchdog.Complete() ? 0 : 2;
}

int EarlyScopeExit()
{
    {
        BootstrapWatchdog watchdog(BootClockNowMs() + 200);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    return 0;
}

int RepeatedLifecycle()
{
    for (int index = 0; index < 100; ++index)
    {
        BootstrapWatchdog watchdog(BootClockNowMs() + 1000);
        if (!watchdog.Complete())
            return 1;
    }
    return 0;
}
} // namespace

int main()
{
    constexpr int deadlineExit = static_cast<int>(TerminationReason::BootstrapDeadline);
    Run("BlockedWorkerCannotExtendDeadline", BlockedWorker, deadlineExit);
    Run("ReadyCancelsDeadline", ReadyBeforeDeadline, 0);
    Run("ReadyAtDeadlineLoses", ReadyAtDeadline, deadlineExit);
    Run("RepeatedReadyStaysComplete", RepeatedReadyAfterDeadline, 0);
    Run("ScopeExitJoinsTimer", EarlyScopeExit, 0);
    Run("RepeatedLifecycleJoinsTimers", RepeatedLifecycle, 0);
    return failures == 0 ? 0 : 1;
}
