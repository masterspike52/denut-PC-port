#include "render/d3dx_texels.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "assets/d3d_texture.h"

namespace render
{
namespace
{
constexpr uint32_t kBlockEdge = 4;
constexpr uint32_t kBlockTexels = kBlockEdge * kBlockEdge;
constexpr uint8_t kOpaque = 255;
constexpr uint8_t kAlphaTest = 128; // BC1 drops the texels below it

struct Colour
{
    uint8_t b;
    uint8_t g;
    uint8_t r;
    uint8_t a;
};
static_assert(sizeof(Colour) == kTexelBytes);
using Block = std::array<Colour, kBlockTexels>;
using Alphas = std::array<uint8_t, kBlockTexels>;

struct Point
{
    float r;
    float g;
    float b;
};

// A colour block: its two ends, two bits a texel and how far the texels are from what it shows.
struct ColourFit
{
    uint16_t first;
    uint16_t second;
    uint32_t indices;
    uint32_t error;
};

uint8_t Byte(uint32_t value)
{
    return static_cast<uint8_t>(value);
}

uint16_t Load16(const uint8_t* bytes)
{
    return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
}

uint32_t Load32(const uint8_t* bytes)
{
    return Load16(bytes) | (static_cast<uint32_t>(Load16(bytes + 2)) << 16);
}

void Store16(uint8_t* bytes, uint16_t value)
{
    bytes[0] = Byte(value & 0xFFu);
    bytes[1] = Byte(value >> 8);
}

void Store32(uint8_t* bytes, uint32_t value)
{
    Store16(bytes, static_cast<uint16_t>(value & 0xFFFF));
    Store16(bytes + 2, static_cast<uint16_t>(value >> 16));
}

Colour Unpack565(uint16_t value)
{
    const uint32_t r = value >> 11;
    const uint32_t g = (value >> 5) & 0x3F;
    const uint32_t b = value & 0x1F;
    return {Byte((b << 3) | (b >> 2)), Byte((g << 2) | (g >> 4)), Byte((r << 3) | (r >> 2)), kOpaque};
}

uint32_t Quantise(float value, float steps)
{
    return static_cast<uint32_t>(std::clamp(value, 0.0f, 255.0f) * steps / 255.0f + 0.5f);
}

uint16_t Pack565(const Point& colour)
{
    return static_cast<uint16_t>((Quantise(colour.r, 31.0f) << 11) | (Quantise(colour.g, 63.0f) << 5) |
                                 Quantise(colour.b, 31.0f));
}

// Without four colours the third is halfway and the last is transparent black.
std::array<Colour, 4> ColourPalette(uint16_t first, uint16_t second, bool fourColours)
{
    const Colour a = Unpack565(first);
    const Colour b = Unpack565(second);
    const auto mix = [&](uint32_t ofA, uint32_t ofB) {
        const uint32_t sum = ofA + ofB;
        return Colour{Byte((a.b * ofA + b.b * ofB + sum / 2) / sum), Byte((a.g * ofA + b.g * ofB + sum / 2) / sum),
                      Byte((a.r * ofA + b.r * ofB + sum / 2) / sum), kOpaque};
    };
    if (fourColours)
        return {a, b, mix(2, 1), mix(1, 2)};
    return {a, b, mix(1, 1), Colour{}};
}

std::array<uint8_t, 8> AlphaPalette(uint32_t first, uint32_t second)
{
    std::array<uint8_t, 8> palette = {Byte(first), Byte(second), 0, 0, 0, 0, 0, kOpaque};
    const uint32_t steps = first > second ? 7 : 5;
    for (uint32_t i = 1; i < steps; ++i)
        palette[i + 1] = Byte(((steps - i) * first + i * second + steps / 2) / steps);
    return palette;
}

void DecodeColours(const uint8_t* bytes, bool canBeTransparent, Block* block)
{
    const uint16_t first = Load16(bytes);
    const uint16_t second = Load16(bytes + 2);
    const uint32_t indices = Load32(bytes + 4);
    const std::array<Colour, 4> palette = ColourPalette(first, second, !canBeTransparent || first > second);
    for (uint32_t i = 0; i < kBlockTexels; ++i)
        (*block)[i] = palette[(indices >> (i * 2)) & 3];
}

Alphas DecodeAlphas(const uint8_t* bytes)
{
    const std::array<uint8_t, 8> palette = AlphaPalette(bytes[0], bytes[1]);
    const uint64_t indices = Load16(bytes + 2) | (static_cast<uint64_t>(Load32(bytes + 4)) << 16);
    Alphas alphas;
    for (uint32_t i = 0; i < kBlockTexels; ++i)
        alphas[i] = palette[(indices >> (i * 3)) & 7];
    return alphas;
}

Block DecodeBlock(uint32_t format, const uint8_t* bytes)
{
    Block block;
    if (format == kDxgiBc1Unorm)
    {
        DecodeColours(bytes, true, &block);
        return block;
    }
    if (format == kDxgiBc5Unorm)
    {
        const Alphas reds = DecodeAlphas(bytes);
        const Alphas greens = DecodeAlphas(bytes + 8);
        for (uint32_t i = 0; i < kBlockTexels; ++i)
            block[i] = {reds[i], greens[i], reds[i], greens[i]};
        return block;
    }
    DecodeColours(bytes + 8, false, &block);
    if (format == kDxgiBc3Unorm)
    {
        const Alphas alphas = DecodeAlphas(bytes);
        for (uint32_t i = 0; i < kBlockTexels; ++i)
            block[i].a = alphas[i];
        return block;
    }
    for (uint32_t i = 0; i < kBlockTexels; ++i)
        block[i].a = Byte(((bytes[i / 2] >> (i % 2 * 4)) & 0xFu) * 17);
    return block;
}

Colour DecodeTexel(uint32_t format, const uint8_t* bytes)
{
    switch (format)
    {
    case kDxgiR8Unorm:
        return {bytes[0], bytes[0], bytes[0], kOpaque};
    case kDxgiA8Unorm:
        return {0, 0, 0, bytes[0]};
    case kDxgiR8G8Unorm:
        return {bytes[0], bytes[1], bytes[0], bytes[1]};
    case kDxgiR8G8B8A8Unorm:
        return {bytes[2], bytes[1], bytes[0], bytes[3]};
    default:
        return {bytes[0], bytes[1], bytes[2], bytes[3]};
    }
}

void EncodeTexel(uint32_t format, const Colour& texel, uint8_t* bytes)
{
    switch (format)
    {
    case kDxgiR8Unorm:
        bytes[0] = texel.r;
        break;
    case kDxgiA8Unorm:
        bytes[0] = texel.a;
        break;
    case kDxgiR8G8Unorm:
        bytes[0] = texel.r;
        bytes[1] = texel.g;
        break;
    case kDxgiR8G8B8A8Unorm:
        bytes[0] = texel.r;
        bytes[1] = texel.g;
        bytes[2] = texel.b;
        bytes[3] = texel.a;
        break;
    default:
        std::memcpy(bytes, &texel, sizeof(texel));
        break;
    }
}

// Whether a block with transparent texels leaves this one out.
bool IsDropped(const Colour& texel, bool transparent)
{
    return transparent && texel.a < kAlphaTest;
}

uint32_t Distance(const Colour& a, const Colour& b)
{
    const int32_t red = a.r - b.r;
    const int32_t green = a.g - b.g;
    const int32_t blue = a.b - b.b;
    return static_cast<uint32_t>(red * red + green * green + blue * blue);
}

// The order of the ends is what tells the two kinds of block apart.
ColourFit FitEnds(const Block& block, const Point& a, const Point& b, bool transparent)
{
    ColourFit fit = {Pack565(a), Pack565(b), 0, 0};
    if (transparent ? fit.first > fit.second : fit.first < fit.second)
        std::swap(fit.first, fit.second);
    const std::array<Colour, 4> palette = ColourPalette(fit.first, fit.second, !transparent);
    const uint32_t colours = transparent ? 3 : 4;
    for (uint32_t i = 0; i < kBlockTexels; ++i)
    {
        uint32_t best = 3;
        if (!IsDropped(block[i], transparent))
        {
            best = 0;
            uint32_t bestDistance = Distance(block[i], palette[0]);
            for (uint32_t k = 1; k < colours; ++k)
            {
                const uint32_t distance = Distance(block[i], palette[k]);
                if (distance < bestDistance)
                {
                    best = k;
                    bestDistance = distance;
                }
            }
            fit.error += bestDistance;
        }
        fit.indices |= best << (i * 2);
    }
    return fit;
}

// The ends that suit the fit's indices best, by least squares; false when the indices don't settle them.
bool RefineEnds(const Block& block, const ColourFit& fit, bool transparent, Point* a, Point* b)
{
    constexpr float kFourShares[4] = {1.0f, 0.0f, 2.0f / 3.0f, 1.0f / 3.0f};
    constexpr float kThreeShares[4] = {1.0f, 0.0f, 0.5f, 0.0f};
    constexpr float kSmallest = 0.001f;
    const float* const shares = transparent ? kThreeShares : kFourShares;
    float aa = 0.0f;
    float ab = 0.0f;
    float bb = 0.0f;
    Point ofA = {};
    Point ofB = {};
    for (uint32_t i = 0; i < kBlockTexels; ++i)
    {
        if (IsDropped(block[i], transparent))
            continue;
        const float share = shares[(fit.indices >> (i * 2)) & 3];
        const float rest = 1.0f - share;
        aa += share * share;
        ab += share * rest;
        bb += rest * rest;
        ofA.r += share * block[i].r;
        ofA.g += share * block[i].g;
        ofA.b += share * block[i].b;
        ofB.r += rest * block[i].r;
        ofB.g += rest * block[i].g;
        ofB.b += rest * block[i].b;
    }
    const float determinant = aa * bb - ab * ab;
    if (determinant < kSmallest)
        return false;
    *a = {(ofA.r * bb - ofB.r * ab) / determinant, (ofA.g * bb - ofB.g * ab) / determinant,
          (ofA.b * bb - ofB.b * ab) / determinant};
    *b = {(ofB.r * aa - ofA.r * ab) / determinant, (ofB.g * aa - ofA.g * ab) / determinant,
          (ofB.b * aa - ofA.b * ab) / determinant};
    return true;
}

// The ends of the texels along the line through them that they spread the most on.
void SpreadEnds(const Block& block, bool transparent, float count, Point* a, Point* b)
{
    constexpr int kIterations = 8;
    Point mean = {};
    for (const Colour& texel : block)
    {
        if (IsDropped(texel, transparent))
            continue;
        mean.r += texel.r / count;
        mean.g += texel.g / count;
        mean.b += texel.b / count;
    }
    float covariance[3][3] = {};
    for (const Colour& texel : block)
    {
        if (IsDropped(texel, transparent))
            continue;
        const float offset[3] = {texel.r - mean.r, texel.g - mean.g, texel.b - mean.b};
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k)
                covariance[i][k] += offset[i] * offset[k];
    }

    int widest = 0;
    for (int i = 1; i < 3; ++i)
        if (covariance[i][i] > covariance[widest][widest])
            widest = i;
    float axis[3] = {covariance[widest][0], covariance[widest][1], covariance[widest][2]};
    for (int step = 0; step < kIterations; ++step)
    {
        const float largest = std::max({std::fabs(axis[0]), std::fabs(axis[1]), std::fabs(axis[2])});
        if (largest <= 0.0f)
        {
            *a = mean;
            *b = mean;
            return;
        }
        const float from[3] = {axis[0] / largest, axis[1] / largest, axis[2] / largest};
        for (int i = 0; i < 3; ++i)
            axis[i] = covariance[i][0] * from[0] + covariance[i][1] * from[1] + covariance[i][2] * from[2];
    }
    const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
    if (length <= 0.0f)
    {
        *a = mean;
        *b = mean;
        return;
    }
    const Point along = {axis[0] / length, axis[1] / length, axis[2] / length};
    float low = 0.0f;
    float high = 0.0f;
    for (const Colour& texel : block)
    {
        if (IsDropped(texel, transparent))
            continue;
        const float at =
            (texel.r - mean.r) * along.r + (texel.g - mean.g) * along.g + (texel.b - mean.b) * along.b;
        low = std::min(low, at);
        high = std::max(high, at);
    }
    *a = {mean.r + along.r * high, mean.g + along.g * high, mean.b + along.b * high};
    *b = {mean.r + along.r * low, mean.g + along.g * low, mean.b + along.b * low};
}

void EncodeColours(const Block& block, bool canBeTransparent, uint8_t* bytes)
{
    constexpr int kRefinements = 2;
    uint32_t kept = 0;
    for (const Colour& texel : block)
        kept += !IsDropped(texel, canBeTransparent);
    ColourFit fit = {0, 0xFFFF, 0xFFFFFFFF, 0}; // a block with nothing in it
    if (kept)
    {
        const bool transparent = kept != kBlockTexels;
        Point a;
        Point b;
        SpreadEnds(block, transparent, static_cast<float>(kept), &a, &b);
        fit = FitEnds(block, a, b, transparent);
        for (int i = 0; i < kRefinements && RefineEnds(block, fit, transparent, &a, &b); ++i)
        {
            const ColourFit refined = FitEnds(block, a, b, transparent);
            if (refined.error >= fit.error)
                break;
            fit = refined;
        }
    }
    Store16(bytes, fit.first);
    Store16(bytes + 2, fit.second);
    Store32(bytes + 4, fit.indices);
}

void EncodeAlphas(const Alphas& alphas, uint8_t* bytes)
{
    const auto [low, high] = std::minmax_element(alphas.begin(), alphas.end());
    bytes[0] = *high;
    bytes[1] = *low;
    uint64_t indices = 0;
    if (*high != *low)
    {
        const std::array<uint8_t, 8> palette = AlphaPalette(*high, *low);
        for (uint32_t i = 0; i < kBlockTexels; ++i)
        {
            uint64_t best = 0;
            int bestDistance = std::abs(alphas[i] - palette[0]);
            for (uint32_t k = 1; k < palette.size(); ++k)
            {
                const int distance = std::abs(alphas[i] - palette[k]);
                if (distance < bestDistance)
                {
                    best = k;
                    bestDistance = distance;
                }
            }
            indices |= best << (i * 3);
        }
    }
    Store16(bytes + 2, static_cast<uint16_t>(indices & 0xFFFF));
    Store32(bytes + 4, static_cast<uint32_t>(indices >> 16));
}

void EncodeBlock(uint32_t format, const Block& block, uint8_t* bytes)
{
    if (format == kDxgiBc1Unorm)
    {
        EncodeColours(block, true, bytes);
        return;
    }
    Alphas alphas;
    if (format == kDxgiBc5Unorm)
    {
        std::transform(block.begin(), block.end(), alphas.begin(), [](const Colour& texel) { return texel.r; });
        EncodeAlphas(alphas, bytes);
        std::transform(block.begin(), block.end(), alphas.begin(), [](const Colour& texel) { return texel.g; });
        EncodeAlphas(alphas, bytes + 8);
        return;
    }
    if (format == kDxgiBc3Unorm)
    {
        std::transform(block.begin(), block.end(), alphas.begin(), [](const Colour& texel) { return texel.a; });
        EncodeAlphas(alphas, bytes);
    }
    else
    {
        for (uint32_t i = 0; i < kBlockTexels; i += 2)
        {
            const uint32_t low = (block[i].a * 15u + 127) / 255;
            const uint32_t high = (block[i + 1].a * 15u + 127) / 255;
            bytes[i / 2] = Byte(low | (high << 4));
        }
    }
    EncodeColours(block, false, bytes + 8);
}
} // namespace

bool DecodeTexels(uint32_t format, const uint8_t* rows, size_t rowPitch, uint32_t width, uint32_t height,
                  uint8_t* texels)
{
    uint32_t edge = 0;
    uint32_t blockBytes = 0;
    if (!DxgiBlock(format, &edge, &blockBytes))
        return false;
    const size_t texelPitch = size_t{width} * kTexelBytes;
    if (edge == 1)
    {
        for (uint32_t y = 0; y < height; ++y)
        {
            const uint8_t* const row = rows + rowPitch * y;
            for (uint32_t x = 0; x < width; ++x)
            {
                const Colour texel = DecodeTexel(format, row + size_t{x} * blockBytes);
                std::memcpy(texels + texelPitch * y + size_t{x} * kTexelBytes, &texel, sizeof(texel));
            }
        }
        return true;
    }

    for (uint32_t y = 0; y < height; y += kBlockEdge)
    {
        const uint8_t* const row = rows + rowPitch * (y / kBlockEdge);
        const uint32_t blockRows = std::min(kBlockEdge, height - y);
        for (uint32_t x = 0; x < width; x += kBlockEdge)
        {
            const Block block = DecodeBlock(format, row + size_t{x / kBlockEdge} * blockBytes);
            const size_t bytes = size_t{std::min(kBlockEdge, width - x)} * kTexelBytes;
            for (uint32_t i = 0; i < blockRows; ++i)
                std::memcpy(texels + texelPitch * (y + i) + size_t{x} * kTexelBytes, &block[i * kBlockEdge], bytes);
        }
    }
    return true;
}

bool EncodeTexels(uint32_t format, const uint8_t* texels, uint32_t width, uint32_t height, uint8_t* rows,
                  size_t rowPitch)
{
    uint32_t edge = 0;
    uint32_t blockBytes = 0;
    if (!DxgiBlock(format, &edge, &blockBytes))
        return false;
    const size_t texelPitch = size_t{width} * kTexelBytes;
    if (edge == 1)
    {
        for (uint32_t y = 0; y < height; ++y)
        {
            uint8_t* const row = rows + rowPitch * y;
            for (uint32_t x = 0; x < width; ++x)
            {
                Colour texel;
                std::memcpy(&texel, texels + texelPitch * y + size_t{x} * kTexelBytes, sizeof(texel));
                EncodeTexel(format, texel, row + size_t{x} * blockBytes);
            }
        }
        return true;
    }

    for (uint32_t y = 0; y < height; y += kBlockEdge)
    {
        uint8_t* const row = rows + rowPitch * (y / kBlockEdge);
        for (uint32_t x = 0; x < width; x += kBlockEdge)
        {
            // A block over the edge repeats the last texels.
            Block block;
            for (uint32_t i = 0; i < kBlockTexels; ++i)
            {
                const uint32_t fromX = std::min(x + i % kBlockEdge, width - 1);
                const uint32_t fromY = std::min(y + i / kBlockEdge, height - 1);
                std::memcpy(&block[i], texels + texelPitch * fromY + size_t{fromX} * kTexelBytes, sizeof(Colour));
            }
            EncodeBlock(format, block, row + size_t{x / kBlockEdge} * blockBytes);
        }
    }
    return true;
}
} // namespace render
