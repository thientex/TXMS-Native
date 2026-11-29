#include "Bootstrap.hpp"

#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <system_error>
#include <thread>

#include "../Adapter/Adapter.hpp"
#include "../Bridge/JavaBindings.hpp"
#include "../Bridge/JniSupport.hpp"
#include "../IPC/ManagerChannel.hpp"
#include "../Identity/IdentityReader.hpp"
#include "../Platform/BootClock.hpp"
#include "../Platform/DebugLog.hpp"
#include "BuildConfig.hpp"
#include "InitializeGate.hpp"
#include "BootstrapWatchdog.hpp"

namespace TXMS::Bootstrap
{
namespace
{
// Waits are sliced so a wake-up deadline measured on the boot clock is re-checked soon
// after the device resumes, even though condition_variable waits on a clock that stops
// during suspend.
constexpr int64_t maxWaitSliceMs = 1000;

struct BootstrapState
{
    InitializeGate gate;
    std::mutex queueMutex;
    std::condition_variable queueSignal;
    std::deque<BootstrapEvent> queue;
    // Global reference owned by the worker for the whole process lifetime.
    jobject context = nullptr;
    AppIdentity identity;
};

// Intentionally leaked: the worker and Binder callbacks may still run while the process exits,
// so the state must never be destroyed by static destructors.
BootstrapState &State()
{
    static BootstrapState *state = new BootstrapState();
    return *state;
}

BootstrapEvent WaitForEvent(int64_t wakeAtMs)
{
    BootstrapState &state = State();
    std::unique_lock<std::mutex> lock(state.queueMutex);
    for (;;)
    {
        if (!state.queue.empty())
        {
            BootstrapEvent event = state.queue.front();
            state.queue.pop_front();
            return event;
        }

        if (wakeAtMs == noWakeup)
        {
            state.queueSignal.wait(lock);
            continue;
        }

        int64_t nowMs = BootClockNowMs();
        if (nowMs >= wakeAtMs)
            return BootstrapEvent{BootstrapEventType::TimerElapsed};

        int64_t sliceMs = std::min(wakeAtMs - nowMs, maxWaitSliceMs);
        state.queueSignal.wait_for(lock, std::chrono::milliseconds(sliceMs));
    }
}

BootstrapEvent ReadIdentityEvent(JNIEnv *env)
{
    BootstrapState &state = State();
    IdentityReadResult result = ReadAppIdentity(env, state.context);
    switch (result.status)
    {
    case IdentityReadStatus::Ready:
        state.identity = std::move(result.identity);
        TXMS_LOG("identity package=%s versionName=%s versionCode=%lld", state.identity.packageName.c_str(),
                 state.identity.versionName.c_str(), static_cast<long long>(state.identity.versionCode));
        return {BootstrapEventType::IdentityRead};
    case IdentityReadStatus::Rejected:
        TXMS_LOG("identity rejected check=%s", DescribeIdentityCheck(result.check));
        return {BootstrapEventType::IdentityRejected};
    case IdentityReadStatus::Unavailable:
        break;
    }
    TXMS_LOG("identity unavailable; retrying within bootstrap deadline");
    return {BootstrapEventType::IdentityUnavailable};
}

void RunBootstrap(JNIEnv *env)
{
    BootstrapState &state = State();

    BootstrapMode mode = TXMS_DEBUG_LOCAL_BUILD ? BootstrapMode::Local : BootstrapMode::Online;
    BootstrapTiming timing{BuildConfig::bootstrapDeadlineMs, BuildConfig::identityRetryMs, BuildConfig::bindRetryMs};
    BootstrapMachine machine(mode, timing);

    BootstrapStep step = machine.Start(BootClockNowMs());
    BootstrapWatchdog watchdog(machine.DeadlineAtMs());
    bool isBootstrapComplete = false;

    Adapter::Declaration declaration;
    Adapter::Declare(declaration);

    TXMS_LOG("bootstrap started pid=%d mode=%s adapter=%s deadlineMs=%lld", getpid(), BuildConfig::buildMode,
             declaration.adapterName ? declaration.adapterName : "?",
             static_cast<long long>(BuildConfig::bootstrapDeadlineMs));
    BootstrapPhase reportedPhase = machine.Phase();

    for (;;)
    {
        BootstrapEvent event;
        switch (step.command)
        {
        case BootstrapCommand::ReadIdentity:
            event = ReadIdentityEvent(env);
            break;
        case BootstrapCommand::BindManager:
            event.type = RequestManagerBinding(env, state.context) ? BootstrapEventType::BindAccepted
                                                                    : BootstrapEventType::BindRefused;
            TXMS_LOG("manager bind %s", event.type == BootstrapEventType::BindAccepted ? "requested" : "refused");
            break;
        case BootstrapCommand::Handshake:
            event.type = BootstrapEventType::HandshakeReplied;
            event.generation = step.generation;
            event.code = PerformHandshake(env, step.generation, state.identity);
            TXMS_LOG("handshake generation=%u reply=%d", step.generation, event.code);
            break;
        case BootstrapCommand::Terminate:
            TerminateProcess(step.reason);
        case BootstrapCommand::Finish:
            TXMS_LOG("bootstrap finished phase=%s", DescribePhase(machine.Phase()));
            return;
        case BootstrapCommand::Wait:
            event = WaitForEvent(step.wakeAtMs);
            break;
        }

        step = machine.Handle(event, BootClockNowMs());
        if (!isBootstrapComplete &&
            (machine.Phase() == BootstrapPhase::ManagerReady || machine.Phase() == BootstrapPhase::LocalReady))
        {
            if (!watchdog.Complete())
                TerminateProcess(TerminationReason::BootstrapDeadline);
            isBootstrapComplete = true;
        }
        if (machine.Phase() != reportedPhase)
        {
            reportedPhase = machine.Phase();
            TXMS_LOG("bootstrap phase=%s", DescribePhase(reportedPhase));
        }
    }
}

void WorkerMain()
{
    JavaVM *vm = Jni::Bindings().vm;
    JNIEnv *env = nullptr;
    JavaVMAttachArgs attachArguments{JNI_VERSION_1_6, "TXMS-Bootstrap", nullptr};
    if (vm->AttachCurrentThread(&env, &attachArguments) != JNI_OK || !env)
        TerminateProcess(TerminationReason::BootstrapInternal);

    try
    {
        RunBootstrap(env);
    }
    catch (const std::system_error &)
    {
        TerminateProcess(TerminationReason::BootstrapInternal);
    }
    vm->DetachCurrentThread();
}
} // namespace

void Initialize(JNIEnv *env, jobject context)
{
    BootstrapState &state = State();
    InitializeResult result = state.gate.Enter();
    if (result == InitializeResult::AlreadyStarted)
    {
        TXMS_LOG("initialize call=%u ignored: bootstrap already started", state.gate.CallCount());
        return;
    }
    TXMS_LOG("initialize call=%u starting bootstrap", state.gate.CallCount());

    // Prefer the Application context so no Activity is pinned for the process lifetime.
    // It can be null when the bridge is called from attachBaseContext.
    jobject applicationContext = env->CallObjectMethod(context, Jni::Bindings().contextGetApplicationContext);
    if (Jni::ClearException(env))
        applicationContext = nullptr;
    state.context = env->NewGlobalRef(applicationContext ? applicationContext : context);
    if (applicationContext)
        env->DeleteLocalRef(applicationContext);
    if (!state.context)
        TerminateProcess(TerminationReason::BootstrapInternal);

    try
    {
        std::thread(WorkerMain).detach();
    }
    catch (const std::system_error &)
    {
        TerminateProcess(TerminationReason::BootstrapInternal);
    }
}

void Post(const BootstrapEvent &event)
{
    BootstrapState &state = State();
    {
        std::lock_guard<std::mutex> lock(state.queueMutex);
        state.queue.push_back(event);
    }
    state.queueSignal.notify_one();
}
} // namespace TXMS::Bootstrap
