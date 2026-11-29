#include "AppIdentity.hpp"

namespace TXMS
{
IdentityCheck CheckIdentity(const std::string &packageName, const std::optional<std::string> &versionName,
                            int64_t versionCode)
{
    if (packageName.empty())
        return IdentityCheck::MissingPackage;
    if (!versionName)
        return IdentityCheck::MissingVersionName;
    if (versionCode < 0)
        return IdentityCheck::NegativeVersionCode;
    return IdentityCheck::Valid;
}

const char *DescribeIdentityCheck(IdentityCheck check)
{
    switch (check)
    {
    case IdentityCheck::Valid:
        return "valid";
    case IdentityCheck::MissingPackage:
        return "missing-package";
    case IdentityCheck::MissingVersionName:
        return "missing-version-name";
    case IdentityCheck::NegativeVersionCode:
        return "negative-version-code";
    }
    return "unknown";
}
} // namespace TXMS
