#include "ConditionEvaluator.hpp"

#include <unordered_set>
#include <utility>

namespace TXMS
{
namespace
{
bool Reject(ConditionError &error, ConditionError reason)
{
    error = reason;
    return false;
}

ConditionTruth Negate(ConditionTruth value) noexcept
{
    if (value == ConditionTruth::True)
        return ConditionTruth::False;
    if (value == ConditionTruth::False)
        return ConditionTruth::True;
    return ConditionTruth::Unknown;
}

ConditionTruth Truth(bool value) noexcept
{
    return value ? ConditionTruth::True : ConditionTruth::False;
}

bool IsScalar(ConditionOperator op)
{
    switch (op)
    {
    case ConditionOperator::Eq:
    case ConditionOperator::Ne:
    case ConditionOperator::Gt:
    case ConditionOperator::Gte:
    case ConditionOperator::Lt:
    case ConditionOperator::Lte:
        return true;
    default:
        return false;
    }
}
} // namespace

bool ConditionProgram::Prepare(const ConditionExpression &expression, size_t declaredContextCount,
                               ConditionError &error)
{
    error = ConditionError::None;
    ConditionProgram candidate;
    size_t rootIndex = 0;
    if (!candidate.Append(expression, declaredContextCount, 1, rootIndex, error))
        return false;
    candidate.isPrepared_ = true;
    *this = std::move(candidate);
    return true;
}

bool ConditionProgram::Append(const ConditionExpression &expression, size_t declaredContextCount, size_t depth,
                              size_t &nodeIndex, ConditionError &error)
{
    if (depth > maxConditionDepth)
        return Reject(error, ConditionError::DepthExceeded);

    if (expression.kind == ConditionKind::Predicate)
    {
        if (!expression.children.empty())
            return Reject(error, ConditionError::InvalidShape);
        switch (expression.input)
        {
        case ConditionInput::Context:
            if (expression.contextIndex >= declaredContextCount)
                return Reject(error, ConditionError::UndeclaredContext);
            break;
        case ConditionInput::Base:
            if (expression.contextIndex != 0)
                return Reject(error, ConditionError::InvalidShape);
            break;
        default:
            return Reject(error, ConditionError::InvalidInput);
        }

        size_t count = expression.operands.size();
        if (IsScalar(expression.op))
        {
            if (count != 1)
                return Reject(error, ConditionError::InvalidOperandCount);
        }
        else
        {
            switch (expression.op)
            {
            case ConditionOperator::In:
            case ConditionOperator::NotIn:
                if (count == 0)
                    return Reject(error, ConditionError::InvalidOperandCount);
                break;
            case ConditionOperator::Between:
            case ConditionOperator::NotBetween:
                if (count != 2)
                    return Reject(error, ConditionError::InvalidOperandCount);
                break;
            default:
                return Reject(error, ConditionError::InvalidOperator);
            }
        }
        for (const NumericValue &operand : expression.operands)
            if (!operand.IsValid())
                return Reject(error, ConditionError::InvalidOperand);
        if ((expression.op == ConditionOperator::Between || expression.op == ConditionOperator::NotBetween) &&
            CompareNumeric(expression.operands[0], expression.operands[1]) == NumericOrder::Greater)
            return Reject(error, ConditionError::ReversedRange);
    }
    else
    {
        if (!expression.operands.empty() || expression.op != ConditionOperator::Eq ||
            expression.input != ConditionInput::Context || expression.contextIndex != 0)
            return Reject(error, ConditionError::InvalidShape);
        switch (expression.kind)
        {
        case ConditionKind::Always:
            if (!expression.children.empty())
                return Reject(error, ConditionError::InvalidShape);
            break;
        case ConditionKind::All:
        case ConditionKind::Any:
            if (expression.children.empty())
                return Reject(error, ConditionError::InvalidShape);
            break;
        case ConditionKind::Not:
            if (expression.children.size() != 1)
                return Reject(error, ConditionError::InvalidShape);
            break;
        default:
            return Reject(error, ConditionError::InvalidKind);
        }
    }

    Node node;
    node.kind = expression.kind;
    node.op = expression.op;
    node.input = expression.input;
    node.contextIndex = expression.contextIndex;
    node.operandOffset = operands_.size();
    node.operandCount = expression.operands.size();
    operands_.insert(operands_.end(), expression.operands.begin(), expression.operands.end());
    node.childOffset = children_.size();
    node.childCount = expression.children.size();
    children_.resize(children_.size() + node.childCount);
    nodeIndex = nodes_.size();
    nodes_.push_back(node);

    for (size_t index = 0; index < node.childCount; ++index)
    {
        size_t childIndex = 0;
        if (!Append(expression.children[index], declaredContextCount, depth + 1, childIndex, error))
            return false;
        children_[node.childOffset + index] = childIndex;
    }
    return true;
}

ConditionTruth ConditionProgram::Evaluate(const ConditionReadView &view) const noexcept
{
    return isPrepared_ ? EvaluateNode(0, view) : ConditionTruth::Unknown;
}

ConditionTruth ConditionProgram::EvaluateNode(size_t nodeIndex, const ConditionReadView &view) const noexcept
{
    const Node &node = nodes_[nodeIndex];
    switch (node.kind)
    {
    case ConditionKind::Always:
        return ConditionTruth::True;
    case ConditionKind::Predicate:
        return EvaluatePredicate(node, view);
    case ConditionKind::Not:
        return Negate(EvaluateNode(children_[node.childOffset], view));
    case ConditionKind::All:
    case ConditionKind::Any:
    {
        bool hasUnknown = false;
        for (size_t index = 0; index < node.childCount; ++index)
        {
            ConditionTruth result = EvaluateNode(children_[node.childOffset + index], view);
            if (node.kind == ConditionKind::All && result == ConditionTruth::False)
                return ConditionTruth::False;
            if (node.kind == ConditionKind::Any && result == ConditionTruth::True)
                return ConditionTruth::True;
            hasUnknown = hasUnknown || result == ConditionTruth::Unknown;
        }
        if (hasUnknown)
            return ConditionTruth::Unknown;
        return node.kind == ConditionKind::All ? ConditionTruth::True : ConditionTruth::False;
    }
    }
    return ConditionTruth::Unknown;
}

ConditionTruth ConditionProgram::EvaluatePredicate(const Node &node, const ConditionReadView &view) const noexcept
{
    NumericValue value = node.input == ConditionInput::Base
                             ? view.base
                             : view.readContext ? view.readContext(view.state, node.contextIndex) : NumericValue{};
    if (!value.IsValid())
        return ConditionTruth::Unknown;

    if (node.op == ConditionOperator::In || node.op == ConditionOperator::NotIn)
    {
        for (size_t index = 0; index < node.operandCount; ++index)
        {
            NumericOrder order = CompareNumeric(value, operands_[node.operandOffset + index]);
            if (order == NumericOrder::Unknown)
                return ConditionTruth::Unknown;
            if (order == NumericOrder::Equal)
                return node.op == ConditionOperator::In ? ConditionTruth::True : ConditionTruth::False;
        }
        return node.op == ConditionOperator::In ? ConditionTruth::False : ConditionTruth::True;
    }

    NumericOrder order = CompareNumeric(value, operands_[node.operandOffset]);
    if (order == NumericOrder::Unknown)
        return ConditionTruth::Unknown;
    switch (node.op)
    {
    case ConditionOperator::Eq:
        return Truth(order == NumericOrder::Equal);
    case ConditionOperator::Ne:
        return Truth(order != NumericOrder::Equal);
    case ConditionOperator::Gt:
        return Truth(order == NumericOrder::Greater);
    case ConditionOperator::Gte:
        return Truth(order != NumericOrder::Less);
    case ConditionOperator::Lt:
        return Truth(order == NumericOrder::Less);
    case ConditionOperator::Lte:
        return Truth(order != NumericOrder::Greater);
    case ConditionOperator::Between:
    case ConditionOperator::NotBetween:
    {
        NumericOrder upperOrder = CompareNumeric(value, operands_[node.operandOffset + 1]);
        if (upperOrder == NumericOrder::Unknown)
            return ConditionTruth::Unknown;
        ConditionTruth inside = Truth(order != NumericOrder::Less && upperOrder != NumericOrder::Greater);
        return node.op == ConditionOperator::Between ? inside : Negate(inside);
    }
    case ConditionOperator::In:
    case ConditionOperator::NotIn:
        break;
    }
    return ConditionTruth::Unknown;
}

bool PreparedRuleConditions::Prepare(const std::vector<RuleConditionDeclaration> &rules,
                                     size_t declaredContextCount, ConditionError &error)
{
    error = ConditionError::None;
    size_t fallbackCount = 0;
    std::unordered_set<uint64_t> ids;
    for (const RuleConditionDeclaration &rule : rules)
    {
        if (!ids.insert(rule.id).second)
            return Reject(error, ConditionError::DuplicateRuleId);
        if (rule.when.kind == ConditionKind::Always)
            ++fallbackCount;
    }
    if (fallbackCount == 0)
        return Reject(error, ConditionError::MissingFallback);
    if (fallbackCount != 1)
        return Reject(error, ConditionError::DuplicateFallback);
    if (rules.back().when.kind != ConditionKind::Always)
        return Reject(error, ConditionError::FallbackNotLast);

    PreparedRuleConditions candidate;
    for (const RuleConditionDeclaration &rule : rules)
    {
        ConditionProgram condition;
        if (!condition.Prepare(rule.when, declaredContextCount, error))
            return false;
        if (rule.when.kind == ConditionKind::Always)
            candidate.fallbackRuleId_ = rule.id;
        else
            candidate.conditionalRules_.push_back({rule.id, std::move(condition)});
    }
    candidate.isPrepared_ = true;
    *this = std::move(candidate);
    return true;
}

std::optional<uint64_t> PreparedRuleConditions::SelectRule(const ConditionReadView &view) const noexcept
{
    if (!isPrepared_)
        return std::nullopt;
    for (const Rule &rule : conditionalRules_)
        if (rule.condition.Evaluate(view) == ConditionTruth::True)
            return rule.id;
    return fallbackRuleId_;
}
} // namespace TXMS
