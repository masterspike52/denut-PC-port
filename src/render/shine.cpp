#include "render/shine.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <span>
#include <utility>

#include "render/material.h"

namespace render
{
namespace
{
// D3D11's numbers.
constexpr uint8_t kCompareEqual = 3;
constexpr uint8_t kCompareAlways = 8;
constexpr uint8_t kStencilKeep = 1;
constexpr uint8_t kBlendWithoutSourceAlpha = 6;
constexpr uint8_t kWriteAll = 0xF;
constexpr uint8_t kWriteColour = 7;

constexpr uint8_t kShineReads = 6; // model_shine.hlsl's
constexpr uint8_t kLastPlace = 2;  // of the interpolators it takes coordinates from
constexpr float kLeastStrength = 0.03f;
constexpr float kLeastGloss = 3.0f; // as powers of two: these have no reflection, and those with the most are mirrors
constexpr float kMostGloss = 7.0f;

// A read times scale, plus number. Without a read it's only the number.
struct Sum
{
    uint8_t read = kNoMaterialIndex;
    uint8_t swizzle = 0;
    float scale[3] = {};
    float number[3] = {};
};

// What the shader can't have a value of counts as being in the middle.
void DropRead(Sum* sum)
{
    for (uint32_t i = 0; i < 3 && sum->read != kNoMaterialIndex; ++i)
        sum->number[i] += 0.5f * sum->scale[i];
    sum->read = kNoMaterialIndex;
}

// Of a picture of the surroundings, it's how much of that there is.
Sum SumOf(const MaterialData& material, const MaterialTermData& term, const float (&scale)[3], const float (&offset)[3],
          bool* mirrors)
{
    Sum sum;
    std::copy(std::begin(offset), std::end(offset), sum.number);
    if (term.source == MaterialSource::Texture && term.read < material.readCount)
    {
        const MaterialReadData& read = material.reads[term.read];
        if (read.kind == MaterialReadKind::Mirror || read.kind == MaterialReadKind::Cube)
        {
            *mirrors = true;
            std::copy(std::begin(scale), std::end(scale), sum.number);
            return sum;
        }
        sum.read = term.read;
        sum.swizzle = term.swizzle;
        std::copy(std::begin(scale), std::end(scale), sum.scale);
        if ((read.kind != MaterialReadKind::Plain && read.kind != MaterialReadKind::Parallax) || read.input > kLastPlace ||
            term.read >= kShineReads)
            DropRead(&sum);
    }
    else if (term.source != MaterialSource::None)
    {
        for (uint32_t i = 0; i < 3; ++i)
            sum.number[i] += scale[i];
    }
    return sum;
}

void Multiply(Sum* sum, Sum by)
{
    if (sum->read != kNoMaterialIndex)
        DropRead(&by);
    else
        std::swap(*sum, by);
    for (uint32_t i = 0; i < 3; ++i)
    {
        sum->scale[i] *= by.number[i];
        sum->number[i] *= by.number[i];
    }
}

// The parts are made of a colour and what it's multiplied by, all but a few of which are only numbers.
Sum SumOf(const MaterialData& material, const MaterialConstants& values, const MaterialRun& layers, bool* mirrors)
{
    Sum sum;
    for (uint32_t i = layers.first; i < uint32_t{layers.first} + layers.count && i < material.layerCount; ++i)
    {
        const MaterialLayerData& layer = material.layers[i];
        const Sum term = SumOf(material, layer.term, values.layers[i].termScale, values.layers[i].termOffset, mirrors);
        if (layer.operation == MaterialOperation::Set)
            sum = term;
        else if (layer.operation == MaterialOperation::Multiply && !layer.masked)
            Multiply(&sum, term);
    }
    return sum;
}

// The weights of the read's four components for one of the sum's.
void AddWeights(const Sum& sum, uint32_t component, float weight, float (&scale)[4], float* number)
{
    if (sum.read != kNoMaterialIndex)
        scale[sum.swizzle >> (component * 2) & 3] += weight * sum.scale[component];
    *number += weight * sum.number[component];
}

// Its brightness, and the most that can be.
float SetBrightness(const Sum& sum, float (&scale)[4], float* number)
{
    static constexpr float kBrightness[3] = {0.299f, 0.587f, 0.114f};
    for (uint32_t i = 0; i < 3; ++i)
        AddWeights(sum, i, kBrightness[i], scale, number);
    float most = *number;
    for (const float each : scale)
        most += std::max(each, 0.0f);
    return std::max(most, 0.0f);
}

// Its hue where the read is white, with the strongest of the three at 1.
void SetTint(const Sum& sum, float (&tint)[4])
{
    float most = 0.0f;
    for (uint32_t i = 0; i < 3; ++i)
    {
        tint[i] = std::max(sum.number[i] + (sum.read != kNoMaterialIndex ? sum.scale[i] : 0.0f), 0.0f);
        most = std::max(most, tint[i]);
    }
    for (uint32_t i = 0; i < 3; ++i)
        tint[i] = most > 0.0f ? tint[i] / most : 1.0f;
}

bool IsPicture(const MaterialData& material, const MaterialTermData& term)
{
    if (term.source != MaterialSource::Texture || term.read >= material.readCount)
        return false;
    const MaterialReadKind kind = material.reads[term.read].kind;
    return kind == MaterialReadKind::Mirror || kind == MaterialReadKind::Cube;
}

// ShineMaterial::picture for a part's layers.
uint32_t PictureOf(const MaterialData& material, const MaterialRun& layers)
{
    constexpr uint32_t kIsCube = 0x100;
    for (uint32_t i = layers.first; i < uint32_t{layers.first} + layers.count && i < material.layerCount; ++i)
    {
        const MaterialTermData& term = material.layers[i].term;
        if (IsPicture(material, term))
            return 1u + term.read + (material.reads[term.read].kind == MaterialReadKind::Cube ? kIsCube : 0);
    }
    return 0;
}

void SetPair(const Sum& sum, float (&scale)[2][4], float (&number)[2])
{
    for (uint32_t i = 0; i < 2; ++i)
        AddWeights(sum, i, 1.0f, scale[i], &number[i]);
}

float PolishOf(const MaterialData& material, const MaterialConstants& values)
{
    if (!material.lit || material.gloss >= material.layerCount)
        return 0.0f;
    float gloss = values.layers[material.gloss].maskOffset[0];
    if (material.roughnessPower != 0.0f)
    {
        bool mirrors = false;
        const MaterialLayerConstants& layer = values.layers[material.gloss];
        Sum roughness = SumOf(material, material.layers[material.gloss].term, layer.termScale, layer.termOffset, &mirrors);
        DropRead(&roughness);
        gloss *= std::pow(std::max(roughness.number[0], 1e-6f), material.roughnessPower);
    }
    return std::clamp((std::log2(std::max(gloss, 1.0f)) - kLeastGloss) / (kMostGloss - kLeastGloss), 0.0f, 1.0f);
}

// The matrix from the texture's space always has its last row in the interpolator before the first's.
bool SetNormal(const MaterialData& material, ShineMaterial* out)
{
    out->isBumped = material.rows[0] != kNoMaterialIndex;
    out->normal = out->isBumped ? material.rows[2] : material.normal;
    if (out->isBumped)
        return out->normal >= 2 && out->normal <= 4 && material.rows[0] == out->normal + 1 &&
               material.rows[1] == out->normal + 2;
    return out->normal >= 1 && out->normal <= 4;
}

// One texture's bumps, and a second's that are added or take their place by a mask.
void SetBumps(const MaterialData& material, const MaterialConstants& values, ShineMaterial* out)
{
    Sum bumps;
    Sum more;
    Sum mask;
    bool mirrors = false;
    for (uint32_t i = material.bumps.first; i < uint32_t{material.bumps.first} + material.bumps.count; ++i)
    {
        const MaterialLayerData& layer = material.layers[i];
        const MaterialLayerConstants& from = values.layers[i];
        const Sum term = SumOf(material, layer.term, from.termScale, from.termOffset, &mirrors);
        if (layer.operation == MaterialOperation::Set)
        {
            bumps = term;
        }
        else if (layer.operation == MaterialOperation::Multiply)
        {
            Multiply(&bumps, term);
        }
        else
        {
            more = term;
            mask = {};
            mask.number[0] = 1.0f;
            if (layer.masked)
                mask = SumOf(material, layer.mask, from.maskScale, from.maskOffset, &mirrors);
            out->blends = layer.operation == MaterialOperation::Blend ? 1.0f : 0.0f;
        }
    }
    out->bumpsRead = bumps.read;
    out->moreRead = more.read;
    out->maskRead = mask.read;
    SetPair(bumps, out->bumpsScale, out->bumpsNumber);
    SetPair(more, out->moreScale, out->moreNumber);
    AddWeights(mask, 0, 1.0f, out->maskScale, &out->maskNumber);
}
} // namespace

bool WorkOutShine(const MaterialData& material, const MaterialConstants& values, ShineMaterial* out)
{
    *out = {};
    if (!SetNormal(material, out))
        return false;

    Sum highlight;
    Sum surroundings;
    float opacity = 0.0f;
    bool hasOpacity = false;
    for (const MaterialPartData& part : std::span(material.parts, material.partCount))
    {
        if (part.tint == MaterialTint::Adds || part.light == MaterialLight::Glow)
            continue;
        bool mirrors = false;
        Sum sum = SumOf(material, values, part.layers, &mirrors);
        if (part.light == MaterialLight::Opacity)
        {
            DropRead(&sum);
            opacity += sum.number[0];
            hasOpacity = true;
        }
        else if (mirrors)
        {
            surroundings = sum;
            out->picture = PictureOf(material, part.layers);
        }
        else if (part.light == MaterialLight::Highlight)
            highlight = sum;
    }
    out->opacity = hasOpacity ? std::clamp(opacity, 0.0f, 1.0f) : 1.0f;
    out->polish = PolishOf(material, values);
    out->highlightRead = highlight.read;
    out->surroundingsRead = surroundings.read;
    const float brightest = SetBrightness(highlight, out->highlightScale, &out->highlightNumber);
    const float most = SetBrightness(surroundings, out->surroundingsScale, &out->surroundingsNumber);
    SetTint(surroundings, out->tint);
    if (std::max(2.0f * std::sqrt(brightest) * out->polish, most) < kLeastStrength)
        return false;

    out->bumpsRead = out->moreRead = out->maskRead = kNoMaterialIndex;
    if (out->isBumped)
        SetBumps(material, values, out);
    for (const uint8_t read : {out->highlightRead, out->surroundingsRead, out->bumpsRead, out->moreRead, out->maskRead})
    {
        if (read == kNoMaterialIndex)
            continue;
        out->usedReads |= static_cast<uint8_t>(1 << read);
        out->places[read] = static_cast<uint8_t>(material.reads[read].input | material.reads[read].components << 2);
    }
    return true;
}

bool DropSurroundings(const MaterialData& material, MaterialConstants* values)
{
    bool hadAny = false;
    for (const MaterialPartData& part : std::span(material.parts, material.partCount))
    {
        if (part.light == MaterialLight::Opacity)
            continue;
        for (uint32_t i = part.layers.first; i < uint32_t{part.layers.first} + part.layers.count && i < material.layerCount; ++i)
        {
            if (!IsPicture(material, material.layers[i].term))
                continue;
            std::ranges::fill(values->layers[i].termScale, 0.0f);
            std::ranges::fill(values->layers[i].termOffset, 0.0f);
            hadAny = true;
        }
    }
    return hadAny;
}

bool WorkOutGlassShine(std::string_view program, ShineMaterial* out)
{
    constexpr float kGlassStrength = 0.7f;
    *out = {};
    const bool isBumped = program == "model_glass.BumpedShadowed";
    if (!isBumped && program != "model_glass.Lit")
        return false;
    out->highlightRead = out->surroundingsRead = out->maskRead = kNoMaterialIndex;
    out->bumpsRead = out->moreRead = kNoMaterialIndex;
    out->isBumped = 0; // its normal alone is enough, as the picture behind it shows the bumps
    out->normal = isBumped ? 3 : 1;
    out->surroundingsNumber = kGlassStrength;
    out->opacity = 1.0f;
    out->polish = 1.0f;
    std::ranges::fill(out->tint, 1.0f);
    return true;
}

bool IsOfScene(const ShineNotes& notes, const DrawCall& draw)
{
    const PipelineState& state = draw.pipeline;
    const bool isGlass = state.blend[0].enable && state.blend[0].dest == kBlendWithoutSourceAlpha;
    return notes.isOn && draw.targets[0] == notes.colour && draw.depthTarget == notes.depth && draw.memory.empty() &&
           state.pixel != ShaderId::None && state.depthEnable && (state.blend[0].writeMask & kWriteColour) &&
           (notes.isOfGlass ? isGlass : !state.blend[0].enable);
}

DrawCall AsShine(const ShineNotes& notes, const DrawCall& draw, ShaderId pixel)
{
    DrawCall shine = draw;
    PipelineState& state = shine.pipeline;
    state.pixel = pixel;
    std::fill(std::begin(state.blend), std::end(state.blend), BlendTarget{});
    std::fill(std::begin(state.targets), std::end(state.targets), Format{});
    std::fill(std::begin(shine.targets), std::end(shine.targets), TextureId::None);
    state.blend[0].writeMask = kWriteAll;
    state.targets[0] = kShineFormat;
    shine.targets[0] = notes.shine;
    state.blend[1].writeMask = kWriteAll;
    state.targets[1] = kShineTintFormat;
    shine.targets[1] = notes.tint;
    state.alphaToCoverage = 0;
    state.depthWrite = 0;
    if (notes.isOfGlass)
    {
        state.blend[2].writeMask = kWriteAll;
        state.targets[2] = kGlassDepthFormat;
        shine.targets[2] = notes.glassDepth;
    }
    else
    {
        state.depthFunc = kCompareEqual;
    }
    state.stencilEnable = 0;
    state.stencilReadMask = 0;
    state.stencilWriteMask = 0;
    state.front = {kStencilKeep, kStencilKeep, kStencilKeep, kCompareAlways};
    state.back = state.front;
    shine.generalPixel = ShaderId::None;
    shine.together = false;
    shine.modelsTest = false;
    shine.modelsShare = true;
    return shine;
}
} // namespace render
