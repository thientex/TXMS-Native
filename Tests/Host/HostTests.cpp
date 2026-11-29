#include <atomic>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "../../Source/Bootstrap/BootstrapMachine.hpp"
#include "../../Source/Bootstrap/InitializeGate.hpp"
#include "../../Source/IPC/ManagerTrust.hpp"
#include "../../Source/IPC/Protocol.hpp"
#include "../../Source/Identity/AppIdentity.hpp"
#include "../../Source/Platform/BootClock.hpp"

namespace
{
int failureCount = 0;
int checkCount = 0;

void Check(bool condition, const char *expression, const char *file, int line)
{
    ++checkCount;
    if (condition)
        return;
    ++failureCount;
    std::fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expression);
}

#define CHECK(expression) Check((expression), #expression, __FILE__, __LINE__)

using namespace TXMS;

constexpr BootstrapTiming timing{30000, 250, 1000};
const std::string pinnedDigest = "1a38576687d190f925a78bc25ac773c63d76ad9d882292d08aac57ae10c8b868";
const ManagerTrust trust{"TXMS.Fixture.Manager", "TXMS.Fixture.Manager.ManagerService", pinnedDigest};

BootstrapEvent Event(BootstrapEventType type, uint32_t generation = 0, int32_t code = 0)
{
    BootstrapEvent event;
    event.type = type;
    event.generation = generation;
    event.code = code;
    return event;
}

BootstrapEvent Connected(uint32_t generation, ManagerVerdict verdict = ManagerVerdict::Trusted)
{
    BootstrapEvent event = Event(BootstrapEventType::ManagerConnected, generation);
    event.verdict = verdict;
    return event;
}

// Drives an online machine to the point where it waits for the Manager connection.
BootstrapMachine MachineAwaitingManager(int64_t startMs)
{
    BootstrapMachine machine(BootstrapMode::Online, timing);
    machine.Start(startMs);
    machine.Handle(Event(BootstrapEventType::IdentityRead), startMs + 1);
    machine.Handle(Event(BootstrapEventType::BindAccepted), startMs + 2);
    return machine;
}

void TestInitializeGateAdmitsOneBootstrap()
{
    InitializeGate gate;
    std::atomic<int> starts{0};
    std::vector<std::thread> threads;
    for (int index = 0; index < 16; ++index)
        threads.emplace_back([&] {
            for (int call = 0; call < 100; ++call)
                if (gate.Enter() == InitializeResult::StartBootstrap)
                    starts.fetch_add(1);
        });
    for (std::thread &thread : threads)
        thread.join();

    CHECK(starts.load() == 1);
    CHECK(gate.CallCount() == 1600);
    CHECK(gate.Enter() == InitializeResult::AlreadyStarted);
}

void TestIdentityChecks()
{
    CHECK(CheckIdentity("TXMS.Fixture.Game", std::string("1.0.0-fixture+A"), 26001) == IdentityCheck::Valid);
    CHECK(CheckIdentity("TXMS.Fixture.Game", std::string(""), 0) == IdentityCheck::Valid);
    CHECK(CheckIdentity("TXMS.Fixture.Game", std::nullopt, 1) == IdentityCheck::MissingVersionName);
    CHECK(CheckIdentity("", std::string("1"), 1) == IdentityCheck::MissingPackage);
    CHECK(CheckIdentity("p.q", std::string("1"), -1) == IdentityCheck::NegativeVersionCode);
    // API 28+ long version codes above 32 bits must survive unchanged.
    CHECK(CheckIdentity("p.q", std::string("1"), (int64_t{2} << 32) | 7) == IdentityCheck::Valid);
}

void TestManagerTrust()
{
    CHECK(VerifyManager(trust, "TXMS.Fixture.Manager", {pinnedDigest}) == ManagerVerdict::Trusted);
    CHECK(VerifyManager(trust, "TXMS.Fixture.Manager2", {pinnedDigest}) == ManagerVerdict::WrongPackage);
    CHECK(VerifyManager(trust, "txms.fixture.manager", {pinnedDigest}) == ManagerVerdict::WrongPackage);
    CHECK(VerifyManager(trust, "TXMS.Fixture.Manager", {}) == ManagerVerdict::NoSigner);
    CHECK(VerifyManager(trust, "TXMS.Fixture.Manager", {pinnedDigest, pinnedDigest}) ==
          ManagerVerdict::MultipleSigners);

    std::string upper = pinnedDigest;
    upper[1] = 'A';
    CHECK(VerifyManager(trust, "TXMS.Fixture.Manager", {upper}) == ManagerVerdict::MalformedDigest);
    CHECK(VerifyManager(trust, "TXMS.Fixture.Manager", {pinnedDigest.substr(1)}) == ManagerVerdict::MalformedDigest);

    std::string rogue = pinnedDigest;
    rogue[63] = rogue[63] == '0' ? '1' : '0';
    CHECK(VerifyManager(trust, "TXMS.Fixture.Manager", {rogue}) == ManagerVerdict::CertificateMismatch);
}

void TestHandshakeClassification()
{
    CHECK(ClassifyHandshakeReply(ipcProtocolVersion) == HandshakeOutcome::Accepted);
    CHECK(ClassifyHandshakeReply(ipcProtocolVersion + 1) == HandshakeOutcome::VersionMismatch);
    CHECK(ClassifyHandshakeReply(0) == HandshakeOutcome::VersionMismatch);
    CHECK(ClassifyHandshakeReply(-1) == HandshakeOutcome::Rejected);
    CHECK(ClassifyHandshakeReply(handshakeTransportFailure) == HandshakeOutcome::TransportFailure);
}

void TestOnlineHappyPath()
{
    BootstrapMachine machine(BootstrapMode::Online, timing);
    BootstrapStep step = machine.Start(1000);
    CHECK(step.command == BootstrapCommand::ReadIdentity);
    CHECK(machine.DeadlineAtMs() == 31000);

    step = machine.Handle(Event(BootstrapEventType::IdentityRead), 1100);
    CHECK(step.command == BootstrapCommand::BindManager);
    step = machine.Handle(Event(BootstrapEventType::BindAccepted), 1200);
    CHECK(step.command == BootstrapCommand::Wait);
    CHECK(step.wakeAtMs == 31000);
    CHECK(machine.Phase() == BootstrapPhase::AwaitingManager);

    step = machine.Handle(Connected(1), 1300);
    CHECK(step.command == BootstrapCommand::Handshake);
    CHECK(step.generation == 1);
    step = machine.Handle(Event(BootstrapEventType::HandshakeReplied, 1, ipcProtocolVersion), 1400);
    CHECK(step.command == BootstrapCommand::Wait);
    CHECK(machine.Phase() == BootstrapPhase::AwaitingCallback);

    step = machine.Handle(Event(BootstrapEventType::ManagerEvent, 1, managerEventHandshakeAccepted), 1500);
    CHECK(machine.Phase() == BootstrapPhase::ManagerReady);
    CHECK(step.command == BootstrapCommand::Wait);
    CHECK(step.wakeAtMs == noWakeup);

    // Past the bootstrap deadline a ready Manager is not terminated by the bootstrap timer.
    step = machine.Handle(Event(BootstrapEventType::TimerElapsed), 90000);
    CHECK(step.command == BootstrapCommand::Wait);
}

void TestStartIsIdempotent()
{
    BootstrapMachine machine(BootstrapMode::Online, timing);
    CHECK(machine.Start(0).command == BootstrapCommand::ReadIdentity);
    CHECK(machine.Start(5000).command == BootstrapCommand::Wait);
    CHECK(machine.DeadlineAtMs() == 30000);
}

void TestLocalModeSkipsManager()
{
    BootstrapMachine machine(BootstrapMode::Local, timing);
    machine.Start(0);
    BootstrapStep step = machine.Handle(Event(BootstrapEventType::IdentityRead), 10);
    CHECK(step.command == BootstrapCommand::Finish);
    CHECK(machine.Phase() == BootstrapPhase::LocalReady);
}

void TestIdentityRetryAndRejection()
{
    BootstrapMachine machine(BootstrapMode::Online, timing);
    machine.Start(0);
    BootstrapStep step = machine.Handle(Event(BootstrapEventType::IdentityUnavailable), 100);
    CHECK(step.command == BootstrapCommand::Wait);
    CHECK(step.wakeAtMs == 350);
    CHECK(machine.Handle(Event(BootstrapEventType::TimerElapsed), 200).command == BootstrapCommand::Wait);
    CHECK(machine.Handle(Event(BootstrapEventType::TimerElapsed), 350).command == BootstrapCommand::ReadIdentity);

    step = machine.Handle(Event(BootstrapEventType::IdentityRejected), 400);
    CHECK(step.command == BootstrapCommand::Terminate);
    CHECK(step.reason == TerminationReason::IdentityInvalid);
}

void TestBindRetryUntilDeadline()
{
    BootstrapMachine machine(BootstrapMode::Online, timing);
    machine.Start(0);
    machine.Handle(Event(BootstrapEventType::IdentityRead), 10);

    int64_t nowMs = 10;
    int bindAttempts = 1;
    BootstrapStep step = machine.Handle(Event(BootstrapEventType::BindRefused), nowMs);
    while (step.command != BootstrapCommand::Terminate)
    {
        CHECK(step.command == BootstrapCommand::Wait || step.command == BootstrapCommand::BindManager);
        if (step.command == BootstrapCommand::BindManager)
        {
            ++bindAttempts;
            step = machine.Handle(Event(BootstrapEventType::BindRefused), nowMs);
            continue;
        }
        CHECK(step.wakeAtMs <= 30000);
        nowMs = step.wakeAtMs;
        step = machine.Handle(Event(BootstrapEventType::TimerElapsed), nowMs);
    }
    CHECK(step.reason == TerminationReason::BootstrapDeadline);
    CHECK(nowMs == 30000);
    CHECK(bindAttempts == 30);
}

void TestUntrustedManagerTerminates()
{
    BootstrapMachine machine = MachineAwaitingManager(0);
    BootstrapStep step = machine.Handle(Connected(1, ManagerVerdict::CertificateMismatch), 100);
    CHECK(step.command == BootstrapCommand::Terminate);
    CHECK(step.reason == TerminationReason::ManagerUntrusted);
}

void TestHandshakeFailures()
{
    BootstrapMachine mismatch = MachineAwaitingManager(0);
    mismatch.Handle(Connected(1), 10);
    BootstrapStep step = mismatch.Handle(Event(BootstrapEventType::HandshakeReplied, 1, ipcProtocolVersion + 1), 20);
    CHECK(step.reason == TerminationReason::ProtocolMismatch);

    BootstrapMachine rejected = MachineAwaitingManager(0);
    rejected.Handle(Connected(1), 10);
    step = rejected.Handle(Event(BootstrapEventType::HandshakeReplied, 1, -3), 20);
    CHECK(step.reason == TerminationReason::ManagerRejected);

    BootstrapMachine transport = MachineAwaitingManager(0);
    transport.Handle(Connected(1), 10);
    step = transport.Handle(Event(BootstrapEventType::HandshakeReplied, 1, handshakeTransportFailure), 20);
    CHECK(step.command == BootstrapCommand::Wait);
    CHECK(transport.Phase() == BootstrapPhase::AwaitingManager);
}

void TestReconnectReverifiesWithoutExtendingDeadline()
{
    BootstrapMachine machine = MachineAwaitingManager(0);
    machine.Handle(Connected(1), 10);
    BootstrapStep step = machine.Handle(Event(BootstrapEventType::ManagerDisconnected, 1), 20);
    CHECK(step.command == BootstrapCommand::Wait);
    CHECK(step.wakeAtMs == 30000);

    // A stale reply from generation 1 must not complete the handshake of generation 2.
    step = machine.Handle(Connected(2), 40);
    CHECK(step.command == BootstrapCommand::Handshake);
    CHECK(step.generation == 2);
    step = machine.Handle(Event(BootstrapEventType::HandshakeReplied, 1, ipcProtocolVersion), 50);
    CHECK(machine.Phase() == BootstrapPhase::Handshaking);
    step = machine.Handle(Event(BootstrapEventType::HandshakeReplied, 2, ipcProtocolVersion), 60);
    CHECK(machine.Phase() == BootstrapPhase::AwaitingCallback);
    step = machine.Handle(Event(BootstrapEventType::ManagerEvent, 1, managerEventHandshakeAccepted), 70);
    CHECK(machine.Phase() == BootstrapPhase::AwaitingCallback);

    step = machine.Handle(Event(BootstrapEventType::TimerElapsed), 30000);
    CHECK(step.command == BootstrapCommand::Terminate);
    CHECK(step.reason == TerminationReason::BootstrapDeadline);
}

void TestReconnectAfterReady()
{
    BootstrapMachine machine = MachineAwaitingManager(0);
    machine.Handle(Connected(1), 10);
    machine.Handle(Event(BootstrapEventType::HandshakeReplied, 1, ipcProtocolVersion), 20);
    machine.Handle(Event(BootstrapEventType::ManagerEvent, 1, managerEventHandshakeAccepted), 30);
    machine.Handle(Event(BootstrapEventType::ManagerDisconnected, 1), 40000);
    CHECK(machine.Phase() == BootstrapPhase::AwaitingManager);

    BootstrapStep step = machine.Handle(Connected(2), 41000);
    CHECK(step.command == BootstrapCommand::Handshake);
    step = machine.Handle(Connected(3, ManagerVerdict::WrongPackage), 41001);
    CHECK(step.reason == TerminationReason::ManagerUntrusted);
}

void TestBootClockIsMonotonic()
{
    int64_t first = BootClockNowMs();
    int64_t second = BootClockNowMs();
    CHECK(first > 0);
    CHECK(second >= first);
}
} // namespace

int main()
{
    const std::vector<std::pair<const char *, std::function<void()>>> tests = {
        {"InitializeGateAdmitsOneBootstrap", TestInitializeGateAdmitsOneBootstrap},
        {"IdentityChecks", TestIdentityChecks},
        {"ManagerTrust", TestManagerTrust},
        {"HandshakeClassification", TestHandshakeClassification},
        {"OnlineHappyPath", TestOnlineHappyPath},
        {"StartIsIdempotent", TestStartIsIdempotent},
        {"LocalModeSkipsManager", TestLocalModeSkipsManager},
        {"IdentityRetryAndRejection", TestIdentityRetryAndRejection},
        {"BindRetryUntilDeadline", TestBindRetryUntilDeadline},
        {"UntrustedManagerTerminates", TestUntrustedManagerTerminates},
        {"HandshakeFailures", TestHandshakeFailures},
        {"ReconnectReverifiesWithoutExtendingDeadline", TestReconnectReverifiesWithoutExtendingDeadline},
        {"ReconnectAfterReady", TestReconnectAfterReady},
        {"BootClockIsMonotonic", TestBootClockIsMonotonic},
    };
    for (const auto &[name, test] : tests)
    {
        int failuresBefore = failureCount;
        test();
        std::printf("%s %s\n", failureCount == failuresBefore ? "PASS" : "FAIL", name);
    }
    std::printf("%d checks, %d failures\n", checkCount, failureCount);
    return failureCount == 0 ? 0 : 1;
}
