#include "game/fur.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <random>
#include <thread>
#include <utility>
#include <vector>

#include "assets/d3d_texture.h"
#include "assets/revision.h"

namespace
{
constexpr int32_t kMostLayers = 16; // what the stacks' height is
constexpr float kGoneAt = 130.0f;   // it's at its full length up to half of this

// The stack of Banjo and his friends. The other ones have feathers or tufts, which stay as they are.
constexpr uint32_t kGameEdge = 128;
constexpr uint32_t kGameSlices = 16;

constexpr uint32_t kTexelBytes = 4;
constexpr int32_t kEdge = 512;
constexpr int32_t kSlices = kGameSlices * kFurParts;
constexpr uint32_t kLevels = 10;

constexpr int32_t kStrandsAcross = 28;
constexpr float kThickness = 0.55f; // the radius at the root, in the room that a strand has
constexpr float kLean = 0.21f;      // how far the game's strands go up the texture on their way out
constexpr float kRoundness = 0.9f;
constexpr float kSharpness = 1.5f; // what each of the first smaller levels' contrast is raised by
constexpr int32_t kSharpEdge = 64; // the levels below this one are plain means, so that nothing flickers far away
constexpr float kTau = 6.2831853f;

std::atomic<bool> g_isFull{false};
std::atomic<D3DTexture*> g_stack{nullptr};

struct Strand
{
    float x; // at the root, in texels
    float y;
    float leanX; // from the root to where the longest ones end
    float leanY;
    float height; // of the stack's
    float radius;
};

std::vector<Strand> MakeStrands()
{
    constexpr float kRoom = static_cast<float>(kEdge) / kStrandsAcross;
    std::minstd_rand numbers(1);
    std::uniform_real_distribution<float> random(0.0f, 1.0f);
    std::vector<Strand> strands;
    strands.reserve(size_t{kStrandsAcross} * kStrandsAcross);
    for (int32_t row = 0; row < kStrandsAcross; ++row)
    {
        for (int32_t column = 0; column < kStrandsAcross; ++column)
        {
            Strand strand{};
            strand.x = (static_cast<float>(column) + random(numbers)) * kRoom;
            strand.y = (static_cast<float>(row) + random(numbers)) * kRoom;
            const float u = strand.x / kEdge * kTau;
            const float v = strand.y / kEdge * kTau;
            const float wave = std::sin(2.0f * u + v) + std::sin(u - 2.0f * v); // neighbours go the same way
            strand.leanX = kEdge * (0.025f * wave + 0.05f * (random(numbers) - 0.5f));
            strand.leanY = -kEdge * kLean * (0.8f + 0.4f * random(numbers));
            strand.height = 0.3f + 0.7f * random(numbers);
            strand.radius = kRoom * kThickness * (0.8f + 0.4f * random(numbers));
            strands.push_back(strand);
        }
    }
    return strands;
}

uint8_t ToByte(float value)
{
    return static_cast<uint8_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f);
}

// Each texel gets the strand that it's deepest in: the normal's x and y in green and blue, and how much is covered.
void DrawSlice(const std::vector<Strand>& strands, float height, std::vector<float>& depths, uint8_t* texels)
{
    std::fill(depths.begin(), depths.end(), -1.0f);
    for (int32_t i = 0; i < kEdge * kEdge; ++i)
    {
        uint8_t* const texel = texels + size_t{kTexelBytes} * i;
        texel[0] = 255;
        texel[1] = texel[2] = 128;
        texel[3] = 0;
    }
    for (const Strand& strand : strands)
    {
        const float share = height / strand.height;
        if (share >= 1.0f)
            continue;
        const float radius = strand.radius * (1.0f - share * share);
        const float bent = height * (0.5f + 0.5f * height);
        const float centreX = strand.x + strand.leanX * bent;
        const float centreY = strand.y + strand.leanY * bent;
        const auto firstX = static_cast<int32_t>(std::floor(centreX - radius - 0.5f));
        const auto firstY = static_cast<int32_t>(std::floor(centreY - radius - 0.5f));
        const auto across = static_cast<int32_t>(2.0f * radius) + 3;
        for (int32_t y = firstY; y < firstY + across; ++y)
        {
            for (int32_t x = firstX; x < firstX + across; ++x)
            {
                const float offsetX = static_cast<float>(x) + 0.5f - centreX;
                const float offsetY = static_cast<float>(y) + 0.5f - centreY;
                const float depth = radius - std::sqrt(offsetX * offsetX + offsetY * offsetY) + 0.5f;
                const size_t at = static_cast<size_t>(y & (kEdge - 1)) * kEdge + static_cast<size_t>(x & (kEdge - 1));
                if (depth <= 0.0f || depth <= depths[at])
                    continue;
                depths[at] = depth;
                const float slope = 0.5f * kRoundness / std::max(radius, 1.0f);
                uint8_t* const texel = texels + kTexelBytes * at;
                texel[1] = ToByte(0.5f + offsetX * slope);
                texel[2] = ToByte(0.5f - offsetY * slope);
                texel[3] = ToByte(depth);
            }
        }
    }
}

// Half the size, each texel the mean of four. The contrast that this takes is given back, or strands blur together
// at the distance that the game is played from.
void Halve(const uint8_t* from, int32_t edge, uint8_t* to)
{
    const size_t row = size_t{kTexelBytes} * edge;
    const float sharpness = edge > kSharpEdge ? kSharpness : 1.0f;
    for (int32_t y = 0; y < edge / 2; ++y)
    {
        for (int32_t x = 0; x < edge / 2; ++x)
        {
            const uint8_t* const texel = from + 2 * y * row + size_t{2 * kTexelBytes} * x;
            for (uint32_t i = 0; i < kTexelBytes; ++i)
            {
                const int32_t sum =
                    texel[i] + texel[i + kTexelBytes] + texel[i + row] + texel[i + row + kTexelBytes];
                *to++ = ToByte(0.5f + (static_cast<float>(sum) / (4.0f * 255.0f) - 0.5f) * sharpness);
            }
        }
    }
}

void MakeStack()
{
    constexpr size_t kSliceBytes = size_t{kTexelBytes} * kEdge * kEdge;
    constexpr size_t kMipBytes = (kSliceBytes - kTexelBytes) / 3; // of a slice, down to a single texel
    // The renderer reads these whenever the texture goes to the graphics card, so they stay.
    static std::vector<uint8_t> texels(kSliceBytes * kSlices);
    static std::vector<uint8_t> mips(kMipBytes * kSlices);
    static D3DTexture stack{};

    const std::vector<Strand> strands = MakeStrands();
    std::vector<float> depths(size_t{kEdge} * kEdge);
    for (int32_t slice = 0; slice < kSlices; ++slice)
    {
        uint8_t* from = texels.data() + kSliceBytes * slice;
        uint8_t* to = mips.data() + kMipBytes * slice;
        DrawSlice(strands, static_cast<float>(slice) / kSlices, depths, from);
        for (int32_t edge = kEdge; edge > 1; edge /= 2)
        {
            Halve(from, edge, to);
            from = to;
            to += size_t{kTexelBytes} * (edge / 2) * (edge / 2);
        }
    }

    stack.format = kDxgiR8G8B8A8Unorm;
    stack.width = stack.height = kEdge;
    stack.depth = kSlices;
    stack.kind = D3DTexture::Kind::Array;
    stack.levels = kLevels;
    for (uint8_t i = 0; i < kTexelBytes; ++i)
        stack.components[i] = i;
    stack.size = static_cast<uint32_t>(texels.size());
    stack.mipSize = static_cast<uint32_t>(mips.size());
    stack.data = texels.data();
    stack.mips = mips.data();
    stack.revision = NextRevision();
    g_stack.store(&stack, std::memory_order_release);
}
} // namespace

void Fur_SetFull(bool isFull)
{
    static bool isMade = false;
    if (isFull && !std::exchange(isMade, true))
        std::thread(MakeStack).detach(); // the game's own is drawn until it's there
    g_isFull = isFull;
}

bool Fur_IsFull()
{
    return g_isFull.load(std::memory_order_relaxed);
}

int32_t Fur_LayerCount(float distance)
{
    const float left = std::clamp(1.0f - distance / kGoneAt, 0.0f, 1.0f);
    return std::min(static_cast<int32_t>(2.0f * left * kMostLayers), kMostLayers);
}

D3DTexture* Fur_StackFor(D3DTexture* stack)
{
    if (!Fur_IsFull() || !stack || stack->kind != D3DTexture::Kind::Array || stack->depth != kGameSlices ||
        stack->width != kGameEdge)
        return stack;
    D3DTexture* const made = g_stack.load(std::memory_order_acquire);
    return made ? made : stack;
}
