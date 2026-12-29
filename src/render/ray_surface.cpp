#include "render/ray_surface.h"

#include <algorithm>
#include <iterator>
#include <span>
#include <utility>

#include "render/kept_models.h"
#include "render/material.h"

namespace render
{
namespace
{
constexpr float kGrey = 0.4f;
constexpr uint32_t kColourOutput = 10; // of the ModelVertexData's outputs, which materials have as the vertices' colour

// (A read times scale, plus number), times the vertices' colour when that's in it.
struct Sum
{
    uint8_t read = kNoMaterialIndex;
    uint8_t swizzle = 0;
    bool isPainted = false;
    uint8_t paint = 0; // the colour's components
    float scale[3] = {};
    float number[3] = {};
};

Sum NumberOf(float number)
{
    Sum sum;
    std::fill(std::begin(sum.number), std::end(sum.number), number);
    return sum;
}

// What there's no room for counts as being in the middle.
void DropRead(Sum* sum)
{
    for (uint32_t i = 0; i < 3 && sum->read != kNoMaterialIndex; ++i)
    {
        sum->number[i] += 0.5f * sum->scale[i];
        sum->scale[i] = 0.0f;
    }
    sum->read = kNoMaterialIndex;
}

void DropPaint(Sum* sum)
{
    for (uint32_t i = 0; i < 3 && sum->isPainted; ++i)
    {
        sum->scale[i] *= 0.5f;
        sum->number[i] *= 0.5f;
    }
    sum->isPainted = false;
}

// mirrors is set for what comes from a picture of the surroundings, which has no place on the surface.
Sum SumOf(const MaterialData& material, const MaterialTermData& term, const float (&scale)[3], const float (&offset)[3],
          bool* mirrors)
{
    Sum sum;
    std::copy(std::begin(offset), std::end(offset), sum.number);
    if (term.source == MaterialSource::Texture && term.read < material.readCount)
    {
        const MaterialReadData& read = material.reads[term.read];
        *mirrors |= read.kind == MaterialReadKind::Mirror || read.kind == MaterialReadKind::Cube;
        sum.read = term.read;
        sum.swizzle = term.swizzle;
        std::copy(std::begin(scale), std::end(scale), sum.scale);
        if (read.kind != MaterialReadKind::Plain && read.kind != MaterialReadKind::Parallax)
            DropRead(&sum);
    }
    else if (term.source == MaterialSource::VertexColour)
    {
        const bool isWhole = std::all_of(std::begin(offset), std::end(offset), [](float each) { return each == 0.0f; });
        for (uint32_t i = 0; i < 3; ++i)
            sum.number[i] += isWhole ? scale[i] : 0.5f * scale[i];
        sum.isPainted = isWhole;
        sum.paint = term.swizzle;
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
    else if (by.read != kNoMaterialIndex)
        std::swap(*sum, by);
    if (sum->isPainted)
        DropPaint(&by);
    for (uint32_t i = 0; i < 3; ++i)
    {
        sum->scale[i] *= by.number[i];
        sum->number[i] *= by.number[i];
    }
    if (by.isPainted)
    {
        sum->isPainted = true;
        sum->paint = by.paint;
    }
}

// Only the numbers of what's added are kept, unless there's nothing yet.
void Add(Sum* sum, Sum more)
{
    const bool isNothing = sum->read == kNoMaterialIndex && !sum->isPainted &&
                           std::all_of(std::begin(sum->number), std::end(sum->number), [](float n) { return n == 0.0f; });
    if (isNothing)
    {
        *sum = more;
        return;
    }
    DropRead(&more);
    DropPaint(&more);
    DropPaint(sum);
    for (uint32_t i = 0; i < 3; ++i)
        sum->number[i] += more.number[i];
}

void Scale(Sum* sum, float by)
{
    for (uint32_t i = 0; i < 3; ++i)
    {
        sum->scale[i] *= by;
        sum->number[i] *= by;
    }
}

// How much of a layer there is, as one number.
float ShareOf(const MaterialData& material, const MaterialLayerData& layer, const MaterialLayerConstants& values)
{
    if (!layer.masked)
        return 1.0f;
    bool mirrors = false;
    Sum mask = SumOf(material, layer.mask, values.maskScale, values.maskOffset, &mirrors);
    DropRead(&mask);
    DropPaint(&mask);
    return std::clamp(mask.number[0], 0.0f, 1.0f);
}

Sum SumOf(const MaterialData& material, const MaterialConstants& values, const MaterialRun& layers, bool* mirrors)
{
    Sum sum;
    for (uint32_t i = layers.first; i < uint32_t{layers.first} + layers.count && i < material.layerCount; ++i)
    {
        const MaterialLayerData& layer = material.layers[i];
        const MaterialLayerConstants& from = values.layers[i];
        Sum term = SumOf(material, layer.term, from.termScale, from.termOffset, mirrors);
        const float share = ShareOf(material, layer, from);
        switch (layer.operation)
        {
        case MaterialOperation::Set:
            sum = term;
            break;
        case MaterialOperation::Multiply:
            if (layer.masked)
            {
                DropRead(&term);
                DropPaint(&term);
                for (float& number : term.number)
                    number = 1.0f + (number - 1.0f) * share;
            }
            Multiply(&sum, term);
            break;
        case MaterialOperation::Blend:
            if (share > 0.5f)
                std::swap(sum, term);
            Scale(&sum, std::max(share, 1.0f - share));
            Scale(&term, std::min(share, 1.0f - share));
            Add(&sum, term);
            break;
        case MaterialOperation::Add:
            Scale(&term, share);
            Add(&sum, term);
            break;
        }
    }
    return sum;
}

// Where the read's coordinates come from, and how they're moved, one of the two at a time.
bool SetPlace(const KeptVertexData& vertices, const MaterialReadData& read, RayPart* part)
{
    const ModelVertexData& data = vertices.data;
    if (read.input >= kModelOutputs)
        return false;
    const ModelOutputData& output = data.outputs[read.input];
    if (output.kind != ModelOutputKind::Places && output.kind != ModelOutputKind::Projected)
        return false;
    part->place = kNoRayNumber;
    for (uint32_t i = 0; i < 2; ++i)
    {
        // The last two of an output's four are the other way round.
        const uint32_t component = read.components >> (i * 2) & 3;
        const uint32_t places = output.places[component / 2];
        const uint32_t which = component < 2 ? component : 3 - component;
        const uint32_t set = places & 0xFF;
        const uint32_t row = places >> 8;
        if (set >= kModelPlaces || data.places[set] == kNoModelNumber)
            return false;
        if (part->place != kNoRayNumber && part->place != data.places[set])
            return false;
        part->place = data.places[set];
        float (&to)[4] = i == 0 ? part->across : part->down;
        std::fill(std::begin(to), std::end(to), 0.0f);
        const bool isFixed = row != kNoModelNumber && (row & kKeptFixedNumber) &&
                             (row & 0xFF) + which < kKeptFixedConstants;
        if (isFixed)
        {
            const float (&from)[4] = vertices.fixedConstants[(row & 0xFF) + which];
            to[0] = from[0];
            to[1] = from[1];
            to[2] = from[3];
        }
        else
        {
            to[which] = 1.0f;
        }
    }
    part->place |= uint32_t{read.input} << 8 | uint32_t{read.components} << 16;
    return true;
}

RayPart PartOf(const KeptVertexData& vertices, const MaterialData& material, Sum sum)
{
    RayPart part{};
    if (sum.read != kNoMaterialIndex && !SetPlace(vertices, material.reads[sum.read], &part))
        DropRead(&sum);
    const ModelOutputData& colour = vertices.data.outputs[kColourOutput];
    if (sum.isPainted && (colour.kind != ModelOutputKind::Colour || colour.index >= kModelColours ||
                          vertices.data.colours[colour.index] == kNoModelNumber))
        sum.isPainted = false;
    std::copy(std::begin(sum.scale), std::end(sum.scale), part.scale);
    std::copy(std::begin(sum.number), std::end(sum.number), part.number);
    part.read = sum.read == kNoMaterialIndex ? kNoRayNumber : sum.read | uint32_t{sum.swizzle} << 8;
    if (sum.isPainted)
        part.read |= kRayReadIsPainted | uint32_t{sum.paint} << 17;
    return part;
}
} // namespace

RaySurface WorkOutRaySurface(const KeptVertexData& vertices, const MaterialData* material,
                             const MaterialConstants* values)
{
    RaySurface surface{};
    const ModelVertexData& data = vertices.data;
    surface.stride = data.stride;
    surface.wholeFloats = data.wholeFloats;
    surface.copies = 1;
    surface.bent = UINT32_MAX;
    const ModelOutputData& painted = data.outputs[kColourOutput];
    surface.colours = painted.kind == ModelOutputKind::Colour && painted.index < kModelColours
                          ? data.colours[painted.index]
                          : kNoRayNumber;
    const auto plain = [&](float number) { return RayPart{{}, kNoRayNumber, {number, number, number}, 0, {}, {}}; };
    surface.colour = plain(kGrey);
    surface.glow = plain(0.0f);
    surface.opacity = plain(1.0f);
    if (!material || !values)
        return surface;

    Sum colour;
    Sum glow;
    Sum opacity = NumberOf(0.0f);
    bool hasOpacity = false;
    for (const MaterialPartData& part : std::span(material->parts, material->partCount))
    {
        if (part.tint == MaterialTint::Adds)
            continue;
        bool mirrors = false;
        const Sum sum = SumOf(*material, *values, part.layers, &mirrors);
        if (part.light == MaterialLight::Opacity)
        {
            Add(&opacity, sum);
            hasOpacity = true;
        }
        else if (mirrors)
        {
            continue;
        }
        else if (part.light == MaterialLight::Diffuse)
        {
            Add(&colour, sum);
        }
        else if (part.light == MaterialLight::None)
        {
            Add(&glow, sum);
        }
    }
    surface.colour = PartOf(vertices, *material, colour);
    surface.glow = PartOf(vertices, *material, glow);
    if (hasOpacity)
        surface.opacity = PartOf(vertices, *material, opacity);
    return surface;
}
} // namespace render
