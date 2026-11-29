#pragma once

#include <jni.h>

#include <cstdint>

#include "../Identity/AppIdentity.hpp"

namespace TXMS
{
// Native side of the Binder transport. The Java bridge owns the SDK Binder objects (API 26
// has no NDK Binder for Java services); decisions stay here.

// Asks the bridge to bind the pinned Manager service. False means bindService refused the
// request (for example the Manager is not installed); the bootstrap retries within its deadline.
bool RequestManagerBinding(JNIEnv *env, jobject context);

// Synchronous handshake transaction on the given connection generation. Returns the Manager
// reply or handshakeTransportFailure.
int32_t PerformHandshake(JNIEnv *env, uint32_t generation, const AppIdentity &identity);
} // namespace TXMS
