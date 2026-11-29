#pragma once

#include <cstdint>

namespace TXMS
{
// IPC protocol version, independent of TXMSVersion (Part 16). Bump on any change to the
// AIDL surface or to the meaning of a field.
constexpr int32_t ipcProtocolVersion = 1;

// Values shared with Bridge/AIDL and the fixture Manager. Negative handshake replies are
// Manager rejections; transportFailure means the call never reached a verified Manager.
constexpr int32_t handshakeTransportFailure = INT32_MIN;
constexpr int32_t managerEventHandshakeAccepted = 1;

enum class HandshakeOutcome : uint8_t
{
    Accepted,
    VersionMismatch,
    Rejected,
    TransportFailure,
};

HandshakeOutcome ClassifyHandshakeReply(int32_t reply);
} // namespace TXMS
