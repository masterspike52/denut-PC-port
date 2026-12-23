#include "install/shader_code.h"

#include <algorithm>
#include <format>

#include "assets/types/shader_record.h"
#include "install/big_endian.h"

namespace install
{
namespace
{
constexpr uint32_t kShaderIsBound = 0x40; // set by D3DVertexShader_Bind (0x8263FBD0)
constexpr uint32_t kInstructionWords = 3;
constexpr uint32_t kLoopConstants = 0x2320; // where they are in the device's constants (0x821F58A8)

uint32_t Bits(uint32_t word, uint32_t first, uint32_t count)
{
    return (word >> first) & ((1u << count) - 1);
}

bool Bit(uint32_t word, uint32_t index)
{
    return (word >> index & 1) != 0;
}

int32_t SignedBits(uint32_t word, uint32_t first, uint32_t count)
{
    const int32_t value = static_cast<int32_t>(Bits(word, first, count));
    const int32_t half = 1 << (count - 1);
    return value >= half ? value - half * 2 : value;
}

class Decoder
{
public:
    Decoder(std::span<const uint8_t> data_, ShaderCode* code_) : data(data_), code(code_) {}

    bool Run()
    {
        const uint32_t flags = Word(0x00);
        const uint32_t header = Word(0x04);
        const uint32_t physical = Word(0x08);
        const uint32_t definitions = Word(0x14);
        const uint32_t program = Word(0x18);
        if (!problem.empty() || header > data.size() || physical > data.size() - header)
        {
            Fail("a damaged shader");
            return false;
        }
        code->vertex = Bit(flags, 0);
        code->bound = (flags & kShaderIsBound) != 0;
        if (flags & assets::kShaderHasTwoPrograms)
            Fail("a shader with two programs");
        microcode = header + Word(program);
        words = Word(program + 0x04) / 4;
        if (microcode > data.size() || words * 4 > data.size() - microcode)
            Fail("microcode past the shader's end");
        if (definitions)
            Definitions(definitions, header);
        Program(program);
        if (problem.empty())
            Flow();
        return problem.empty();
    }

    const std::string& Problem() const { return problem; }

private:
    void Fail(const std::string& what)
    {
        if (problem.empty())
            problem = what;
    }

    uint32_t Word(uint32_t at)
    {
        if (data.size() < 4 || at > data.size() - 4)
        {
            Fail("a shader that ends early");
            return 0;
        }
        return BigU32(&data[at]);
    }

    uint32_t Half(uint32_t at)
    {
        const uint32_t word = Word(at & ~3u);
        return (at & 2) != 0 ? word & 0xFFFF : word >> 16;
    }

    uint32_t CodeWord(uint32_t index) { return Word(microcode + index * 4); }

    // The constants the shader brings itself (0x821FADD0 for the floats, 0x821F58A8 for the rest).
    void Definitions(uint32_t at, uint32_t literalsAt)
    {
        uint32_t next = at + assets::kDefinitionsBytes;
        uint32_t count = Half(next + 2);
        while (count && problem.empty())
        {
            const uint32_t first = Half(next) & 0xFF; // a pixel shader's count from 256
            const uint32_t from = literalsAt + Word(next + 4);
            for (uint32_t i = 0; i < count / 4; ++i)
            {
                ShaderLiteral literal;
                literal.number = first + i;
                for (uint32_t lane = 0; lane < 4; ++lane)
                    literal.bits[lane] = Word(from + i * 16 + lane * 4);
                code->literals.push_back(literal);
            }
            next += 8;
            count = Half(next + 2);
        }
        next += 4;
        count = Half(next + 2);
        while (count && problem.empty())
        {
            const uint32_t offset = Half(next);
            if (offset < kLoopConstants || offset + count * 4 > kLoopConstants + 32 * 4)
                Fail("a definition that is neither a float nor a loop constant");
            for (uint32_t i = 0; i < count; ++i)
            {
                ShaderLoopConstant loop;
                loop.number = (offset - kLoopConstants) / 4 + i;
                loop.value = Word(next + 4 + i * 4);
                code->loopConstants.push_back(loop);
            }
            next += 4 + count * 4;
            count = Half(next + 2);
        }
        next += 4;
        if (Half(next + 2))
            Fail("a definition of bool constants");
    }

    // What the program links to: the elements of D3DVertexShader_BindStream (0x821B5040) and the interpolators
    // 0x8263F930 matches. For a pixel shader's word at 0x0C see MicrocodeAsm_ValidateConfig 0x82758CE8.
    void Program(uint32_t at)
    {
        const uint32_t interpolators = Bits(Word(at + 0x14), 5, 5);
        uint32_t next = at + assets::kProgramBytes;
        if (code->vertex)
        {
            next = at + assets::kVertexProgramBytes + Word(at + 0x18) * 4;
            const uint32_t elements = Word(at + 0x1C);
            for (uint32_t i = 0; i < elements && problem.empty(); ++i)
            {
                const uint32_t word = Word(next);
                ShaderElement element;
                element.instruction = Bits(word, 0, 12);
                element.usage = Bits(word, 12, 4);
                element.usageIndex = Bits(word, 16, 4);
                code->elements.push_back(element);
                next += 4;
            }
        }
        else
        {
            const uint32_t word = Word(at + 0x0C);
            code->generatedRegister = Bits(word, 8, 8);
            code->generatesPosition = Bit(word, 1);
        }
        for (uint32_t i = 0; i < interpolators && problem.empty(); ++i)
        {
            const uint32_t word = Word(next);
            ShaderInterpolator interpolator;
            interpolator.usageIndex = Bits(word, 0, 4);
            interpolator.usage = Bits(word, 4, 4);
            interpolator.number = Bits(word, 8, 4);
            interpolator.mask = Bits(word, 12, 4);
            code->interpolators.push_back(interpolator);
            next += 4;
        }
    }

    // Every three words hold two control flow instructions, up to the lowest address an exec has (0x8263C970).
    void Flow()
    {
        uint32_t end = words / kInstructionWords;
        uint32_t last = 0;
        for (uint32_t i = 0; i < end && problem.empty(); ++i)
        {
            const uint32_t first = CodeWord(i * 3);
            const uint32_t middle = CodeWord(i * 3 + 1);
            const uint32_t third = CodeWord(i * 3 + 2);
            for (uint32_t half = 0; half < 2; ++half)
            {
                const uint32_t low = half ? middle >> 16 | (third & 0xFFFF) << 16 : first;
                const uint32_t high = half ? third >> 16 : middle & 0xFFFF;
                const ShaderControl control = Control(low, high);
                code->controls.push_back(control);
                if (control.count)
                {
                    end = std::min(end, control.address);
                    last = std::max(last, control.address + control.count);
                }
            }
        }
        if (last * kInstructionWords > words)
            Fail("an exec past the microcode's end");
        code->instructions.resize(last);
        for (const ShaderControl& control : code->controls)
        {
            for (uint32_t i = 0; i < control.count && problem.empty(); ++i)
            {
                const uint32_t at = control.address + i;
                const uint32_t first = CodeWord(at * 3);
                const uint32_t second = CodeWord(at * 3 + 1);
                const uint32_t third = CodeWord(at * 3 + 2);
                if (!Bit(control.fetches, i))
                    code->instructions[at] = Alu(first, second, third);
                else if (Bits(first, 0, 5) == 0)
                    code->instructions[at] = VertexFetch(first, second, third);
                else
                    code->instructions[at] = TextureFetch(first, second, third);
            }
        }
    }

    // ShaderDisasm_PrintInstruction 0x826D7BE8. Left out, as they only time the hardware: an exec's yield bit, the serialize
    // bits, the vertex cache's six, whether the predicate is clean, and an allocation's size and bit 8.
    ShaderControl Control(uint32_t low, uint32_t high)
    {
        ShaderControl control;
        control.op = high >> 12;
        uint32_t unknown = 0;
        if (IsExec(control.op))
        {
            control.address = Bits(low, 0, 12);
            control.count = Bits(low, 12, 3);
            for (uint32_t i = 0; i < control.count; ++i)
                control.fetches |= Bits(low, 16 + i * 2, 1) << i;
            control.condition = Bit(high, 10);
            if (control.op == ShaderFlow_Exec || control.op == ShaderFlow_ExecEnd)
                unknown = high & 0xDFC;
            else if (control.op == ShaderFlow_PredicateExec || control.op == ShaderFlow_PredicateExecEnd)
                unknown = high & 0x9FC;
            else
            {
                control.boolean = Bits(high, 2, 8);
                unknown = high & 0x800;
            }
        }
        else if (control.op == ShaderFlow_Loop || control.op == ShaderFlow_EndLoop)
        {
            control.address = Bits(low, 0, 13);
            control.loop = Bits(low, 16, 5);
            unknown = (low & 0xFFE0E000) | (high & 0xFFF);
        }
        else if (control.op == ShaderFlow_Jump)
        {
            control.address = Bits(low, 0, 13);
            control.unconditional = Bit(low, 13);
            control.predicated = Bit(low, 14);
            control.boolean = Bits(high, 2, 8);
            control.condition = Bit(high, 10);
            unknown = (low & 0xFFFF8000) | (high & 0x803);
        }
        else if (control.op == ShaderFlow_Allocate)
        {
            control.allocation = Bits(high, 9, 2);
            unknown = (low & 0xFFFFFFF8) | (high & 0x8FF);
        }
        else if (control.op == ShaderFlow_Nop)
            unknown = low | (high & 0xFFF);
        else
            Fail("a control flow instruction no shader of the game has");
        if (unknown)
            Fail("a control flow instruction with an unknown bit");
        return control;
    }

    static bool IsExec(uint32_t op)
    {
        return (op >= ShaderFlow_Exec && op <= ShaderFlow_PredicateExecEnd) || op == ShaderFlow_BoolExecClean ||
               op == ShaderFlow_BoolExecEndClean;
    }

    // 0x826D6558, 0x826D6938 and 0x826D5CC0. An export's components that both units write are 1, and with bit 14 those
    // that neither writes are 0.
    ShaderInstruction Alu(uint32_t first, uint32_t second, uint32_t third)
    {
        ShaderInstruction out;
        out.kind = ShaderInstructionKind_Alu;
        out.predicated = Bit(second, 28);
        out.condition = Bit(second, 27);
        ShaderAlu& alu = out.alu;
        alu.exports = Bit(first, 15);
        alu.vectorOp = Bits(third, 24, 5);
        alu.scalarOp = Bits(first, 26, 6);
        alu.vectorMask = Bits(first, 16, 4);
        alu.scalarMask = Bits(first, 20, 4);
        alu.vectorTarget = Bits(first, 0, 6);
        alu.scalarTarget = alu.exports ? alu.vectorTarget : Bits(first, 8, 6);
        alu.vectorSaturate = Bit(first, 24);
        alu.scalarSaturate = Bit(first, 25);
        if (alu.exports)
        {
            alu.ones = alu.vectorMask & alu.scalarMask;
            alu.zeros = Bit(first, 14) ? 15 & ~(alu.vectorMask | alu.scalarMask) : 0;
            alu.vectorMask &= ~alu.ones;
            alu.scalarMask &= ~alu.ones;
        }
        if (Bit(first, 6) || (Bit(first, 14) && !alu.exports))
            Fail("a target register that is relative");
        if (Bits(second, 29, 3) && !Bit(second, 29))
            Fail("a constant relative to the loop counter");
        if (Bits(second, 29, 3) == 1)
            Fail("an a0 that no constant uses");
        if (out.condition && !out.predicated)
            Fail("a condition without a predicate");

        // 0x826D6038. Bit 31 makes the first constant among the three relative, bit 30 the later ones.
        bool later = false;
        for (uint32_t i = 0; i < 3; ++i)
        {
            ShaderOperand& operand = alu.operands[i];
            const uint32_t number = Bits(third, 16 - i * 8, 8);
            const uint32_t swizzle = Bits(second, 16 - i * 8, 8);
            operand.constant = !Bit(third, 31 - i);
            operand.negate = Bit(second, 26 - i);
            for (uint32_t lane = 0; lane < 4; ++lane)
                operand.lanes |= ((Bits(swizzle, lane * 2, 2) + lane) & 3) << (lane * 2);
            if (operand.constant)
            {
                operand.number = number;
                operand.absolute = Bit(first, 7);
                operand.relative = Bit(second, later ? 30 : 31);
                later = true;
            }
            else
            {
                operand.number = number & 0x3F;
                operand.absolute = (number & 0x80) != 0;
            }
        }
        if (TakesConstant(alu.scalarOp))
        {
            // The third operand is a constant whatever its bit says, which is part of the register's number here.
            ShaderOperand& constant = alu.operands[2];
            constant.constant = true;
            constant.number = Bits(third, 0, 8);
            constant.absolute = Bit(first, 7);
            constant.relative = Bit(second, !Bit(third, 31) || !Bit(third, 30) ? 30 : 31);
            const uint32_t component = Bits(second, 0, 2);
            alu.scalarRegister.number = (second & 0x3C) | (alu.scalarOp & 1) | Bits(third, 29, 1) << 1;
            alu.scalarRegister.lanes = component | component << 2 | component << 4 | component << 6;
            alu.scalarRegister.absolute = constant.absolute;
            alu.scalarRegister.negate = constant.negate;
        }
        return out;
    }

    static bool TakesConstant(uint32_t op) { return op >= ShaderScalarOp_Mulsc && op <= ShaderScalarOp_Subsc1; }

    // ShaderDisasm_PrintFetch 0x826D6D98 and 0x827FDD20. Bits 27 to 29 of the first word only size the prefetch.
    ShaderInstruction VertexFetch(uint32_t first, uint32_t second, uint32_t third)
    {
        ShaderInstruction out;
        out.kind = ShaderInstructionKind_VertexFetch;
        out.target = Bits(first, 12, 6);
        out.swizzle = Bits(second, 0, 12);
        out.predicated = Bit(second, 31);
        out.condition = Bit(third, 31);
        out.vertex.source = Bits(first, 5, 6);
        out.vertex.sourceComponent = Bits(first, 30, 2);
        out.vertex.stream = 95 - (Bits(first, 20, 5) * 3 + Bits(first, 25, 2));
        out.vertex.isSigned = Bit(second, 12);
        out.vertex.integer = Bit(second, 13);
        out.vertex.format = Bits(second, 16, 6);
        out.vertex.mini = Bit(second, 30);
        out.vertex.stride = Bits(third, 0, 8) * 4;
        out.vertex.offset = SignedBits(third, 8, 23) * 4;
        if (Bit(first, 11) || Bit(first, 18))
            Fail("a vertex fetch with a relative register");
        if (second & 0x3FC0C000) // rounded indices, exponents and what else no shader of the game has
            Fail("a vertex fetch with an unknown modifier");
        return out;
    }

    // ShaderDisasm_PrintFetch too. Left out: bit 19 of the first word, only valid pixels, and the arbitrary filter, which
    // needs a sampler with one.
    ShaderInstruction TextureFetch(uint32_t first, uint32_t second, uint32_t third)
    {
        ShaderInstruction out;
        out.kind = ShaderInstructionKind_TextureFetch;
        out.target = Bits(first, 12, 6);
        out.swizzle = Bits(second, 0, 12);
        out.predicated = Bit(second, 31);
        out.condition = Bit(third, 31);
        ShaderTextureFetch& texture = out.texture;
        texture.op = Bits(first, 0, 5);
        texture.source = Bits(first, 5, 6);
        texture.sourceComponents = Bits(first, 26, 6);
        texture.constant = Bits(first, 20, 5);
        texture.unnormalized = Bit(first, 25);
        texture.dimension = Bits(third, 14, 2);
        texture.magFilter = Bits(second, 12, 2);
        texture.minFilter = Bits(second, 14, 2);
        texture.mipFilter = Bits(second, 16, 2);
        texture.anisotropy = Bits(second, 18, 3);
        texture.volumeMagFilter = Bits(second, 24, 2);
        texture.volumeMinFilter = Bits(second, 26, 2);
        texture.computedLod = Bit(second, 28);
        texture.registerLod = Bit(second, 29);
        for (uint32_t i = 0; i < 3; ++i)
            texture.offsets[i] = SignedBits(third, 16 + i * 5, 5);
        if (texture.op != ShaderTextureOp_Fetch && texture.op != ShaderTextureOp_GetComputedLod &&
            texture.op != ShaderTextureOp_SetLod)
            Fail("a texture fetch no shader of the game has");
        if (Bit(first, 11) || Bit(first, 18))
            Fail("a texture fetch with a relative register");
        if (Bit(second, 30)) // the LOD of the second LOD register
            Fail("a texture fetch with an unknown LOD");
        if (third & 0x3FFF) // gradients from registers, centroid sampling and a LOD bias
            Fail("a texture fetch with an unknown modifier");
        return out;
    }

    std::span<const uint8_t> data;
    ShaderCode* code;
    std::string problem;
    uint32_t microcode = 0;
    uint32_t words = 0;
};
} // namespace

bool DecodeShader(std::span<const uint8_t> shader, ShaderCode* code, std::string* why)
{
    Decoder decoder(shader, code);
    if (decoder.Run())
        return true;
    *why = decoder.Problem();
    return false;
}

uint64_t HashShaderCode(std::span<const uint8_t> shader)
{
    uint64_t hash = 0xCBF29CE484222325;
    for (const uint8_t byte : shader.subspan(BigU32(&shader[0x04]), BigU32(&shader[0x08])))
        hash = (hash ^ byte) * 0x100000001B3;
    return hash;
}
} // namespace install
