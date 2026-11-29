package TXMS.IPC;

// Manager -> game notifications. The bridge drops calls whose Binder caller UID is not the
// verified Manager before anything reaches Native.
oneway interface IClientCallback {
    void OnManagerEvent(int eventType, long value);
}
