package TXMS.IPC;

import TXMS.IPC.IClientCallback;

// Stage A surface. The Manager verifies the caller UID, package and signing certificate.
// Returns the Manager IPC protocol version, or a negative rejection code.
interface IManagerService {
    int Handshake(int protocolVersion, String packageName, String versionName, long versionCode,
                  IClientCallback callback);
}
