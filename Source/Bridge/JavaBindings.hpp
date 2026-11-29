#pragma once

#include <jni.h>

namespace TXMS::Jni
{
// Classes and member IDs resolved once in JNI_OnLoad. The bridge classes must be resolved
// there: a natively attached worker thread only sees the boot class loader and cannot find
// app classes such as TXMS.Bridge.ManagerConnection by name.
struct JavaBindings
{
    JavaVM *vm = nullptr;
    jint sdkInt = 0;

    jmethodID contextGetApplicationContext = nullptr;
    jmethodID contextGetPackageName = nullptr;
    jmethodID contextGetPackageManager = nullptr;
    jmethodID packageManagerGetPackageInfo = nullptr;
    jfieldID packageInfoVersionName = nullptr;
    jfieldID packageInfoVersionCode = nullptr;
    // Present on API 28+ only; null on API 26-27.
    jmethodID packageInfoGetLongVersionCode = nullptr;

    jclass managerConnectionClass = nullptr;
    jmethodID managerConnectionBind = nullptr;
    jmethodID managerConnectionHandshake = nullptr;
};

// Written once inside JNI_OnLoad before any native method can run, read-only afterwards.
const JavaBindings &Bindings();

bool ResolveBindings(JNIEnv *env, JavaVM *vm);
} // namespace TXMS::Jni
