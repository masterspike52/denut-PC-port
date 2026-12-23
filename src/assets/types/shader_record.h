#pragma once

#include <cstdint>

#include "assets/codec.h"

// A pixel or vertex shader: D3DShaderCode in assets/gpu_data.h. Its microcode isn't visited, only what's around it.
namespace assets
{
constexpr uint32_t kShaderHeaderBytes = 0x24;
constexpr uint32_t kShaderIsVertex = 0x01;
constexpr uint32_t kShaderHasTwoPrograms = 0x20; // 0x826376C8 then reads a second program's offset
constexpr uint32_t kConstantTableBytes = 0x1C;
constexpr uint32_t kConstantBytes = 0x14;
constexpr uint32_t kDefinitionsBytes = 0x14;
constexpr uint32_t kProgramBytes = 0x20;       // a pixel shader's
constexpr uint32_t kVertexProgramBytes = 0x24; // it has three counts instead of two words

// Registers loaded from the literals before the microcode (0x821FADD0). Pixel shader registers start at 256.
inline uint32_t VisitShaderFloats(Codec& c, uint32_t next, uint32_t literals)
{
    uint32_t count = 1;
    c.BeginList("floats");
    while (count)
    {
        c.BeginItem();
        c.U16("register", next);
        count = c.U16("count", next + 0x02);
        next += 0x04;
        if (count)
        {
            const uint32_t offset = c.U32("offset", next);
            c.F32s("values", literals + offset, count);
            next += 0x04;
        }
        c.EndItem();
    }
    c.EndList();
    return next;
}

// Words that go to a byte offset in the device's constants (0x821F58A8); "masks" are pairs of an and and an or.
inline uint32_t VisitShaderWords(Codec& c, const char* name, uint32_t next)
{
    uint32_t count = 1;
    c.BeginList(name);
    while (count)
    {
        c.BeginItem();
        c.U16("offset", next);
        count = c.U16("count", next + 0x02);
        next += 0x04;
        if (count)
        {
            c.U32s("words", next, count);
            next += count * 0x04;
        }
        c.EndItem();
    }
    c.EndList();
    return next;
}

// The constants a shader brings itself. Each list ends with an item whose count is 0.
inline void VisitShaderDefinitions(Codec& c, uint32_t at, uint32_t literals)
{
    c.U32s("registers", at, 2); // a bit for every four registers in "floats", from the top
    c.U32("unk08", at + 0x08);
    c.U32("unk0C", at + 0x0C);
    const uint32_t bytes = c.U32("bytes", at + 0x10);
    uint32_t next = VisitShaderFloats(c, at + kDefinitionsBytes, literals);
    next = VisitShaderWords(c, "words", next);
    next = VisitShaderWords(c, "masks", next);
    if (next != at + kDefinitionsBytes + bytes)
        c.Fail("the shader's constants don't fill their bytes");
}

// D3DXSHADER_TYPEINFO, whose members come after a struct's.
inline void VisitShaderConstantType(Codec& c, uint32_t at)
{
    c.U16("class", at);
    c.U16("type", at + 0x02);
    c.U16("rows", at + 0x04);
    c.U16("columns", at + 0x06);
    c.U16("elements", at + 0x08);
    if (c.U16("structMembers", at + 0x0A) != 0 || c.U32("structMemberInfo", at + 0x0C) != 0)
        c.Fail("a shader constant that is a struct, which no asset had");
}

// D3DXSHADER_CONSTANTINFO; its offsets count from the table.
inline void VisitShaderConstant(Codec& c, uint32_t at, uint32_t table)
{
    c.U32("name", at);
    c.U16("registerSet", at + 0x04);
    c.U16("registerIndex", at + 0x06);
    c.U16("registerCount", at + 0x08);
    c.U16("reserved", at + 0x0A);
    const uint32_t type = c.U32("typeInfo", at + 0x0C);
    if (c.U32("defaultValue", at + 0x10) != 0)
        c.Fail("a shader constant with a default value, which no asset had");
    c.BeginRecord("type");
    VisitShaderConstantType(c, table + type);
    c.EndRecord();
}

// Its bytes, then D3DXSHADER_CONSTANTTABLE. Only shaders in models have one; "rest" has the texts, padded with 0xAB,
// and holds the types too, which are written over it.
inline void VisitShaderConstantTable(Codec& c, uint32_t at)
{
    const uint32_t table = at + 0x04;
    const uint32_t bytes = c.U32("bytes", at);
    c.U32("size", table);
    c.U32("creator", table + 0x04);
    c.U32("version", table + 0x08);
    const uint32_t count = c.U32("constantCount", table + 0x0C);
    const uint32_t constants = c.U32("constantInfo", table + 0x10);
    c.U32("flags", table + 0x14);
    c.U32("target", table + 0x18);
    const uint32_t rest = kConstantTableBytes + count * kConstantBytes;
    if (rest > bytes || (count && constants != kConstantTableBytes))
    {
        c.Fail("a shader's constant table in another order");
        return;
    }
    c.Bytes("rest", table + rest, bytes - rest);
    c.BeginList("constants");
    for (uint32_t i = 0; i < count; ++i)
    {
        c.BeginItem();
        VisitShaderConstant(c, table + kConstantTableBytes + i * kConstantBytes, table);
        c.EndItem();
    }
    c.EndList();
}

// The fetch instruction that D3DVertexShader_BindStream (0x821B5040) gives a vertex declaration's element.
inline void VisitShaderElement(Codec& c, uint32_t at)
{
    c.Bits("instruction", at, 0, 12);
    c.Bits("usage", at, 12, 4); // D3DDECLUSAGE
    c.Bits("usageIndex", at, 16, 4);
    c.Bits("unk14", at, 20, 12);
}

// What a vertex shader hands to a pixel shader; 0x8263F930 matches the two by usage.
inline void VisitShaderInterpolator(Codec& c, uint32_t at)
{
    c.Bits("usageIndex", at, 0, 4);
    c.Bits("usage", at, 4, 4);
    c.Bits("register", at, 8, 4);
    c.Bits("unk0C", at, 12, 4);
    c.Bits("firstExport", at, 16, 12); // in a vertex shader's "exports"
    c.Bits("unk1C", at, 28, 4);
}

// An instruction that writes an interpolator (0x8263F878).
inline void VisitShaderExport(Codec& c, uint32_t at)
{
    c.Bits("instruction", at, 0, 12);
    c.Bits("last", at, 12, 1); // of its interpolator
    c.Bits("unk0D", at, 13, 19);
}

inline void VisitShaderProgram(Codec& c, uint32_t at, uint32_t flags, uint32_t end, uint32_t codeEnd)
{
    const uint32_t codeAt = c.U32("codeOffset", at); // after the literals
    const uint32_t codeBytes = c.U32("codeSize", at + 0x04);
    c.U32("unk08", at + 0x08);
    c.U32("unk0C", at + 0x0C);
    c.U32("unk10", at + 0x10);
    c.Bits("unk14", at + 0x14, 0, 5);
    const uint32_t interpolators = c.Bits("interpolatorCount", at + 0x14, 5, 5);
    c.Bits("unk14High", at + 0x14, 10, 22);
    uint32_t next = at + kProgramBytes;
    if (flags & kShaderIsVertex)
    {
        const uint32_t words = c.U32("unk18", at + 0x18);
        const uint32_t elements = c.U32("elementCount", at + 0x1C);
        const uint32_t exports = c.U32("exportCount", at + 0x20);
        next = at + kVertexProgramBytes;
        c.U32s("unk24", next, words);
        next += words * 0x04;
        c.List("elements", next, elements, 0x04, VisitShaderElement);
        next += elements * 0x04;
        c.List("interpolators", next, interpolators, 0x04, VisitShaderInterpolator);
        next += interpolators * 0x04;
        c.List("exports", next, exports, 0x04, VisitShaderExport);
        next += exports * 0x04;
    }
    else
    {
        c.U32("unk18", at + 0x18);
        c.U32("unk1C", at + 0x1C);
        c.List("interpolators", next, interpolators, 0x04, VisitShaderInterpolator);
        next += interpolators * 0x04;
    }
    if (next != end || codeAt + codeBytes != codeEnd)
        c.Fail("the shader's program doesn't fill its bytes");
}

// The whole asset but its microcode, which starts at headerSize + codeOffset.
inline void VisitShaderRecord(Codec& c, uint32_t at)
{
    const uint32_t flags = c.U32("flags", at);
    const uint32_t headerBytes = c.U32("headerSize", at + 0x04);
    const uint32_t codeBytes = c.U32("physicalSize", at + 0x08);
    c.U32("shaderAddress", at + 0x0C);
    const uint32_t table = c.U32("constantTable", at + 0x10);
    const uint32_t definitions = c.U32("definitionsOffset", at + 0x14);
    const uint32_t program = c.U32("programOffset", at + 0x18);
    c.U32("unk1C", at + 0x1C);
    c.U32("unk20", at + 0x20);
    if (flags & kShaderHasTwoPrograms)
        c.Fail("a shader with two programs, which no asset had");
    if (table)
    {
        c.BeginRecord("constants");
        VisitShaderConstantTable(c, at + table);
        c.EndRecord();
    }
    if (definitions)
    {
        c.BeginRecord("definitions");
        VisitShaderDefinitions(c, at + definitions, at + headerBytes);
        c.EndRecord();
    }
    c.BeginRecord("program");
    VisitShaderProgram(c, at + program, flags, at + headerBytes, codeBytes);
    c.EndRecord();
}
} // namespace assets
