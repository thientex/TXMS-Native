#include "ManagerChannel.hpp"

#include "../Bridge/JavaBindings.hpp"
#include "../Bridge/JniSupport.hpp"
#include "BuildConfig.hpp"
#include "Protocol.hpp"

namespace TXMS
{
bool RequestManagerBinding(JNIEnv *env, jobject context)
{
    const Jni::JavaBindings &bindings = Jni::Bindings();
    Jni::LocalFrame frame(env, 8);
    if (!frame.IsOpen())
        return false;

    jstring packageName = env->NewStringUTF(BuildConfig::managerPackage);
    jstring serviceClass = env->NewStringUTF(BuildConfig::managerService);
    if (Jni::ClearException(env) || !packageName || !serviceClass)
        return false;

    jboolean isBound = env->CallStaticBooleanMethod(bindings.managerConnectionClass, bindings.managerConnectionBind,
                                                    context, packageName, serviceClass);
    if (Jni::ClearException(env))
        return false;
    return isBound == JNI_TRUE;
}

int32_t PerformHandshake(JNIEnv *env, uint32_t generation, const AppIdentity &identity)
{
    const Jni::JavaBindings &bindings = Jni::Bindings();
    Jni::LocalFrame frame(env, 8);
    if (!frame.IsOpen())
        return handshakeTransportFailure;

    jstring packageName = env->NewStringUTF(identity.packageName.c_str());
    jstring versionName = env->NewStringUTF(identity.versionName.c_str());
    if (Jni::ClearException(env) || !packageName || !versionName)
        return handshakeTransportFailure;

    jint reply = env->CallStaticIntMethod(bindings.managerConnectionClass, bindings.managerConnectionHandshake,
                                          static_cast<jint>(generation), ipcProtocolVersion, packageName,
                                          versionName, static_cast<jlong>(identity.versionCode));
    if (Jni::ClearException(env))
        return handshakeTransportFailure;
    return reply;
}
} // namespace TXMS
