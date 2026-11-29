#pragma once

#include <jni.h>

#include "AppIdentity.hpp"

namespace TXMS
{
enum class IdentityReadStatus : uint8_t
{
    Ready,
    // JNI or PackageManager failed; the bootstrap may retry within its deadline.
    Unavailable,
    // PackageManager answered but the data cannot activate (for example a null versionName).
    Rejected,
};

struct IdentityReadResult
{
    IdentityReadStatus status = IdentityReadStatus::Unavailable;
    AppIdentity identity;
    IdentityCheck check = IdentityCheck::Valid;
};

// Reads package, versionName and versionCode of the running app through PackageManager.
// Must run on the bootstrap worker, never on the game thread.
IdentityReadResult ReadAppIdentity(JNIEnv *env, jobject context);
} // namespace TXMS
