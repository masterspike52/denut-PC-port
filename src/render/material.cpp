#include "render/material.h"

#include <cstring>

namespace render
{
namespace
{
constexpr uint8_t kFirstLiteral = 0x80;
constexpr uint8_t kPaintRegister = 69;

// Paint is only there while its amount is positive.
const float* Register(const MaterialData& material, const float (*constants)[4], uint8_t number)
{
    static constexpr float kNoPaint[4] = {0.0f, 1.0f, 0.0f, 1.0f};
    if (number >= kFirstLiteral)
        return material.literals[(number - kFirstLiteral) % kMaterialLiterals];
    return number == kPaintRegister && !(constants[number][0] > 0.0f) ? kNoPaint : constants[number];
}

void WorkOut(const MaterialData& material, const float (*constants)[4], const MaterialValueData& value, float (&out)[3])
{
    float product[3] = {value.scale, value.scale, value.scale};
    for (uint32_t i = 0; i < 2 && value.scale != 0.0f; ++i)
    {
        if (value.registers[i] == kNoMaterialIndex)
            continue;
        const float* const from = Register(material, constants, value.registers[i]);
        for (uint32_t k = 0; k < 3; ++k)
            product[k] *= from[value.swizzles[i] >> (k * 2) & 3];
    }
    for (uint32_t k = 0; k < 3; ++k)
        out[k] = value.number + product[k];
}
} // namespace

uint32_t WorkOutMaterial(const MaterialData& material, const float (*constants)[4], MaterialConstants* out)
{
    std::memcpy(out->shared, &material, sizeof(out->shared));
    for (uint32_t i = 0; i < material.layerCount; ++i)
    {
        const MaterialLayerData& from = material.layers[i];
        MaterialLayerConstants& to = out->layers[i];
        WorkOut(material, constants, from.term.scale, to.termScale);
        WorkOut(material, constants, from.term.offset, to.termOffset);
        std::memcpy(&to.term, &from.term, sizeof(to.term));
        to.operation = static_cast<uint32_t>(from.operation) | uint32_t{from.masked} << 8;
        WorkOut(material, constants, from.mask.scale, to.maskScale);
        WorkOut(material, constants, from.mask.offset, to.maskOffset);
        std::memcpy(&to.mask, &from.mask, sizeof(to.mask));
        to.unused = 0;
    }
    return static_cast<uint32_t>(offsetof(MaterialConstants, layers) + material.layerCount * sizeof(MaterialLayerConstants));
}

// What the shader doesn't look at is left out, so that materials don't differ by it.
MaterialStructure StructureOf(const MaterialData& material)
{
    MaterialData kept = material;
    kept.painted = 0;
    kept.unused3 = 0;
    kept.literalCount = 0;
    kept.unused0 = 0;
    kept.rows[3] = 0;
    kept.unused1 = 0;
    std::memset(kept.unused2, 0, sizeof(kept.unused2));

    MaterialStructure structure{};
    std::memcpy(structure.header, &kept, sizeof(structure.header));
    for (uint32_t i = 0; i < material.readCount && i < kMaterialReads; ++i)
    {
        MaterialReadData read = material.reads[i];
        read.constant = 0;
        std::memcpy(structure.reads[i], &read, sizeof(structure.reads[i]));
    }
    for (uint32_t i = 0; i < material.layerCount && i < kMaterialLayers; ++i)
    {
        const MaterialLayerData& layer = material.layers[i];
        std::memcpy(&structure.layers[i][0], &layer.term, sizeof(uint32_t));
        if (layer.masked)
            std::memcpy(&structure.layers[i][1], &layer.mask, sizeof(uint32_t));
        structure.layers[i][2] = static_cast<uint32_t>(layer.operation) | uint32_t{layer.masked} << 8;
    }
    return structure;
}

// FNV-1a, by words.
uint64_t HashOf(const MaterialStructure& structure)
{
    uint32_t words[sizeof(structure) / sizeof(uint32_t)];
    std::memcpy(words, &structure, sizeof(words));
    uint64_t hash = 0xCBF29CE484222325;
    for (const uint32_t word : words)
        hash = (hash ^ word) * 0x100000001B3;
    return hash;
}
} // namespace render
