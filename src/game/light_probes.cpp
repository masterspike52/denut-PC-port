#include "game/light_probes.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
constexpr int32_t kProbeVectors = 7;       // three colours of nine coefficients and one word over
constexpr int32_t kProbeShorts = 28;       // a packed probe, 56 bytes
constexpr size_t kColourSize = 0x24;       // nine coefficients
constexpr size_t kColourWords = 16;        // what is given of each

// A box of the probes' grid, 64 bytes at the probes' regions.
struct ProbeRegion
{
    Vec4 low;        // 0x00, its low corner
    Vec4 high;       // 0x10, its high corner
    int32_t columns; // 0x20, the columns
    int32_t rows;    // 0x24, the rows
    uint8_t unk28[4];
    int32_t firstProbe; // 0x2C, its first probe
    float cellSize;     // 0x30, a cell's size
    uint8_t unk34[0xC];
};
static_assert(sizeof(ProbeRegion) == 0x40);

void LerpProbe(const Vec4* from, const Vec4* to, float t, Vec4* out)
{
    for (int32_t i = 0; i < kProbeVectors; ++i)
    {
        const Vec4 a = from[i];
        const Vec4 b = to[i];
        out[i] = Vec4{(b.x - a.x) * t + a.x, (b.y - a.y) * t + a.y, (b.z - a.z) * t + a.z, (b.w - a.w) * t + a.w};
    }
}

void LoadVectors(Vec4* out, const void* source)
{
    std::memcpy(out, source, sizeof(Vec4) * kProbeVectors);
}
} // namespace

// 0x8238F7B8. Unpacks a probe's normalised shorts.
void LightProbe_Unpack(Vec4* out, const int16_t* packed)
{
    constexpr float kScale = 2.0f / 32767.0f;
    float values[kProbeShorts];
    for (int32_t i = 0; i < kProbeShorts; ++i)
        values[i] = static_cast<float>(packed[i]) * kScale;
    std::memcpy(out, values, sizeof(values));
}

// 0x82218E98
void LightProbes_GetLighting(LightProbes* probes, const Matrix44* transform, float* red, float* green,
                           float* blue, int32_t lights, int32_t scaleIndex)
{
    const Vec4 position = transform->r[3];
    LightProbes_BlendAtPosition(probes, &position, red, green, blue, scaleIndex);
    if (!lights)
        return;
    const WorldEnvironmentLightBoxes* const entries = g_environmentConstants.lightBoxes;
    if (!entries)
        return;
    WorldEnvironment* const environment = entries->environment;
    const auto count = static_cast<int32_t>(entries->pairCount);
    for (int32_t i = 0; i < count; ++i)
    {
        // Pairs, whose second is a slot of the boxes.
        const auto* const pair = reinterpret_cast<const int32_t*>(Caff_Pointer(entries->pairs)) + 2 * i;
        WorldEnvironment_AddLightAtTransform(environment, entries->boxes->boxes[pair[1]].userValues[3], transform, red, green,
                                     blue);
    }
}

// 0x82218F80. Blends the four probes round the position, or takes the one nearest in height where they're too far
// apart; the light fades to another record's above the ground and below water.
void LightProbes_BlendAtPosition(LightProbes* probes, const Vec4* position, float* red, float* green, float* blue,
                           int32_t scaleIndex)
{
    constexpr float kMostStep = 20.0f;
    constexpr float kGridEdge = 1.01f;
    constexpr float kFadeStart = 5.0f;
    constexpr float kFadeScale = 0.06666667f;
    const uint8_t* const entries = probes->probes;
    if (!probes->isOn || probes->usesWorldLight ||!entries || probes->regionCount <= 0)
    {
        std::memcpy(red, g_environmentConstants.ambientRed, sizeof(float) * kColourWords);
        std::memcpy(green, g_environmentConstants.ambientGreen, sizeof(float) * kColourWords);
        std::memcpy(blue, g_environmentConstants.ambientBlue, sizeof(float) * kColourWords);
        return;
    }

    const auto* const regions = reinterpret_cast<const ProbeRegion*>(probes->regions);
    int32_t index = probes->regionCount - 1;
    while (index > 0 && !Aabb_ContainsPointMinMax(&position->x, &regions[index].low.x, &regions[index].high.x))
        --index;
    const ProbeRegion& region = regions[index];
    const float scale = 1.0f / region.cellSize;
    const float x = std::min(std::max((position->x - region.low.x) * scale, 0.0f),
                             static_cast<float>(region.columns) - kGridEdge);
    const float z = std::min(std::max((position->z - region.low.z) * scale, 0.0f),
                             static_cast<float>(region.rows) - kGridEdge);
    const int32_t column = static_cast<int32_t>(x);
    const int32_t row = static_cast<int32_t>(z);
    const float alongX = x - static_cast<float>(column);
    const float alongZ = z - static_cast<float>(row);
    const int32_t first = region.columns * row + region.firstProbe + column;
    const int32_t corners[4] = {first, first + 1, first + region.columns, first + region.columns + 1};
    const auto* const heights = reinterpret_cast<const float*>(probes->heights);
    const float height[4] = {heights[corners[0]], heights[corners[1]], heights[corners[2]], heights[corners[3]]};
    const auto unpack = [&](int32_t corner, Vec4* out) {
        LightProbe_Unpack(
            out, reinterpret_cast<const int16_t*>(entries) + kProbeShorts * probes->probeIndices[corners[corner]]);
    };

    Vec4 result[kProbeVectors];
    float ground;
    if (std::fabs(height[0] - height[1]) >= kMostStep || std::fabs(height[0] - height[2]) >= kMostStep ||
        std::fabs(height[1] - height[3]) >= kMostStep)
    {
        int32_t nearest = 0;
        for (int32_t i = 1; i < 4; ++i)
        {
            if (std::fabs(position->y - height[i]) < std::fabs(position->y - height[nearest]))
                nearest = i;
        }
        unpack(nearest, result);
        ground = height[nearest];
    }
    else
    {
        Vec4 a[kProbeVectors];
        Vec4 b[kProbeVectors];
        Vec4 front[kProbeVectors];
        Vec4 behind[kProbeVectors];
        unpack(0, a);
        unpack(1, b);
        LerpProbe(a, b, alongX, front);
        unpack(2, a);
        unpack(3, b);
        LerpProbe(a, b, alongX, behind);
        LerpProbe(front, behind, alongZ, result);
        const float frontHeight = (height[1] - height[0]) * alongX + height[0];
        const float behindHeight = (height[3] - height[2]) * alongX + height[2];
        ground = (behindHeight - frontHeight) * alongZ + frontHeight;
    }

    const float strength = probes->strengths[scaleIndex == 0 ? 0 : scaleIndex == 1 ? 1 : 2];
    if (strength < 1.0f)
    {
        Vec4 base[kProbeVectors];
        LoadVectors(base, probes);
        LerpProbe(base, result, strength, result);
    }

    float weight = 1.0f - std::clamp((position->y - ground - kFadeStart) * kFadeScale, 0.0f, 1.0f);
    LevelWater* const water = probes->world->water;
    float surface = 0.0f;
    if (water && LevelWater_GetHeight(water, &position->x, &surface, nullptr, 1))
        weight *= 1.0f - std::clamp(surface - ground, 0.0f, 1.0f);
    if (weight < 1.0f)
    {
        Vec4 base[kProbeVectors];
        LoadVectors(base, probes->upperBaseLight);
        LerpProbe(base, result, weight, result);
    }

    const auto* const out = reinterpret_cast<const uint8_t*>(result);
    std::memcpy(red, out, kColourSize);
    std::memcpy(green, out + kColourSize, kColourSize);
    std::memcpy(blue, out + 2 * kColourSize, kColourSize);
}

// 0x82377A48. Adds the light the handle names as a directional one, from a metre above the transform.
void WorldEnvironment_AddLightAtTransform(WorldEnvironment* environment, uint32_t handle, const Matrix44* transform, float* red,
                                  float* green, float* blue)
{
    constexpr float kShortest = 0.0000099999997f;
    constexpr float kConeInner = 0.80000001f;
    constexpr uint32_t kOrder = 4;
    const WorldEnvironmentLight& light = environment->lights[environment->lightOfHandle[handle]];
    const Vec4& position = transform->r[3];
    const Vec4 offset{position.x - light.position.x, position.y + 1.0f - light.position.y, position.z - light.position.z,
                      0.0f};
    const float length =
        std::max(std::sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z), kShortest);
    const float inverse = 1.0f / length;
    const Vec4 direction{offset.x * inverse, offset.y * inverse, offset.z * inverse, 0.0f};
    float strength = std::clamp((light.radius - length) / (light.radius - light.innerRadius), 0.0f, 1.0f);
    if (light.coneCosine > 0.0f)
    {
        const float facing =
            light.direction.x * direction.x + light.direction.y * direction.y + light.direction.z * direction.z;
        strength *= Math_Remap(facing, light.coneCosine * kConeInner, light.coneCosine, 0.0f, 1.0f);
    }
    if (strength <= 0.0f)
        return;
    float added[3][kColourWords] = {};
    D3DXSHEvalDirectionalLight(kOrder, &direction, light.color.x * strength, light.color.y * strength,
                                 light.color.z * strength, added[0], added[1], added[2]);
    for (size_t i = 0; i < kColourWords; ++i)
    {
        red[i] += added[0][i];
        green[i] += added[1][i];
        blue[i] += added[2][i];
    }
}
