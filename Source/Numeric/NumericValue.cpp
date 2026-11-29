#include "NumericValue.hpp"

#include <cmath>

namespace TXMS
{
namespace
{
template <typename T> NumericOrder CompareSame(T left, T right) noexcept
{
    return left < right ? NumericOrder::Less : left > right ? NumericOrder::Greater : NumericOrder::Equal;
}

NumericOrder Reverse(NumericOrder order) noexcept
{
    if (order == NumericOrder::Less)
        return NumericOrder::Greater;
    if (order == NumericOrder::Greater)
        return NumericOrder::Less;
    return order;
}

NumericOrder CompareSignedUnsigned(int64_t left, uint64_t right) noexcept
{
    if (left < 0)
        return NumericOrder::Less;
    return CompareSame(static_cast<uint64_t>(left), right);
}

NumericOrder CompareSignedDouble(int64_t left, double right) noexcept
{
    if (right < -0x1p63)
        return NumericOrder::Greater;
    if (right >= 0x1p63)
        return NumericOrder::Less;

    // The bounds make this conversion defined. Truncation preserves the integer
    // part of the double; the integer operand itself is never converted.
    NumericOrder wholeOrder = CompareSame(left, static_cast<int64_t>(right));
    if (wholeOrder != NumericOrder::Equal)
        return wholeOrder;
    return CompareSame(std::trunc(right), right);
}

NumericOrder CompareUnsignedDouble(uint64_t left, double right) noexcept
{
    if (right < 0.0)
        return NumericOrder::Greater;
    if (right >= 0x1p64)
        return NumericOrder::Less;

    NumericOrder wholeOrder = CompareSame(left, static_cast<uint64_t>(right));
    if (wholeOrder != NumericOrder::Equal)
        return wholeOrder;
    return CompareSame(std::trunc(right), right);
}
} // namespace

NumericValue NumericValue::FromSigned(int64_t value) noexcept
{
    NumericValue result;
    result.type_ = NumericType::Int64;
    result.values_.signedValue = value;
    return result;
}

NumericValue NumericValue::FromUnsigned(uint64_t value) noexcept
{
    NumericValue result;
    result.type_ = NumericType::UInt64;
    result.values_.unsignedValue = value;
    return result;
}

NumericValue NumericValue::FromDouble(double value) noexcept
{
    NumericValue result;
    result.type_ = NumericType::Double;
    result.values_.doubleValue = value;
    return result;
}

bool NumericValue::IsValid() const noexcept
{
    return type_ != NumericType::Unknown &&
           (type_ != NumericType::Double || std::isfinite(values_.doubleValue));
}

NumericOrder CompareNumeric(const NumericValue &left, const NumericValue &right) noexcept
{
    if (!left.IsValid() || !right.IsValid())
        return NumericOrder::Unknown;

    switch (left.type_)
    {
    case NumericType::Int64:
        switch (right.type_)
        {
        case NumericType::Int64:
            return CompareSame(left.values_.signedValue, right.values_.signedValue);
        case NumericType::UInt64:
            return CompareSignedUnsigned(left.values_.signedValue, right.values_.unsignedValue);
        case NumericType::Double:
            return CompareSignedDouble(left.values_.signedValue, right.values_.doubleValue);
        case NumericType::Unknown:
            break;
        }
        break;
    case NumericType::UInt64:
        switch (right.type_)
        {
        case NumericType::Int64:
            return Reverse(CompareSignedUnsigned(right.values_.signedValue, left.values_.unsignedValue));
        case NumericType::UInt64:
            return CompareSame(left.values_.unsignedValue, right.values_.unsignedValue);
        case NumericType::Double:
            return CompareUnsignedDouble(left.values_.unsignedValue, right.values_.doubleValue);
        case NumericType::Unknown:
            break;
        }
        break;
    case NumericType::Double:
        switch (right.type_)
        {
        case NumericType::Int64:
            return Reverse(CompareSignedDouble(right.values_.signedValue, left.values_.doubleValue));
        case NumericType::UInt64:
            return Reverse(CompareUnsignedDouble(right.values_.unsignedValue, left.values_.doubleValue));
        case NumericType::Double:
            return CompareSame(left.values_.doubleValue, right.values_.doubleValue);
        case NumericType::Unknown:
            break;
        }
        break;
    case NumericType::Unknown:
        break;
    }
    return NumericOrder::Unknown;
}
} // namespace TXMS
