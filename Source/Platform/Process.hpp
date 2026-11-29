#pragma once

namespace TXMS
{
enum class TerminationReason : int
{
    IdentityInvalid = 11,
    ManagerUntrusted = 12,
    ProtocolMismatch = 13,
    ManagerRejected = 14,
    BootstrapDeadline = 15,
    BootstrapInternal = 16,
};

const char *DescribeTermination(TerminationReason reason);

// Ends the whole process without running static destructors or atexit handlers, so no
// game code observes a half torn-down TXMS (Part 14).
[[noreturn]] void TerminateProcess(TerminationReason reason);
} // namespace TXMS
