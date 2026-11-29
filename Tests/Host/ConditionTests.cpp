#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <new>
#include <utility>
#include <vector>

#include "../../Source/RuleEngine/ConditionEvaluator.hpp"

namespace
{
thread_local bool countAllocations = false;
thread_local size_t allocationCount = 0;
}

void *operator new(std::size_t size)
{
    if (countAllocations)
        ++allocationCount;
    if (void *memory = std::malloc(size == 0 ? 1 : size))
        return memory;
    throw std::bad_alloc();
}

void *operator new[](std::size_t size)
{
    return ::operator new(size);
}

void operator delete(void *memory) noexcept
{
    std::free(memory);
}

void operator delete[](void *memory) noexcept
{
    std::free(memory);
}

void operator delete(void *memory, std::size_t) noexcept
{
    std::free(memory);
}

void operator delete[](void *memory, std::size_t) noexcept
{
    std::free(memory);
}

namespace
{
using namespace TXMS;
using Op = ConditionOperator;
using Kind = ConditionKind;
using Tri = ConditionTruth;
int failures = 0;
int checks = 0;

void Check(bool condition, const char *expression, int line)
{
    ++checks;
    if (!condition)
    {
        ++failures;
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expression);
    }
}

#define CHECK(expression) Check((expression), #expression, __LINE__)

NumericValue S(int64_t value)
{
    return NumericValue::FromSigned(value);
}

NumericValue U(uint64_t value)
{
    return NumericValue::FromUnsigned(value);
}

NumericValue D(double value)
{
    return NumericValue::FromDouble(value);
}

ConditionExpression Predicate(Op op, std::initializer_list<NumericValue> operands, size_t index = 0)
{
    ConditionExpression expression;
    expression.kind = Kind::Predicate;
    expression.op = op;
    expression.contextIndex = index;
    expression.operands = operands;
    return expression;
}

ConditionExpression Logical(Kind kind, std::initializer_list<ConditionExpression> children)
{
    ConditionExpression expression;
    expression.kind = kind;
    expression.children = children;
    return expression;
}

struct Inputs
{
    std::array<NumericValue, 1024> values{};
    mutable std::array<size_t, 1024> reads{};
    mutable bool badIndex = false;
};

NumericValue ReadContext(const void *state, size_t index) noexcept
{
    const Inputs &inputs = *static_cast<const Inputs *>(state);
    if (index >= inputs.values.size())
    {
        inputs.badIndex = true;
        return {};
    }
    ++inputs.reads[index];
    return inputs.values[index];
}

ConditionReadView View(const Inputs &inputs, NumericValue base = {})
{
    return {ReadContext, &inputs, base};
}

Tri Evaluate(const ConditionExpression &expression, const Inputs &inputs, size_t declaredCount = 1024)
{
    ConditionProgram program;
    ConditionError error;
    CHECK(program.Prepare(expression, declaredCount, error));
    CHECK(error == ConditionError::None);
    return program.Evaluate(View(inputs));
}

void CheckOrder(NumericValue left, NumericValue right, NumericOrder expected)
{
    CHECK(CompareNumeric(left, right) == expected);
    NumericOrder reverse = expected == NumericOrder::Less      ? NumericOrder::Greater
                           : expected == NumericOrder::Greater ? NumericOrder::Less
                                                               : expected;
    CHECK(CompareNumeric(right, left) == reverse);
}

void TestExactNumericOrdering()
{
    constexpr int64_t signedMin = std::numeric_limits<int64_t>::min();
    constexpr int64_t signedMax = std::numeric_limits<int64_t>::max();
    constexpr uint64_t unsignedMax = std::numeric_limits<uint64_t>::max();
    CheckOrder(S(-1), U(0), NumericOrder::Less);
    CheckOrder(S(signedMin), U(unsignedMax), NumericOrder::Less);
    CheckOrder(S(signedMax), U(uint64_t{1} << 63), NumericOrder::Less);
    CheckOrder(S(signedMax), U(static_cast<uint64_t>(signedMax)), NumericOrder::Equal);
    CheckOrder(U(unsignedMax), D(0x1p64), NumericOrder::Less);
    CheckOrder(U(unsignedMax), D(std::nextafter(0x1p64, 0.0)), NumericOrder::Greater);
    CheckOrder(S(signedMax), D(0x1p63), NumericOrder::Less);
    CheckOrder(S(signedMin), D(-0x1p63), NumericOrder::Equal);
    CheckOrder(S(signedMin), D(std::nextafter(-0x1p63, -INFINITY)), NumericOrder::Greater);
    CheckOrder(S(signedMin), D(std::nextafter(-0x1p63, 0.0)), NumericOrder::Less);
    CheckOrder(S(9007199254740993LL), D(9007199254740992.0), NumericOrder::Greater);
    CheckOrder(U(9007199254740993ULL), D(9007199254740992.0), NumericOrder::Greater);
    CheckOrder(S(9007199254740991LL), D(9007199254740992.0), NumericOrder::Less);
    CheckOrder(S(0), D(-0.0), NumericOrder::Equal);
    CheckOrder(U(0), D(-0.0), NumericOrder::Equal);
    CheckOrder(S(0), D(std::numeric_limits<double>::denorm_min()), NumericOrder::Less);
    CheckOrder(S(0), D(-std::numeric_limits<double>::denorm_min()), NumericOrder::Greater);
    CheckOrder(U(0), D(-std::numeric_limits<double>::denorm_min()), NumericOrder::Greater);
    CheckOrder(S(signedMax), D(1e300), NumericOrder::Less);
    CheckOrder(S(signedMin), D(-1e300), NumericOrder::Greater);
    CheckOrder({}, S(0), NumericOrder::Unknown);
    CheckOrder(D(std::numeric_limits<double>::quiet_NaN()), S(0), NumericOrder::Unknown);
    CheckOrder(D(INFINITY), U(0), NumericOrder::Unknown);
    CheckOrder(D(-INFINITY), D(0), NumericOrder::Unknown);
    CHECK(!NumericValue{}.IsValid());
    CHECK(S(0).Type() == NumericType::Int64);
    CHECK(U(0).Type() == NumericType::UInt64);
    CHECK(D(0).Type() == NumericType::Double);

    // Small rational reference values exercise both signs and fractional truncation.
    for (int integer = -10; integer <= 10; ++integer)
        for (int numerator = -21; numerator <= 21; ++numerator)
        {
            NumericOrder expected = integer * 2 < numerator   ? NumericOrder::Less
                                    : integer * 2 > numerator ? NumericOrder::Greater
                                                              : NumericOrder::Equal;
            CheckOrder(S(integer), D(numerator / 2.0), expected);
            if (integer >= 0)
                CheckOrder(U(static_cast<uint64_t>(integer)), D(numerator / 2.0), expected);
        }
}

void TestTenOperators()
{
    struct Case
    {
        Op op;
        std::vector<NumericValue> operands;
        Tri expected;
    };
    const std::vector<Case> cases = {
        {Op::Eq, {S(5)}, Tri::True}, {Op::Eq, {U(6)}, Tri::False},
        {Op::Ne, {D(5)}, Tri::False}, {Op::Ne, {S(6)}, Tri::True},
        {Op::Gt, {S(4)}, Tri::True}, {Op::Gt, {S(5)}, Tri::False},
        {Op::Gte, {S(5)}, Tri::True}, {Op::Gte, {D(5.5)}, Tri::False},
        {Op::Lt, {U(6)}, Tri::True}, {Op::Lt, {S(5)}, Tri::False},
        {Op::Lte, {D(5)}, Tri::True}, {Op::Lte, {D(4.5)}, Tri::False},
        {Op::In, {U(1), D(5), S(9)}, Tri::True}, {Op::In, {S(1), S(9)}, Tri::False},
        {Op::NotIn, {S(1), U(9)}, Tri::True}, {Op::NotIn, {D(5)}, Tri::False},
        {Op::Between, {S(5), U(7)}, Tri::True}, {Op::Between, {D(3), D(5)}, Tri::True},
        {Op::Between, {S(5), U(5)}, Tri::True}, {Op::Between, {U(6), U(7)}, Tri::False},
        {Op::Between, {S(1), D(4.5)}, Tri::False},
        {Op::NotBetween, {U(6), U(7)}, Tri::True}, {Op::NotBetween, {S(5), S(7)}, Tri::False},
        {Op::NotBetween, {S(3), S(5)}, Tri::False},
    };
    Inputs inputs;
    for (const Case &test : cases)
    {
        ConditionExpression expression = Predicate(test.op, {});
        expression.operands = test.operands;
        inputs.values[0] = S(5);
        CHECK(Evaluate(expression, inputs) == test.expected);
        inputs.values[0] = {};
        CHECK(Evaluate(expression, inputs) == Tri::Unknown);
        inputs.values[0] = D(std::numeric_limits<double>::quiet_NaN());
        CHECK(Evaluate(expression, inputs) == Tri::Unknown);
        inputs.values[0] = D(INFINITY);
        CHECK(Evaluate(expression, inputs) == Tri::Unknown);
    }

    inputs.values[0] = U(9007199254740993ULL);
    CHECK(Evaluate(Predicate(Op::In, {D(9007199254740992.0)}), inputs) == Tri::False);
    CHECK(Evaluate(Predicate(Op::NotIn, {D(9007199254740992.0)}), inputs) == Tri::True);
    inputs.values[0] = S(true);
    CHECK(Evaluate(Predicate(Op::Eq, {U(1)}), inputs) == Tri::True);
    inputs.values[0] = S(false);
    CHECK(Evaluate(Predicate(Op::Eq, {D(0)}), inputs) == Tri::True);
}

void TestThreeValuedLogicAndShortCircuit()
{
    constexpr Tri allTable[3][3] = {
        {Tri::False, Tri::False, Tri::False},
        {Tri::False, Tri::True, Tri::Unknown},
        {Tri::False, Tri::Unknown, Tri::Unknown},
    };
    constexpr Tri anyTable[3][3] = {
        {Tri::False, Tri::True, Tri::Unknown},
        {Tri::True, Tri::True, Tri::True},
        {Tri::Unknown, Tri::True, Tri::Unknown},
    };
    const std::array<NumericValue, 3> values{S(0), S(1), NumericValue{}};
    for (size_t left = 0; left < 3; ++left)
        for (size_t right = 0; right < 3; ++right)
        {
            Inputs inputs;
            inputs.values[0] = values[left];
            inputs.values[1] = values[right];
            CHECK(Evaluate(Logical(Kind::All, {Predicate(Op::Eq, {S(1)}, 0),
                                              Predicate(Op::Eq, {S(1)}, 1)}), inputs) == allTable[left][right]);
            CHECK(inputs.reads[0] == 1);
            CHECK(inputs.reads[1] == (left == 0 ? 0U : 1U));
            inputs.reads.fill(0);
            CHECK(Evaluate(Logical(Kind::Any, {Predicate(Op::Eq, {S(1)}, 0),
                                              Predicate(Op::Eq, {S(1)}, 1)}), inputs) == anyTable[left][right]);
            CHECK(inputs.reads[0] == 1);
            CHECK(inputs.reads[1] == (left == 1 ? 0U : 1U));
        }
    for (size_t index = 0; index < 3; ++index)
    {
        Inputs inputs;
        inputs.values[0] = values[index];
        Tri expected = index == 0 ? Tri::True : index == 1 ? Tri::False : Tri::Unknown;
        CHECK(Evaluate(Logical(Kind::Not, {Predicate(Op::Eq, {S(1)})}), inputs) == expected);
    }

    Inputs inputs;
    inputs.values[0] = S(0);
    auto nested = Logical(Kind::All, {
        Logical(Kind::All, {Predicate(Op::Eq, {S(1)}, 0), Predicate(Op::Eq, {S(1)}, 1)}),
        Predicate(Op::Eq, {S(1)}, 2)});
    CHECK(Evaluate(nested, inputs) == Tri::False);
    CHECK(inputs.reads[0] == 1 && inputs.reads[1] == 0 && inputs.reads[2] == 0);
    inputs.reads.fill(0);
    CHECK(Evaluate(Logical(Kind::Any, {ConditionExpression{}, nested}), inputs) == Tri::True);
    CHECK(inputs.reads[0] == 0);
    CHECK(Evaluate(ConditionExpression{}, inputs) == Tri::True);
}

void ExpectRejected(const ConditionExpression &expression, size_t declaredCount, ConditionError expected)
{
    ConditionProgram program;
    ConditionError error;
    CHECK(!program.Prepare(expression, declaredCount, error));
    CHECK(error == expected);
    CHECK(program.Evaluate({}) == Tri::Unknown);
}

void TestPreparationValidationAndDepth()
{
    for (Op op : {Op::Eq, Op::Ne, Op::Gt, Op::Gte, Op::Lt, Op::Lte})
    {
        ExpectRejected(Predicate(op, {}), 1, ConditionError::InvalidOperandCount);
        ExpectRejected(Predicate(op, {S(1), S(2)}), 1, ConditionError::InvalidOperandCount);
    }
    for (Op op : {Op::In, Op::NotIn})
        ExpectRejected(Predicate(op, {}), 1, ConditionError::InvalidOperandCount);
    for (Op op : {Op::Between, Op::NotBetween})
    {
        ExpectRejected(Predicate(op, {S(1)}), 1, ConditionError::InvalidOperandCount);
        ExpectRejected(Predicate(op, {S(1), S(2), S(3)}), 1, ConditionError::InvalidOperandCount);
        ExpectRejected(Predicate(op, {U(5), S(-1)}), 1, ConditionError::ReversedRange);
        ExpectRejected(Predicate(op, {D(5.5), S(5)}), 1, ConditionError::ReversedRange);
    }
    for (NumericValue invalid : {NumericValue{}, D(INFINITY), D(-INFINITY),
                                 D(std::numeric_limits<double>::quiet_NaN())})
        ExpectRejected(Predicate(Op::Eq, {invalid}), 1, ConditionError::InvalidOperand);
    ExpectRejected(Predicate(Op::Eq, {S(1)}, 1), 1, ConditionError::UndeclaredContext);
    ExpectRejected(Predicate(Op::Eq, {S(1)}), 0, ConditionError::UndeclaredContext);
    ExpectRejected(Predicate(static_cast<Op>(255), {S(1)}), 1, ConditionError::InvalidOperator);
    for (Kind kind : {Kind::All, Kind::Any, Kind::Not})
        ExpectRejected(Logical(kind, {}), 1, ConditionError::InvalidShape);
    ExpectRejected(Logical(Kind::Not, {ConditionExpression{}, ConditionExpression{}}),
                   1, ConditionError::InvalidShape);
    ExpectRejected(Logical(Kind::Always, {ConditionExpression{}}), 1, ConditionError::InvalidShape);
    ExpectRejected(Logical(static_cast<Kind>(255), {}), 1, ConditionError::InvalidKind);
    auto invalid = Predicate(Op::Eq, {S(1)});
    invalid.input = static_cast<ConditionInput>(255);
    ExpectRejected(invalid, 1, ConditionError::InvalidInput);
    invalid = Predicate(Op::Eq, {S(1)});
    invalid.children.push_back({});
    ExpectRejected(invalid, 1, ConditionError::InvalidShape);
    invalid = Logical(Kind::All, {ConditionExpression{}});
    invalid.op = Op::Gt;
    ExpectRejected(invalid, 1, ConditionError::InvalidShape);
    invalid = {};
    invalid.operands.push_back(S(1));
    ExpectRejected(invalid, 1, ConditionError::InvalidShape);
    invalid = Predicate(Op::Eq, {S(1)}, 1);
    invalid.input = ConditionInput::Base;
    ExpectRejected(invalid, 1, ConditionError::InvalidShape);

    ConditionExpression nested = Predicate(Op::Eq, {S(1)});
    for (size_t depth = 1; depth < maxConditionDepth; ++depth)
        nested = Logical(Kind::Not, {nested});
    Inputs inputs;
    inputs.values[0] = S(1);
    CHECK(Evaluate(nested, inputs) == Tri::False);
    nested = Logical(Kind::Not, {nested});
    ExpectRejected(nested, 1, ConditionError::DepthExceeded);
}

void TestBoundInputsAndTransactionalPreparation()
{
    Inputs inputs;
    inputs.values[1000] = U(7);
    CHECK(Evaluate(Predicate(Op::Eq, {S(7)}, 1000), inputs) == Tri::True);
    CHECK(inputs.reads[1000] == 1 && !inputs.badIndex);

    ConditionProgram program;
    ConditionError error;
    auto base = Predicate(Op::Between, {S(-2), D(2.5)});
    base.input = ConditionInput::Base;
    CHECK(program.Prepare(base, 0, error));
    CHECK(program.Evaluate(View(inputs, D(1.5))) == Tri::True);
    CHECK(program.Evaluate(View(inputs)) == Tri::Unknown);
    CHECK(inputs.reads[0] == 0);
    CHECK(!program.Prepare(Predicate(Op::Eq, {}), 1, error));
    CHECK(program.Evaluate(View(inputs, D(1.5))) == Tri::True);

    CHECK(program.Prepare(Predicate(Op::Eq, {S(1)}), 1, error));
    CHECK(program.Evaluate({}) == Tri::Unknown);
    CHECK(ConditionProgram{}.Evaluate({}) == Tri::Unknown);
}

void TestFallbackAndFirstTrue()
{
    Inputs inputs;
    inputs.values[1] = S(1);
    inputs.values[2] = S(1);
    PreparedRuleConditions rules;
    ConditionError error;
    CHECK(!rules.SelectRule(View(inputs)).has_value());
    CHECK(!rules.FallbackRuleId().has_value());
    const std::vector<RuleConditionDeclaration> declarations{
        {1, Predicate(Op::Eq, {S(1)}, 0)},
        {2, Predicate(Op::Eq, {S(1)}, 1)},
        {3, Predicate(Op::Eq, {S(1)}, 2)},
        {99, {}},
    };
    CHECK(rules.Prepare(declarations, 3, error));
    CHECK(rules.ConditionalCount() == 3);
    CHECK(rules.FallbackRuleId() == 99);
    CHECK(rules.SelectRule(View(inputs)) == 2);
    CHECK(inputs.reads[0] == 1 && inputs.reads[1] == 1 && inputs.reads[2] == 0);
    inputs.values[1] = S(0);
    CHECK(rules.SelectRule(View(inputs)) == 3);
    inputs.values[2] = {};
    CHECK(rules.SelectRule(View(inputs)) == 99);

    auto rejectRules = [&](const std::vector<RuleConditionDeclaration> &bad, ConditionError expected) {
        CHECK(!rules.Prepare(bad, 3, error));
        CHECK(error == expected);
        CHECK(rules.SelectRule(View(inputs)) == 99);
        CHECK(rules.ConditionalCount() == 3);
    };
    rejectRules({}, ConditionError::MissingFallback);
    rejectRules({{1, Predicate(Op::Eq, {S(1)})}}, ConditionError::MissingFallback);
    rejectRules({{1, {}}, {2, {}}}, ConditionError::DuplicateFallback);
    rejectRules({{1, {}}, {2, Predicate(Op::Eq, {S(1)})}}, ConditionError::FallbackNotLast);
    rejectRules({{1, Predicate(Op::Eq, {S(1)})}, {1, {}}}, ConditionError::DuplicateRuleId);
    ConditionExpression malformedFallback;
    malformedFallback.operands.push_back(S(1));
    rejectRules({{1, malformedFallback}}, ConditionError::InvalidShape);

    CHECK(rules.Prepare({{0, {}}}, 0, error));
    CHECK(rules.ConditionalCount() == 0);
    CHECK(rules.FallbackRuleId() == 0);
    inputs.reads.fill(0);
    CHECK(rules.SelectRule(View(inputs)) == 0);
    CHECK(inputs.reads[0] == 0);
}

void TestEvaluationDoesNotAllocate()
{
    Inputs inputs;
    inputs.values[0] = S(5);
    inputs.values[1] = U(9007199254740993ULL);
    auto expression = Logical(Kind::All, {
        Predicate(Op::Between, {S(1), S(8)}, 0),
        Logical(Kind::Not, {Predicate(Op::Eq, {D(9007199254740992.0)}, 1)}),
    });
    ConditionProgram program;
    PreparedRuleConditions rules;
    ConditionError error;
    CHECK(program.Prepare(expression, 2, error));
    CHECK(rules.Prepare({{17, expression}, {99, {}}}, 2, error));
    size_t before = allocationCount;
    bool correct = true;
    countAllocations = true;
    for (int index = 0; index < 10000; ++index)
    {
        correct = correct && program.Evaluate(View(inputs)) == Tri::True;
        correct = correct && rules.SelectRule(View(inputs)) == 17;
    }
    countAllocations = false;
    CHECK(correct);
    CHECK(allocationCount == before);
}
} // namespace

int main()
{
    TestExactNumericOrdering();
    TestTenOperators();
    TestThreeValuedLogicAndShortCircuit();
    TestPreparationValidationAndDepth();
    TestBoundInputsAndTransactionalPreparation();
    TestFallbackAndFirstTrue();
    TestEvaluationDoesNotAllocate();
    std::printf("%d condition checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
