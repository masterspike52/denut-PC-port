#include "render/render_states.h"

#include <algorithm>
#include <iterator>

#include "render/quality.h"
#include "render/ray_instance.h"

namespace render
{
namespace
{
constexpr uint32_t kStencilEnable = 1;
constexpr uint32_t kDepthEnable = 2;
constexpr uint32_t kDepthWrite = 4;
constexpr uint32_t kTwoSidedStencil = 0x80;
constexpr uint32_t kStencilShift = 8;
constexpr uint32_t kOtherStencilShift = 20;
constexpr uint32_t kAlphaTest = 8;
constexpr uint32_t kAlphaToMask = 0x10;
constexpr uint32_t kCullFront = 1;
constexpr uint32_t kCullBack = 2;
constexpr uint32_t kClockwiseFront = 4;
constexpr uint32_t kDepthBiasEnable = 0x1800;
constexpr uint32_t kAlphaBlend = 1u << 31;
constexpr uint32_t kSeparateAlpha = 1u << 30;
constexpr uint32_t kConstantAlpha = 14; // and 15 for one minus it
constexpr uint8_t kBaseMipFilter = 2;

// D3D11's numbers.
constexpr uint8_t kWireframe = 2;
constexpr uint8_t kSolid = 3;
constexpr uint8_t kAlways = 8;
constexpr uint8_t kLinearMip = 1;
constexpr uint8_t kLinearMag = 4;
constexpr uint8_t kLinearMin = 0x10;
constexpr uint8_t kAnisotropic = 0x55;
constexpr uint8_t kOne = 2;

// By the Xbox's blend factors, 16 for the source's saturated alpha. The constant's alpha is made its colour instead.
constexpr uint8_t kColorFactors[32] = {1, 2, 1, 1, 3, 4, 5, 6, 9, 10, 7, 8, 14, 15, 14, 15, 11};
constexpr uint8_t kAlphaFactors[32] = {1, 2, 1, 1, 5, 6, 5, 6, 7, 8, 7, 8, 14, 15, 14, 15, kOne};
constexpr uint8_t kBlendOps[8] = {1, 2, 4, 5, 3, 1, 1, 1};

// By the fetch constant's address modes. Two of them clamp halfway into the border, which is the edge here.
constexpr uint8_t kAddressModes[8] = {1, 2, 3, 5, 3, 5, 4, 4};

constexpr uint8_t kAnisotropy[8] = {0, 1, 2, 4, 8, 16, 1, 1};

uint32_t Bits(uint32_t word, uint32_t shift, uint32_t count)
{
    return (word >> shift) & ((1u << count) - 1);
}

uint8_t FactorOf(const uint8_t (&factors)[32], uint32_t word, uint32_t shift)
{
    const uint8_t factor = factors[Bits(word, shift, 5)];
    return factor ? factor : factors[0];
}

StencilFace FaceOf(uint32_t word, uint32_t shift)
{
    const auto at = [&](uint32_t place) { return static_cast<uint8_t>(Bits(word, shift + 3 * place, 3) + 1); };
    return {at(1), at(3), at(2), at(0)};
}

bool Replaces(int8_t use)
{
    return use != kFetchDecides;
}
} // namespace

uint32_t WritesOf(const RenderStates& states, uint32_t shaderTargets)
{
    uint32_t writes = 0;
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        if ((shaderTargets & (1u << i)) && Bits(states.colourWriteMasks, 4 * i, 4))
            writes |= 1u << i;
    }
    const bool depth = (states.depthStencil & (kDepthEnable | kDepthWrite)) == (kDepthEnable | kDepthWrite);
    if (depth || (states.depthStencil & kStencilEnable))
        writes |= kDepthWrites;
    return writes;
}

uint32_t AlphaFuncOf(const RenderStates& states)
{
    return states.alphaTest & kAlphaTest ? states.alphaTest & 7 : kAlphaAlways;
}

bool IsCoveredByAlpha(const RenderStates& states)
{
    return (states.alphaTest & kAlphaToMask) != 0;
}

bool IsBlended(const RenderStates& states)
{
    return (states.blendEnable & kAlphaBlend) != 0;
}

// Which faces are the front ones is part of the cull mode; the backend's are the clockwise ones.
uint8_t CullOf(const RenderStates& states)
{
    const bool clockwise = (states.rasterMode & kClockwiseFront) != 0;
    if (states.rasterMode & kCullFront)
        return clockwise ? kCullFrontFaces : kCullBackFaces;
    if (states.rasterMode & kCullBack)
        return clockwise ? kCullBackFaces : kCullFrontFaces;
    return kCullNone;
}

float SeeThroughOf(const RenderStates& states)
{
    constexpr uint8_t kSourceAlpha = 5;
    constexpr uint8_t kWithoutSourceAlpha = 6;
    const uint8_t source = FactorOf(kColorFactors, states.blendModes, 0);
    const uint8_t dest = FactorOf(kColorFactors, states.blendModes, 8);
    if (Bits(states.blendModes, 5, 3) || (source != kOne && source != kSourceAlpha) ||
        (dest != kOne && dest != kWithoutSourceAlpha))
        return 0.0f;
    const uint32_t kind = (source == kSourceAlpha ? kSeeThroughByOpacity : 0) |
                          (dest == kWithoutSourceAlpha ? kSeeThroughCovers : 0);
    return -1.0f - static_cast<float>(kind);
}

void ApplyStates(const RenderStates& states, uint32_t writes, bool culls, PipelineState* pipeline)
{
    const uint32_t factors = states.blendModes;
    BlendTarget blend{};
    if (states.blendEnable & kAlphaBlend)
    {
        const uint32_t alphaShift = states.blendEnable & kSeparateAlpha ? 16 : 0;
        blend.enable = 1;
        blend.source = FactorOf(kColorFactors, factors, 0);
        blend.op = kBlendOps[Bits(factors, 5, 3)];
        blend.dest = FactorOf(kColorFactors, factors, 8);
        blend.sourceAlpha = FactorOf(kAlphaFactors, factors, alphaShift);
        blend.opAlpha = kBlendOps[Bits(factors, alphaShift + 5, 3)];
        blend.destAlpha = FactorOf(kAlphaFactors, factors, alphaShift + 8);
    }
    for (uint32_t i = 0; i < kMaxTargets; ++i)
    {
        if (!pipeline->targets[i])
            continue;
        pipeline->blend[i] = blend;
        pipeline->blend[i].writeMask = writes & (1u << i) ? static_cast<uint8_t>(Bits(states.colourWriteMasks, 4 * i, 4)) : 0;
    }
    pipeline->alphaToCoverage = pipeline->samples > 1 && (states.alphaTest & kAlphaToMask);

    const uint32_t mode = states.rasterMode;
    const bool clockwise = (mode & kClockwiseFront) != 0;
    pipeline->cull = culls ? CullOf(states) : kCullNone;
    pipeline->fill = Bits(mode, 3, 2) && Bits(mode, 5, 3) == 1 ? kWireframe : kSolid;
    pipeline->slopeDepthBias = mode & kDepthBiasEnable ? states.slopeDepthBias : 0.0f;

    pipeline->depthFunc = kAlways;
    pipeline->front = {1, 1, 1, kAlways};
    pipeline->back = pipeline->front;
    if (!pipeline->depthTarget)
        return;
    const uint32_t depth = states.depthStencil;
    if (depth & kDepthEnable)
    {
        pipeline->depthEnable = 1;
        pipeline->depthWrite = (depth & kDepthWrite) != 0;
        pipeline->depthFunc = static_cast<uint8_t>(Bits(depth, 4, 3) + 1);
    }
    if (depth & kStencilEnable)
    {
        const StencilFace face = FaceOf(depth, kStencilShift);
        const StencilFace other = depth & kTwoSidedStencil ? FaceOf(depth, kOtherStencilShift) : face;
        pipeline->stencilEnable = 1;
        pipeline->stencilReadMask = static_cast<uint8_t>(states.stencilMasks >> 8);
        pipeline->stencilWriteMask = static_cast<uint8_t>(states.stencilMasks >> 16);
        pipeline->front = clockwise ? face : other;
        pipeline->back = clockwise ? other : face;
    }
}

void ApplyValues(const RenderStates& states, DrawCall* draw)
{
    std::copy(std::begin(states.blendFactor), std::end(states.blendFactor), draw->blendFactor);
    const uint32_t source = Bits(states.blendModes, 0, 5) & ~1u;
    const uint32_t dest = Bits(states.blendModes, 8, 5) & ~1u;
    if (source == kConstantAlpha || dest == kConstantAlpha)
        std::fill_n(draw->blendFactor, 3, states.blendFactor[3]);
    draw->stencilRef = states.stencilMasks & 0xFF;
}

float DepthBiasOf(const RenderStates& states)
{
    return states.rasterMode & kDepthBiasEnable ? states.depthBias : 0.0f;
}

LevelRange LevelsOf(const FetchConstant& fetch, uint32_t firstLevel, uint32_t levels)
{
    const uint32_t end = firstLevel + std::max(levels, 1u) - 1;
    const uint32_t first = std::clamp(Bits(fetch.words[4], 2, 4), firstLevel, end);
    return {first, std::clamp(Bits(fetch.words[4], 6, 4), first, end)};
}

uint32_t StackBits(const FetchConstant& fetch, const SamplerUse& use)
{
    constexpr uint32_t kBlends = 0x1000; // components.hlsli has these too
    constexpr uint32_t kEnds = 0x2000;
    const bool blends = Replaces(use.volume) ? use.volume == 1 : (fetch.words[4] & 1) != 0;
    return (blends ? kBlends : 0) | (Bits(fetch.words[0], 16, 3) > 1 ? kEnds : 0);
}

SamplerState SamplerOf(const FetchConstant& fetch, const SamplerUse& use, bool volume, uint32_t levels)
{
    const uint32_t filters = fetch.words[3];
    uint32_t mag = Replaces(use.mag) ? use.mag : Bits(filters, 19, 2);
    uint32_t min = Replaces(use.min) ? use.min : Bits(filters, 21, 2);
    const uint32_t mip = Replaces(use.mip) ? use.mip : Bits(filters, 23, 2);
    if (volume && Replaces(use.volume))
        mag = min = use.volume;
    uint32_t most = Replaces(use.anisotropy) ? use.anisotropy : kAnisotropy[Bits(filters, 25, 3)];
    if (!Replaces(use.anisotropy) && mag == 1 && min == 1 && mip != kBaseMipFilter && levels != 1)
        most = std::max(most, g_leastAnisotropy.load(std::memory_order_relaxed));

    SamplerState sampler{};
    if (most > 1 && !volume)
    {
        sampler.filter = kAnisotropic;
        sampler.anisotropy = static_cast<uint8_t>(std::min(most, 16u));
    }
    else
    {
        sampler.filter = static_cast<uint8_t>((mag == 1 ? kLinearMag : 0) | (min == 1 ? kLinearMin : 0) |
                                              (mip == 1 ? kLinearMip : 0));
    }
    for (uint32_t i = 0; i < 3; ++i)
        sampler.address[i] = kAddressModes[Bits(fetch.words[0], 10 + 3 * i, 3)];
    const uint32_t border = fetch.words[5];
    sampler.border = border & 3 ? 2 : border & 4 ? 1 : 0;
    sampler.maxLevel = mip == kBaseMipFilter ? 0 : static_cast<uint8_t>(levels ? levels - 1 : UINT8_MAX);
    const auto bias = static_cast<int32_t>(fetch.words[4] << 10) >> 22; // ten signed bits from bit 12 on
    sampler.bias = static_cast<float>(bias) / 32.0f;
    return sampler;
}
} // namespace render
