#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace TXMS
{
// Immutable for the whole process once published by the bootstrap worker (Part 13).
struct AppIdentity
{
    std::string packageName;
    std::string versionName;
    int64_t versionCode = 0;
};

enum class IdentityCheck : uint8_t
{
    Valid,
    MissingPackage,
    MissingVersionName,
    NegativeVersionCode,
};

// versionName is optional because PackageInfo.versionName may be null; a null versionName
// is not enough to activate.
IdentityCheck CheckIdentity(const std::string &packageName, const std::optional<std::string> &versionName,
                            int64_t versionCode);

const char *DescribeIdentityCheck(IdentityCheck check);
} // namespace TXMS
