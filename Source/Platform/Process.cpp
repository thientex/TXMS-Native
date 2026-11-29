#include "Process.hpp"

#include <unistd.h>

#include "DebugLog.hpp"

namespace TXMS
{
const char *DescribeTermination(TerminationReason reason)
{
    switch (reason)
    {
    case TerminationReason::IdentityInvalid:
        return "identity-invalid";
    case TerminationReason::ManagerUntrusted:
        return "manager-untrusted";
    case TerminationReason::ProtocolMismatch:
        return "protocol-mismatch";
    case TerminationReason::ManagerRejected:
        return "manager-rejected";
    case TerminationReason::BootstrapDeadline:
        return "bootstrap-deadline";
    case TerminationReason::BootstrapInternal:
        return "bootstrap-internal";
    }
    return "unknown";
}

void TerminateProcess(TerminationReason reason)
{
    TXMS_LOG("process terminating reason=%s", DescribeTermination(reason));
    _exit(static_cast<int>(reason));
}
} // namespace TXMS
