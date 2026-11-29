#pragma once

#include <jni.h>

#include "BootstrapMachine.hpp"

namespace TXMS::Bootstrap
{
// Entry for every init call from the APK bridge. The first call hands over the Context and
// starts the single bootstrap worker; later calls return immediately (Part 14).
void Initialize(JNIEnv *env, jobject context);

// Thread-safe; used by Binder and main-thread callbacks to hand work to the worker.
void Post(const BootstrapEvent &event);
} // namespace TXMS::Bootstrap
