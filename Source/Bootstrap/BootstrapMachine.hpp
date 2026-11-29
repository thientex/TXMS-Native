#pragma once

#include <cstdint>

#include "../IPC/ManagerTrust.hpp"
#include "../Platform/Process.hpp"

namespace TXMS
{
enum class BootstrapMode : uint8_t
{
    Online,
    Local,
};

enum class BootstrapPhase : uint8_t
{
    Idle,
    ReadingIdentity,
    BindingManager,
    AwaitingManager,
    Handshaking,
    AwaitingCallback,
    ManagerReady,
    LocalReady,
    Terminated,
};

enum class BootstrapEventType : uint8_t
{
    IdentityRead,
    IdentityUnavailable,
    IdentityRejected,
    BindAccepted,
    BindRefused,
    ManagerConnected,
    ManagerDisconnected,
    HandshakeReplied,
    ManagerEvent,
    TimerElapsed,
};

struct BootstrapEvent
{
    BootstrapEventType type = BootstrapEventType::TimerElapsed;
    // Connection generation assigned by the Java bridge; events of an older connection are stale.
    uint32_t generation = 0;
    ManagerVerdict verdict = ManagerVerdict::Trusted;
    int32_t code = 0;
    int64_t value = 0;
};

enum class BootstrapCommand : uint8_t
{
    Wait,
    ReadIdentity,
    BindManager,
    Handshake,
    Terminate,
    Finish,
};

struct BootstrapStep
{
    BootstrapCommand command = BootstrapCommand::Wait;
    // For Wait: absolute boot-clock time of the next timer, noWakeup when only events matter.
    int64_t wakeAtMs = 0;
    uint32_t generation = 0;
    TerminationReason reason = TerminationReason::BootstrapInternal;
};

struct BootstrapTiming
{
    int64_t deadlineMs = 0;
    int64_t identityRetryMs = 0;
    int64_t bindRetryMs = 0;
};

constexpr int64_t noWakeup = INT64_MAX;

// Pure bootstrap policy: the worker feeds it events and executes the returned command.
// Keeping JNI and threads out of this class lets the host tests drive every transition.
//
// One deadline covers identity, Manager connection and handshake. It is anchored at Start
// and is never reset by retries, reconnects or step changes (Part 14). Once the Manager is
// ready the bootstrap deadline no longer applies; later stages own authorization expiry.
class BootstrapMachine
{
public:
    BootstrapMachine(BootstrapMode mode, BootstrapTiming timing);

    BootstrapStep Start(int64_t nowMs);
    BootstrapStep Handle(const BootstrapEvent &event, int64_t nowMs);

    BootstrapPhase Phase() const
    {
        return phase_;
    }

    int64_t DeadlineAtMs() const
    {
        return deadlineAtMs_;
    }

private:
    BootstrapStep Dispatch(const BootstrapEvent &event, int64_t nowMs);
    BootstrapStep ScheduleRetry(BootstrapCommand command, int64_t delayMs, int64_t nowMs);
    BootstrapStep WaitStep() const;
    BootstrapStep Terminate(TerminationReason reason);

    BootstrapMode mode_;
    BootstrapTiming timing_;
    BootstrapPhase phase_ = BootstrapPhase::Idle;
    int64_t deadlineAtMs_ = noWakeup;
    bool isDeadlineActive_ = false;
    BootstrapCommand pendingRetry_ = BootstrapCommand::Wait;
    int64_t retryAtMs_ = noWakeup;
    uint32_t generation_ = 0;
};

const char *DescribePhase(BootstrapPhase phase);
} // namespace TXMS
