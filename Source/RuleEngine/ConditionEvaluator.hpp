#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "../Numeric/NumericValue.hpp"

namespace TXMS
{
enum class ConditionTruth : uint8_t
{
    False,
    True,
    Unknown,
};

enum class ConditionOperator : uint8_t
{
    Eq,
    Ne,
    Gt,
    Gte,
    Lt,
    Lte,
    In,
    NotIn,
    Between,
    NotBetween,
};

enum class ConditionKind : uint8_t
{
    Always,
    Predicate,
    All,
    Any,
    Not,
};

enum class ConditionInput : uint8_t
{
    Context,
    Base,
};

enum class ConditionError : uint8_t
{
    None,
    InvalidKind,
    InvalidOperator,
    InvalidInput,
    UndeclaredContext,
    InvalidShape,
    InvalidOperand,
    InvalidOperandCount,
    ReversedRange,
    DepthExceeded,
    MissingFallback,
    DuplicateFallback,
    FallbackNotLast,
    DuplicateRuleId,
};

constexpr size_t maxConditionDepth = 32;

// Preparation input only. A future schema parser maps names/operators into this typed
// tree; parser-specific JSON nesting and unknown-property checks remain at that boundary.
// Always represents the literal empty condition object, not a folded logical expression.
struct ConditionExpression
{
    ConditionKind kind = ConditionKind::Always;
    ConditionOperator op = ConditionOperator::Eq;
    ConditionInput input = ConditionInput::Context;
    size_t contextIndex = 0;
    std::vector<NumericValue> operands;
    std::vector<ConditionExpression> children;
};

struct ConditionReadView
{
    // The provider owns Context storage and Local -> Global -> Unknown lookup.
    // It must honor the same no-allocation/no-lock/no-I/O contract as Evaluate.
    NumericValue (*readContext)(const void *state, size_t index) noexcept = nullptr;
    const void *state = nullptr;
    NumericValue base;
};

class ConditionProgram
{
public:
    // Root depth is 1; every child expression adds 1, including predicate leaves.
    // Preparation is transactional: failure preserves a previously prepared program.
    bool Prepare(const ConditionExpression &expression, size_t declaredContextCount, ConditionError &error);
    ConditionTruth Evaluate(const ConditionReadView &view) const noexcept;

private:
    struct Node
    {
        ConditionKind kind = ConditionKind::Always;
        ConditionOperator op = ConditionOperator::Eq;
        ConditionInput input = ConditionInput::Context;
        size_t contextIndex = 0;
        size_t operandOffset = 0;
        size_t operandCount = 0;
        size_t childOffset = 0;
        size_t childCount = 0;
    };

    bool Append(const ConditionExpression &expression, size_t declaredContextCount, size_t depth,
                size_t &nodeIndex, ConditionError &error);
    ConditionTruth EvaluateNode(size_t nodeIndex, const ConditionReadView &view) const noexcept;
    ConditionTruth EvaluatePredicate(const Node &node, const ConditionReadView &view) const noexcept;

    std::vector<Node> nodes_;
    std::vector<size_t> children_;
    std::vector<NumericValue> operands_;
    bool isPrepared_ = false;
};

struct RuleConditionDeclaration
{
    uint64_t id = 0;
    ConditionExpression when;
};

// Condition-only selection: actions, snapshots and hook guards belong to later modules.
class PreparedRuleConditions
{
public:
    bool Prepare(const std::vector<RuleConditionDeclaration> &rules, size_t declaredContextCount,
                 ConditionError &error);
    std::optional<uint64_t> SelectRule(const ConditionReadView &view) const noexcept;

    size_t ConditionalCount() const noexcept
    {
        return conditionalRules_.size();
    }

    std::optional<uint64_t> FallbackRuleId() const noexcept
    {
        return isPrepared_ ? std::optional<uint64_t>(fallbackRuleId_) : std::nullopt;
    }

private:
    struct Rule
    {
        uint64_t id = 0;
        ConditionProgram condition;
    };

    std::vector<Rule> conditionalRules_;
    uint64_t fallbackRuleId_ = 0;
    bool isPrepared_ = false;
};
} // namespace TXMS
