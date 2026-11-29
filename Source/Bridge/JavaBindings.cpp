#include "JavaBindings.hpp"

#include "JniSupport.hpp"

namespace TXMS::Jni
{
namespace
{
JavaBindings bindings;

jmethodID FindMethod(JNIEnv *env, jclass type, const char *name, const char *signature)
{
    jmethodID method = env->GetMethodID(type, name, signature);
    ClearException(env);
    return method;
}

jmethodID FindStaticMethod(JNIEnv *env, jclass type, const char *name, const char *signature)
{
    jmethodID method = env->GetStaticMethodID(type, name, signature);
    ClearException(env);
    return method;
}

jfieldID FindField(JNIEnv *env, jclass type, const char *name, const char *signature)
{
    jfieldID field = env->GetFieldID(type, name, signature);
    ClearException(env);
    return field;
}

jclass FindClass(JNIEnv *env, const char *name)
{
    jclass type = env->FindClass(name);
    ClearException(env);
    return type;
}
} // namespace

const JavaBindings &Bindings()
{
    return bindings;
}

bool ResolveBindings(JNIEnv *env, JavaVM *vm)
{
    LocalFrame frame(env, 16);
    if (!frame.IsOpen())
        return false;

    jclass versionClass = FindClass(env, "android/os/Build$VERSION");
    jclass contextClass = FindClass(env, "android/content/Context");
    jclass packageManagerClass = FindClass(env, "android/content/pm/PackageManager");
    jclass packageInfoClass = FindClass(env, "android/content/pm/PackageInfo");
    jclass managerConnectionClass = FindClass(env, "TXMS/Bridge/ManagerConnection");
    if (!versionClass || !contextClass || !packageManagerClass || !packageInfoClass || !managerConnectionClass)
        return false;

    jfieldID sdkIntField = env->GetStaticFieldID(versionClass, "SDK_INT", "I");
    if (ClearException(env) || !sdkIntField)
        return false;
    bindings.sdkInt = env->GetStaticIntField(versionClass, sdkIntField);

    bindings.contextGetApplicationContext =
        FindMethod(env, contextClass, "getApplicationContext", "()Landroid/content/Context;");
    bindings.contextGetPackageName = FindMethod(env, contextClass, "getPackageName", "()Ljava/lang/String;");
    bindings.contextGetPackageManager =
        FindMethod(env, contextClass, "getPackageManager", "()Landroid/content/pm/PackageManager;");
    bindings.packageManagerGetPackageInfo = FindMethod(env, packageManagerClass, "getPackageInfo",
                                                       "(Ljava/lang/String;I)Landroid/content/pm/PackageInfo;");
    bindings.packageInfoVersionName = FindField(env, packageInfoClass, "versionName", "Ljava/lang/String;");
    bindings.packageInfoVersionCode = FindField(env, packageInfoClass, "versionCode", "I");
    if (bindings.sdkInt >= 28)
        bindings.packageInfoGetLongVersionCode = FindMethod(env, packageInfoClass, "getLongVersionCode", "()J");

    bindings.managerConnectionBind =
        FindStaticMethod(env, managerConnectionClass, "Bind",
                         "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)Z");
    bindings.managerConnectionHandshake = FindStaticMethod(env, managerConnectionClass, "Handshake",
                                                           "(IILjava/lang/String;Ljava/lang/String;J)I");

    bool isVersionCodeReadable = bindings.sdkInt >= 28 ? bindings.packageInfoGetLongVersionCode != nullptr
                                                       : bindings.packageInfoVersionCode != nullptr;
    if (!bindings.contextGetApplicationContext || !bindings.contextGetPackageName ||
        !bindings.contextGetPackageManager || !bindings.packageManagerGetPackageInfo ||
        !bindings.packageInfoVersionName || !isVersionCodeReadable || !bindings.managerConnectionBind ||
        !bindings.managerConnectionHandshake)
        return false;

    bindings.managerConnectionClass = static_cast<jclass>(env->NewGlobalRef(managerConnectionClass));
    if (!bindings.managerConnectionClass)
        return false;
    bindings.vm = vm;
    return true;
}
} // namespace TXMS::Jni
