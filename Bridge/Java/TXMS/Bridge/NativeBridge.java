package TXMS.Bridge;

import android.content.Context;

/**
 * Single init entry for every integration path (Smali call, JNI). Hands the Context to Native
 * and returns; Native makes repeated calls idempotent.
 */
public final class NativeBridge
{
    private NativeBridge()
    {
    }

    public static void Initialize(Context context)
    {
        System.loadLibrary("TXMS");
        NativeInitialize(context);
    }

    private static native void NativeInitialize(Context context);
}
