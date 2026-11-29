#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace TXMS
{
struct ManagerTrust
{
    std::string_view packageName;
    std::string_view serviceClass;
    // Lowercase hex SHA-256 of the Manager signing certificate (DER).
    std::string_view certificateSha256;
};

enum class ManagerVerdict : uint8_t
{
    Trusted,
    WrongPackage,
    NoSigner,
    MultipleSigners,
    MalformedDigest,
    CertificateMismatch,
};

// The Manager must be exactly the pinned package with exactly one signer whose certificate
// digest equals the pin. Multiple signers are refused instead of accepting "any match".
ManagerVerdict VerifyManager(const ManagerTrust &trust, std::string_view packageName,
                             const std::vector<std::string> &certificateDigests);

bool IsLowercaseSha256Hex(std::string_view text);

const char *DescribeManagerVerdict(ManagerVerdict verdict);
} // namespace TXMS
