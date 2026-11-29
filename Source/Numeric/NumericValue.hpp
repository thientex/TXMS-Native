#pragma once

#include <cstdint>

namespace TXMS
{
enum class NumericType : uint8_t
{
    Unknown,
    Int64,
    UInt64,
    Double,
};

enum class NumericOrder : int8_t
{
    Less = -1,
    Equal = 0,
    Greater = 1,
    Unknown = 2,
};

// Typed internal values, independent of JSON wire encoding and adapter ABI.
class NumericValue
{
public:
    static NumericValue FromSigned(int64_t value) noexcept;
    static NumericValue FromUnsigned(uint64_t value) noexcept;
    static NumericValue FromDouble(double value) noexcept;

    NumericType Type() const noexcept
    {
        return type_;
    }

    bool IsValid() const noexcept;

private:
    friend NumericOrder CompareNumeric(const NumericValue &left, const NumericValue &right) noexcept;

    union Values
    {
        int64_t signedValue = 0;
        uint64_t unsignedValue;
        double doubleValue;
    };

    NumericType type_ = NumericType::Unknown;
    Values values_{};
};

// Exact mathematical ordering for finite values. Integer/double comparisons do not
// coerce large integers to double. Arithmetic conversion and rounding policy are separate.
NumericOrder CompareNumeric(const NumericValue &left, const NumericValue &right) noexcept;
} // namespace TXMS
