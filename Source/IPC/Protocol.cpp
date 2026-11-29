#include "Protocol.hpp"

namespace TXMS
{
HandshakeOutcome ClassifyHandshakeReply(int32_t reply)
{
    if (reply == handshakeTransportFailure)
        return HandshakeOutcome::TransportFailure;
    if (reply < 0)
        return HandshakeOutcome::Rejected;
    if (reply != ipcProtocolVersion)
        return HandshakeOutcome::VersionMismatch;
    return HandshakeOutcome::Accepted;
}
} // namespace TXMS
