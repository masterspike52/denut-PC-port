#include "install/shader_expression.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <format>
#include <iterator>
#include <utility>

namespace install
{
namespace
{
constexpr double kNothing = 1e-6; // what is left of terms that cancel out
constexpr uint32_t kDepthExport = 61;
constexpr uint32_t kPositionExport = 62;
constexpr uint32_t kFirstPixelBool = 128;
constexpr uint32_t kRegisters = 64;
constexpr uint32_t kSmooth = 2; // digits of rounding below a float's own

bool IsTest(ExpressionOp op)
{
    return op >= ExpressionOp::IsEqual && op <= ExpressionOp::IsGreaterOrEqual;
}

double Evaluate(ExpressionOp op, double a, double b)
{
    switch (op)
    {
    case ExpressionOp::Saturate: return std::clamp(a, 0.0, 1.0);
    case ExpressionOp::Absolute: return std::abs(a);
    case ExpressionOp::SquareRoot: return std::sqrt(a);
    case ExpressionOp::ReciprocalRoot: return 1.0 / std::sqrt(a);
    case ExpressionOp::Reciprocal: return 1.0 / a;
    case ExpressionOp::Exponential: return std::exp2(a);
    case ExpressionOp::Logarithm: return std::log2(a);
    case ExpressionOp::Fraction: return a - std::floor(a);
    case ExpressionOp::Floor: return std::floor(a);
    case ExpressionOp::Truncate: return std::trunc(a);
    case ExpressionOp::Maximum: return std::max(a, b);
    case ExpressionOp::Minimum: return std::min(a, b);
    case ExpressionOp::IsEqual: return a == b ? 1.0 : 0.0;
    case ExpressionOp::IsNotEqual: return a != b ? 1.0 : 0.0;
    case ExpressionOp::IsGreater: return a > b ? 1.0 : 0.0;
    case ExpressionOp::IsGreaterOrEqual: return a >= b ? 1.0 : 0.0;
    default: return 0.0;
    }
}

bool CanEvaluate(ExpressionOp op)
{
    return op >= ExpressionOp::Saturate && op <= ExpressionOp::IsGreaterOrEqual;
}
} // namespace

ExpressionId Expressions::Intern(Expression expression)
{
    std::string key(1, static_cast<char>(expression.op));
    const auto append = [&](const auto& value) { key.append(reinterpret_cast<const char*>(&value), sizeof(value)); };
    // Sums of the same numbers in another order differ in their last bits.
    const auto rounded = [](double value)
    {
        const auto bits = std::bit_cast<uint32_t>(static_cast<float>(value));
        return value == 0.0 ? 0u : (bits + (1u << (kSmooth - 1))) >> kSmooth;
    };
    append(rounded(expression.number));
    append(expression.data);
    for (size_t i = 0; i < expression.parts.size(); ++i)
    {
        append(expression.parts[i]);
        if (!expression.factors.empty())
            append(rounded(expression.factors[i]));
    }
    const auto [place, added] = m_known.try_emplace(std::move(key), static_cast<ExpressionId>(m_all.size()));
    if (added)
        m_all.push_back(std::move(expression));
    if (const auto name = m_names.find(place->second); name != m_names.end())
        return Leaf(ExpressionOp::Name, name->second);
    return place->second;
}

ExpressionId Expressions::Number(double value)
{
    Expression e;
    e.number = std::abs(value) < 1e-30 ? 0.0 : value;
    return Intern(std::move(e));
}

ExpressionId Expressions::Leaf(ExpressionOp op, uint32_t data)
{
    Expression e;
    e.op = op;
    e.data = data;
    return Intern(std::move(e));
}

ExpressionId Expressions::Make(ExpressionOp op, std::vector<ExpressionId> parts, uint32_t data)
{
    if (CanEvaluate(op))
    {
        const bool two = parts.size() > 1;
        if (m_all[parts[0]].op == ExpressionOp::Number && (!two || m_all[parts[1]].op == ExpressionOp::Number))
            return Number(Evaluate(op, m_all[parts[0]].number, two ? m_all[parts[1]].number : 0.0));
        if (op == ExpressionOp::Maximum || op == ExpressionOp::Minimum)
        {
            if (parts[0] == parts[1])
                return parts[0];
            std::ranges::sort(parts);
        }
    }
    if (op == ExpressionOp::Floor && m_all[parts[0]].op == ExpressionOp::Floor)
        return parts[0];
    if (op == ExpressionOp::Choose)
    {
        const Expression& test = m_all[parts[0]];
        if (test.op == ExpressionOp::Number)
            return test.number != 0.0 ? parts[1] : parts[2];
        // A test turned round is the other test with its branches exchanged.
        if (test.op == ExpressionOp::Choose && IsNumber(test.parts[1], 0.0) && IsNumber(test.parts[2], 1.0))
            return Make(op, {test.parts[0], parts[2], parts[1]});
        parts[1] = Under(parts[1], parts[0], 1);
        parts[2] = Under(parts[2], parts[0], 2);
        if (parts[1] == parts[2])
            return parts[1];
        if (IsNumber(parts[1], 1.0) && IsNumber(parts[2], 0.0) && IsTest(m_all[parts[0]].op))
            return parts[0];
    }
    Expression e;
    e.op = op;
    e.data = data;
    e.parts = std::move(parts);
    return Intern(std::move(e));
}

ExpressionId Expressions::Under(ExpressionId id, ExpressionId test, size_t side, int depth)
{
    while (m_all[id].op == ExpressionOp::Choose && m_all[id].parts[0] == test)
        id = m_all[id].parts[side];
    Expression e = m_all[id];
    if (depth == 0 || (e.op != ExpressionOp::Sum && e.op != ExpressionOp::Product))
        return id;
    bool changed = false;
    for (ExpressionId& part : e.parts)
    {
        const ExpressionId was = part;
        part = Under(part, test, side, depth - 1);
        changed |= part != was;
    }
    if (!changed)
        return id;
    for (size_t i = 0; i < e.factors.size(); ++i)
        e.parts[i] = Times(e.factors[i], e.parts[i]);
    e.parts.push_back(Number(e.number));
    return e.op == ExpressionOp::Sum ? Sum(e.parts) : Product(e.parts);
}

ExpressionId Expressions::Scaled(double factor, ExpressionId rest)
{
    if (std::abs(factor) < kNothing)
        return Number(0.0);
    Expression e = m_all[rest];
    if (e.op == ExpressionOp::Product)
    {
        e.number *= factor;
        if (e.number == 1.0 && e.parts.size() == 1)
            return e.parts[0];
        return Intern(std::move(e));
    }
    if (factor == 1.0)
        return rest;
    e = {};
    e.op = ExpressionOp::Product;
    e.number = factor;
    e.parts = {rest};
    return Intern(std::move(e));
}

ExpressionId Expressions::Sum(std::span<const ExpressionId> parts)
{
    double number = 0.0;
    std::map<ExpressionId, double> terms;
    const auto add = [&](ExpressionId id, double factor)
    {
        const Expression e = m_all[id];
        if (e.op == ExpressionOp::Number)
            number += factor * e.number;
        else if (e.op == ExpressionOp::Sum)
        {
            number += factor * e.number;
            for (size_t i = 0; i < e.parts.size(); ++i)
                terms[e.parts[i]] += factor * e.factors[i];
        }
        else if (e.op == ExpressionOp::Product && e.number != 1.0)
            terms[Scaled(1.0 / e.number, id)] += factor * e.number;
        else
            terms[id] += factor;
    };
    for (const ExpressionId part : parts)
        add(part, 1.0);
    Expression e;
    e.op = ExpressionOp::Sum;
    for (const auto& [term, factor] : terms)
    {
        if (std::abs(factor) < kNothing)
            continue;
        e.parts.push_back(term);
        e.factors.push_back(factor);
    }
    e.number = std::abs(number) < kNothing ? 0.0 : number;
    if (e.parts.empty())
        return Number(e.number);
    if (e.parts.size() == 1 && e.number == 0.0)
        return Scaled(e.factors[0], e.parts[0]);
    return Intern(std::move(e));
}

ExpressionId Expressions::Product(std::span<const ExpressionId> parts)
{
    Expression product;
    product.op = ExpressionOp::Product;
    product.number = 1.0;
    for (const ExpressionId part : parts)
    {
        const Expression& e = m_all[part];
        if (e.op == ExpressionOp::Number || e.op == ExpressionOp::Product)
            product.number *= e.number;
        if (e.op == ExpressionOp::Product)
            product.parts.insert(product.parts.end(), e.parts.begin(), e.parts.end());
        else if (e.op != ExpressionOp::Number)
            product.parts.push_back(part);
    }
    if (product.number == 0.0)
        return Number(0.0);
    if (product.parts.empty())
        return Number(product.number);
    if (product.parts.size() == 1)
    {
        if (product.number == 1.0)
            return product.parts[0];
        Expression e = m_all[product.parts[0]];
        if (e.op == ExpressionOp::Sum)
        {
            e.number *= product.number;
            for (double& factor : e.factors)
                factor *= product.number;
            return Intern(std::move(e));
        }
    }
    std::ranges::sort(product.parts);
    return Intern(std::move(product));
}

ExpressionId Expressions::Sum(ExpressionId a, ExpressionId b)
{
    const ExpressionId parts[] = {a, b};
    return Sum(parts);
}

ExpressionId Expressions::Product(ExpressionId a, ExpressionId b)
{
    const ExpressionId parts[] = {a, b};
    return Product(parts);
}

ExpressionId Expressions::Times(double factor, ExpressionId a)
{
    return Product(Number(factor), a);
}

bool Expressions::IsNumber(ExpressionId id, double value) const
{
    return m_all[id].op == ExpressionOp::Number && std::abs(m_all[id].number - value) < kNothing;
}

std::vector<ExpressionId> Expressions::Terms(ExpressionId id)
{
    const Expression e = m_all[id];
    if (e.op != ExpressionOp::Sum)
        return {id};
    std::vector<ExpressionId> terms;
    if (e.number != 0.0)
        terms.push_back(Number(e.number));
    for (size_t i = 0; i < e.parts.size(); ++i)
        terms.push_back(Scaled(e.factors[i], e.parts[i]));
    return terms;
}

std::vector<ExpressionId> Expressions::Factors(ExpressionId id, double* number) const
{
    const Expression& e = m_all[id];
    *number = e.op == ExpressionOp::Number || e.op == ExpressionOp::Product ? e.number : 1.0;
    if (e.op == ExpressionOp::Number)
        return {};
    return e.op == ExpressionOp::Product ? e.parts : std::vector{id};
}

std::string Expressions::Text(ExpressionId id, int depth) const
{
    static constexpr const char* kOps[] = {"num", "c",   "in",   "t",     "name",  "+",   "*",   "sat",  "abs",
                                           "sqrt", "rsq", "rcp",  "exp2",  "log2",  "frac", "floor", "trunc", "max",
                                           "min",  "eq",  "ne",   "gt",    "ge",    "?",   "cube", "other",
                                           "fetched", "relative"};
    const Expression& e = m_all[id];
    if (e.op == ExpressionOp::Number)
        return std::format("{:.6g}", e.number);
    if (depth < 0)
        return "~";
    const char component = "xyzw"[e.data & 3];
    if (e.op == ExpressionOp::Constant || e.op == ExpressionOp::Input || e.op == ExpressionOp::Name)
        return std::format("{}{}.{}", kOps[static_cast<size_t>(e.op)], e.data >> 2, component);
    std::string out;
    if (e.op == ExpressionOp::Sum || e.op == ExpressionOp::Product)
    {
        const bool sum = e.op == ExpressionOp::Sum;
        out = "(";
        if (e.number != (sum ? 0.0 : 1.0))
            out += std::format("{:.6g}{}", e.number, sum ? " + " : "*");
        for (size_t i = 0; i < e.parts.size(); ++i)
        {
            if (i)
                out += sum ? " + " : "*";
            if (sum && e.factors[i] != 1.0)
                out += std::format("{:.6g}*", e.factors[i]);
            out += Text(e.parts[i], depth - 1);
        }
        return out + ")";
    }
    out = e.op == ExpressionOp::Texture ? std::format("t{}{}(", e.data >> 4, "1?3C"[e.data >> 2 & 3])
                                        : std::format("{}(", kOps[static_cast<size_t>(e.op)]);
    for (size_t i = 0; i < e.parts.size(); ++i)
        out += (i ? ", " : "") + Text(e.parts[i], depth - 1);
    out += ")";
    if (e.op == ExpressionOp::Fetched || e.op == ExpressionOp::Relative)
        out += std::format("[{}]", e.data >> 2);
    if (e.op == ExpressionOp::Texture || e.op == ExpressionOp::Cube || e.op >= ExpressionOp::Fetched)
        out += std::format(".{}", component);
    return out;
}

namespace
{
class ShaderRunner
{
public:
    ShaderRunner(const ShaderCode& code_, const uint32_t (&bools_)[4], BranchChooser& chooser_, Expressions& all_,
                 PixelResult& result_, VertexResult& vertex_)
        : code(code_), bools(bools_), chooser(chooser_), all(all_), result(result_), vertex(vertex_)
    {
        zero = address = all.Number(0.0);
        one = all.Number(1.0);
        for (auto& reg : registers)
            std::ranges::fill(reg, zero);
        for (auto& output : vertex.outputs)
            std::ranges::fill(output, zero);
        std::ranges::fill(vertex.position, zero);
        if (code.vertex)
            registers[0][0] = all.Leaf(ExpressionOp::Input, kVertexNumberInput * 4);
        for (const ShaderInterpolator& interpolator : code.interpolators)
        {
            const uint32_t input = InputOf(interpolator);
            for (uint32_t i = 0; i < 4 && interpolator.number < kRegisters && !code.vertex; ++i)
                if (interpolator.mask >> i & 1)
                    registers[interpolator.number][i] = all.Leaf(ExpressionOp::Input, input * 4 + i);
        }
        if (const uint32_t generated = code.generatedRegister)
            for (uint32_t i = 0; i < 4; ++i)
                registers[generated][i] = all.Leaf(ExpressionOp::Input, (i < 2 ? kPixelInput : kPointInput) * 4 + i % 2);
        previous = predicate = zero;
        std::ranges::fill(result.colour, zero);
        result.killed = zero;
    }

    std::string Run()
    {
        Structure(0, static_cast<uint32_t>(code.controls.size()), one);
        return problem;
    }

private:
    void Fail(const std::string& what)
    {
        if (problem.empty())
            problem = what;
    }

    uint32_t InputOf(const ShaderInterpolator& interpolator)
    {
        for (uint32_t i = 0; i < std::size(kShaderInputs); ++i)
            if (kShaderInputs[i].usage == interpolator.usage && kShaderInputs[i].index == interpolator.usageIndex)
                return i;
        Fail("an interpolator with an unusual usage");
        return 0;
    }

    bool Bool(uint32_t number)
    {
        const uint32_t at = code.vertex ? number : number - kFirstPixelBool;
        if (at >= kFirstPixelBool)
        {
            Fail("a bool constant of the other kind of shaders");
            return false;
        }
        result.boolsRead[at / 32] |= 1u << (at % 32);
        return (bools[at / 32] >> (at % 32) & 1) != 0;
    }

    ExpressionId Not(ExpressionId test) { return all.Make(ExpressionOp::Choose, {test, zero, one}); }

    ExpressionId Test(ExpressionOp op, ExpressionId a, ExpressionId b)
    {
        if (all[a].op != ExpressionOp::Number && all.IsNumber(b, 0.0))
        {
            const int way = chooser.Choose(all, op, a);
            if (way >= 0)
                return way ? one : zero;
        }
        return all.Make(op, {a, b});
    }

    // The controls [first, last) where running isn't 0. A jump ahead is an if, with an else when its block ends in one.
    void Structure(uint32_t first, uint32_t last, ExpressionId running)
    {
        for (uint32_t i = first; i < last && problem.empty();)
        {
            const ShaderControl& control = code.controls[i];
            ++i;
            switch (control.op)
            {
            case ShaderFlow_Nop:
            case ShaderFlow_Allocate:
                break;
            case ShaderFlow_Exec:
            case ShaderFlow_ExecEnd:
            case ShaderFlow_PredicateExec:
                Execute(control, running);
                break;
            case ShaderFlow_BoolExec:
            case ShaderFlow_BoolExecClean:
            case ShaderFlow_BoolExecEnd:
            case ShaderFlow_BoolExecEndClean:
                if (Bool(control.boolean) == control.condition)
                {
                    Execute(control, running);
                    if (control.op == ShaderFlow_BoolExecEnd || control.op == ShaderFlow_BoolExecEndClean)
                        return;
                }
                break;
            case ShaderFlow_Jump:
                i = Jump(i - 1, last, running);
                break;
            default:
                Fail("control flow no model's pixel shader has");
            }
            if (control.op == ShaderFlow_ExecEnd)
                return;
        }
    }

    uint32_t Jump(uint32_t at, uint32_t last, ExpressionId running)
    {
        const ShaderControl& control = code.controls[at];
        const uint32_t target = control.address;
        if (control.unconditional || target <= at || target > last)
        {
            Fail("a jump that isn't an if");
            return last;
        }
        if (!control.predicated)
            return Bool(control.boolean) == control.condition ? target : at + 1;
        uint32_t bodyEnd = target;
        uint32_t elseEnd = target;
        const ShaderControl& before = code.controls[target - 1];
        if (target - 1 > at && before.op == ShaderFlow_Jump && before.unconditional && before.address > target &&
            before.address <= last)
        {
            bodyEnd = target - 1;
            elseEnd = before.address;
        }
        const ExpressionId skipped = control.condition ? predicate : Not(predicate);
        Branch(at + 1, bodyEnd, all.Product(running, Not(skipped)));
        Branch(target, elseEnd, all.Product(running, skipped));
        return elseEnd;
    }

    void Branch(uint32_t first, uint32_t last, ExpressionId running)
    {
        if (!all.IsNumber(running, 0.0))
            Structure(first, last, running);
    }

    void Execute(const ShaderControl& control, ExpressionId running)
    {
        for (uint32_t i = 0; i < control.count && problem.empty(); ++i)
        {
            const ShaderInstruction& instruction = code.instructions[control.address + i];
            guard = running;
            if (instruction.predicated)
                guard = all.Product(running, instruction.condition ? predicate : Not(predicate));
            if (all.IsNumber(guard, 0.0))
                continue;
            if (instruction.kind == ShaderInstructionKind_Alu)
                Alu(instruction.alu);
            else if (instruction.kind == ShaderInstructionKind_TextureFetch)
                Fetch(instruction);
            else
                FetchVertex(instruction);
        }
    }

    // Two 16 bit values that share 32 bits are the other way round in memory.
    static bool HasPairs(uint32_t format)
    {
        return format == ShaderFormat_16_16 || format == ShaderFormat_16_16_16_16 || format == ShaderFormat_16_16_Float ||
               format == ShaderFormat_16_16_16_16_Float;
    }

    void FetchVertex(const ShaderInstruction& instruction)
    {
        const ShaderVertexFetch& fetch = instruction.vertex;
        if (!fetch.mini)
        {
            fetched = registers[fetch.source % kRegisters][fetch.sourceComponent];
            stream = fetch.stream;
        }
        const uint32_t flip = HasPairs(fetch.format);
        ExpressionId values[4];
        for (uint32_t lane = 0; lane < 4; ++lane)
        {
            const uint32_t from = instruction.swizzle >> (lane * 3) & 7;
            if (from >= 4)
                values[lane] = from == kFetchOne ? one : zero;
            else
                values[lane] = all.Make(ExpressionOp::Fetched, {fetched},
                                        (stream * 4096 + static_cast<uint32_t>(fetch.offset)) * 4 + (from ^ flip));
        }
        SetFetched(instruction, values);
    }

    void SetFetched(const ShaderInstruction& instruction, const ExpressionId (&values)[4])
    {
        for (uint32_t lane = 0; lane < 4; ++lane)
            if ((instruction.swizzle >> (lane * 3) & 7) != kFetchKeep)
                Set(&registers[instruction.target % kRegisters][lane], values[lane]);
    }

    void Set(ExpressionId* place, ExpressionId value) { *place = all.Make(ExpressionOp::Choose, {guard, value, *place}); }

    ExpressionId Read(const ShaderOperand& operand, uint32_t lane)
    {
        const uint32_t component = operand.lanes >> (lane * 2) & 3;
        ExpressionId value = zero;
        if (operand.relative)
            value = all.Make(ExpressionOp::Relative, {address}, operand.number * 4 + component);
        else if (!operand.constant)
            value = registers[operand.number % kRegisters][component];
        else
        {
            const auto literal = std::ranges::find(code.literals, operand.number, &ShaderLiteral::number);
            value = literal != code.literals.end()
                        ? all.Number(std::bit_cast<float>(literal->bits[component]))
                        : all.Leaf(ExpressionOp::Constant, operand.number * 4 + component);
        }
        if (operand.absolute)
            value = all.Make(ExpressionOp::Absolute, {value});
        return operand.negate ? all.Times(-1.0, value) : value;
    }

    ExpressionId Dot(const ShaderAlu& alu, uint32_t count)
    {
        std::vector<ExpressionId> products;
        for (uint32_t i = 0; i < count; ++i)
            products.push_back(all.Product(Read(alu.operands[0], i), Read(alu.operands[1], i)));
        return all.Sum(products);
    }

    void Alu(const ShaderAlu& alu)
    {
        ExpressionId vector[4] = {zero, zero, zero, zero};
        ExpressionId newPredicate = predicate;
        const bool usesVector = alu.vectorMask || (alu.vectorOp >= ShaderVectorOp_SetpEqPush &&
                                                   alu.vectorOp <= ShaderVectorOp_KillNe);
        if (usesVector)
            Vector(alu, vector, &newPredicate);
        ExpressionId scalar = previous;
        if (alu.scalarOp != ShaderScalarOp_RetainPrev)
        {
            scalar = Scalar(alu, &newPredicate);
            if (alu.scalarSaturate)
                scalar = all.Make(ExpressionOp::Saturate, {scalar});
        }
        for (uint32_t i = 0; i < 4; ++i)
        {
            if (alu.vectorMask >> i & 1)
                Write(alu, alu.vectorTarget, i,
                      alu.vectorSaturate ? all.Make(ExpressionOp::Saturate, {vector[i]}) : vector[i]);
            if (alu.scalarMask >> i & 1)
                Write(alu, alu.exports ? alu.vectorTarget : alu.scalarTarget, i, scalar);
            if (alu.exports && (alu.ones >> i & 1))
                Write(alu, alu.vectorTarget, i, one);
            if (alu.exports && (alu.zeros >> i & 1))
                Write(alu, alu.vectorTarget, i, zero);
        }
        Set(&previous, scalar);
        Set(&predicate, newPredicate);
    }

    void Write(const ShaderAlu& alu, uint32_t target, uint32_t component, ExpressionId value)
    {
        if (!alu.exports)
            Set(&registers[target % kRegisters][component], value);
        else if (code.vertex)
            WriteVertex(target, component, value);
        else if (target == 0)
            Set(&result.colour[component], value);
        else
            Fail(target == kDepthExport ? "a pixel shader that writes depth" : "a pixel shader with more than one colour");
    }

    void WriteVertex(uint32_t target, uint32_t component, ExpressionId value)
    {
        if (target == kPositionExport)
        {
            Set(&vertex.position[component], value);
            return;
        }
        const auto output = std::ranges::find(code.interpolators, target, &ShaderInterpolator::number);
        if (target > 15)
            Fail("a vertex shader that writes something else than its position and interpolators");
        else if (output != code.interpolators.end())
        {
            const uint32_t at = InputOf(*output);
            Set(&vertex.outputs[at][component], value);
            vertex.written[at] |= static_cast<uint8_t>(1 << component);
        }
    }

    void Vector(const ShaderAlu& alu, ExpressionId (&out)[4], ExpressionId* newPredicate)
    {
        const uint32_t op = alu.vectorOp;
        ExpressionId whole = zero;
        bool one4 = true;
        if (op == ShaderVectorOp_Dp4)
            whole = Dot(alu, 4);
        else if (op == ShaderVectorOp_Dp3)
            whole = Dot(alu, 3);
        else if (op == ShaderVectorOp_Dp2Add)
            whole = all.Sum(Dot(alu, 2), Read(alu.operands[2], 0));
        else if (op == ShaderVectorOp_Max4)
        {
            whole = Read(alu.operands[0], 0);
            for (uint32_t i = 1; i < 4; ++i)
                whole = all.Make(ExpressionOp::Maximum, {whole, Read(alu.operands[0], i)});
        }
        else if (op >= ShaderVectorOp_SetpEqPush && op <= ShaderVectorOp_SetpGePush)
        {
            static constexpr ExpressionOp kTests[] = {ExpressionOp::IsEqual, ExpressionOp::IsNotEqual,
                                                      ExpressionOp::IsGreater, ExpressionOp::IsGreaterOrEqual};
            const ExpressionId depth = Read(alu.operands[0], 3);
            *newPredicate = all.Product(Test(ExpressionOp::IsEqual, depth, zero),
                                        Test(kTests[op - ShaderVectorOp_SetpEqPush], Read(alu.operands[1], 3), zero));
            whole = all.Make(ExpressionOp::Choose, {*newPredicate, zero, all.Sum(depth, one)});
        }
        else if (op >= ShaderVectorOp_KillEq && op <= ShaderVectorOp_KillNe)
        {
            static constexpr ExpressionOp kTests[] = {ExpressionOp::IsEqual, ExpressionOp::IsGreater,
                                                      ExpressionOp::IsGreaterOrEqual, ExpressionOp::IsNotEqual};
            for (uint32_t i = 0; i < 4; ++i)
                whole = all.Make(ExpressionOp::Maximum, {whole, Test(kTests[op - ShaderVectorOp_KillEq],
                                                                     Read(alu.operands[0], i), Read(alu.operands[1], i))});
            Kill(whole);
        }
        else if (op == ShaderVectorOp_Cube)
        {
            // The operands are a vector's zzxy and yxzz.
            const std::vector<ExpressionId> v = {Read(alu.operands[0], 2), Read(alu.operands[0], 3), Read(alu.operands[0], 0)};
            for (uint32_t i = 0; i < 4; ++i)
                out[i] = all.Make(ExpressionOp::Cube, v, i);
            return;
        }
        else
            one4 = false;
        for (uint32_t i = 0; i < 4; ++i)
            out[i] = one4 ? whole : (alu.vectorMask >> i & 1) ? Lane(alu, i) : zero;
    }

    void Kill(ExpressionId test)
    {
        result.kills = true;
        Set(&result.killed, all.Make(ExpressionOp::Maximum, {result.killed, test}));
    }

    ExpressionId Lane(const ShaderAlu& alu, uint32_t lane)
    {
        const auto read = [&](uint32_t i) { return Read(alu.operands[i], lane); };
        const auto choose = [&](ExpressionOp test)
        { return all.Make(ExpressionOp::Choose, {Test(test, read(0), zero), read(1), read(2)}); };
        switch (alu.vectorOp)
        {
        case ShaderVectorOp_Add: return all.Sum(read(0), read(1));
        case ShaderVectorOp_Mul: return all.Product(read(0), read(1));
        case ShaderVectorOp_Max: return all.Make(ExpressionOp::Maximum, {read(0), read(1)});
        case ShaderVectorOp_Min: return all.Make(ExpressionOp::Minimum, {read(0), read(1)});
        case ShaderVectorOp_Seq: return Test(ExpressionOp::IsEqual, read(0), read(1));
        case ShaderVectorOp_Sgt: return Test(ExpressionOp::IsGreater, read(0), read(1));
        case ShaderVectorOp_Sge: return Test(ExpressionOp::IsGreaterOrEqual, read(0), read(1));
        case ShaderVectorOp_Sne: return Test(ExpressionOp::IsNotEqual, read(0), read(1));
        case ShaderVectorOp_Frc: return all.Make(ExpressionOp::Fraction, {read(0)});
        case ShaderVectorOp_Trunc: return all.Make(ExpressionOp::Truncate, {read(0)});
        case ShaderVectorOp_Floor: return all.Make(ExpressionOp::Floor, {read(0)});
        case ShaderVectorOp_Mad: return all.Sum(all.Product(read(0), read(1)), read(2));
        case ShaderVectorOp_CndEq: return choose(ExpressionOp::IsEqual);
        case ShaderVectorOp_CndGe: return choose(ExpressionOp::IsGreaterOrEqual);
        case ShaderVectorOp_CndGt: return choose(ExpressionOp::IsGreater);
        default: Fail("a vector operation no model's pixel shader has"); return zero;
        }
    }

    ExpressionId Scalar(const ShaderAlu& alu, ExpressionId* newPredicate)
    {
        const uint32_t op = alu.scalarOp;
        const bool constant = op >= ShaderScalarOp_Mulsc && op <= ShaderScalarOp_Subsc1;
        const ExpressionId a = Read(alu.operands[2], 3);
        const bool usesPrevious =
            op == ShaderScalarOp_AddsPrev || op == ShaderScalarOp_MulsPrev || op == ShaderScalarOp_SubsPrev;
        const ExpressionId b = usesPrevious ? previous : constant ? Read(alu.scalarRegister, 3) : Read(alu.operands[2], 0);
        const auto unary = [&](ExpressionOp what) { return all.Make(what, {a}); };
        switch (op)
        {
        case ShaderScalarOp_Adds:
        case ShaderScalarOp_AddsPrev:
        case ShaderScalarOp_Addsc:
        case ShaderScalarOp_Addsc1: return all.Sum(a, b);
        case ShaderScalarOp_Subs:
        case ShaderScalarOp_SubsPrev:
        case ShaderScalarOp_Subsc:
        case ShaderScalarOp_Subsc1: return all.Sum(a, all.Times(-1.0, b));
        case ShaderScalarOp_Muls:
        case ShaderScalarOp_MulsPrev:
        case ShaderScalarOp_Mulsc:
        case ShaderScalarOp_Mulsc1: return all.Product(a, b);
        case ShaderScalarOp_Maxs: return all.Make(ExpressionOp::Maximum, {a, b});
        case ShaderScalarOp_Mins: return all.Make(ExpressionOp::Minimum, {a, b});
        case ShaderScalarOp_Seqs: return Test(ExpressionOp::IsEqual, a, zero);
        case ShaderScalarOp_Sgts: return Test(ExpressionOp::IsGreater, a, zero);
        case ShaderScalarOp_Sges: return Test(ExpressionOp::IsGreaterOrEqual, a, zero);
        case ShaderScalarOp_Snes: return Test(ExpressionOp::IsNotEqual, a, zero);
        case ShaderScalarOp_Frcs: return unary(ExpressionOp::Fraction);
        case ShaderScalarOp_Truncs: return unary(ExpressionOp::Truncate);
        case ShaderScalarOp_Floors: return unary(ExpressionOp::Floor);
        case ShaderScalarOp_Exp: return unary(ExpressionOp::Exponential);
        case ShaderScalarOp_Log:
        case ShaderScalarOp_Logc: return unary(ExpressionOp::Logarithm);
        case ShaderScalarOp_Rcp:
        case ShaderScalarOp_Rcpc:
        case ShaderScalarOp_Rcpf: return unary(ExpressionOp::Reciprocal);
        case ShaderScalarOp_Rsq:
        case ShaderScalarOp_Rsqc:
        case ShaderScalarOp_Rsqf: return unary(ExpressionOp::ReciprocalRoot);
        case ShaderScalarOp_Sqrt: return unary(ExpressionOp::SquareRoot);
        case ShaderScalarOp_Sin:
        case ShaderScalarOp_Cos: return all.Make(ExpressionOp::Other, {a}, op);
        case ShaderScalarOp_SetpEq:
        case ShaderScalarOp_SetpNe:
        case ShaderScalarOp_SetpGt:
        case ShaderScalarOp_SetpGe:
        {
            static constexpr ExpressionOp kTests[] = {ExpressionOp::IsEqual, ExpressionOp::IsNotEqual,
                                                      ExpressionOp::IsGreater, ExpressionOp::IsGreaterOrEqual};
            *newPredicate = Test(kTests[op - ShaderScalarOp_SetpEq], a, zero);
            return Not(*newPredicate);
        }
        case ShaderScalarOp_SetpInv:
            *newPredicate = Test(ExpressionOp::IsEqual, a, one);
            return all.Make(ExpressionOp::Choose,
                            {*newPredicate, zero,
                             all.Make(ExpressionOp::Choose, {Test(ExpressionOp::IsEqual, a, zero), one, a})});
        case ShaderScalarOp_SetpPop:
            *newPredicate = Test(ExpressionOp::IsGreaterOrEqual, one, a);
            return all.Make(ExpressionOp::Choose, {*newPredicate, zero, all.Sum(a, all.Number(-1.0))});
        case ShaderScalarOp_MaxAs:
        case ShaderScalarOp_MaxAsf:
        {
            const ExpressionId most = all.Make(ExpressionOp::Maximum, {a, b});
            const double half = op == ShaderScalarOp_MaxAs ? 0.5 : 0.0;
            Set(&address, all.Make(ExpressionOp::Floor, {all.Sum(a == b ? a : most, all.Number(half))}));
            return a == b ? a : most;
        }
        case ShaderScalarOp_KillsEq: return KillScalar(ExpressionOp::IsEqual, a);
        case ShaderScalarOp_KillsGt: return KillScalar(ExpressionOp::IsGreater, a);
        case ShaderScalarOp_KillsNe: return KillScalar(ExpressionOp::IsNotEqual, a);
        case ShaderScalarOp_KillsGe: return KillScalar(ExpressionOp::IsGreaterOrEqual, a);
        case ShaderScalarOp_KillsOne: return KillScalar(ExpressionOp::IsEqual, all.Sum(a, all.Number(-1.0)));
        default: Fail("a scalar operation no model's pixel shader has"); return zero;
        }
    }

    ExpressionId KillScalar(ExpressionOp test, ExpressionId a)
    {
        const ExpressionId killed = Test(test, a, zero);
        Kill(killed);
        return killed;
    }

    void Fetch(const ShaderInstruction& instruction)
    {
        const ShaderTextureFetch& fetch = instruction.texture;
        if (fetch.op == ShaderTextureOp_SetLod || fetch.unnormalized || fetch.registerLod || fetch.offsets[0] ||
            fetch.offsets[1] || fetch.offsets[2])
        {
            Fail("a texture read no model's pixel shader has");
            return;
        }
        const uint32_t count = fetch.dimension == 0 ? 1 : fetch.dimension == 1 ? 2 : 3;
        std::vector<ExpressionId> coordinates;
        for (uint32_t i = 0; i < count; ++i)
            coordinates.push_back(registers[fetch.source % kRegisters][fetch.sourceComponents >> (i * 2) & 3]);
        const bool level = fetch.op == ShaderTextureOp_GetComputedLod;
        const uint32_t data = fetch.constant * 16 + fetch.dimension * 4;
        ExpressionId values[4];
        for (uint32_t lane = 0; lane < 4; ++lane)
        {
            const uint32_t from = instruction.swizzle >> (lane * 3) & 7;
            if (from < 4)
                values[lane] = all.Make(level ? ExpressionOp::Other : ExpressionOp::Texture, coordinates, data + from);
            else
                values[lane] = from == kFetchOne ? one : zero;
        }
        SetFetched(instruction, values);
    }

    const ShaderCode& code;
    const uint32_t (&bools)[4];
    BranchChooser& chooser;
    Expressions& all;
    PixelResult& result;
    VertexResult& vertex;
    ExpressionId address;
    ExpressionId fetched = 0; // the vertex of the last whole fetch
    uint32_t stream = 0;
    std::string problem;
    ExpressionId registers[kRegisters][4];
    ExpressionId previous;
    ExpressionId predicate;
    ExpressionId guard = 0; // of the instruction at hand
    ExpressionId zero;
    ExpressionId one;
};
} // namespace

bool RunPixelShader(const ShaderCode& code, const uint32_t (&bools)[4], BranchChooser& chooser, Expressions& all,
                    PixelResult* result, std::string* why)
{
    VertexResult none;
    ShaderRunner runner(code, bools, chooser, all, *result, none);
    *why = runner.Run();
    return why->empty();
}

bool RunVertexShader(const ShaderCode& code, BranchChooser& chooser, Expressions& all, VertexResult* result, std::string* why)
{
    static constexpr uint32_t kNoBools[4] = {};
    PixelResult none;
    ShaderRunner runner(code, kNoBools, chooser, all, none, *result);
    *why = runner.Run();
    if (why->empty() && none.boolsRead[0])
        *why = "a vertex shader with bool constants";
    return why->empty();
}
} // namespace install
