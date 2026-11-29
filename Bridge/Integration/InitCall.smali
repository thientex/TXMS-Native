# TXMS init call. Insert into a method whose register {CONTEXT} holds a Context
# (usually p0 of Application.onCreate()V or Activity.onCreate(Landroid/os/Bundle;)V),
# right after the invoke-super call. Repeated calls are safe: Native starts one bootstrap.
    invoke-static {{CONTEXT}}, LTXMS/Bridge/NativeBridge;->Initialize(Landroid/content/Context;)V
