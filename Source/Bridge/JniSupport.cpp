#include "JniSupport.hpp"

namespace TXMS::Jni
{
bool ClearException(JNIEnv *env)
{
    if (!env->ExceptionCheck())
        return false;
    env->ExceptionClear();
    return true;
}

std::optional<std::string> ToString(JNIEnv *env, jstring value)
{
    if (!value)
        return std::nullopt;

    const char *characters = env->GetStringUTFChars(value, nullptr);
    if (!characters)
    {
        ClearException(env);
        return std::nullopt;
    }
    std::string result(characters);
    env->ReleaseStringUTFChars(value, characters);
    return result;
}

LocalFrame::LocalFrame(JNIEnv *env, jint capacity) : env_(env), isOpen_(env->PushLocalFrame(capacity) == JNI_OK)
{
    if (!isOpen_)
        ClearException(env_);
}

LocalFrame::~LocalFrame()
{
    if (isOpen_)
        env_->PopLocalFrame(nullptr);
}
} // namespace TXMS::Jni
