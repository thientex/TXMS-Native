#include <jni.h>

#include <string>
#include <vector>

#include "../Bootstrap/Bootstrap.hpp"
#include "../IPC/ManagerTrust.hpp"
#include "../Platform/DebugLog.hpp"
#include "BuildConfig.hpp"
#include "JavaBindings.hpp"
#include "JniSupport.hpp"

namespace TXMS::Jni
{
namespace
{
void NativeInitialize(JNIEnv *env, jclass, jobject context)
{
    if (!context)
        return;
    Bootstrap::Initialize(env, context);
}

// Runs on the app main thread (ServiceConnection). Verification is cheap and local; the
// handshake itself is left to the worker.
void NativeOnManagerConnected(JNIEnv *env, jclass, jint generation, jstring packageName,
                              jobjectArray certificateDigests)
{
    std::vector<std::string> digests;
    jsize count = certificateDigests ? env->GetArrayLength(certificateDigests) : 0;
    for (jsize index = 0; index < count; ++index)
    {
        auto element = static_cast<jstring>(env->GetObjectArrayElement(certificateDigests, index));
        std::optional<std::string> digest = ToString(env, element);
        if (element)
            env->DeleteLocalRef(element);
        digests.push_back(digest.value_or(std::string()));
    }
    std::string connectedPackage = ToString(env, packageName).value_or(std::string());

    ManagerTrust trust{BuildConfig::managerPackage, BuildConfig::managerService,
                       BuildConfig::managerCertificateSha256};
    ManagerVerdict verdict = VerifyManager(trust, connectedPackage, digests);
    TXMS_LOG("manager connected generation=%d package=%s signers=%zu verdict=%s", generation,
             connectedPackage.c_str(), digests.size(), DescribeManagerVerdict(verdict));

    BootstrapEvent event;
    event.type = BootstrapEventType::ManagerConnected;
    event.generation = static_cast<uint32_t>(generation);
    event.verdict = verdict;
    Bootstrap::Post(event);
}

void NativeOnManagerDisconnected(JNIEnv *, jclass, jint generation)
{
    TXMS_LOG("manager transport lost generation=%d", generation);
    BootstrapEvent event;
    event.type = BootstrapEventType::ManagerDisconnected;
    event.generation = static_cast<uint32_t>(generation);
    Bootstrap::Post(event);
}

// Runs on a Binder thread after the bridge checked the caller UID against the verified
// Manager. Only queues; no work happens on the Binder thread.
void NativeOnManagerEvent(JNIEnv *, jclass, jint generation, jint eventType, jlong value)
{
    TXMS_LOG("manager event generation=%d type=%d value=%lld", generation, eventType, static_cast<long long>(value));
    BootstrapEvent event;
    event.type = BootstrapEventType::ManagerEvent;
    event.generation = static_cast<uint32_t>(generation);
    event.code = eventType;
    event.value = value;
    Bootstrap::Post(event);
}

bool RegisterNatives(JNIEnv *env)
{
    LocalFrame frame(env, 4);
    if (!frame.IsOpen())
        return false;

    jclass nativeBridge = env->FindClass("TXMS/Bridge/NativeBridge");
    if (ClearException(env) || !nativeBridge)
        return false;
    const JNINativeMethod bridgeMethods[] = {
        {"NativeInitialize", "(Landroid/content/Context;)V", reinterpret_cast<void *>(NativeInitialize)},
    };
    if (env->RegisterNatives(nativeBridge, bridgeMethods, 1) != JNI_OK)
    {
        ClearException(env);
        return false;
    }

    const JNINativeMethod connectionMethods[] = {
        {"NativeOnManagerConnected", "(ILjava/lang/String;[Ljava/lang/String;)V",
         reinterpret_cast<void *>(NativeOnManagerConnected)},
        {"NativeOnManagerDisconnected", "(I)V", reinterpret_cast<void *>(NativeOnManagerDisconnected)},
        {"NativeOnManagerEvent", "(IIJ)V", reinterpret_cast<void *>(NativeOnManagerEvent)},
    };
    if (env->RegisterNatives(Bindings().managerConnectionClass, connectionMethods, 3) != JNI_OK)
    {
        ClearException(env);
        return false;
    }
    return true;
}
} // namespace
} // namespace TXMS::Jni

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *)
{
    JNIEnv *env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK || !env)
        return JNI_ERR;
    if (!TXMS::Jni::ResolveBindings(env, vm) || !TXMS::Jni::RegisterNatives(env))
        return JNI_ERR;

    TXMS_LOG("library loaded mode=%s sdk=%d", TXMS::BuildConfig::buildMode, TXMS::Jni::Bindings().sdkInt);
    return JNI_VERSION_1_6;
}
