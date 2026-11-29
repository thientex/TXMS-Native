#pragma once

#include <jni.h>

#include <optional>
#include <string>

namespace TXMS::Jni
{
// Clears a pending Java exception raised by our own call and reports whether there was one.
bool ClearException(JNIEnv *env);

std::optional<std::string> ToString(JNIEnv *env, jstring value);

// Every JNI operation on the worker runs inside one local frame so local references never
// accumulate on a thread that lives for the whole process.
class LocalFrame
{
public:
    LocalFrame(JNIEnv *env, jint capacity);
    ~LocalFrame();

    LocalFrame(const LocalFrame &) = delete;
    LocalFrame &operator=(const LocalFrame &) = delete;

    bool IsOpen() const
    {
        return isOpen_;
    }

private:
    JNIEnv *env_;
    bool isOpen_;
};
} // namespace TXMS::Jni
