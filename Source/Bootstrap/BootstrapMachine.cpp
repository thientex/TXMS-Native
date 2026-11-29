#include "BootstrapMachine.hpp"

#include <algorithm>

#include "../IPC/Protocol.hpp"

namespace TXMS
{
BootstrapMachine::BootstrapMachine(BootstrapMode mode, BootstrapTiming timing) : mode_(mode), timing_(timing)
{
}

BootstrapStep BootstrapMachine::Start(int64_t nowMs)
{
    if (phase_ != BootstrapPhase::Idle)
        return WaitStep();

    deadlineAtMs_ = nowMs + timing_.deadlineMs;
    isDeadlineActive_ = true;
    phase_ = BootstrapPhase::ReadingIdentity;
    return {BootstrapCommand::ReadIdentity};
}

BootstrapStep BootstrapMachine::Handle(const BootstrapEvent &event, int64_t nowMs)
{
    if (phase_ == BootstrapPhase::Terminated || phase_ == BootstrapPhase::Idle)
        return Terminate(TerminationReason::BootstrapInternal);
    if (phase_ == BootstrapPhase::LocalReady)
        return {BootstrapCommand::Finish};
    if (isDeadlineActive_ && nowMs >= deadlineAtMs_)
        return Terminate(TerminationReason::BootstrapDeadline);

    return Dispatch(event, nowMs);
}

BootstrapStep BootstrapMachine::Dispatch(const BootstrapEvent &event, int64_t nowMs)
{
    switch (event.type)
    {
    case BootstrapEventType::IdentityRead:
        if (phase_ != BootstrapPhase::ReadingIdentity)
            return WaitStep();
        if (mode_ == BootstrapMode::Local)
        {
            phase_ = BootstrapPhase::LocalReady;
            isDeadlineActive_ = false;
            return {BootstrapCommand::Finish};
        }
        phase_ = BootstrapPhase::BindingManager;
        return {BootstrapCommand::BindManager};

    case BootstrapEventType::IdentityUnavailable:
        if (phase_ != BootstrapPhase::ReadingIdentity)
            return WaitStep();
        return ScheduleRetry(BootstrapCommand::ReadIdentity, timing_.identityRetryMs, nowMs);

    case BootstrapEventType::IdentityRejected:
        return Terminate(TerminationReason::IdentityInvalid);

    case BootstrapEventType::BindAccepted:
        if (phase_ != BootstrapPhase::BindingManager)
            return WaitStep();
        phase_ = BootstrapPhase::AwaitingManager;
        return WaitStep();

    case BootstrapEventType::BindRefused:
        if (phase_ != BootstrapPhase::BindingManager)
            return WaitStep();
        return ScheduleRetry(BootstrapCommand::BindManager, timing_.bindRetryMs, nowMs);

    case BootstrapEventType::ManagerConnected:
        // Every (re)connection is verified again before any transaction (Part 16).
        if (event.verdict != ManagerVerdict::Trusted)
            return Terminate(TerminationReason::ManagerUntrusted);
        if (phase_ == BootstrapPhase::ReadingIdentity)
            return WaitStep();
        generation_ = event.generation;
        phase_ = BootstrapPhase::Handshaking;
        return {BootstrapCommand::Handshake, 0, generation_};

    case BootstrapEventType::ManagerDisconnected:
        if (event.generation != generation_ || phase_ == BootstrapPhase::BindingManager)
            return WaitStep();
        // Binder death is a transport loss only: no deadline extension and no revocation.
        // The binding stays registered, so Android redelivers onServiceConnected on restart.
        phase_ = BootstrapPhase::AwaitingManager;
        return WaitStep();

    case BootstrapEventType::HandshakeReplied:
        if (event.generation != generation_ || phase_ != BootstrapPhase::Handshaking)
            return WaitStep();
        switch (ClassifyHandshakeReply(event.code))
        {
        case HandshakeOutcome::Accepted:
            phase_ = BootstrapPhase::AwaitingCallback;
            return WaitStep();
        case HandshakeOutcome::VersionMismatch:
            return Terminate(TerminationReason::ProtocolMismatch);
        case HandshakeOutcome::Rejected:
            return Terminate(TerminationReason::ManagerRejected);
        case HandshakeOutcome::TransportFailure:
            phase_ = BootstrapPhase::AwaitingManager;
            return WaitStep();
        }
        return Terminate(TerminationReason::BootstrapInternal);

    case BootstrapEventType::ManagerEvent:
        if (event.generation != generation_ || phase_ != BootstrapPhase::AwaitingCallback ||
            event.code != managerEventHandshakeAccepted)
            return WaitStep();
        phase_ = BootstrapPhase::ManagerReady;
        isDeadlineActive_ = false;
        return WaitStep();

    case BootstrapEventType::TimerElapsed:
        if (pendingRetry_ != BootstrapCommand::Wait && nowMs >= retryAtMs_)
        {
            BootstrapCommand command = pendingRetry_;
            pendingRetry_ = BootstrapCommand::Wait;
            retryAtMs_ = noWakeup;
            return {command};
        }
        return WaitStep();
    }
    return Terminate(TerminationReason::BootstrapInternal);
}

BootstrapStep BootstrapMachine::ScheduleRetry(BootstrapCommand command, int64_t delayMs, int64_t nowMs)
{
    pendingRetry_ = command;
    retryAtMs_ = nowMs + delayMs;
    return WaitStep();
}

BootstrapStep BootstrapMachine::WaitStep() const
{
    int64_t wakeAtMs = noWakeup;
    if (isDeadlineActive_)
        wakeAtMs = deadlineAtMs_;
    if (pendingRetry_ != BootstrapCommand::Wait)
        wakeAtMs = std::min(wakeAtMs, retryAtMs_);
    return {BootstrapCommand::Wait, wakeAtMs};
}

BootstrapStep BootstrapMachine::Terminate(TerminationReason reason)
{
    phase_ = BootstrapPhase::Terminated;
    isDeadlineActive_ = false;
    return {BootstrapCommand::Terminate, 0, 0, reason};
}

const char *DescribePhase(BootstrapPhase phase)
{
    switch (phase)
    {
    case BootstrapPhase::Idle:
        return "idle";
    case BootstrapPhase::ReadingIdentity:
        return "reading-identity";
    case BootstrapPhase::BindingManager:
        return "binding-manager";
    case BootstrapPhase::AwaitingManager:
        return "awaiting-manager";
    case BootstrapPhase::Handshaking:
        return "handshaking";
    case BootstrapPhase::AwaitingCallback:
        return "awaiting-callback";
    case BootstrapPhase::ManagerReady:
        return "manager-ready";
    case BootstrapPhase::LocalReady:
        return "local-ready";
    case BootstrapPhase::Terminated:
        return "terminated";
    }
    return "unknown";
}
} // namespace TXMS
