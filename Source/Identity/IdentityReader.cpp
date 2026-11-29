#include "IdentityReader.hpp"

#include "../Bridge/JavaBindings.hpp"
#include "../Bridge/JniSupport.hpp"

namespace TXMS
{
IdentityReadResult ReadAppIdentity(JNIEnv *env, jobject context)
{
    const Jni::JavaBindings &bindings = Jni::Bindings();
    IdentityReadResult result;

    Jni::LocalFrame frame(env, 16);
    if (!frame.IsOpen())
        return result;

    auto packageNameObject = static_cast<jstring>(env->CallObjectMethod(context, bindings.contextGetPackageName));
    if (Jni::ClearException(env) || !packageNameObject)
        return result;
    std::optional<std::string> packageName = Jni::ToString(env, packageNameObject);
    if (!packageName)
        return result;

    jobject packageManager = env->CallObjectMethod(context, bindings.contextGetPackageManager);
    if (Jni::ClearException(env) || !packageManager)
        return result;
    jobject packageInfo =
        env->CallObjectMethod(packageManager, bindings.packageManagerGetPackageInfo, packageNameObject, 0);
    if (Jni::ClearException(env) || !packageInfo)
        return result;

    auto versionNameObject = static_cast<jstring>(env->GetObjectField(packageInfo, bindings.packageInfoVersionName));
    std::optional<std::string> versionName = Jni::ToString(env, versionNameObject);

    // API 28+ exposes the full 64-bit code (versionCodeMajor << 32 | versionCode); API 26-27
    // only has the 32-bit field, widened without sign tricks.
    int64_t versionCode = 0;
    if (bindings.packageInfoGetLongVersionCode)
        versionCode = env->CallLongMethod(packageInfo, bindings.packageInfoGetLongVersionCode);
    else
        versionCode = env->GetIntField(packageInfo, bindings.packageInfoVersionCode);
    if (Jni::ClearException(env))
        return result;

    result.check = CheckIdentity(*packageName, versionName, versionCode);
    if (result.check != IdentityCheck::Valid)
    {
        result.status = IdentityReadStatus::Rejected;
        return result;
    }

    result.status = IdentityReadStatus::Ready;
    result.identity = AppIdentity{std::move(*packageName), std::move(*versionName), versionCode};
    return result;
}
} // namespace TXMS
