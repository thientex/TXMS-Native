#include "ManagerTrust.hpp"

namespace TXMS
{
bool IsLowercaseSha256Hex(std::string_view text)
{
    if (text.size() != 64)
        return false;
    for (char character : text)
    {
        bool isDigit = character >= '0' && character <= '9';
        bool isLowerHex = character >= 'a' && character <= 'f';
        if (!isDigit && !isLowerHex)
            return false;
    }
    return true;
}

ManagerVerdict VerifyManager(const ManagerTrust &trust, std::string_view packageName,
                             const std::vector<std::string> &certificateDigests)
{
    if (packageName != trust.packageName)
        return ManagerVerdict::WrongPackage;
    if (certificateDigests.empty())
        return ManagerVerdict::NoSigner;
    if (certificateDigests.size() > 1)
        return ManagerVerdict::MultipleSigners;

    const std::string &digest = certificateDigests.front();
    if (!IsLowercaseSha256Hex(digest) || !IsLowercaseSha256Hex(trust.certificateSha256))
        return ManagerVerdict::MalformedDigest;
    if (digest != trust.certificateSha256)
        return ManagerVerdict::CertificateMismatch;
    return ManagerVerdict::Trusted;
}

const char *DescribeManagerVerdict(ManagerVerdict verdict)
{
    switch (verdict)
    {
    case ManagerVerdict::Trusted:
        return "trusted";
    case ManagerVerdict::WrongPackage:
        return "wrong-package";
    case ManagerVerdict::NoSigner:
        return "no-signer";
    case ManagerVerdict::MultipleSigners:
        return "multiple-signers";
    case ManagerVerdict::MalformedDigest:
        return "malformed-digest";
    case ManagerVerdict::CertificateMismatch:
        return "certificate-mismatch";
    }
    return "unknown";
}
} // namespace TXMS
