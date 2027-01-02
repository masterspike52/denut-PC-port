#include "game/gpu_particles.h"

#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>

#include "core/asset_key.h"
#include "core/caff.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/asset_handlers.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/engine.h"
#include "game/entity_math.h"
#include "game/global_shaders.h"
#include "game/graphics_quality.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/post_process.h"
#include "game/random_points.h"
#include "game/replay_recorder.h"
#include "game/vertex_word.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

namespace
{
constexpr uint32_t kPointList = 1;
constexpr uint32_t kQuadList = 13;
constexpr uint32_t kLockFlags = 0x3000000;
constexpr uint32_t kMaxVertices = 250000;
constexpr int32_t kOutOfMemory = static_cast<int32_t>(0x8007000E);
constexpr float kNoPrev = -1.0f;
constexpr float kBigValue = 999999.0f;
constexpr float kMaxFadeBase = 0.999f;
constexpr float kRangeScale = 5.1f;
constexpr float kAngleScale = 13.475118f; // 127 over 3 pi
constexpr float kGravity = -0.981f;
constexpr float kTwoPi = 6.2831855f;
constexpr float kByteScale = 0.0039215689f;
constexpr uint64_t kVertexConstants192To195 = 0x8000;
constexpr uint64_t kVertexConstants192To199 = 0xC000;
constexpr uint64_t kVertexConstants192To215 = 0xFC00;
constexpr uint64_t kPixelConstants4To7 = 1ull << 62;
constexpr uint64_t kPixelConstants8To11 = 1ull << 61;
constexpr uint64_t kPixelConstants192To195 = 0x8000;
constexpr uint64_t kPixelConstants196To199 = 0x4000;
constexpr Vec4 kAxisZ = {0.0f, 0.0f, 1.0f, 0.0f}; // unk_82DA2890

constexpr D3DVertexElement kEnd = {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0}; // D3DDECL_END

constexpr D3DVertexElement kPosVelAccelElements[] = {
    {0, 0, 0x1A23A6, 0, 0, 0, 0}, {0, 0x10, 0x1A2360, 0, 5, 0, 0}, {0, 0x18, 0x1A2360, 0, 5, 1, 0},
    {0, 0x20, 0x2C23A5, 0, 5, 2, 0}, kEnd,
}; // unk_82D9AB30
constexpr D3DVertexElement kThetaElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},    {0, 0xC, 0x1A2286, 0, 5, 0, 0},  {0, 0x10, 0x1A2360, 0, 5, 1, 0},
    {0, 0x18, 0x2C235F, 0, 5, 2, 0}, {0, 0x1C, 0x2C83A4, 0, 5, 3, 0}, kEnd,
}; // unk_82D9AB90
constexpr D3DVertexElement kThetaColouredElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},     {0, 0xC, 0x1A2286, 0, 5, 0, 0},  {0, 0x10, 0x1A2360, 0, 5, 1, 0},
    {0, 0x18, 0x182886, 0, 0xA, 0, 0}, {0, 0x1C, 0x2C83A4, 0, 5, 2, 0}, kEnd,
}; // unk_82D9ABD8
constexpr D3DVertexElement kRingElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},     {0, 0xC, 0x1A2286, 0, 5, 0, 0},  {0, 0x10, 0x1A2360, 0, 5, 1, 0},
    {0, 0x18, 0x182886, 0, 0xA, 0, 0}, {0, 0x1C, 0x2C83A4, 0, 5, 2, 0}, {0, 0x20, 0x2A2191, 0, 3, 0, 0},
    {0, 0x24, 0x2C235F, 0, 5, 3, 0},  kEnd,
}; // unk_82D9AC20
// unk_82D9AC80, unk_82D9ACE0 and unk_82D9AD40 are three copies of it.
constexpr D3DVertexElement kGenerationElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},    {0, 0xC, 0x2A23B9, 0, 0, 1, 0},  {0, 0x18, 0x2A23B9, 0, 3, 0, 0},
    {0, 0x24, 0x2A23B9, 0, 6, 0, 0}, {0, 0x30, 0x2A23B9, 0, 7, 0, 0}, {0, 0x3C, 0x2A23B9, 0, 5, 0, 0},
    {0, 0x48, 0x1A23A6, 0, 5, 1, 0}, kEnd,
};
constexpr D3DVertexElement kIndependentElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},     {0, 0xC, 0x1A2360, 0, 5, 0, 0},  {0, 0x14, 0x1A2360, 0, 5, 1, 0},
    {0, 0x1C, 0x182886, 0, 0xA, 0, 0}, {0, 0x20, 0x2C23A5, 0, 5, 2, 0}, {0, 0x28, 0x1A2360, 0, 5, 3, 0},
    {0, 0x30, 0x1A2360, 0, 5, 4, 0},  kEnd,
}; // unk_82D9B138

struct VertexShaderDef
{
    const char* name;
    const D3DVertexElement* elements;
    uint32_t stride;
};

constexpr VertexShaderDef kVertexShaders[31] = {
    {"gpuParticlePVAGenerationVertexShader", kGenerationElements, 0x58},
    {"gpuParticleThetaGenerationVertexShader", kGenerationElements, 0x58},
    {"gpuParticleThetaColouredGenerationVertexShader", kGenerationElements, 0x58},
    {"gpuParticleVertexShaderPosVelAccel", kPosVelAccelElements, 0x28},
    {"gpuParticleVertexShaderTheta", kThetaElements, 0x20},
    {"gpuParticleVertexShaderThetaColoured", kThetaColouredElements, 0x20},
    {"gpuParticleVertexShaderThetaColouredRing", kRingElements, 0x28},
    {"gpuParticleVertexShaderPosVelAccelSoftEdged", kPosVelAccelElements, 0x28},
    {"gpuParticleVertexShaderThetaSoftEdged", kThetaElements, 0x20},
    {"gpuParticleVertexShaderThetaColouredSoftEdged", kThetaColouredElements, 0x20},
    {"gpuParticleVertexShaderThetaColouredRingSoftEdged", kRingElements, 0x28},
    {"gpuParticleVertexShaderFourFrameTheta", kThetaElements, 0x20},
    {"gpuParticleVertexShaderFourFrameThetaColoured", kThetaColouredElements, 0x20},
    {"gpuParticleVertexShaderFourFrameThetaColouredRing", kRingElements, 0x28},
    {"gpuParticleVertexShaderFourFrameThetaSoftEdged", kThetaElements, 0x20},
    {"gpuParticleVertexShaderFourFrameThetaColouredSoftEdged", kThetaColouredElements, 0x20},
    {"gpuParticleVertexShaderFourFrameThetaColouredRingSoftEdged", kRingElements, 0x28},
    {"gpuParticleVertexShaderThetaColouredWobble", kThetaColouredElements, 0x20},
    {"gpuParticleVertexShaderThetaColouredSoftEdgedWobble", kThetaColouredElements, 0x20},
    {"gpuParticleVertexShaderPosVelAccelShadowed", kPosVelAccelElements, 0x28},
    {"gpuParticleVertexShaderThetaShadowed", kThetaElements, 0x20},
    {"gpuParticleVertexShaderThetaColouredShadowed", kThetaColouredElements, 0x20},
    {"gpuParticleVertexShaderThetaColouredRingShadowed", kRingElements, 0x28},
    {"gpuParticleVertexShaderPosVelAccelSoftEdgedShadowed", kPosVelAccelElements, 0x28},
    {"gpuParticleVertexShaderThetaSoftEdgedShadowed", kThetaElements, 0x20},
    {"gpuParticleVertexShaderThetaColouredSoftEdgedShadowed", kThetaColouredElements, 0x20},
    {"gpuParticleVertexShaderThetaColouredRingSoftEdgedShadowed", kRingElements, 0x28},
    {"gpuParticleVertexShaderPerturbation", kPosVelAccelElements, 0x28},
    {"gpuParticleVertexShaderPerturbation", kThetaElements, 0x20},
    {"gpuParticleVertexShaderPerturbation", kThetaColouredElements, 0x20},
    {"gpuParticleVertexShaderPerturbation", kRingElements, 0x28},
};

constexpr const char* kPixelShaders[18] = {
    "gpuParticleGenerationPixelShader",
    "gpuParticlePixelShaderPosVelAccel",
    "gpuParticlePixelShaderTheta",
    "gpuParticlePixelShaderThetaColoured",
    "gpuParticlePixelShaderPosVelAccelSoftEdged",
    "gpuParticlePixelShaderThetaSoftEdged",
    "gpuParticlePixelShaderThetaColouredSoftEdged",
    "gpuParticlePixelShaderFourFrameTheta",
    "gpuParticlePixelShaderFourFrameThetaColoured",
    "gpuParticlePixelShaderFourFrameThetaSoftEdged",
    "gpuParticlePixelShaderFourFrameThetaColouredSoftEdged",
    "gpuParticlePixelShaderFourFrameNormalMappedSoftEdgedTheta",
    "gpuParticlePixelShaderNormalMapped",
    "gpuParticlePixelShaderNormalMappedSoftEdged",
    "gpuParticlePixelShaderNormalMappedSoftEdgedTheta",
    "gpuParticlePixelShaderNormalMappedSoftEdgedShadowed",
    "gpuParticlePixelShaderPerturbation",
    "gpuParticlePixelShaderPerturbationHighlight",
};

// The buffer kinds' vertices.
struct PosVelAccelVertex
{
    float position[3];        // 0x00, the position
    float size;               // 0x0C
    uint32_t packedMotion[4]; // 0x10, halves: the velocity, unk, the acceleration, unk
    float birthTime;          // 0x20, its birth
    float deathTime;          // 0x24, its death
};
static_assert(sizeof(PosVelAccelVertex) == 40);

struct ThetaVertex
{
    float position[3];         // 0x00
    uint32_t packedAngleSizes; // 0x0C, bytes: the angle, then three the emitter gives
    uint32_t packedMotion[3];  // 0x10, halves: the velocity, the life and two more
    float birthTime;           // 0x1C, its birth
};
static_assert(sizeof(ThetaVertex) == 32);

struct ThetaColouredVertex
{
    float position[3];         // 0x00
    uint32_t packedAngleSizes; // 0x0C, bytes, as ThetaVertex's
    uint32_t packedMotion[2];  // 0x10, halves: the velocity and the life
    uint32_t colour;           // 0x18, the colour
    float birthTime;           // 0x1C
};
static_assert(sizeof(ThetaColouredVertex) == 32);

struct RingVertex
{
    ThetaColouredVertex thetaVertex; // 0x00
    uint32_t packedAxis;             // 0x20, the axis packed 11:11:10
    uint32_t packedAxisMotion[1];    // 0x24, two halves
};
static_assert(sizeof(RingVertex) == 40);

struct IndependentVertex
{
    float position[3];          // 0x00, the position
    uint32_t packedVelocity[2]; // 0x0C, halves: the velocity and the gravity
    uint32_t packedCorner[2];   // 0x14, halves: the corner
    uint32_t colour;            // 0x1C, the colour
    float birthTime;            // 0x20, its birth
    float life;                 // 0x24, its life
    uint32_t packedSpin[4];     // 0x28, halves: the turn and the spin's axis and speed
};
static_assert(sizeof(IndependentVertex) == 56);

D3DDevice* Device()
{
    return g_device;
}

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

float RandomRange(float low, float high)
{
    return (high - low) * RandomUnit() + low;
}

float RandomSpread(float spread)
{
    return RandomRange(-spread, spread);
}

float RandomSigned()
{
    return RandomUnit() * 2.0f - 1.0f;
}

float HalfToFloat(uint16_t half)
{
    const uint32_t sign = (half & 0x8000u) << 16;
    const uint32_t exponent = (half >> 10) & 0x1F;
    const uint32_t mantissa = half & 0x3FF;
    if (exponent == 0)
    {
        const float value = std::ldexp(static_cast<float>(mantissa), -24);
        return sign ? -value : value;
    }
    return std::bit_cast<float>(sign | ((exponent + 112) << 23) | (mantissa << 13));
}

// A theta vertex's death, its half life plus its birth rounded through a half as the Xbox does.
float ThetaDeath(uint16_t life, float birth)
{
    const float death = HalfToFloat(life) + birth;
    uint16_t rounded;
    D3DXFloat32To16Array(&rounded, &death, 1);
    return HalfToFloat(rounded);
}

uint8_t RangeByte(float value)
{
    return value <= 255.0f ? static_cast<uint8_t>(static_cast<int64_t>(value)) : 0xFF;
}

uint8_t AngleByte(float angle)
{
    const float value = angle * kAngleScale + 127.0f;
    if (value > 255.0f)
        return 0xFF;
    if (value >= 0.0f)
        return static_cast<uint8_t>(static_cast<int64_t>(value));
    return 0;
}

void AdvanceRing(GpuParticleBuffer* buffer)
{
    if (++buffer->nextVertex == buffer->vertexCount)
        buffer->nextVertex = 0;
}

// The XMLoadColor of a 0xRRGGBBAA colour.
Vec4 LoadColor(uint32_t color)
{
    return {static_cast<float>(color >> 24) / 255.0f, static_cast<float>((color >> 16) & 0xFF) / 255.0f,
            static_cast<float>((color >> 8) & 0xFF) / 255.0f, static_cast<float>(color & 0xFF) / 255.0f};
}

uint32_t ArgbToRgba(uint32_t color)
{
    return (color << 8) | (color >> 24);
}

void PutConstant(float* out, const Vec4& v, D3DDevice* device, uint64_t dirty)
{
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
    out[3] = v.w;
    device->dirtyPixelConstants |= dirty;
}

void SetFetchBits(D3DDevice* device, uint32_t sampler, uint32_t shift, uint32_t value)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~(7u << shift)) | ((value & 7) << shift);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

void SetDepthWrite(D3DDevice* device, uint32_t bit)
{
    device->depthStencil = (device->depthStencil & ~4u) | ((bit & 1) << 2);
    device->dirtyStates |= 0x800;
}

void SetCullMode(D3DDevice* device, uint32_t value)
{
    device->rasterMode = (device->rasterMode & ~7u) | (value & 7);
    device->dirtyStates |= 0x40;
}

// colourWriteMasks's low nibble follows colourWriteMask only while a render target is set.
void SetColourWriteEnable(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | ((device->renderTarget ? value : 0) & 0xF);
    device->dirtyStates |= 1ull << 37;
}

void SetAlphaTestEnabled(D3DDevice* device, uint32_t bit)
{
    device->alphaTest = (device->alphaTest & ~8u) | ((bit & 1) << 3);
    device->dirtyStates |= 0x40200;
}

void SetAlphaRef(D3DDevice* device, float ref)
{
    device->alphaReference = ref;
    device->dirtyStates |= 0x8000000;
}

void SetPointScale(D3DDevice* device, float x, float y)
{
    device->pointScaleX = x;
    device->dirtyMiscStates |= 0x80000000;
    device->pointScaleY = y;
    device->dirtyMiscStates |= 1ull << 33;
}

void PutColumn(float* out, const Matrix44& m, int column)
{
    const float* f = &m.r[0].x;
    for (int row = 0; row < 4; ++row)
        out[row] = f[row * 4 + column];
}

// The texture's middle frame.
D3DTexture* MiddleFrame(const TextureAsset* texture)
{
    const uint8_t frames = static_cast<uint8_t>(TextureAsset_GetFrameCount(texture));
    D3DTexture* first;
    TextureResource_D3DTexture(texture, &first);
    return first + (frames >> 1);
}

void* LockVertices(D3DVertexBuffer* buffer)
{
    const uint32_t base = Caff_Address(buffer->data);
    return D3DResource_Lock(buffer, 10, 0, base, 0, base, buffer->size, 0, kLockFlags);
}

void UnlockVertices(D3DVertexBuffer* buffer)
{
    D3DResource_Unlock(buffer, Caff_Address(buffer->data), 0);
}

void DrawRanges(D3DDevice* device, const GpuParticleBuffer* buffer)
{
    if (buffer->firstRangeCount)
        D3DDevice_DrawVertices(device, kPointList, buffer->firstRangeStart, buffer->firstRangeCount);
    if (buffer->secondRangeCount)
        D3DDevice_DrawVertices(device, kPointList, buffer->secondRangeStart, buffer->secondRangeCount);
}

constexpr uint32_t kMaxAssetParticles = 500;
constexpr uint32_t kMaxAssetBytes = 0x400000; // 0x80000 and 0x60000 on the Xbox; effects past this don't show
constexpr uint32_t kTrimAssetBytes = 0x300000;
constexpr float kAxisEpsilon = 0.0001f;
constexpr float kQuiet = 0.01f; // the least strength an effect sounds at

constexpr D3DVertexElement kAssetElements[] = {
    {0, 0, 0x1A23A6, 0, 0, 0, 0},    {0, 0x10, 0x182886, 0, 0xA, 0, 0}, {0, 0x14, 0x1A2360, 0, 5, 0, 0},
    {0, 0x1C, 0x1A2360, 0, 5, 4, 0}, {0, 0x24, 0x1A2360, 0, 5, 1, 0},  {0, 0x2C, 0x1A2360, 0, 5, 2, 0},
    {0, 0x34, 0x1A2360, 0, 5, 3, 0}, kEnd,
}; // word_82D9B198
constexpr D3DVertexElement kScreenColourElements[] = {
    {0, 0, 0x2A23B9, 0, 0, 0, 0},
    kEnd,
}; // word_82D9B1F8

// A GpuParticleAsset's vertex; each quad's four share all but the corner.
struct AssetVertex
{
    float position[3];        // 0x00, the position
    float birthTime;          // 0x0C, its birth
    uint32_t colour;          // 0x10, the colour
    uint32_t packedCorner[3]; // 0x14, halves: the corner
    uint32_t packedMotion[7]; // 0x20, halves: the fade, the velocity, the life, the turn and the spin
};
static_assert(sizeof(AssetVertex) == 60);

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

// Sideways of the axis, flat, and up from both; (1, 0, 0) and (0, 0, -1) for an upright axis.
void Basis(const Vec4& axis, Vec4* side, Vec4* up)
{
    *side = Vec4{-axis.z, 0.0f, axis.x, 0.0f};
    if (side->x >= kAxisEpsilon || side->x <= -kAxisEpsilon || side->z >= kAxisEpsilon || side->z <= -kAxisEpsilon)
    {
        *side = Vec3_Normalize(*side);
        *up = Vec3_Normalize(Vec3_Cross(axis, *side));
    }
    else
    {
        *side = Vec4{1.0f, 0.0f, 0.0f, 0.0f};
        *up = Vec4{0.0f, 0.0f, -1.0f, 0.0f};
    }
}

void SetExportStream(uint32_t* constants, const void* data, uint32_t count, uint32_t format = 0x4B072602)
{
    constants[0] = (D3D_GpuAddress(data) >> 2) | 0x40000000;
    constants[1] = 0x4B000000;
    constants[2] = format; // the Xbox also keeps bits 0xC0F8 of an uninitialised stack word
    constants[3] = 0x4B000000 | count;
}

void ReleaseTexture(TextureAsset*& texture)
{
    if (texture)
    {
        Asset_Release(texture);
        texture = nullptr;
    }
}

// The screen colour's 16-byte export and its shaders, as kinds 0 and 3 make them.
void MakeScreenColourExport(D3DVertexBuffer*& buffer, float*& data, D3DVertexShader*& vertexShader,
                            D3DPixelShader*& pixelShader)
{
    buffer = D3DDevice_CreateVertexBuffer(16, 0, 0);
    data = static_cast<float*>(LockVertices(buffer));
    UnlockVertices(buffer);
    AssetId vertexId;
    AssetId pixelId;
    NamedAssets_Find("fxScreenColourExportVertexShader", &vertexId);
    NamedAssets_Find("fxScreenColourExportPixelShader", &pixelId);
    void* shader = Asset_Get(&vertexId, 0);
    vertexShader = D3DDevice_CreateVertexShader(shader);
    Asset_Release(shader);
    shader = Asset_Get(&pixelId, 0);
    pixelShader = D3DDevice_CreatePixelShader(shader);
    Asset_Release(shader);
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kScreenColourElements);
    const uint32_t strides[1] = {12};
    D3DVertexShader_Bind(vertexShader, declaration, strides);
    D3DResource_Release(declaration);
}

// Locks and unlocks the export once more before releasing it.
void ReleaseScreenColourExport(D3DVertexBuffer*& buffer, float*& data, D3DVertexShader*& vertexShader,
                               D3DPixelShader*& pixelShader)
{
    if (buffer)
    {
        data = static_cast<float*>(LockVertices(buffer));
        UnlockVertices(buffer);
        D3DResource_Release(buffer);
        buffer = nullptr;
        data = nullptr;
    }
    if (vertexShader)
        Resource_UnbindVertexShaderAndRelease(&vertexShader);
    if (pixelShader)
        Resource_UnbindPixelShaderAndRelease(&pixelShader);
}
} // namespace

// 0x8231F030
D3DVertexShader* ParticleSystem_GetVertexShader(ParticleSystem* system, uint32_t index)
{
    if (index > 30)
        return nullptr;
    D3DVertexShader*& slot = system->vertexShaders[index];
    if (slot)
        return slot;
    const VertexShaderDef& def = kVertexShaders[index];
    AssetId id;
    NamedAssets_Find(def.name, &id);
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(def.elements);
    const uint32_t strides[1] = {def.stride};
    void* const asset = Asset_Get(&id, 0);
    slot = D3DDevice_CreateVertexShader(asset);
    Asset_Release(asset);
    if (slot)
        D3DVertexShader_Bind(slot, declaration, strides);
    D3DResource_Release(declaration);
    return slot;
}

// 0x8231F2F0
D3DPixelShader* ParticleSystem_GetPixelShader(ParticleSystem* system, uint32_t index)
{
    if (index > 17)
        return nullptr;
    D3DPixelShader*& slot = system->pixelShaders[index];
    if (slot)
        return slot;
    AssetId id;
    NamedAssets_Find(kPixelShaders[index], &id);
    void* const asset = Asset_Get(&id, 0);
    slot = D3DDevice_CreatePixelShader(asset);
    Asset_Release(asset);
    return slot;
}

// 0x8231FB38. The draw shaders follow the kind, isFourFrame, isSoftEdged, isShadowed and wobbles; kinds 0 and 1 then
// the blend.
GpuParticleBuffer* GpuParticleBuffer_Create(ParticleSystem* system, uint32_t kind, int32_t shadingMode, int32_t isSoftEdged,
                                            int32_t isFourFrame, int32_t isShareable, uint32_t count, uint32_t undrawnCount,
                                            float pointSize, int32_t ignoresLight, int32_t isShadowed, float dragBase, float endAlpha,
                                            float fadeInEnd, float fadeOutStart, int32_t skipsAxisDrag, int32_t flickers, float flickersPerSecond,
                                            float gravity, float softEdgeDistance, float framesPerSecond, int32_t turnsAlongVelocity, int32_t wobbles,
                                            float wobbleFirstA, float wobbleFirstB, float wobbleFirstC, float wobbleFirstD, float wobbleSecondA,
                                            float wobbleSecondB, float wobbleSecondC, float wobbleSecondD, int32_t hasRamp, int32_t rampsBeforeSplit,
                                            float rampSplit)
{
    auto* const buffer = static_cast<GpuParticleBuffer*>(Mem_AllocZeroed(sizeof(GpuParticleBuffer)));
    if (!buffer)
        return nullptr;
    buffer->isShareable = isShareable;
    buffer->softEdgeDistance = softEdgeDistance;
    buffer->isSoftEdged = isSoftEdged;
    buffer->halfPointSize = pointSize * 0.5f;
    buffer->isFourFrame = isFourFrame;
    buffer->framesPerSecond = framesPerSecond;
    buffer->ignoresLight = ignoresLight;
    buffer->dragBase = dragBase;
    buffer->isShadowed = isShadowed;
    buffer->wobbleFirstA = wobbleFirstA;
    buffer->skipsAxisDrag = skipsAxisDrag;
    buffer->wobbleFirstB = wobbleFirstB;
    buffer->turnsAlongVelocity = turnsAlongVelocity;
    buffer->wobbleFirstC = wobbleFirstC;
    buffer->wobbles = wobbles;
    buffer->wobbleFirstD = wobbleFirstD;
    buffer->flickers = flickers;
    buffer->wobbleSecondA = wobbleSecondA;
    buffer->hasRamp = hasRamp;
    buffer->wobbleSecondB = wobbleSecondB;
    buffer->rampsBeforeSplit = rampsBeforeSplit;
    buffer->wobbleSecondC = wobbleSecondC;
    buffer->undrawnCount = undrawnCount;
    buffer->wobbleSecondD = wobbleSecondD;
    buffer->flickersPerSecond = flickersPerSecond;
    buffer->rampSplit = rampSplit;
    buffer->gravity = gravity;
    buffer->vertexCount = count + undrawnCount > kMaxVertices ? kMaxVertices : count + undrawnCount;
    buffer->vertexKind = kind;

    int32_t result;
    if (kind <= 2)
    {
        const uint32_t stride = kind == 0 ? sizeof(PosVelAccelVertex) : sizeof(ThetaVertex);
        buffer->vertexBuffer = D3DDevice_CreateVertexBuffer((stride * buffer->vertexCount + 15) & ~15u, 0, 0);
        result = buffer->vertexBuffer ? 0 : kOutOfMemory;
        buffer->queuedRecords = static_cast<GpuParticleRecord*>(Mem_Alloc(sizeof(GpuParticleRecord) * undrawnCount));
    }
    else if (kind == 3)
    {
        buffer->vertexBuffer = D3DDevice_CreateVertexBuffer((sizeof(RingVertex) * buffer->vertexCount + 15) & ~15u, 0, 0);
        buffer->queuedRecords = nullptr;
        result = buffer->vertexBuffer ? 0 : kOutOfMemory;
    }
    else
    {
        Mem_Free(buffer);
        return nullptr;
    }
    buffer->maxQueuedCount = undrawnCount;
    buffer->queuedCount = 0;
    buffer->queuedEmitterCount = 0;
    if (result < 0)
    {
        if (buffer->queuedRecords)
        {
            Mem_Free(buffer->queuedRecords);
            buffer->queuedRecords = nullptr;
        }
        Mem_Free(buffer);
        return nullptr;
    }
    if (!buffer->queuedRecords && kind != 3)
    {
        if (buffer->vertexBuffer)
        {
            D3DResource_Release(buffer->vertexBuffer);
            buffer->vertexBuffer = nullptr;
        }
        Mem_Free(buffer);
        return nullptr;
    }

    buffer->vertices = static_cast<uint8_t*>(LockVertices(buffer->vertexBuffer));
    const uint32_t stride = kind != 0 && kind <= 2 ? sizeof(ThetaVertex) : sizeof(PosVelAccelVertex);
    std::memset(buffer->vertices, 0, stride * buffer->vertexCount);
    UnlockVertices(buffer->vertexBuffer);
    buffer->shadingMode = shadingMode;

    int32_t pixel = -1; // the pixel shader once the blend has had its say
    if (!isFourFrame)
    {
        uint32_t vertex;
        uint32_t firstPixel = 0;
        if (isSoftEdged)
        {
            if (kind == 0)
                vertex = isShadowed ? 23 : 7, firstPixel = 4;
            else if (kind == 1)
                vertex = isShadowed ? 24 : 8, firstPixel = 5;
            else
            {
                if (isShadowed)
                    vertex = kind < 3 ? 25 : 26;
                else
                    vertex = kind < 3 ? (buffer->wobbles ? 18 : 9) : 10;
                pixel = 6;
            }
        }
        else
        {
            if (kind == 0)
                vertex = isShadowed ? 19 : 3, firstPixel = 1;
            else if (kind == 1)
                vertex = isShadowed ? 20 : 4, firstPixel = 2;
            else
            {
                if (isShadowed)
                    vertex = kind < 3 ? 21 : 22;
                else
                    vertex = kind < 3 ? (buffer->wobbles ? 17 : 5) : 6;
                pixel = 3;
            }
        }
        buffer->vertexShader = ParticleSystem_GetVertexShader(system, vertex);
        if (pixel < 0)
            buffer->pixelShader = ParticleSystem_GetPixelShader(system, firstPixel);
    }
    else if (isSoftEdged)
    {
        if (kind >= 2)
        {
            buffer->vertexShader = ParticleSystem_GetVertexShader(system, kind < 3 ? 15 : 16);
            pixel = 10;
        }
        else
        {
            buffer->vertexShader = ParticleSystem_GetVertexShader(system, 14);
            buffer->pixelShader = ParticleSystem_GetPixelShader(system, 9);
        }
    }
    else if (kind >= 2)
    {
        buffer->vertexShader = ParticleSystem_GetVertexShader(system, kind < 3 ? 12 : 13);
        pixel = 8;
    }
    else
    {
        buffer->vertexShader = ParticleSystem_GetVertexShader(system, 11);
        buffer->pixelShader = ParticleSystem_GetPixelShader(system, 7);
    }

    // Only kinds 0 and 1 reach the blend's shaders.
    if (pixel < 0)
    {
        switch (shadingMode)
        {
        case 1:
            if (!isSoftEdged)
            {
                if (!isFourFrame && !kind)
                    pixel = 12;
            }
            else if (kind)
                pixel = isFourFrame ? 11 : 14;
            else if (!isFourFrame)
                pixel = isShadowed ? 15 : 13;
            break;
        case 2:
            buffer->vertexShader = ParticleSystem_GetVertexShader(system, kind ? 28 : 27);
            pixel = 16;
            break;
        case 3:
            buffer->vertexShader = ParticleSystem_GetVertexShader(system, kind ? 28 : 27);
            pixel = 17;
            break;
        default:
            break;
        }
    }
    if (pixel >= 0)
        buffer->pixelShader = ParticleSystem_GetPixelShader(system, static_cast<uint32_t>(pixel));

    const uint32_t generation = kind == 1 ? 1 : kind == 2 ? 2 : 0;
    buffer->generationVertexShader = ParticleSystem_GetVertexShader(system, generation);
    buffer->generationPixelShader = ParticleSystem_GetPixelShader(system, 0);
    buffer->endAlpha = endAlpha;
    buffer->fadeInEnd = fadeInEnd;
    buffer->fadeOutStart = fadeOutStart;
    buffer->textureAsset = nullptr;
    buffer->colour = 0xFFFFFFFF;
    buffer->texture = nullptr;
    buffer->drawnThisFrame = 0;
    buffer->nextVertex = 0;
    buffer->unk64 = 2.0f;
    buffer->unk6C = 2.0f;
    buffer->unk60 = 1.0f;
    buffer->unk68 = 1.0f;
    buffer->unk70 = 3.0f;
    buffer->unk74 = 5.0f;
    buffer->unk78 = 1.0f;
    buffer->lightColour = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
    buffer->highlightPower = 1.0f;
    buffer->perturbationScale = 0.0f;
    buffer->highlightColour = 255;
    buffer->blendFactorAlpha = 0.0f;
    buffer->blendMode = 0;
    buffer->isStopped = 0;
    buffer->secondLightColour = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    return buffer;
}

// 0x823202C0. Locks and unlocks the vertices once more before releasing them.
void GpuParticleBuffer_Destroy(GpuParticleBuffer* buffer)
{
    if (buffer->textureAsset)
    {
        Asset_Release(buffer->textureAsset);
        buffer->textureAsset = nullptr;
        buffer->texture = nullptr;
    }
    if (buffer->secondTextureAsset)
    {
        Asset_Release(buffer->secondTextureAsset);
        buffer->secondTextureAsset = nullptr;
        buffer->secondTexture = nullptr;
    }
    buffer->pixelShader = nullptr;
    buffer->vertexShader = nullptr;
    if (buffer->vertexBuffer)
    {
        buffer->vertices = static_cast<uint8_t*>(LockVertices(buffer->vertexBuffer));
        UnlockVertices(buffer->vertexBuffer);
        D3DResource_Release(buffer->vertexBuffer);
        buffer->vertexBuffer = nullptr;
        buffer->vertices = nullptr;
    }
    buffer->vertices = nullptr;
    if (buffer->queuedRecords)
    {
        Mem_Free(buffer->queuedRecords);
        buffer->queuedRecords = nullptr;
    }
    buffer->queuedCount = 0;
    buffer->queuedEmitterCount = 0;
    buffer->generationVertexShader = nullptr;
    buffer->generationPixelShader = nullptr;
    Mem_Free(buffer);
}

// 0x823210C8. Remakes the vertices and records World_OnLeaving released, cleared, and lets the buffer run again.
// The Xbox makes kind 3's vertices then releases them at once for want of records, leaving it stopped.
void GpuParticleBuffer_Restart(GpuParticleBuffer* buffer)
{
    if (!buffer->isStopped)
        return;
    const uint32_t stride = buffer->vertexKind != 0 && buffer->vertexKind <= 2 ? sizeof(ThetaVertex) : sizeof(PosVelAccelVertex);
    if (buffer->vertexKind > 3)
        return;
    buffer->vertexBuffer = D3DDevice_CreateVertexBuffer(stride * buffer->vertexCount, 0, 0);
    if (!buffer->vertexBuffer)
        return;
    buffer->queuedRecords = buffer->vertexKind == 3
                         ? nullptr
                         : static_cast<GpuParticleRecord*>(Mem_Alloc(sizeof(GpuParticleRecord) * buffer->undrawnCount));
    if (!buffer->queuedRecords)
    {
        D3DResource_Release(buffer->vertexBuffer);
        buffer->vertexBuffer = nullptr;
        return;
    }
    buffer->vertices = static_cast<uint8_t*>(LockVertices(buffer->vertexBuffer));
    std::memset(buffer->vertices, 0, stride * buffer->vertexCount);
    UnlockVertices(buffer->vertexBuffer);
    buffer->isStopped = 0;
}

// 0x823203C0
void GpuParticleBuffer_SetTextures(GpuParticleBuffer* buffer, const AssetId* texture, const AssetId* texture2)
{
    if (buffer->textureAsset)
        Asset_Release(buffer->textureAsset);
    buffer->textureId = *texture;
    buffer->textureAsset = static_cast<TextureAsset*>(Asset_Get(texture, 0));
    buffer->texture = MiddleFrame(buffer->textureAsset);
    if (texture2 && *texture2)
    {
        if (buffer->secondTextureAsset)
            Asset_Release(buffer->secondTextureAsset);
        buffer->secondTextureId = *texture2;
        buffer->secondTextureAsset = static_cast<TextureAsset*>(Asset_Get(texture2, 0));
        buffer->secondTexture = MiddleFrame(buffer->secondTextureAsset);
    }
}

// 0x82320498
int32_t GpuParticleBuffer_EmitPosVelAccel(GpuParticleBuffer* buffer, const Vec4* position, const Vec4* velocity,
                                          const Vec4* acceleration, float sizeMin, float sizeMax, float lifeLow,
                                          float lifeHigh, float startAlpha, float endAlpha, float time, float prev)
{
    auto* const vertices = reinterpret_cast<PosVelAccelVertex*>(buffer->vertices);
    if (prev != kNoPrev && time - prev <= vertices[buffer->nextVertex].deathTime)
        return -1;
    if (buffer->isStopped)
        return -1;
    const uint32_t index = buffer->nextVertex;
    PosVelAccelVertex& vertex = vertices[index];
    const float halves[8] = {velocity->x,     velocity->y,     velocity->z,     startAlpha,
                             acceleration->x, acceleration->y, acceleration->z, endAlpha};
    VertexFloatsToHalves(vertex.packedMotion, halves);
    vertex.position[0] = position->x;
    vertex.position[1] = position->y;
    vertex.position[2] = position->z;
    vertex.size = RandomRange(sizeMin, sizeMax);
    vertex.birthTime = time;
    vertex.deathTime = RandomRange(lifeLow, lifeHigh) + time;
    if (vertex.deathTime > buffer->lastDeathTime)
        buffer->lastDeathTime = vertex.deathTime;
    AdvanceRing(buffer);
    return static_cast<int32_t>(index);
}

// 0x82320688
int32_t GpuParticleBuffer_EmitTheta(GpuParticleBuffer* buffer, const Vec4* position, const Vec4* velocity,
                                    uint8_t randomByte, float angle, float lowA, float highA, float lowB, float highB,
                                    float lifeLow, float lifeHigh, float startAlpha, float endAlpha, float time, float prev)
{
    auto* const vertices = reinterpret_cast<ThetaVertex*>(buffer->vertices);
    if (prev != kNoPrev)
    {
        const ThetaVertex& old = vertices[buffer->nextVertex];
        if (time - prev <= ThetaDeath(VertexSecondHalf(old.packedMotion[1]), old.birthTime))
            return -1;
    }
    if (buffer->isStopped)
        return -1;
    const float life = RandomRange(lifeLow, lifeHigh);
    if (life + time > buffer->lastDeathTime)
        buffer->lastDeathTime = life + time;
    const float a = RandomRange(lowA, highA) * kRangeScale;
    const float b = RandomRange(lowB, highB) * kRangeScale;
    const uint32_t index = buffer->nextVertex;
    ThetaVertex& vertex = vertices[index];
    const float halves[6] = {velocity->x, velocity->y, velocity->z, life, startAlpha, endAlpha};
    VertexFloatsToHalves(vertex.packedMotion, halves);
    vertex.position[0] = position->x;
    vertex.position[1] = position->y;
    vertex.position[2] = position->z;
    vertex.birthTime = time;
    vertex.packedAngleSizes = VertexBytes(AngleByte(angle), randomByte, RangeByte(b), RangeByte(a));
    AdvanceRing(buffer);
    return static_cast<int32_t>(index);
}

// 0x823209B0. The alpha replaces the colour's top byte.
int32_t GpuParticleBuffer_EmitThetaColoured(GpuParticleBuffer* buffer, const Vec4* position, const Vec4* velocity,
                                            uint8_t randomByte, float angle, float lowA, float highA, float lowB,
                                            float highB, float lifeLow, float lifeHigh, float alpha, uint32_t colour,
                                            float time, float prev)
{
    auto* const vertices = reinterpret_cast<ThetaColouredVertex*>(buffer->vertices);
    if (prev != kNoPrev)
    {
        const ThetaColouredVertex& old = vertices[buffer->nextVertex];
        if (time - prev <= ThetaDeath(VertexSecondHalf(old.packedMotion[1]), old.birthTime))
            return -1;
    }
    if (buffer->isStopped)
        return -1;
    const float life = RandomRange(lifeLow, lifeHigh);
    if (life + time > buffer->lastDeathTime)
        buffer->lastDeathTime = life + time;
    const float a = RandomRange(lowA, highA) * kRangeScale;
    const float b = RandomRange(lowB, highB) * kRangeScale;
    const uint32_t index = buffer->nextVertex;
    ThetaColouredVertex& vertex = vertices[index];
    const float halves[4] = {velocity->x, velocity->y, velocity->z, life};
    VertexFloatsToHalves(vertex.packedMotion, halves);
    const uint8_t alphaByte = static_cast<uint8_t>(static_cast<int64_t>(alpha * 255.0f));
    vertex.position[0] = position->x;
    vertex.position[1] = position->y;
    vertex.position[2] = position->z;
    vertex.colour = (static_cast<uint32_t>(alphaByte) << 24) | (colour & 0xFFFFFF);
    vertex.birthTime = time;
    vertex.packedAngleSizes = VertexBytes(AngleByte(angle), randomByte, RangeByte(b), RangeByte(a));
    AdvanceRing(buffer);
    return static_cast<int32_t>(index);
}

// 0x82320CF8. As EmitThetaColoured, with the axis packed after and axisAcceleration halved.
int32_t GpuParticleBuffer_EmitThetaColouredRing(GpuParticleBuffer* buffer, const Vec4* position,
                                                const Vec4* velocity, uint8_t randomByte, float angle, float lowA,
                                                float highA, float lowB, float highB, float lifeLow, float lifeHigh,
                                                float alpha, uint32_t colour, const Vec4* axis, float axisSpeed,
                                                float axisAcceleration, float time, float prev)
{
    auto* const vertices = reinterpret_cast<RingVertex*>(buffer->vertices);
    if (prev != kNoPrev)
    {
        const ThetaColouredVertex& old = vertices[buffer->nextVertex].thetaVertex;
        if (time - prev <= ThetaDeath(VertexSecondHalf(old.packedMotion[1]), old.birthTime))
            return -1;
    }
    if (buffer->isStopped)
        return -1;
    const float extra[2] = {axisSpeed, axisAcceleration * 0.5f};
    const float life = RandomRange(lifeLow, lifeHigh);
    if (life + time > buffer->lastDeathTime)
        buffer->lastDeathTime = life + time;
    const float a = RandomRange(lowA, highA) * kRangeScale;
    const float b = RandomRange(lowB, highB) * kRangeScale;
    const uint32_t index = buffer->nextVertex;
    RingVertex& ring = vertices[index];
    ThetaColouredVertex& vertex = ring.thetaVertex;
    const float halves[4] = {velocity->x, velocity->y, velocity->z, life};
    VertexFloatsToHalves(vertex.packedMotion, halves);
    const uint8_t alphaByte = static_cast<uint8_t>(static_cast<int64_t>(alpha * 255.0f));
    vertex.position[0] = position->x;
    vertex.position[1] = position->y;
    vertex.position[2] = position->z;
    vertex.colour = (static_cast<uint32_t>(alphaByte) << 24) | (colour & 0xFFFFFF);
    vertex.birthTime = time;
    vertex.packedAngleSizes = VertexBytes(AngleByte(angle), randomByte, RangeByte(b), RangeByte(a));
    const uint32_t x = static_cast<uint32_t>(static_cast<int32_t>(axis->x * 511.0f));
    const uint32_t y = static_cast<uint32_t>(static_cast<int32_t>(axis->y * 1023.0f));
    const uint32_t z = static_cast<uint32_t>(static_cast<int32_t>(axis->z * 1023.0f));
    ring.packedAxis = (z << 21) | ((y & 0x7FF) << 10) | (x & 0x3FF);
    VertexFloatsToHalves(ring.packedAxisMotion, extra);
    AdvanceRing(buffer);
    return static_cast<int32_t>(index);
}

// 0x821F9DC8. Vertex constants 192 to 214 carry the camera, screen and fades; the blend picks the lighting or
// perturbation inputs. Draws the newest vertexCount less undrawnCount vertices, in two ranges when they wrap.
void GpuParticleBuffer_Draw(GpuParticleBuffer* buffer, float time, uint32_t viewport, bool /*tiled*/)
{
    D3DDevice* const device = Device();
    if (buffer->drawnThisFrame)
        return;
    buffer->drawnThisFrame = 1;
    if (buffer->lastDeathTime < time || buffer->isStopped)
        return;

    const ViewportView& slot = g_viewportViews[viewport];
    const Matrix44& view = slot.isActive ? slot.view : g_viewMatrix;
    const Matrix44& projection = slot.isActive ? slot.projection : g_projectionMatrix;
    const Matrix44 product = Matrix44_Transpose(Matrix44_Multiply(view, projection));
    const int32_t width = static_cast<int32_t>(g_displaySettings.width);
    const int32_t height = static_cast<int32_t>(g_displaySettings.height);

    // The Xbox leaves 27, 75 and, without hasRamp, 84 to 91 unset.
    float constants[92] = {};
    std::memcpy(constants, &product, sizeof(product));
    PutColumn(&constants[16], projection, 0);
    constants[20] = static_cast<float>(width) * 0.5f;
    constants[21] = static_cast<float>(height) * 0.5f;
    constants[22] = time;
    constants[23] = buffer->framesPerSecond;
    constants[24] = 1.0f;
    constants[25] = 1.0f;
    constants[26] = 1.0f;
    PutColumn(&constants[28], view, 2);
    PutColumn(&constants[32], view, 0);
    PutColumn(&constants[36], view, 1);
    PutColumn(&constants[40], view, 2);
    PutColumn(&constants[44], view, 3);
    PutColumn(&constants[48], projection, 0);
    PutColumn(&constants[52], projection, 1);
    PutColumn(&constants[56], projection, 2);
    PutColumn(&constants[60], projection, 3);
    constants[64] = 0.5f;
    if (buffer->dragBase > kMaxFadeBase)
        buffer->dragBase = kMaxFadeBase;
    const float logBase = static_cast<float>(std::log(static_cast<double>(buffer->dragBase)));
    constants[65] = 1.0f / logBase;
    constants[66] = logBase / static_cast<float>(std::log(2.0));
    constants[67] = buffer->endAlpha;
    const float fadeIn = buffer->fadeInEnd;
    const float fadeOut = buffer->fadeOutStart;
    constants[68] = fadeIn > 0.0f ? 1.0f / fadeIn : kBigValue;
    constants[69] = fadeOut < 1.0f ? 1.0f / (1.0f - fadeOut) : kBigValue;
    const float between = fadeIn == fadeOut ? 0.0f : 1.0f / std::fabs(fadeOut - fadeIn);
    constants[70] = between;
    constants[71] = (1.0f - fadeOut) * between;
    constants[72] = buffer->flickersPerSecond;
    constants[73] = buffer->gravity * 0.5f;
    constants[74] = buffer->gravity;
    constants[76] = buffer->wobbleFirstD;
    constants[77] = buffer->wobbleFirstA;
    constants[78] = buffer->wobbleFirstB;
    constants[79] = buffer->wobbleFirstC;
    constants[80] = buffer->wobbleSecondA;
    constants[81] = buffer->wobbleSecondB;
    constants[82] = buffer->wobbleSecondC;
    constants[83] = buffer->wobbleSecondD;
    if (buffer->hasRamp)
    {
        const float split = buffer->rampSplit;
        if (buffer->rampsBeforeSplit)
        {
            constants[84] = 0.0f;
            constants[85] = split > 0.0f ? 1.0f / split : kBigValue;
            constants[87] = 0.0f;
            constants[88] = split;
            constants[89] = split;
            constants[90] = 1.0f - split;
        }
        else
        {
            const float rest = 1.0f - split;
            constants[84] = split;
            constants[85] = rest > 0.0f ? 1.0f / rest : kBigValue;
            constants[87] = 1.0f;
            constants[88] = rest;
            constants[89] = 0.0f;
            constants[90] = split;
        }
        constants[91] = 0.5f;
        constants[86] = 1.0f;
    }
    const float* p = &projection.r[0].x;
    const float pixelConstants[8] = {p[10],
                                     -p[14],
                                     -p[11],
                                     p[15],
                                     1.0f / static_cast<float>(width),
                                     1.0f / static_cast<float>(height),
                                     1.0f / buffer->softEdgeDistance,
                                     0.0f};
    const int32_t bools[4] = {buffer->skipsAxisDrag, buffer->flickers, buffer->turnsAlongVelocity, buffer->hasRamp};
    D3DDevice_SetVertexShaderConstantF(device, 192, constants, 23, kVertexConstants192To215);
    D3DDevice_SetPixelShaderConstantF(device, 192, pixelConstants, 2, kPixelConstants192To195);
    D3DDevice_SetShaderConstantB(device, 0, bools, 4);
    if (buffer->isSoftEdged)
    {
        SetFetchBits(device, 1, 10, 2);
        SetFetchBits(device, 1, 13, 2);
        SetFetchBits(device, 1, 16, 2);
    }

    D3DTexture* const second = buffer->secondTexture ? buffer->secondTexture : buffer->texture;
    if (buffer->shadingMode == 1)
    {
        const Matrix44& sceneView = g_viewMatrix;
        const Vec4& light = g_environmentConstants.lightDirection;
        const Vec4 lit = {light.x * sceneView.r[0].x + light.y * sceneView.r[1].x + light.z * sceneView.r[2].x,
                          light.x * sceneView.r[0].y + light.y * sceneView.r[1].y + light.z * sceneView.r[2].y,
                          light.x * sceneView.r[0].z + light.y * sceneView.r[1].z + light.z * sceneView.r[2].z,
                          light.x * sceneView.r[0].w + light.y * sceneView.r[1].w + light.z * sceneView.r[2].w};
        const Vec4 toward = {kAxisZ.x - lit.x, kAxisZ.y - lit.y, kAxisZ.z - lit.z, kAxisZ.w - lit.w};
        const float scale = 1.0f / std::sqrt(toward.x * toward.x + toward.y * toward.y + toward.z * toward.z);
        PutConstant(device->pixelConstant4, lit, device, kPixelConstants4To7);
        PutConstant(device->pixelConstant5, g_environmentConstants.lightColor, device, kPixelConstants4To7);
        PutConstant(device->pixelConstant6, g_environmentConstants.ambientColor, device, kPixelConstants4To7);
        PutConstant(device->pixelConstant7, Vec4{toward.x * scale, toward.y * scale, toward.z * scale, toward.w * scale},
                    device, kPixelConstants4To7);
        const Vec4 tint = LoadColor(buffer->highlightColour);
        PutConstant(device->pixelConstant8, Vec4{tint.x, tint.y, tint.z, buffer->highlightPower}, device, kPixelConstants8To11);
        PutConstant(device->pixelConstant9, LoadColor(ArgbToRgba(buffer->colour)), device, kPixelConstants8To11);
        const uint32_t sampler = buffer->isSoftEdged ? 2 : 1;
        D3DDevice_SetTexture(device, sampler, second, SamplerBit(sampler));
    }
    else if (buffer->shadingMode == 2 || buffer->shadingMode == 3)
    {
        PutConstant(device->pixelConstant4, Vec4{buffer->perturbationScale, buffer->perturbationScale, Layout_PixelsPerUnit(), 0.0f}, device, kPixelConstants4To7);
        PutConstant(device->pixelConstant5, LoadColor(ArgbToRgba(buffer->colour)), device, kPixelConstants4To7);
        D3DDevice_SetTexture(device, 1, PostProcess_GetCurrentViewportCopy(static_cast<int32_t>(viewport)), SamplerBit(1));
        SetFetchBits(device, 1, 10, 2);
        SetFetchBits(device, 1, 13, 2);
        if (buffer->shadingMode == 3)
        {
            D3DDevice_SetTexture(device, 2, second, SamplerBit(2));
            PutConstant(device->pixelConstant6, LoadColor(buffer->highlightColour), device, kPixelConstants4To7);
        }
    }

    if (buffer->blendMode == 1 || buffer->blendMode == 2)
    {
        D3DDevice_SetBlendOp(device, buffer->blendMode == 2 ? 4 : 0);
        D3DDevice_SetSrcBlend(device, 6);
        D3DDevice_SetDestBlend(device, 1);
    }
    else
    {
        D3DDevice_SetBlendOp(device, 0);
        D3DDevice_SetSrcBlend(device, 6);
        D3DDevice_SetDestBlend(device, 7);
    }
    if (buffer->blendFactorAlpha > 0.0f)
    {
        D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
        D3DDevice_SetBlendOpAlpha(device, 0);
        D3DDevice_SetSrcBlendAlpha(device, 12);
        D3DDevice_SetDestBlendAlpha(device, 7);
        const uint8_t alpha = static_cast<uint8_t>(static_cast<int64_t>(buffer->blendFactorAlpha * 255.0f));
        D3DDevice_SetBlendFactor(device, (static_cast<uint32_t>(alpha) << 24) | 0xFFFFFF);
    }
    else
    {
        D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
        D3DDevice_SetBlendOpAlpha(device, 4);
        D3DDevice_SetSrcBlendAlpha(device, 1);
        D3DDevice_SetDestBlendAlpha(device, 1);
    }
    if (buffer->ignoresLight && !buffer->isShadowed)
    {
        PutConstant(device->pixelConstant195, Vec4{1.0f, 1.0f, 1.0f, 1.0f}, device, kPixelConstants192To195);
        PutConstant(device->pixelConstant196, Vec4{0.0f, 0.0f, 0.0f, 0.0f}, device, kPixelConstants196To199);
    }
    else
    {
        PutConstant(device->pixelConstant195, buffer->lightColour, device, kPixelConstants192To195);
        PutConstant(device->pixelConstant196, buffer->secondLightColour, device, kPixelConstants196To199);
    }

    D3DDevice_SetAlphaBlendEnable(device, 1);
    SetDepthWrite(device, 0);
    device->stencilEnabled = 0;
    device->depthStencil &= ~1u;
    device->dirtyStates |= 0x20800;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, buffer->vertexShader);
    D3DDevice_SetPixelShader(device, buffer->pixelShader);
    D3DDevice_SetTexture(device, 0, buffer->texture, SamplerBit(0));
    SetFetchBits(device, 0, 10, 2);
    SetFetchBits(device, 0, 13, 2);
    D3DDevice_SetStreamSource(device, 0, buffer->vertexBuffer, 0, 0, 1);
    const float halfPixels = buffer->halfPointSize * Layout_PixelsPerUnit();
    D3DDevice_SetPointSizeMax(g_device, halfPixels);
    const float size = halfPixels * 2.0f;
    SetPointScale(device, size / static_cast<float>(width) + 1.0f, size / static_cast<float>(height) + 1.0f);

    const int32_t start =
        static_cast<int32_t>(buffer->nextVertex) + static_cast<int32_t>(buffer->undrawnCount) - static_cast<int32_t>(buffer->vertexCount);
    if (start >= 0)
    {
        buffer->firstRangeStart = static_cast<uint32_t>(start);
        buffer->firstRangeCount = buffer->nextVertex - static_cast<uint32_t>(start);
        buffer->secondRangeCount = 0;
    }
    else
    {
        buffer->firstRangeStart = 0;
        buffer->firstRangeCount = buffer->nextVertex;
        buffer->secondRangeStart = static_cast<uint32_t>(start + static_cast<int32_t>(buffer->vertexCount));
        buffer->secondRangeCount = static_cast<uint32_t>(-start);
    }
    // With tiled set the Xbox draws once for each screen tile, with its top in pixel constant 194. Here pixel positions
    // are the whole screen's already.
    D3DDevice* const current = g_device;
    PutConstant(current->pixelConstant194, Vec4{0.0f, 0.0f, 0.0f, 0.0f}, current, kPixelConstants192To195);
    DrawRanges(device, buffer);

    SetPointScale(device, 1.0f, 1.0f);
    SetDepthWrite(device, 1);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
}

// 0x822F86F8. Trap: the Xbox clears the vertices after unlocking them, through the pointer it keeps.
GpuParticleIndependent* GpuParticleIndependent_Create(const AssetId* texture, const AssetId* texture2)
{
    auto* const particles = static_cast<GpuParticleIndependent*>(Mem_Alloc(sizeof(GpuParticleIndependent)));
    if (!particles)
        return nullptr;
    particles->textureAsset = texture ? static_cast<TextureAsset*>(Asset_Get(texture, 0)) : nullptr;
    particles->texture = nullptr;
    if (particles->textureAsset)
        TextureResource_D3DTexture(particles->textureAsset, &particles->texture);
    particles->secondTextureAsset = texture2 ? static_cast<TextureAsset*>(Asset_Get(texture2, 0)) : nullptr;
    particles->secondTexture = nullptr;
    if (particles->secondTextureAsset)
        TextureResource_D3DTexture(particles->secondTextureAsset, &particles->secondTexture);
    particles->nextParticle = 0;
    particles->particleCount = 100;
    particles->vertexBuffer = D3DDevice_CreateVertexBuffer(4 * sizeof(IndependentVertex) * 100, 0, 0);
    particles->vertices = static_cast<uint8_t*>(LockVertices(particles->vertexBuffer));
    UnlockVertices(particles->vertexBuffer);
    std::memset(particles->vertices, 0, 4 * sizeof(IndependentVertex) * 100);

    AssetId id;
    NamedAssets_Find("gpu3DParticleIndependentVertexShader", &id);
    void* asset = Asset_Get(&id, 0);
    particles->vertexShader = D3DDevice_CreateVertexShader(asset);
    Asset_Release(asset);
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kIndependentElements);
    const uint32_t strides[1] = {sizeof(IndependentVertex)};
    D3DVertexShader_Bind(particles->vertexShader, declaration, strides);
    D3DResource_Release(declaration);
    NamedAssets_Find("gpu3DParticleIndependentPixelShader", &id);
    asset = Asset_Get(&id, 0);
    particles->pixelShader = D3DDevice_CreatePixelShader(asset);
    Asset_Release(asset);
    particles->alphaReference = 127;
    particles->writesDepth = 1;
    particles->lastDeathTime = 0.0f;
    return particles;
}

// 0x822F8CC8
void GpuParticleIndependent_Destroy(GpuParticleIndependent* particles)
{
    if (particles->textureAsset)
    {
        Asset_Release(particles->textureAsset);
        particles->textureAsset = nullptr;
        particles->texture = nullptr;
    }
    if (particles->secondTextureAsset)
    {
        Asset_Release(particles->secondTextureAsset);
        particles->secondTextureAsset = nullptr;
        particles->secondTexture = nullptr;
    }
    particles->particleCount = 0;
    if (particles->vertexBuffer)
        D3DResource_Release(particles->vertexBuffer);
    particles->vertexBuffer = nullptr;
    particles->vertices = nullptr;
    if (particles->vertexShader)
        Resource_UnbindVertexShaderAndRelease(&particles->vertexShader);
    if (particles->pixelShader)
        Resource_UnbindPixelShaderAndRelease(&particles->pixelShader);
    Mem_Free(particles);
}

// 0x822F8E20
int32_t GpuParticleIndependent_AddParticle(GpuParticleIndependent* particles, const Vec4* position,
                                           const Vec4* velocity, float spin, float width, float height,
                                           uint32_t colour, float time, float life)
{
    if (time + life > particles->lastDeathTime)
        particles->lastDeathTime = time + life;
    const float a1 = RandomSigned();
    const float a2 = RandomSigned();
    const float a3 = RandomSigned();
    const float halfTurn = RandomUnit() * kTwoPi * 0.5f;
    const Vec4 axis = Vec3_Normalize(Vec4{a3, a2, a1, 0.0f});
    const float s = std::sin(halfTurn);
    const float c = std::cos(halfTurn);
    const float b1 = RandomSigned();
    const float b2 = RandomSigned();
    const float b3 = RandomSigned();
    const Vec4 spinAxis = Vec3_Normalize(Vec4{b3, b2, b1, 0.0f});
    const float turn[8] = {axis.x * s, axis.y * s, axis.z * s, c, spinAxis.x, spinAxis.y, spinAxis.z, spin};

    IndependentVertex* const quad = reinterpret_cast<IndependentVertex*>(particles->vertices) + 4 * particles->nextParticle;
    const float velocityHalves[4] = {velocity->x, velocity->y, velocity->z, kGravity};
    const float corners[4][4] = {
        {-width, height, 0.0f, 0.0f},
        {width, height, 1.0f, 0.0f},
        {width, -height, 1.0f, 1.0f},
        {-width, -height, 0.0f, 1.0f},
    };
    IndependentVertex& first = quad[0];
    first.position[0] = position->x;
    first.position[1] = position->y;
    first.position[2] = position->z;
    VertexFloatsToHalves(first.packedVelocity, velocityHalves);
    first.colour = colour;
    first.birthTime = time;
    VertexFloatsToHalves(first.packedSpin, turn);
    for (int corner = 0; corner < 4; ++corner)
    {
        IndependentVertex& vertex = quad[corner];
        if (corner)
        {
            std::memcpy(vertex.position, first.position, sizeof(vertex.position));
            std::memcpy(vertex.packedVelocity, first.packedVelocity, sizeof(vertex.packedVelocity));
            vertex.colour = colour;
            vertex.birthTime = time;
            std::memcpy(vertex.packedSpin, first.packedSpin, sizeof(vertex.packedSpin));
        }
        VertexFloatsToHalves(vertex.packedCorner, corners[corner]);
        vertex.life = life;
    }
    if (++particles->nextParticle == particles->particleCount)
        particles->nextParticle = 0;
    return 1;
}

// 0x822FA068. Alpha-tested quads; the device's states come back as they were.
void GpuParticleIndependent_Draw(GpuParticleIndependent* particles, float time, uint32_t viewport)
{
    if (time > particles->lastDeathTime)
        return;
    const ViewportView& slot = g_viewportViews[viewport];
    const Matrix44& view = slot.isActive ? slot.view : g_viewMatrix;
    const Matrix44& projection = slot.isActive ? slot.projection : g_projectionMatrix;
    Matrix44 product;
    Matrix4_MultiplyUnaligned(&product.r[0].x, &view.r[0].x, &projection.r[0].x);
    float constants[20];
    Matrix4_Transpose(constants, &product.r[0].x);
    constants[16] = 0.0f;
    constants[17] = time;
    constants[18] = 0.0f;
    constants[19] = 0.0f;
    D3DDevice_SetVertexShaderConstantF(g_device, 192, constants, 5, kVertexConstants192To199);

    D3DDevice* device = g_device;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    const int64_t savedRef = static_cast<int64_t>(device->alphaReference * 255.0f + 0.5f);
    const uint32_t savedBit31 = device->blendEnable >> 31;
    const uint32_t savedDepthWrite = (device->depthStencil >> 2) & 1;
    const uint32_t savedCullMode = device->rasterMode & 7;
    SetAlphaRef(device, static_cast<float>(particles->alphaReference) * kByteScale);
    SetAlphaTestEnabled(device, 1);
    D3DDevice_SetAlphaBlendEnable(g_device, 1);
    SetCullMode(g_device, 0);
    SetColourWriteEnable(g_device, 7);
    SetDepthWrite(g_device, particles->writesDepth);
    device = g_device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(g_device, particles->vertexShader);
    D3DDevice_SetPixelShader(g_device, particles->pixelShader);
    D3DDevice_SetStreamSource(g_device, 0, particles->vertexBuffer, 0, sizeof(IndependentVertex), 1);
    D3DDevice_SetTexture(g_device, 0, particles->texture, SamplerBit(0));
    D3DDevice_SetTexture(g_device, 1, particles->secondTexture, SamplerBit(1));
    D3DDevice_DrawVertices(g_device, kQuadList, 0, 4 * particles->particleCount);

    SetDepthWrite(g_device, savedDepthWrite);
    SetColourWriteEnable(g_device, savedColourWriteMask);
    SetCullMode(g_device, savedCullMode);
    D3DDevice_SetAlphaBlendEnable(g_device, savedBit31);
    SetAlphaTestEnabled(g_device, savedAlphaTest);
    SetAlphaRef(g_device, static_cast<float>(savedRef) * kByteScale);
}

// 0x8231C578. Each emitter's interval is the reciprocal of its rate, or 1 without one.
ExplosionEffectInstance::ExplosionEffectInstance(Effect* effect, const ExplosionEffectAsset* asset, float time, ParticleSystem* system)
{
    quadClock = time;
    fallingClock = time;
    colouredClock = time;
    thetaClock = time;
    ownerEffect = effect;
    lastUpdateTime = time;
    explosionAsset = asset;
    startTime = time;
    thetaInterval = asset->thetaRate > 0.0f ? 1.0f / asset->thetaRate : 1.0f;
    colouredInterval = asset->colouredRate > 0.0f ? 1.0f / asset->colouredRate : 1.0f;
    fallingInterval = asset->fallingRate > 0.0f ? 1.0f / asset->fallingRate : 1.0f;
    quadInterval = asset->quadRate > 0.0f ? 1.0f / asset->quadRate : 1.0f;
    // Theta lit, coloured unlit, then falling lit.
    static constexpr uint32_t kKinds[3] = {1, 2, 0};
    static constexpr int32_t kBlends[3] = {1, 0, 1};
    static constexpr float kFourFrameSettings[3] = {2.0f, 1.0f, 2.0f};
    GpuParticleBuffer** const slots[3] = {&thetaBuffer, &colouredBuffer, &fallingBuffer};
    for (int i = 0; i < 3; ++i)
    {
        *slots[i] = GpuParticleBuffer_Create(system, kKinds[i], kBlends[i], 1, 0, 0, 2000, 200, 128.0f, 0, 0, 1.0f,
                                             0.0f, 0.0f, 1.0f, 0, 0, 1.0f, 0.0f, 0.25f, kFourFrameSettings[i], 0, 0,
                                             0.3f, 0.3f, 0.3f, 0.0f, 1.0f, 0.05f, 0.05f, 0.05f, 0, 0, 0.3f);
    }
    quads = GpuParticleIndependent_Create(&explosionAsset->quadTexture, &explosionAsset->quadSecondTexture);
    if (thetaBuffer)
    {
        GpuParticleBuffer_SetTextures(thetaBuffer, &explosionAsset->thetaTexture, &explosionAsset->thetaSecondTexture);
        thetaBuffer->blendMode = 0;
        thetaBuffer->blendFactorAlpha = 0.0f;
        thetaBuffer->colour = 0xFF000000u | static_cast<uint32_t>(explosionAsset->thetaColour[0]) << 16 |
                       static_cast<uint32_t>(explosionAsset->thetaColour[1]) << 8 | explosionAsset->thetaColour[2];
    }
    if (colouredBuffer)
    {
        GpuParticleBuffer_SetTextures(colouredBuffer, &explosionAsset->colouredTexture, nullptr);
        colouredBuffer->blendMode = 0;
        colouredBuffer->blendFactorAlpha = 1.0f;
    }
    if (fallingBuffer)
    {
        GpuParticleBuffer_SetTextures(fallingBuffer, &explosionAsset->fallingTexture, nullptr);
        fallingBuffer->blendMode = 0;
        fallingBuffer->blendFactorAlpha = 1.0f;
    }
}

// 0x8231C958
ExplosionEffectInstance::~ExplosionEffectInstance()
{
    if (thetaBuffer)
    {
        GpuParticleBuffer_Destroy(thetaBuffer);
        thetaBuffer = nullptr;
    }
    if (colouredBuffer)
    {
        GpuParticleBuffer_Destroy(colouredBuffer);
        colouredBuffer = nullptr;
    }
    if (fallingBuffer)
    {
        GpuParticleBuffer_Destroy(fallingBuffer);
        fallingBuffer = nullptr;
    }
    if (quads)
    {
        GpuParticleIndependent_Destroy(quads);
        quads = nullptr;
    }
}

// 0x8231C900, ExplosionEffectInstance's deleting destructor: the body above, then Mem_Free.

// 0x8231D8D0
void ExplosionEffectInstance::Draw(float time, uint32_t viewport)
{
    D3DDevice_SetTexture(g_device, 1, PostProcess_GetViewportDepth(), SamplerBit(1));
    if (quads)
        GpuParticleIndependent_Draw(quads, time, viewport);
    for (GpuParticleBuffer* buffer : {thetaBuffer, colouredBuffer, fallingBuffer})
    {
        if (!buffer)
            continue;
        buffer->drawnThisFrame = 0;
        GpuParticleBuffer_Draw(buffer, time, viewport, true);
    }
}

// 0x8231D9A8
int32_t ExplosionEffectInstance::SetParameter(int32_t param, uintptr_t value)
{
    if (param != 5)
        return EffectInstance::SetParameter(param, value);
    quadClock = fallingClock = colouredClock = thetaClock = startTime = lastUpdateTime;
    ownerEffect->isActive = 1;
    EffectInstance_RecordParameter(this, 5, 0, 0);
    return 0;
}

// 0x8231C9E8. While placed or held and on, each emitter makes the particles its clock owes until its duration is up.
// Trap: the second theta stream sits inside the first's duration check yet tests colouredDuration.
void ExplosionEffectInstance::Update(float time)
{
    Effect* const effect = ownerEffect;
    if ((effect->wasPlaced || effect->skipsPlacement) && effect->isActive)
    {
        const ExplosionEffectAsset* asset = explosionAsset;
        const float elapsed = time - startTime;
        if (elapsed > asset->thetaDuration && elapsed > asset->colouredDuration && elapsed > asset->fallingDuration && elapsed > asset->quadDuration)
        {
            effect->isActive = 0;
            return;
        }
        const uint32_t count = static_cast<uint32_t>(static_cast<int64_t>((time - thetaClock) * asset->thetaRate));
        const uint32_t count2 = static_cast<uint32_t>(static_cast<int64_t>((time - colouredClock) * asset->colouredRate));
        const uint32_t count3 = static_cast<uint32_t>(static_cast<int64_t>((time - fallingClock) * asset->fallingRate));
        const uint32_t count4 = static_cast<uint32_t>(static_cast<int64_t>((time - quadClock) * asset->quadRate));

        if (elapsed < asset->thetaDuration)
        {
            for (uint32_t i = 0; i < count; ++i)
            {
                Vec4 velocity = ownerEffect->placedAxis;
                Vec4 position = ownerEffect->placedPosition;
                position.x = RandomSpread(explosionAsset->thetaSpread) + position.x;
                position.y = RandomSpread(explosionAsset->thetaSpread) + position.y;
                position.z = RandomSpread(explosionAsset->thetaSpread) + position.z;
                velocity.x = (RandomUnit() * 0.6f + velocity.x) - 0.3f;
                velocity.y = (RandomUnit() * 0.6f + velocity.y) - 0.3f;
                velocity.z = (RandomUnit() * 0.6f + velocity.z) - 0.3f;
                const float speed = RandomRange(explosionAsset->thetaSpeedMin, explosionAsset->thetaSpeedMax);
                const float angle = RandomSpread(explosionAsset->thetaAngleSpread);
                const uint8_t shade = static_cast<uint8_t>(static_cast<int32_t>(RandomUnit() * 255.0f));
                velocity = Vec4{velocity.x * speed, velocity.y * speed, velocity.z * speed, velocity.w * speed};
                asset = explosionAsset;
                GpuParticleBuffer_EmitTheta(thetaBuffer, &position, &velocity, shade, angle, asset->thetaSizeMin * 0.3f,
                                            asset->thetaSizeMax * 0.3f, asset->thetaSizeMin, asset->thetaSizeMax, asset->thetaLife * 0.8f,
                                            asset->thetaLife * 1.2f, 0.6f, 0.0f,
                                            static_cast<float>(i) * thetaInterval + thetaClock, kNoPrev);
            }
            if (elapsed < explosionAsset->colouredDuration)
            {
                for (uint32_t i = 0; i < count; ++i)
                {
                    Vec4 position = ownerEffect->placedPosition;
                    position.x = RandomSpread(explosionAsset->thetaSpread) + position.x;
                    position.y = RandomSpread(explosionAsset->thetaSpread) + position.y;
                    position.z = RandomSpread(explosionAsset->thetaSpread) + position.z;
                    Vec4 velocity;
                    velocity.x = RandomSigned();
                    velocity.y = RandomSigned();
                    velocity.z = RandomSigned();
                    velocity.w = 0.0f;
                    const float speed = RandomRange(explosionAsset->thetaSpeedMin * 0.5f, explosionAsset->thetaSpeedMax * 0.5f);
                    const float angle = RandomSpread(explosionAsset->thetaAngleSpread);
                    const uint8_t shade = static_cast<uint8_t>(static_cast<int32_t>(RandomUnit() * 255.0f));
                    velocity = Vec4{velocity.x * speed, velocity.y * speed, velocity.z * speed, 0.0f};
                    asset = explosionAsset;
                    GpuParticleBuffer_EmitTheta(thetaBuffer, &position, &velocity, shade, angle, asset->thetaSizeMin * 0.3f,
                                                asset->thetaSizeMax * 0.3f, asset->thetaSizeMin, asset->thetaSizeMax, asset->thetaLife * 0.5f,
                                                asset->thetaLife * 0.7f, 0.9f, 0.0f,
                                                static_cast<float>(i) * thetaInterval + thetaClock, kNoPrev);
                }
            }
        }

        if (elapsed < explosionAsset->colouredDuration)
        {
            const uint32_t colour = 0xFF000000u | static_cast<uint32_t>(explosionAsset->colouredColour[0]) << 16 |
                                    static_cast<uint32_t>(explosionAsset->colouredColour[1]) << 8 | explosionAsset->colouredColour[2];
            for (uint32_t i = 0; i < count2; ++i)
            {
                Vec4 position = ownerEffect->placedPosition;
                position.x = RandomSpread(explosionAsset->colouredSpread) + position.x;
                position.y = RandomSpread(explosionAsset->colouredSpread) + position.y;
                position.z = RandomSpread(explosionAsset->colouredSpread) + position.z;
                Vec4 velocity;
                velocity.x = RandomSigned();
                velocity.y = RandomSigned();
                velocity.z = RandomSigned();
                velocity.w = 0.0f;
                const float speed = RandomRange(explosionAsset->colouredSpeedMin, explosionAsset->colouredSpeedMax);
                const float angle = RandomSpread(explosionAsset->colouredAngleSpread);
                const uint8_t shade = static_cast<uint8_t>(static_cast<int32_t>(RandomUnit() * 255.0f));
                velocity = Vec4{velocity.x * speed, velocity.y * speed, velocity.z * speed, 0.0f};
                asset = explosionAsset;
                GpuParticleBuffer_EmitThetaColoured(colouredBuffer, &position, &velocity, shade, angle, asset->colouredSizeMin * 0.3f,
                                                    asset->colouredSizeMax * 0.3f, asset->colouredSizeMin, asset->colouredSizeMax,
                                                    asset->colouredLife * 0.6f, asset->colouredLife * 1.4f, 0.8f, colour,
                                                    static_cast<float>(i) * colouredInterval + colouredClock, kNoPrev);
            }
        }

        if (elapsed < explosionAsset->fallingDuration)
        {
            for (uint32_t i = 0; i < count3; ++i)
            {
                const Vec4 acceleration = {0.0f, kGravity, 0.0f, 0.0f};
                Vec4 position = ownerEffect->placedPosition;
                position.x = RandomSpread(explosionAsset->fallingSpread) + position.x;
                position.y = RandomSpread(explosionAsset->fallingSpread) + position.y;
                position.z = RandomSpread(explosionAsset->fallingSpread) + position.z;
                Vec4 velocity;
                velocity.x = RandomSigned();
                velocity.y = RandomSigned();
                velocity.z = RandomSigned();
                velocity.w = 0.0f;
                const float speed = RandomRange(explosionAsset->fallingSpeedMin, explosionAsset->fallingSpeedMax);
                velocity = Vec4{velocity.x * speed, velocity.y * speed, velocity.z * speed, 0.0f};
                asset = explosionAsset;
                GpuParticleBuffer_EmitPosVelAccel(fallingBuffer, &position, &velocity, &acceleration, asset->fallingSizeMin,
                                                  asset->fallingSizeMax, asset->fallingLife * 0.8f, asset->fallingLife * 1.2f, 1.0f, 0.0f,
                                                  static_cast<float>(i) * fallingInterval + fallingClock, kNoPrev);
            }
        }

        if (elapsed < explosionAsset->quadDuration)
        {
            const uint32_t colour = 0xFF000000u | static_cast<uint32_t>(explosionAsset->quadColour[0]) << 16 |
                                    static_cast<uint32_t>(explosionAsset->quadColour[1]) << 8 | explosionAsset->quadColour[2];
            for (uint32_t i = 0; i < count4; ++i)
            {
                const float size = RandomRange(explosionAsset->quadSizeMin * 0.5f, explosionAsset->quadSizeMax * 0.5f);
                float spin = RandomRange(explosionAsset->quadSpinMin, explosionAsset->quadSpinMax);
                g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
                if (static_cast<int32_t>(g_randomSeed) <= 0)
                    spin = -spin;
                Vec4 position = ownerEffect->placedPosition;
                position.x = RandomSpread(explosionAsset->quadSpread) + position.x;
                position.y = RandomSpread(explosionAsset->quadSpread) + position.y;
                position.z = RandomSpread(explosionAsset->quadSpread) + position.z;
                Vec4 velocity;
                velocity.x = RandomSigned();
                velocity.y = RandomSigned();
                velocity.z = RandomSigned();
                velocity.w = 0.0f;
                const float speed = RandomRange(explosionAsset->quadSpeedMin, explosionAsset->quadSpeedMax);
                const float life = RandomRange(explosionAsset->quadLife * 0.8f, explosionAsset->quadLife * 1.2f);
                velocity = Vec4{velocity.x * speed, velocity.y * speed, velocity.z * speed, 0.0f};
                GpuParticleIndependent_AddParticle(quads, &position, &velocity, spin, size, size, colour,
                                                   static_cast<float>(i) * quadInterval + quadClock, life);
            }
        }

        thetaClock = thetaInterval * static_cast<float>(count) + thetaClock;
        quadClock = quadInterval * static_cast<float>(count4) + quadClock;
        colouredClock = colouredInterval * static_cast<float>(count2) + colouredClock;
        fallingClock = fallingInterval * static_cast<float>(count3) + fallingClock;
    }
    lastUpdateTime = time;
}

// 0x8231DA68
ExplosionEffectSystem::~ExplosionEffectSystem()
{
    for (Node* node = firstNode; node;)
    {
        if (node->instance)
        {
            delete node->instance;
            node->instance = nullptr;
        }
        Node* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstNode = nullptr;
}

// 0x8231DA10, ExplosionEffectSystem's deleting destructor: the body above, then Mem_Free.

// 0x8231DAE0
EffectInstance* ExplosionEffectSystem::CreateInstance(void* asset, Effect* effect, float time, const AssetId*, void* extra)
{
    auto* const node = static_cast<Node*>(Mem_Alloc(sizeof(Node)));
    node->instance = new ExplosionEffectInstance(effect, static_cast<const ExplosionEffectAsset*>(asset), time,
                                    static_cast<ParticleSystem*>(extra));
    node->next = firstNode;
    firstNode = node;
    return node->instance;
}

// 0x8231DB68
void ExplosionEffectSystem::Update(GameWorld*, float time)
{
    for (Node* node = firstNode; node; node = node->next)
        static_cast<ExplosionEffectInstance*>(node->instance)->Update(time);
}

// 0x822F88D8. Trap: the Xbox clears the vertices after unlocking them, through the pointer it keeps.
GpuParticleAsset* GpuParticleAsset_Create(const QuadParticleDef* asset)
{
    auto* const particles = static_cast<GpuParticleAsset*>(Mem_Alloc(sizeof(GpuParticleAsset)));
    if (!particles)
        return nullptr;
    particles->textureAsset = asset->textureId ? static_cast<TextureAsset*>(Asset_Get(&asset->textureId, 0)) : nullptr;
    particles->secondTextureAsset = asset->secondTextureId ? static_cast<TextureAsset*>(Asset_Get(&asset->secondTextureId, 0)) : nullptr;
    particles->textureId = asset->textureId;
    particles->secondTextureId = asset->secondTextureId;
    particles->nextParticle = 0;
    particles->undrawnCount = asset->undrawnCount;
    const uint32_t count = asset->keptCount + asset->undrawnCount;
    particles->particleCount = count > kMaxAssetParticles ? kMaxAssetParticles : count;
    particles->vertexBuffer = D3DDevice_CreateVertexBuffer(4 * sizeof(AssetVertex) * particles->particleCount, 0, 0);
    if (!particles->vertexBuffer)
    {
        ReleaseTexture(particles->textureAsset);
        ReleaseTexture(particles->secondTextureAsset);
        Mem_Free(particles);
        return nullptr;
    }
    particles->vertices = static_cast<uint8_t*>(LockVertices(particles->vertexBuffer));
    UnlockVertices(particles->vertexBuffer);
    std::memset(particles->vertices, 0, 4 * sizeof(AssetVertex) * particles->particleCount);

    particles->blendMode = asset->blendMode;
    particles->blendFactorAlpha = asset->blendFactorAlpha > 1.0f ? 1.0f : asset->blendFactorAlpha;
    particles->pixelColour = Vec4{asset->pixelColour[0] * kByteScale, asset->pixelColour[1] * kByteScale, asset->pixelColour[2] * kByteScale,
                            asset->pixelAlpha};
    particles->dragBase = asset->dragBase > kMaxFadeBase ? kMaxFadeBase : asset->dragBase;
    particles->gravity = asset->gravity;
    const float fadeIn = asset->fadeInEnd;
    particles->fadeInEnd = fadeIn;
    particles->fadeOutStart = asset->fadeOutStart;
    particles->fadeInScale = fadeIn <= 0.0f ? kBigValue : 1.0f / fadeIn;
    particles->middleScale = fadeIn == particles->fadeOutStart ? kBigValue : 1.0f / (asset->fadeOutStart - asset->fadeInEnd);
    particles->fadeOutScale = asset->fadeOutStart >= 1.0f ? kBigValue : 1.0f / (1.0f - asset->fadeOutStart);
    const uint32_t ref = static_cast<uint32_t>(static_cast<int64_t>(asset->alphaReference * 255.0f));
    particles->alphaReference = ref > 255 ? 255 : ref;
    particles->lean = asset->lean;

    const char* const name = asset->usesPfvShader   ? "gpu3DParticleAssetPFVVertexShader"
                             : asset->usesYfvShader ? "gpu3DParticleAssetYFVVertexShader"
                                            : "gpu3DParticleAssetVertexShader";
    AssetId id;
    NamedAssets_Find(name, &id);
    void* shader = Asset_Get(&id, 0);
    particles->vertexShader = D3DDevice_CreateVertexShader(shader);
    Asset_Release(shader);
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kAssetElements);
    const uint32_t strides[1] = {sizeof(AssetVertex)};
    D3DVertexShader_Bind(particles->vertexShader, declaration, strides);
    D3DResource_Release(declaration);
    NamedAssets_Find("gpu3DParticleAssetPixelShader", &id);
    shader = Asset_Get(&id, 0);
    particles->pixelShader = D3DDevice_CreatePixelShader(shader);
    Asset_Release(shader);
    particles->lastDeathTime = 0.0f;
    particles->isUnlit = asset->isUnlit;
    particles->drawnThisFrame = 0;
    particles->isShareable = asset->keepsOwnParticles == 0;
    return particles;
}

// 0x822F8D78
void GpuParticleAsset_Destroy(GpuParticleAsset* particles)
{
    ReleaseTexture(particles->textureAsset);
    ReleaseTexture(particles->secondTextureAsset);
    particles->particleCount = 0;
    if (particles->vertexBuffer)
        D3DResource_Release(particles->vertexBuffer);
    particles->vertexBuffer = nullptr;
    particles->vertices = nullptr;
    if (particles->vertexShader)
        Resource_UnbindVertexShaderAndRelease(&particles->vertexShader);
    if (particles->pixelShader)
        Resource_UnbindPixelShaderAndRelease(&particles->pixelShader);
    Mem_Free(particles);
}

// 0x822F97D8. The Xbox also stores a zero half into each vertex's fade before the fade overwrites it.
int32_t GpuParticleAsset_AddParticle(GpuParticleAsset* particles, const Vec4* position, const Vec4* velocity,
                                     float spin, float width, float height, float life, float a, float b, float time,
                                     uint32_t colour)
{
    if (life + time > particles->lastDeathTime)
        particles->lastDeathTime = life + time;
    const float a1 = RandomSigned();
    const float a2 = RandomSigned();
    const float a3 = RandomSigned();
    const float halfTurn = RandomUnit() * kTwoPi * 0.5f;
    const Vec4 axis = Vec3_Normalize(Vec4{a3, a2, a1, 0.0f});
    const float s = std::sin(halfTurn);
    const float c = std::cos(halfTurn);
    const float b1 = RandomSigned();
    const float b2 = RandomSigned();
    const float b3 = RandomSigned();
    const Vec4 spinAxis = Vec3_Normalize(Vec4{b3, b2, b1, 0.0f});
    const float rest[14] = {a,          b - a,      velocity->x, velocity->y, velocity->z, life,       axis.x * s,
                            axis.y * s, axis.z * s, c,           spinAxis.x,  spinAxis.y,  spinAxis.z, spin};

    AssetVertex* const quad = reinterpret_cast<AssetVertex*>(particles->vertices) + 4 * particles->nextParticle;
    AssetVertex& first = quad[0];
    first.position[0] = position->x;
    first.position[1] = position->y;
    first.position[2] = position->z;
    first.birthTime = time;
    first.colour = colour;
    for (int corner = 1; corner < 4; ++corner)
        std::memcpy(&quad[corner], &first, offsetof(AssetVertex, packedCorner));

    const float lean = particles->lean;
    const float corners[4][6] = {
        {-lean * width, width, -lean * height, height, 0.0f, 0.0f},
        {lean * width, width, lean * height, height, 1.0f, 0.0f},
        {lean * width, -width, lean * height, -height, 1.0f, 1.0f},
        {-lean * width, -width, -lean * height, -height, 0.0f, 1.0f},
    };
    for (int corner = 0; corner < 4; ++corner)
        VertexFloatsToHalves(quad[corner].packedCorner, corners[corner]);
    VertexFloatsToHalves(first.packedMotion, rest);
    for (int corner = 1; corner < 4; ++corner)
        std::memcpy(quad[corner].packedMotion, first.packedMotion, sizeof(first.packedMotion));
    if (++particles->nextParticle == particles->particleCount)
        particles->nextParticle = 0;
    return 1;
}

// 0x822F7108. The settings baked into the particles must match, and they must hold as many as the asset keeps.
bool EffectHandlerKind3_CanShareAsset(const QuadParticleDef* asset, const GpuParticleAsset* particles)
{
    if (!Movie_SameAsset(&particles->textureId, &asset->textureId) || !Movie_SameAsset(&particles->secondTextureId, &asset->secondTextureId) ||
        asset->blendMode != particles->blendMode || asset->blendFactorAlpha != particles->blendFactorAlpha || asset->dragBase != particles->dragBase ||
        asset->fadeInEnd != particles->fadeInEnd || asset->fadeOutStart != particles->fadeOutStart ||
        static_cast<uint32_t>(static_cast<int64_t>(asset->alphaReference * 255.0f)) != particles->alphaReference ||
        asset->lean != particles->lean || asset->isUnlit != particles->isUnlit)
        return false;
    const uint32_t count = asset->keptCount > kMaxAssetParticles ? kMaxAssetParticles : asset->keptCount;
    return particles->particleCount >= count;
}

// 0x8223E138. Alpha-tested quads, blended by blendMode; the blend and blend factor states are left as set, the rest
// come back as they were.
void GpuParticleAsset_Draw(GpuParticleAsset* particles, float time, uint32_t viewport)
{
    D3DDevice* const device = g_device;
    if (time > particles->lastDeathTime)
        return;
    const ViewportView& slot = g_viewportViews[viewport];
    const Matrix44 view = slot.isActive ? slot.view : g_viewMatrix;
    const Matrix44 projection = slot.isActive ? slot.projection : g_projectionMatrix;
    Matrix44 product;
    Matrix4_MultiplyUnaligned(&product.r[0].x, &view.r[0].x, &projection.r[0].x);
    const float logBase = static_cast<float>(std::log(static_cast<double>(particles->dragBase)));
    const float facing = view.r[2].z / std::sqrt(view.r[0].z * view.r[0].z + view.r[2].z * view.r[2].z);
    float s;
    float c;
    Math_SinCos(Math_Acos(facing) * 0.5f, &s, &c);

    float constants[28];
    Matrix4_Transpose(constants, &product.r[0].x);
    constants[16] = -particles->gravity;
    constants[17] = time;
    constants[18] = 1.0f / logBase;
    constants[19] = logBase / static_cast<float>(std::log(2.0));
    constants[20] = 0.0f;
    constants[21] = view.r[0].z <= 0.0f ? -s : s;
    constants[22] = 0.0f;
    constants[23] = c;
    constants[24] = particles->fadeInEnd;
    constants[25] = particles->fadeInScale;
    constants[26] = particles->middleScale;
    constants[27] = particles->fadeOutScale;
    D3DDevice_SetVertexShaderConstantF(device, 192, constants, 7, kVertexConstants192To199);
    PutConstant(device->pixelConstant192, particles->pixelColour, device, kPixelConstants192To195);
    PutConstant(device->pixelConstant193, g_environmentConstants.lightDirection, device, kPixelConstants192To195);
    D3DDevice_SetBoolConstants(device, 0, &particles->isUnlit, 1);

    const uint32_t savedBlend = (device->blendModes & 0xFF) >> 5;
    const uint32_t savedAlphaTest = (device->alphaTest >> 3) & 1;
    const uint32_t savedBit31 = device->blendEnable >> 31;
    const uint32_t savedBit30 = (device->blendEnable >> 30) & 1;
    const uint32_t savedColourWriteMask = device->colourWriteMask;
    const uint32_t savedCullMode = device->rasterMode & 7;
    const int64_t savedRef = static_cast<int64_t>(device->alphaReference * 255.0f + 0.5f);
    SetAlphaRef(device, static_cast<float>(particles->alphaReference) * kByteScale);
    SetAlphaTestEnabled(device, 1);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    SetCullMode(device, 0);
    SetColourWriteEnable(device, 15);
    if (particles->blendMode == 1 || particles->blendMode == 2)
    {
        D3DDevice_SetBlendOp(device, particles->blendMode == 2 ? 4 : 0);
        D3DDevice_SetSrcBlend(device, 6);
        D3DDevice_SetDestBlend(device, 1);
    }
    else
    {
        D3DDevice_SetBlendOp(device, 0);
        D3DDevice_SetSrcBlend(device, 6);
        D3DDevice_SetDestBlend(device, 7);
    }
    if (particles->blendFactorAlpha > 0.0f)
    {
        D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
        D3DDevice_SetBlendOpAlpha(device, 0);
        D3DDevice_SetSrcBlendAlpha(device, 12);
        D3DDevice_SetDestBlendAlpha(device, 7);
        const uint8_t alpha = static_cast<uint8_t>(static_cast<int64_t>(particles->blendFactorAlpha * 255.0f));
        D3DDevice_SetBlendFactor(device, (static_cast<uint32_t>(alpha) << 24) | 0xFFFFFF);
    }
    else
    {
        D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
        D3DDevice_SetBlendOpAlpha(device, 4);
        D3DDevice_SetSrcBlendAlpha(device, 1);
        D3DDevice_SetDestBlendAlpha(device, 1);
    }
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, particles->vertexShader);
    D3DDevice_SetPixelShader(device, particles->pixelShader);
    D3DDevice_SetStreamSource(device, 0, particles->vertexBuffer, 0, 0, 1);
    D3DTexture* texture = nullptr;
    if (particles->textureAsset)
        TextureResource_D3DTexture(particles->textureAsset, &texture);
    D3DDevice_SetTexture(device, 0, texture, SamplerBit(0));
    D3DTexture* texture2 = nullptr;
    if (particles->secondTextureAsset)
        TextureResource_D3DTexture(particles->secondTextureAsset, &texture2);
    D3DDevice_SetTexture(device, 1, texture2, SamplerBit(1));

    const int32_t start = static_cast<int32_t>(particles->undrawnCount) - static_cast<int32_t>(particles->particleCount) +
                          static_cast<int32_t>(particles->nextParticle);
    if (start >= 0)
    {
        particles->firstRangeStart = static_cast<uint32_t>(start);
        particles->firstRangeCount = particles->nextParticle - static_cast<uint32_t>(start);
        particles->secondRangeCount = 0;
    }
    else
    {
        particles->firstRangeStart = 0;
        particles->firstRangeCount = particles->nextParticle;
        particles->secondRangeStart = static_cast<uint32_t>(start + static_cast<int32_t>(particles->particleCount));
        particles->secondRangeCount = static_cast<uint32_t>(-start);
    }
    if (particles->firstRangeCount)
        D3DDevice_DrawVertices(device, kQuadList, 4 * particles->firstRangeStart, 4 * particles->firstRangeCount);
    if (particles->secondRangeCount)
        D3DDevice_DrawVertices(device, kQuadList, 4 * particles->secondRangeStart, 4 * particles->secondRangeCount);

    SetColourWriteEnable(device, savedColourWriteMask);
    SetCullMode(device, savedCullMode);
    D3DDevice_SetSeparateAlphaBlendEnable(device, savedBit30);
    D3DDevice_SetAlphaBlendEnable(device, savedBit31);
    SetAlphaTestEnabled(device, savedAlphaTest);
    D3DDevice_SetBlendOp(device, savedBlend);
    SetAlphaRef(device, static_cast<float>(savedRef) * kByteScale);
}

// 0x822F7218. The colour comes from the effect's id argument, or the asset's; with tintsByScreen it also makes the
// screen colour export.
QuadParticleInstance::QuadParticleInstance(Effect* effect, GpuParticleAsset* particles, const QuadParticleDef* asset, float time,
                             const uint8_t* colour, GameWorld* world)
{
    clock = time;
    particleAsset = particles;
    ownerEffect = effect;
    particleDef = asset;
    ownerWorld = world;
    const uint8_t* const rgb = colour ? colour : asset->colour;
    tint = Vec4{rgb[0] * kByteScale, rgb[1] * kByteScale, rgb[2] * kByteScale, 1.0f};
    needsColourReadback = 0;
    if (asset->tintsByScreen)
    {
        needsColourExport = 1;
        MakeScreenColourExport(exportBuffer, exportedColour, exportVertexShader, exportPixelShader);
    }
    else
    {
        needsColourExport = 0;
        exportBuffer = nullptr;
        exportedColour = nullptr;
        exportVertexShader = nullptr;
        exportPixelShader = nullptr;
    }
    spawnInterval = 1.0f / asset->spawnRate;
    emitPosition = effect->position;
    lastEmitPosition = effect->position;
    needsPlacement = 1;
    emitAxis = effect->axis;
    emitTimeLeft = asset->emitDuration;
    wind = Vec4{};
    Basis(emitAxis, &sideAxis, &upAxis);
    if (Audio_CueExists(asset->soundCue))
    {
        hasSound = 1;
        sound.emitter = nullptr;
        sound.workspace = 0xFFFFFFFF;
        sound.source = -1;
        if (effect->isActive && effect->strength >= kQuiet)
            AudioEmitter_PlayCue(&world->audioWorkspace, &sound, &asset->soundCue, nullptr, 4, &effect->placedPosition, &effect->placedAxis,
                                 1.0f);
    }
    else
    {
        hasSound = 0;
    }
}

// 0x822F76B8
QuadParticleInstance::~QuadParticleInstance()
{
    ReleaseScreenColourExport(exportBuffer, exportedColour, exportVertexShader, exportPixelShader);
    if (hasSound)
        AudioEmitter_Release(&sound, true, 0);
}

// 0x822F7660, QuadParticleInstance's deleting destructor: the body above, then Mem_Free.

// 0x822F8618. 7 and 22 take a float's bits; each but 22 is also recorded for replays.
int32_t QuadParticleInstance::SetParameter(int32_t param, uintptr_t value)
{
    switch (param)
    {
    case 5:
        ownerEffect->isActive = 1;
        EffectInstance_UpdatePlacement(this, nullptr, false);
        lastEmitPosition = ownerEffect->placedPosition;
        EffectInstance_RecordParameter(this, 5, 0, 0);
        return 1;
    case 7:
        ownerEffect->isActive = 1;
        emitTimeLeft = std::bit_cast<float>(static_cast<uint32_t>(value));
        EffectInstance_RecordParameter(this, 7, value, -1);
        return 1;
    case 12:
        wind = *reinterpret_cast<const Vec4*>(value);
        EffectInstance_RecordParameter(this, 12, value, 16);
        return 1;
    case 22:
        clock = std::bit_cast<float>(static_cast<uint32_t>(value));
        needsPlacement = 1;
        return 1;
    default:
        return EffectInstance::SetParameter(param, value);
    }
}

// 0x822F7798. Trap: a burst emits spawnRate particles, yet the clock advances by the count due since it, as for a
// stream.
void QuadParticleInstance_Update(QuadParticleInstance* instance, float time)
{
    Effect* effect = instance->ownerEffect;
    if ((!effect->isActive || effect->strength < kQuiet) && instance->hasSound && AudioEmitter_IsPlaying(&instance->sound))
        AudioEmitter_Release(&instance->sound, true, 0);
    effect = instance->ownerEffect;
    const QuadParticleDef* asset = instance->particleDef;
    if ((!effect->wasPlaced && !effect->skipsPlacement) || asset->spawnRate == 0.0f || !effect->isActive || effect->strength < kQuiet)
    {
        instance->clock = time;
        instance->needsPlacement = 1;
        return;
    }
    if (asset->isBurst && !instance->needsPlacement)
        return;
    if (asset->tintsByScreen && (instance->needsColourExport || instance->needsColourReadback))
        return;

    const float elapsed = time - instance->clock;
    const float wanted = asset->spawnRate * elapsed;
    const int32_t whole = static_cast<int32_t>(wanted);
    const int32_t count = static_cast<float>(whole) > wanted ? whole - 1 : whole;
    const bool inherit = asset->inheritsMotion && elapsed > 0.0f;
    Vec4 motion = {};
    if (inherit)
        motion = Scale(Sub(effect->placedPosition, instance->lastEmitPosition), 1.0f / elapsed);

    instance->emitPosition = effect->placedPosition;
    instance->emitAxis = effect->placedAxis;
    Basis(instance->emitAxis, &instance->sideAxis, &instance->upAxis);
    const Vec4 moved = Sub(instance->emitPosition, instance->lastEmitPosition);
    uint32_t total;
    float step;
    if (asset->isBurst)
    {
        total = static_cast<uint32_t>(static_cast<int64_t>(asset->spawnRate));
        step = 0.0f;
        effect->isFinished = 1;
    }
    else
    {
        step = instance->spawnInterval;
        total = static_cast<uint32_t>(count);
    }
    Vec4 start = instance->emitPosition;
    Vec4 stride = {};
    if (!instance->needsPlacement && total)
    {
        start = instance->lastEmitPosition;
        stride = Scale(moved, 1.0f / static_cast<float>(total));
    }
    if (total)
    {
        instance->needsPlacement = 0;
        instance->lastEmitPosition = instance->emitPosition;
    }

    for (uint32_t i = 0; i < total; ++i)
    {
        asset = instance->particleDef;
        const float offsetZ = RandomRange(asset->offsetMin[2], asset->offsetMax[2]);
        const float offsetY = RandomRange(asset->offsetMin[1], asset->offsetMax[1]);
        const float offsetX = RandomRange(asset->offsetMin[0], asset->offsetMax[0]);
        const float index = static_cast<float>(i);
        const Vec4 position = Add(Add(Scale(stride, index), start), Vec4{offsetX, offsetY, offsetZ, 0.0f});

        Vec4 direction;
        const Vec4& axis = instance->emitAxis;
        if (asset->emitsInCone)
        {
            const float n1 = RandomSigned();
            const float n2 = RandomSigned();
            const float n3 = RandomSigned();
            const Vec4 normal = Vec3_Normalize(Vec4{n3, n2, n1, 0.0f});
            const float along = RandomSpread(asset->spread);
            direction = Add(Scale(axis, along), Vec3_Cross(axis, normal));
        }
        else
        {
            const float n1 = RandomSigned();
            const float n2 = RandomSigned();
            const float radius = RandomUnit() * asset->spread;
            const Vec4 offset = Scale(Vec3_Normalize(Vec4{n2, n1, 0.0f, 0.0f}), radius);
            direction = Add(Add(axis, Scale(instance->sideAxis, offset.x)), Scale(instance->upAxis, offset.y));
        }
        direction = Vec3_Normalize(direction);
        const float speed = RandomRange(asset->speedMin, asset->speedMax);
        Vec4 velocity = Scale(direction, speed);
        if (inherit)
            velocity = Add(velocity, motion);
        velocity = Add(velocity, instance->wind);

        float spin = RandomRange(asset->spinMin, asset->spinMax);
        g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
        if (static_cast<int32_t>(g_randomSeed) <= 0)
            spin = -spin;
        const float width = RandomRange(asset->widthMin, asset->widthMax);
        const float height = RandomRange(asset->heightMin, asset->heightMax);
        const float life = RandomRange(asset->lifeMin, asset->lifeMax);
        const float added = RandomRange(asset->colourAddMin, asset->colourAddMax);
        const float scaled = RandomRange(asset->colourScaleMin, asset->colourScaleMax);
        const Vec4& tint = instance->tint;
        uint32_t channels[3];
        const float tints[3] = {tint.x, tint.y, tint.z};
        for (int k = 0; k < 3; ++k)
        {
            float value = tints[k] * scaled + added;
            value = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
            channels[k] = static_cast<uint32_t>(value * 255.0f);
        }
        const uint32_t rgb = (channels[0] << 16) | (channels[1] << 8) | channels[2];
        const float fadeB = RandomRange(asset->endAlphaMin, asset->endAlphaMax) * instance->ownerEffect->strength;
        const float fadeA = RandomRange(asset->startAlphaMin, asset->startAlphaMax) * instance->ownerEffect->strength;
        GpuParticleAsset_AddParticle(instance->particleAsset, &position, &velocity, spin, width, height, life, fadeA, fadeB,
                                     index * step + instance->clock, rgb);
    }

    instance->clock += instance->spawnInterval * static_cast<float>(count);
    if (instance->hasSound)
    {
        if (!AudioEmitter_IsPlaying(&instance->sound))
            AudioEmitter_PlayCue(&instance->ownerWorld->audioWorkspace, &instance->sound, &instance->particleDef->soundCue, nullptr, 4,
                                 &instance->ownerEffect->placedPosition, &instance->ownerEffect->placedAxis, 1.0f);
        AudioEmitter_SetPosition(&instance->sound, &instance->ownerEffect->placedPosition);
        Audio_SetSoundDirection(instance->sound.emitter, &instance->ownerEffect->placedAxis.x);
    }
    if (instance->emitTimeLeft > 0.0f)
    {
        instance->emitTimeLeft -= elapsed;
        if (instance->emitTimeLeft <= 0.0f)
            instance->ownerEffect->isActive = 0;
    }
}

namespace
{
// Kinds 0 and 3 share the screen colour's fields, all but the two flags.
template <typename Instance, uint8_t Instance::*Export, uint8_t Instance::*Readback>
void ScreenColourPass(Instance* instance, uint32_t viewport)
{
    if (instance->*Export && instance->exportedColour)
    {
        const Vec4& at = instance->ownerEffect->placedPosition;
        const float position[3] = {at.x, at.y, at.z};
        const ViewportView& slot = g_viewportViews[viewport];
        const Matrix44 view = slot.isActive ? slot.view : g_viewMatrix;
        const Matrix44& projection = slot.isActive ? slot.projection : g_projectionMatrix;
        Matrix44 product;
        Matrix4_MultiplyUnaligned(&product.r[0].x, &view.r[0].x, &projection.r[0].x);
        float constants[16];
        Matrix4_Transpose(constants, &product.r[0].x);
        D3DDevice_SetVertexShaderConstantF(g_device, 192, constants, 4, kVertexConstants192To195);
        D3DDevice* device = g_device;
        SetExportStream(device->vertexConstant196, instance->exportedColour, 1);
        device->dirtyVertexConstants |= 0x4000;
        D3DDevice_SetTexture(g_device, 0, PostProcess_GetCurrentViewportCopy(static_cast<int32_t>(viewport)), SamplerBit(0));
        device = g_device;
        device->vertexDeclaration = nullptr;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetVertexShader(g_device, instance->exportVertexShader);
        D3DDevice_SetPixelShader(g_device, instance->exportPixelShader);
        D3DDevice_BeginExport(g_device, 0, instance->exportBuffer, 0);
        device = g_device;
        if (void* const vertices = D3DDevice_BeginVertices(device, kPointList, 1, 12))
        {
            std::memcpy(vertices, position, sizeof(position));
            device->commandPosition = device->verticesEnd;
        }
        D3DDevice_EndExport(g_device, 0, instance->exportBuffer, 0);
        D3DDevice_ReadBackExport(g_device, instance->exportBuffer);
        instance->exportViewport = viewport;
        instance->*Export = 0;
        instance->*Readback = 1;
    }
    else if (instance->*Readback && instance->exportViewport == viewport)
    {
        D3DVertexBuffer* const buffer = instance->exportBuffer;
        const uint32_t base = Caff_Address(buffer->data);
        instance->exportedColour =
            static_cast<float*>(D3DResource_Lock(buffer, 10, 0, base, 0, base, buffer->size, 16, kLockFlags));
        const float* const read = instance->exportedColour;
        instance->tint = Scale(Add(instance->tint, Vec4{read[0], read[1], read[2], 0.0f}), 0.5f);
        UnlockVertices(buffer);
        instance->*Readback = 0;
    }
}
} // namespace

// 0x822F81D8. The export writes the screen's colour at the effect into the instance's buffer, which the next pass
// locks to average into the tint.
void QuadParticleInstance_SampleScreenColour(QuadParticleInstance* instance, uint32_t viewport)
{
    ScreenColourPass<QuadParticleInstance, &QuadParticleInstance::needsColourExport, &QuadParticleInstance::needsColourReadback>(instance, viewport);
}

// 0x822F6D68
QuadParticleSystem::~QuadParticleSystem()
{
    for (Node* node = firstInstance; node;)
    {
        delete node->instance;
        Node* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstInstance = nullptr;
    for (AssetNode* node = firstAsset; node;)
    {
        GpuParticleAsset_Destroy(node->particles);
        AssetNode* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstAsset = nullptr;
}

// 0x822F6D10, QuadParticleSystem's deleting destructor: the body above, then Mem_Free.

// 0x822F6E18. An asset that doesn't insist on its own shares the first particles that fit it.
EffectInstance* QuadParticleSystem::CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void*)
{
    if (usedBytes > kMaxAssetBytes)
        return nullptr;
    const auto* const params = static_cast<const QuadParticleDef*>(asset);
    AssetNode* shared = nullptr;
    if (!params->keepsOwnParticles)
    {
        for (AssetNode* node = firstAsset; node; node = node->next)
        {
            if (node->particles->isShareable && EffectHandlerKind3_CanShareAsset(params, node->particles))
            {
                ++node->userCount;
                shared = node;
                break;
            }
        }
    }
    if (!shared)
    {
        GpuParticleAsset* const particles = GpuParticleAsset_Create(params);
        if (!particles)
            return nullptr;
        shared = static_cast<AssetNode*>(Mem_Alloc(sizeof(AssetNode)));
        shared->particles = particles;
        shared->userCount = 1;
        shared->next = firstAsset;
        firstAsset = shared;
        usedBytes += 4 * sizeof(AssetVertex) * particles->particleCount;
    }
    auto* const instance = new QuadParticleInstance(effect, shared->particles, params, time,
                                             reinterpret_cast<const uint8_t*>(id), ownerWorld);
    auto* const node = static_cast<Node*>(Mem_Alloc(sizeof(Node)));
    node->creationTime = time;
    node->instance = instance;
    node->emitDuration = params->emitDuration;
    node->isBurst = params->isBurst;
    node->assetNode = shared;
    node->next = firstInstance;
    firstInstance = node;
    return instance;
}

// 0x822F6F80. The particles stay until ReleaseUnused finds them unused.
bool QuadParticleSystem::RemoveInstance(Effect* effect)
{
    Node* previous = nullptr;
    Node* node = firstInstance;
    while (node && node->instance->ownerEffect->id != effect->id)
    {
        previous = node;
        node = node->next;
    }
    if (!node)
        return false;
    if (previous)
        previous->next = node->next;
    else
        firstInstance = node->next;
    delete node->instance;
    if (node->assetNode)
    {
        --node->assetNode->userCount;
        node->assetNode = nullptr;
    }
    Mem_Free(node);
    return true;
}

// 0x821B2B60. Removes the effects that are done and not held; past 384 KB of particles it drops the unused ones.
void QuadParticleSystem::Update(GameWorld*, float time)
{
    for (Node* node = firstInstance; node;)
    {
        Effect* const effect = node->instance->ownerEffect;
        if (effect->heldByModel || effect->heldBySpawner ||
            (!effect->isFinished && (node->emitDuration <= 0.0f || node->creationTime + node->emitDuration >= time)))
        {
            QuadParticleInstance_Update(node->instance, time);
            node = node->next;
        }
        else
        {
            Node* const next = node->next;
            EffectManager_RemoveEffect(manager, effect);
            node = next;
        }
    }
    if (usedBytes > kTrimAssetBytes)
        ReleaseUnused(time);
}

// 0x82274B30
void QuadParticleSystem::DrawEarly(float, uint32_t viewport)
{
    for (AssetNode* node = firstAsset; node; node = node->next)
        node->particles->drawnThisFrame = 0;
    for (Node* node = firstInstance; node; node = node->next)
    {
        if (node->instance)
            QuadParticleInstance_SampleScreenColour(node->instance, viewport);
    }
}

// 0x821B5798
void QuadParticleSystem::DrawMiddle(float time, uint32_t viewport)
{
    for (AssetNode* node = firstAsset; node; node = node->next)
        GpuParticleAsset_Draw(node->particles, time, viewport);
}

// 0x822F7050
void QuadParticleSystem::ReleaseUnused(float time)
{
    AssetNode* previous = nullptr;
    for (AssetNode* node = firstAsset; node;)
    {
        AssetNode* const next = node->next;
        if (node->userCount <= 0)
        {
            GpuParticleAsset* const particles = node->particles;
            if (!particles || time > particles->lastDeathTime)
            {
                if (particles)
                {
                    usedBytes -= 4 * sizeof(AssetVertex) * particles->particleCount;
                    GpuParticleAsset_Destroy(particles);
                }
                if (previous)
                    previous->next = next;
                else
                    firstAsset = next;
                Mem_Free(node);
                node = next;
                continue;
            }
        }
        previous = node;
        node = next;
    }
}

namespace
{
constexpr Vec4 kAxisY = {0.0f, 1.0f, 0.0f, 0.0f};
// Effects past these don't show. The Xbox's are 0x500000, 0x400000 and 0x380000.
constexpr uint32_t kMaxParticleBytes = 0x2000000;
constexpr uint32_t kMaxParticleBytesTight = 0x2000000; // in multiplayer, or an online game's replay
constexpr uint32_t kTrimParticleBytes = 0x1800000;
constexpr uint32_t kMaxLocatorParticles = 50;
constexpr uint32_t kMaxEmitters = 10;
constexpr float kLocatorPrev = 1.0f / 9.0f; // flt_8210A008
constexpr float kDistanceBase = 0.05f;       // flt_82108A2C
constexpr float kDistanceScale = 0.4f;       // flt_82100528
constexpr float kFirstSeedScale = 149.0f;    // flt_8210A380
constexpr float kSecondSeedScale = 1500.0f;  // flt_82DA2870
constexpr int64_t kTopBit = static_cast<int64_t>(1ull << 63);

// 0xFFRRGGBB from the emitter's colour.
uint32_t EmitterColour(const GpuParticleEmitterDef* def)
{
    const auto channel = [](float value) {
        return static_cast<uint32_t>(static_cast<uint8_t>(static_cast<int64_t>(value * 255.0f)));
    };
    return 0xFF000000u | channel(def->colour[0]) << 16 | channel(def->colour[1]) << 8 | channel(def->colour[2]);
}

// The instance's colour scaled then offset and clamped, as 0xFFRRGGBB.
uint32_t TintColour(const Vec4& tint, float scaled, float added)
{
    const float channels[3] = {tint.x, tint.y, tint.z};
    uint32_t colour = 0xFF000000u;
    for (int k = 0; k < 3; ++k)
    {
        float value = channels[k] * scaled + added;
        value = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
        colour |= static_cast<uint32_t>(value * 255.0f) << (16 - 8 * k);
    }
    return colour;
}

uint32_t BufferBytes(const GpuParticleBuffer* buffer)
{
    if (buffer->isStopped)
        return 0;
    switch (buffer->vertexKind)
    {
    case 0:
    case 3:
        return 40 * buffer->vertexCount;
    case 1:
    case 2:
        return 32 * buffer->vertexCount;
    default:
        return 0;
    }
}

GpuParticleBuffer* CreateEmitterBuffer(ParticleSystem* system, const GpuParticleEmitterDef* def, uint32_t count,
                                       uint32_t undrawnCount)
{
    return GpuParticleBuffer_Create(system, def->vertexKind, def->shadingMode, def->isSoftEdged, def->isFourFrame, def->particleEffectId ? 0 : 1, count,
                                    undrawnCount, def->pointSize, def->ignoresLight, def->isShadowed, def->dragBase, def->endAlphaMin, def->fadeInEnd,
                                    def->fadeOutStart, def->skipsAxisDrag, def->flickers, def->flickersPerSecond, def->gravity, def->softEdgeDistance,
                                    def->framesPerSecond, def->turnsAlongVelocity, def->wobbles, def->wobbleFirst[0], def->wobbleFirst[1], def->wobbleFirst[2],
                                    def->wobbleFirst[3], def->wobbleSecond[0], def->wobbleSecond[1], def->wobbleSecond[2], def->wobbleSecond[3],
                                    def->hasRamp, def->rampsBeforeSplit, def->rampSplit);
}

// The offset's z, y then x, each bound scaled by the emitter's scale.
Vec4 RandomOffset(const float* low, const float* high, float scale)
{
    const float z = RandomRange(low[2] * scale, high[2] * scale);
    const float y = RandomRange(low[1] * scale, high[1] * scale);
    const float x = RandomRange(low[0] * scale, high[0] * scale);
    return Vec4{x, y, z, 0.0f};
}

// Normalised: in a cone about the axis, or through a disc across it.
Vec4 RandomDirection(const GpuParticleInstance* instance)
{
    const GpuParticleEmitterDef* const def = instance->emitterDef;
    const Vec4& axis = instance->emitAxis;
    Vec4 direction;
    if (def->emitsInCone)
    {
        const float n1 = RandomSigned();
        const float n2 = RandomSigned();
        const float n3 = RandomSigned();
        const Vec4 normal = Vec3_Normalize(Vec4{n3, n2, n1, 0.0f});
        const float along = RandomSpread(def->spread);
        direction = Add(Scale(axis, along), Vec3_Cross(axis, normal));
    }
    else
    {
        const float n1 = RandomSigned();
        const float n2 = RandomSigned();
        const float radius = RandomUnit() * def->spread;
        const Vec4 offset = Scale(Vec3_Normalize(Vec4{n2, n1, 0.0f, 0.0f}), radius);
        direction = Add(Add(Scale(instance->sideAxis, offset.x), axis), Scale(instance->upAxis, offset.y));
    }
    return Vec3_Normalize(direction);
}

// Spawns the emitter's effect at the particle written, to follow its locator record.
void SpawnAtParticle(GpuParticleInstance* instance, int32_t index, float time)
{
    if (!instance->locatorBuffer || index == -1)
        return;
    FollowedParticle extra;
    extra.locatorBuffer = instance->locatorBuffer;
    extra.record = reinterpret_cast<const FollowedParticle::Record*>(instance->locatorRecords + 32 * index);
    extra.index = index;
    EffectManager* const manager = instance->ownerWorld->effectManager;
    if (!manager)
        return;
    EffectSpawnBlock block;
    EffectParams_Init(&block);
    block.placementFlags[0] = 1;
    LevelScript_SetRecordsEffects(0);
    EffectManager_CreateEffect(manager, instance->particleEffectAsset, 1, &block, false, false, 0, time, &extra, nullptr, -1.0f,
                               nullptr, nullptr);
    LevelScript_SetRecordsEffects(1);
}

void ClearLocatorRecords(GpuParticleInstance* instance)
{
    instance->locatorRecords = static_cast<uint8_t*>(LockVertices(instance->locatorBuffer));
    std::memset(instance->locatorRecords, 0, 32 * instance->locatorCount);
    UnlockVertices(instance->locatorBuffer);
}
} // namespace

// 0x8231EDF8
ParticleSystem::ParticleSystem(EffectManager* manager, GameWorld* world)
    : EffectSystem(manager), vertexShaders{}, pixelShaders{}, firstInstance(nullptr), firstBuffer(nullptr), usedBytes(0), ownerWorld(world)
{
    AssetId id;
    NamedAssets_Find("fx2DNoiseTexture", &id);
    noiseAsset = static_cast<TextureAsset*>(Asset_Get(&id, 0));
    TextureResource_D3DTexture(noiseAsset, &noiseTexture);
}

// 0x8231EF00
ParticleSystem::~ParticleSystem()
{
    for (InstanceNode* node = firstInstance; node;)
    {
        if (node->instance)
        {
            delete node->instance;
            node->instance = nullptr;
        }
        if (node->bufferNode)
            --node->bufferNode->userCount;
        InstanceNode* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstInstance = nullptr;
    for (BufferNode* node = firstBuffer; node;)
    {
        if (node->buffer)
        {
            GpuParticleBuffer_Destroy(node->buffer);
            node->buffer = nullptr;
        }
        BufferNode* const next = node->next;
        Mem_Free(node);
        node = next;
    }
    firstBuffer = nullptr;
    if (noiseAsset)
    {
        Asset_Release(noiseAsset);
        noiseAsset = nullptr;
        noiseTexture = nullptr;
    }
    for (D3DVertexShader*& shader : vertexShaders)
    {
        if (shader)
            Resource_UnbindVertexShaderAndRelease(&shader);
    }
    for (D3DPixelShader*& shader : pixelShaders)
    {
        if (shader)
            Resource_UnbindPixelShaderAndRelease(&shader);
    }
}

// 0x8231EEA8, ParticleSystem's deleting destructor: the body above, then Mem_Free.

// 0x82244490. An emitter without a spawned effect shares the first buffer it matches; one with keeps its own, with at
// most 50 vertices.
EffectInstance* ParticleSystem::CreateInstance(void* asset, Effect* effect, float time, const AssetId* id, void* extra)
{
    uint32_t limit = kMaxParticleBytes;
    if (g_isOnline)
        limit = kMaxParticleBytesTight;
    else if (const LevelScript* const script = Level_CurrentScript(); script && script->isReplay && script->replayWasOnline)
        limit = kMaxParticleBytesTight;
    const auto* const def = static_cast<const GpuParticleEmitterDef*>(asset);
    if (usedBytes > limit || (g_isOnline && def->particleEffectId))
        return nullptr;
    {
        const AssetKey key(def->textureId);
        if (!FileManager_Contains(&key, 0xFF))
            return nullptr;
    }

    BufferNode* shared = nullptr;
    uint32_t count = def->vertexCount;
    uint32_t undrawnCount = def->undrawnCount;
    if (def->particleEffectId)
    {
        count = count > kMaxLocatorParticles ? kMaxLocatorParticles : count;
        undrawnCount = undrawnCount > kMaxLocatorParticles ? kMaxLocatorParticles : undrawnCount;
    }
    else
    {
        for (BufferNode* node = firstBuffer; node; node = node->next)
        {
            if (node->buffer->isShareable && GpuParticleBuffer_MatchesEmitterDef(def, node->buffer) &&
                static_cast<uint8_t>(def->drawsOverSceneCopy == 1) == node->drawsOverSceneCopy &&
                static_cast<uint8_t>(def->drawsEarly == 1) == node->drawsEarly &&
                static_cast<uint8_t>(def->drawsLate == 1) == node->drawsLate)
            {
                shared = node;
                break;
            }
        }
    }

    if (shared)
    {
        ++shared->userCount;
    }
    else
    {
        GpuParticleBuffer* buffer = count ? CreateEmitterBuffer(this, def, count, undrawnCount) : nullptr;
        if (!buffer)
        {
            ReleaseUnused(time);
            if (!count)
                return nullptr;
            buffer = CreateEmitterBuffer(this, def, count, undrawnCount);
            if (!buffer)
                return nullptr;
        }
        GpuParticleBuffer_SetTextures(buffer, &def->textureId, &def->secondTextureId);
        buffer->blendMode = def->blendMode;
        buffer->blendFactorAlpha = def->blendFactorAlpha > 1.0f ? 1.0f : (def->blendFactorAlpha < 0.0f ? 0.0f : def->blendFactorAlpha);
        buffer->highlightPower = def->highlightPower;
        buffer->highlightColour = def->highlightColour;
        buffer->perturbationScale = def->perturbationScale;
        buffer->colour = EmitterColour(def);

        shared = static_cast<BufferNode*>(Mem_Alloc(sizeof(BufferNode)));
        shared->buffer = buffer;
        shared->userCount = 1;
        shared->byteCount = BufferBytes(buffer);
        shared->drawsOverSceneCopy = def->drawsOverSceneCopy == 1;
        shared->drawsEarly = def->drawsEarly == 1;
        shared->drawsLate = def->drawsLate == 1;
        shared->next = nullptr;
        BufferNode** tail = &firstBuffer;
        while (*tail)
            tail = &(*tail)->next;
        *tail = shared;
        usedBytes += shared->byteCount;
    }

    auto* const instance = new GpuParticleInstance(effect, shared->buffer, def, static_cast<const FollowedParticle*>(extra),
                                             time, reinterpret_cast<const uint8_t*>(id), ownerWorld);
    auto* const node = static_cast<InstanceNode*>(Mem_Alloc(sizeof(InstanceNode)));
    node->instance = instance;
    node->creationTime = time;
    node->bufferNode = shared;
    node->emitDuration = def->emitDuration;
    node->emitsInBursts = def->emitsInBursts;
    node->next = firstInstance;
    firstInstance = node;
    return instance;
}

// 0x822390D8. The buffer stays until ReleaseUnused finds it unused.
bool ParticleSystem::RemoveInstance(Effect* effect)
{
    InstanceNode* previous = nullptr;
    InstanceNode* node = firstInstance;
    while (node && node->instance->ownerEffect->id != effect->id)
    {
        previous = node;
        node = node->next;
    }
    if (!node)
        return false;
    if (previous)
        previous->next = node->next;
    else
        firstInstance = node->next;
    delete node->instance;
    if (node->bufferNode)
    {
        --node->bufferNode->userCount;
        node->bufferNode = nullptr;
    }
    Mem_Free(node);
    return true;
}

// 0x821F8770. Removes the effects that are done and not held, then generates each buffer's queued particles.
void ParticleSystem::Update(GameWorld* world, float time)
{
    for (InstanceNode* node = firstInstance; node;)
    {
        Effect* const effect = node->instance->ownerEffect;
        if (effect->heldByModel || effect->heldBySpawner ||
            (!effect->isFinished && (node->emitDuration <= 0.0f || node->creationTime + node->emitDuration >= time)))
        {
            GpuParticleInstance_Update(node->instance, world, time);
            node = node->next;
        }
        else
        {
            InstanceNode* const next = node->next;
            EffectManager_RemoveEffect(manager, effect);
            node = next;
        }
    }
    if (usedBytes > kTrimParticleBytes)
        ReleaseUnused(time);
    D3DDevice_SetPredication(Device(), 3);
    D3DDevice_SetTexture(Device(), 0, noiseTexture, SamplerBit(0));
    for (BufferNode* node = firstBuffer; node; node = node->next)
    {
        if (node->buffer)
            GpuParticleBuffer_GenerateQueued(node->buffer);
    }
    D3DDevice_SetPredication(Device(), 0);
}

// 0x82257428. Draws the buffers flagged for this pass after the instances' screen colour passes.
void ParticleSystem::DrawEarly(float time, uint32_t viewport)
{
    for (BufferNode* node = firstBuffer; node; node = node->next)
        node->buffer->drawnThisFrame = 0;
    for (InstanceNode* node = firstInstance; node; node = node->next)
    {
        if (node->instance)
            GpuParticleInstance_SampleScreenColour(node->instance, viewport);
    }
    D3DDevice_SetTexture(Device(), 1, PostProcess_GetViewportDepth(), SamplerBit(1));
    for (BufferNode* node = firstBuffer; node; node = node->next)
    {
        if (!node->drawsOverSceneCopy && node->drawsEarly)
            GpuParticleBuffer_Draw(node->buffer, time, viewport, true);
    }
}

// 0x821F9D10
void ParticleSystem::DrawMiddle(float time, uint32_t viewport)
{
    D3DDevice_SetTexture(Device(), 1, PostProcess_GetViewportDepth(), SamplerBit(1));
    D3DDevice_SetShaderGPRAllocation(Device(), 0, 44, 0x54);
    for (BufferNode* node = firstBuffer; node; node = node->next)
    {
        if (!node->drawsOverSceneCopy && !node->drawsEarly && !node->drawsLate)
            GpuParticleBuffer_Draw(node->buffer, time, viewport, true);
    }
    D3DDevice_SetShaderGPRAllocation(Device(), 0, 32, 0x60);
}

// 0x821CF788. These buffers draw untiled, each made ready to draw again first.
void ParticleSystem::DrawLate(float time, uint32_t viewport)
{
    D3DDevice_SetTexture(Device(), 1, PostProcess_GetViewportDepth(), SamplerBit(1));
    for (BufferNode* node = firstBuffer; node; node = node->next)
    {
        if (!node->drawsOverSceneCopy && !node->drawsEarly && node->drawsLate)
        {
            node->buffer->drawnThisFrame = 0;
            GpuParticleBuffer_Draw(node->buffer, time, viewport, false);
        }
    }
}

// 0x822443E0
void ParticleSystem::ReleaseUnused(float time)
{
    BufferNode* previous = nullptr;
    for (BufferNode* node = firstBuffer; node;)
    {
        BufferNode* const next = node->next;
        if (node->userCount <= 0 && (!node->buffer || time >= node->buffer->lastDeathTime))
        {
            if (node->buffer)
            {
                GpuParticleBuffer_Destroy(node->buffer);
                node->buffer = nullptr;
            }
            usedBytes -= node->byteCount;
            if (node == firstBuffer)
                firstBuffer = next;
            else
                previous->next = next;
            Mem_Free(node);
            node = next;
            continue;
        }
        previous = node;
        node = next;
    }
}

// 0x8231F458. The settings baked into the buffer must match, and it must hold as many vertices as the emitter keeps.
bool GpuParticleBuffer_MatchesEmitterDef(const GpuParticleEmitterDef* def, const GpuParticleBuffer* buffer)
{
    if (!Movie_SameAsset(&buffer->textureId, &def->textureId) || !Movie_SameAsset(&buffer->secondTextureId, &def->secondTextureId))
        return false;
    const uint32_t kind = def->vertexKind;
    if (kind != buffer->vertexKind || def->shadingMode != buffer->shadingMode)
        return false;
    if (def->isSoftEdged != buffer->isSoftEdged || (def->isSoftEdged && def->softEdgeDistance != buffer->softEdgeDistance))
        return false;
    if (def->blendMode != buffer->blendMode || def->blendFactorAlpha != buffer->blendFactorAlpha || def->highlightColour != buffer->highlightColour ||
        def->highlightPower != buffer->highlightPower || def->perturbationScale != buffer->perturbationScale)
        return false;
    if (def->shadingMode && EmitterColour(def) != buffer->colour)
        return false;
    if (def->pointSize > buffer->halfPointSize * 2.0f + 10.0f)
        return false;
    if (def->isFourFrame != buffer->isFourFrame || (def->isFourFrame && def->framesPerSecond != buffer->framesPerSecond))
        return false;
    if (def->ignoresLight != buffer->ignoresLight || def->isShadowed != buffer->isShadowed || def->turnsAlongVelocity != buffer->turnsAlongVelocity ||
        def->dragBase != buffer->dragBase)
        return false;
    if (def->flickers != buffer->flickers || (def->flickers && def->flickersPerSecond != buffer->flickersPerSecond))
        return false;
    if ((kind == 3 && def->skipsAxisDrag != buffer->skipsAxisDrag) || ((kind == 2 || kind == 3) && def->endAlphaMin != buffer->endAlpha))
        return false;
    if (kind && def->gravity != buffer->gravity)
        return false;
    if (def->fadeInEnd != buffer->fadeInEnd || def->fadeOutStart != buffer->fadeOutStart)
        return false;
    if (buffer->vertexCount < def->vertexCount)
        return false;
    if (def->wobbles != buffer->wobbles)
        return false;
    if (def->wobbles)
    {
        if (buffer->wobbleFirstA != def->wobbleFirst[0] || buffer->wobbleFirstB != def->wobbleFirst[1] || buffer->wobbleFirstC != def->wobbleFirst[2] ||
            buffer->wobbleFirstD != def->wobbleFirst[3])
            return false;
        if (buffer->wobbleSecondB != def->wobbleSecond[1] || buffer->wobbleSecondC != def->wobbleSecond[2] || buffer->wobbleSecondD != def->wobbleSecond[3] ||
            buffer->wobbleSecondA != def->wobbleSecond[0])
            return false;
    }
    return def->hasRamp == buffer->hasRamp &&
           (!def->hasRamp || (buffer->rampsBeforeSplit == def->rampsBeforeSplit && buffer->rampSplit == def->rampSplit));
}

// 0x82245260. The colour comes from the effect's id argument, or the emitter's. Trap: for a kind past 3 the Xbox
// looks up no locator vertex shader and makes one from an uninitialised id.
GpuParticleInstance::GpuParticleInstance(Effect* effect, GpuParticleBuffer* buffer, const GpuParticleEmitterDef* def,
                             const FollowedParticle* extra, float time, const uint8_t* colour,
                             GameWorld* world)
{
    particleBuffer = buffer;
    ownerEffect = effect;
    emitterDef = def;
    clock = time - def->clockOffset;
    ownerWorld = world;
    if (colour)
        tint = Vec4{colour[0] * kByteScale, colour[1] * kByteScale, colour[2] * kByteScale, 1.0f};
    else
        tint = Vec4{def->colour[0], def->colour[1], def->colour[2], 1.0f};
    needsColourReadback = 0;
    if (def->tintsByScreen)
    {
        needsColourExport = 1;
        MakeScreenColourExport(exportBuffer, exportedColour, exportVertexShader, exportPixelShader);
    }
    else
    {
        needsColourExport = 0;
        exportBuffer = nullptr;
        exportedColour = nullptr;
        exportVertexShader = nullptr;
        exportPixelShader = nullptr;
    }

    particleEffectAsset = nullptr;
    locatorBuffer = nullptr;
    locatorRecords = nullptr;
    locatorCount = 0;
    locatorVertexShader = nullptr;
    locatorPixelShader = nullptr;
    if (extra)
    {
        followedParticle = *extra;
        if (followedParticle.locatorBuffer)
            D3DResource_AddRef(followedParticle.locatorBuffer);
    }
    else
    {
        followedParticle = FollowedParticle{};
        if (def->particleEffectId)
        {
            particleEffectAsset = Asset_Get(&def->particleEffectId, 0);
            locatorCount = buffer->vertexCount;
            locatorBuffer = D3DDevice_CreateVertexBuffer(32 * locatorCount, 0, 0);
            ClearLocatorRecords(this);
            AssetId pixelId;
            AssetId vertexId{};
            NamedAssets_Find("fxParticleLocatorExportPixelShader", &pixelId);
            const D3DVertexElement* elements = nullptr;
            uint32_t stride = 0;
            switch (buffer->vertexKind)
            {
            case 0:
                NamedAssets_Find("fxParticleLocatorExportBasicVertexShader", &vertexId);
                elements = kPosVelAccelElements; // unk_82D9A8CC
                stride = sizeof(PosVelAccelVertex);
                break;
            case 1:
                NamedAssets_Find("fxParticleLocatorExportThetaVertexShader", &vertexId);
                elements = kThetaElements; // unk_82D9A908
                stride = sizeof(ThetaVertex);
                break;
            case 2:
                NamedAssets_Find("fxParticleLocatorExportThetaColouredVertexShader", &vertexId);
                elements = kThetaColouredElements; // unk_82D9A950
                stride = sizeof(ThetaColouredVertex);
                break;
            case 3:
                NamedAssets_Find("fxParticleLocatorExportThetaRingVertexShader", &vertexId);
                elements = kRingElements; // unk_82D9A998
                stride = sizeof(RingVertex);
                break;
            default:
                break;
            }
            void* shader = Asset_Get(&vertexId, 0);
            locatorVertexShader = D3DDevice_CreateVertexShader(shader);
            Asset_Release(shader);
            shader = Asset_Get(&pixelId, 0);
            locatorPixelShader = D3DDevice_CreatePixelShader(shader);
            Asset_Release(shader);
            D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(elements);
            const uint32_t strides[1] = {stride};
            D3DVertexShader_Bind(locatorVertexShader, declaration, strides);
            D3DResource_Release(declaration);
        }
    }

    spawnInterval = def->spawnRate <= 0.0f ? 1.0f : 1.0f / def->spawnRate;
    emitPosition = effect->position;
    emitAxis = def->emitsAlongY ? kAxisY : effect->axis;
    lastEmitPosition = Add(Scale(emitAxis, def->axisOffset), emitPosition);
    isIdle = 1;
    needsPlacement = 1;
    emitTimeLeft = def->emitDuration;
    pauseTimeLeft = def->pauseDuration;
    usesOffsetBox = 0;
    usesOverrideSpeed = 0;
    activationDelay = 0.0f;
    wind = Vec4{};
    Basis(emitAxis, &sideAxis, &upAxis);
    if (Audio_CueExists(def->soundCue))
    {
        hasSound = 1;
        sound.emitter = nullptr;
        sound.workspace = 0xFFFFFFFF;
        sound.source = -1;
        if (effect->isActive && effect->strength >= kQuiet)
            AudioEmitter_PlayCue(&world->audioWorkspace, &sound, &def->soundCue, nullptr, 4, &effect->placedPosition, &effect->placedAxis,
                                 1.0f);
    }
    else
    {
        hasSound = 0;
    }
    waitedTime = 0.0f;
    hasWaited = 0;
}

// 0x821DD4D0. Clears the locator records once more before releasing them.
GpuParticleInstance::~GpuParticleInstance()
{
    if (followedParticle.locatorBuffer)
    {
        D3DResource_Release(followedParticle.locatorBuffer);
        followedParticle.locatorBuffer = nullptr;
    }
    if (locatorBuffer)
    {
        ClearLocatorRecords(this);
        D3DResource_Release(locatorBuffer);
        locatorBuffer = nullptr;
        locatorRecords = nullptr;
    }
    if (locatorVertexShader)
        Resource_UnbindVertexShaderAndRelease(&locatorVertexShader);
    if (locatorPixelShader)
        Resource_UnbindPixelShaderAndRelease(&locatorPixelShader);
    if (particleEffectAsset)
    {
        Asset_Release(particleEffectAsset);
        particleEffectAsset = nullptr;
    }
    ReleaseScreenColourExport(exportBuffer, exportedColour, exportVertexShader, exportPixelShader);
    if (hasSound)
        AudioEmitter_Release(&sound, true, 0);
}

// 0x82246738, GpuParticleInstance's deleting destructor: the body above, then Mem_Free.

// 0x8231F828
void GpuParticleInstance::Draw(float time, uint32_t viewport)
{
    D3DDevice_SetTexture(Device(), 1, PostProcess_GetViewportDepth(), SamplerBit(1));
    GpuParticleBuffer_Draw(particleBuffer, time, viewport, true);
}

// 0x8224A6B0. 7 to 9, 20 and 22 take a float's bits, 12 and 15 a vector's address; each but 22 is recorded for
// replays.
int32_t GpuParticleInstance::SetParameter(int32_t param, uintptr_t value)
{
    const float bits = std::bit_cast<float>(static_cast<uint32_t>(value));
    const auto place = [this] {
        emitTimeLeft = emitterDef->emitDuration;
        pauseTimeLeft = emitterDef->pauseDuration;
        ownerEffect->isActive = 1;
        EffectInstance_UpdatePlacement(this, nullptr, false);
        const Vec4& axis = emitterDef->emitsAlongY ? kAxisY : ownerEffect->placedAxis;
        lastEmitPosition = Add(Scale(axis, emitterDef->axisOffset), ownerEffect->placedPosition);
    };
    switch (param)
    {
    case 5:
        place();
        EffectInstance_RecordParameter(this, 5, value, 0);
        return 1;
    case 6:
        if (!ownerEffect->isActive)
            place();
        EffectInstance_RecordParameter(this, 6, value, 0);
        return 1;
    case 7:
        ownerEffect->isActive = 1;
        emitTimeLeft = bits;
        EffectInstance_RecordParameter(this, 7, value, -1);
        return 1;
    case 8:
        if (!ownerEffect->isActive)
            activationDelay = bits;
        EffectInstance_RecordParameter(this, 8, value, -1);
        return 1;
    case 9:
        if (bits != 0.0f)
        {
            overrideSpeed = bits;
            usesOverrideSpeed = 1;
            EffectInstance_RecordParameter(this, 9, value, -1);
        }
        return 1;
    case 12:
        wind = *reinterpret_cast<const Vec4*>(value);
        EffectInstance_RecordParameter(this, 12, value, 16);
        return 1;
    case 15:
        if (!value)
        {
            usesOffsetBox = 0;
            EffectInstance_RecordParameter(this, 15, 0, 0);
            return 1;
        }
        {
            const Vec4& box = *reinterpret_cast<const Vec4*>(value);
            usesOffsetBox = 1;
            offsetBoxMax[0] = box.x;
            offsetBoxMax[1] = box.y;
            offsetBoxMax[2] = box.z;
            offsetBoxMin[0] = -offsetBoxMax[0];
            offsetBoxMin[1] = -offsetBoxMax[1];
            offsetBoxMin[2] = -offsetBoxMax[2];
        }
        EffectInstance_RecordParameter(this, 15, value, 16);
        return 1;
    case 20:
        if (bits != 0.0f)
        {
            Effect* const effect = ownerEffect;
            if (effect->assetIsHeapBlock)
            {
                static_cast<GpuParticleEmitterDef*>(effect->asset)->scale = bits;
            }
            else if (!effect->skipsAssetRelease && effect->asset)
            {
                auto* const copy = static_cast<GpuParticleEmitterDef*>(Mem_Alloc(sizeof(GpuParticleEmitterDef)));
                std::memcpy(copy, effect->asset, sizeof(GpuParticleEmitterDef));
                copy->scale = bits;
                Asset_Release(effect->asset);
                emitterDef = copy;
                effect->asset = copy;
                effect->assetIsHeapBlock = 1;
            }
            EffectInstance_RecordParameter(this, 20, value, -1);
        }
        return 1;
    case 22:
        if (bits != 0.0f)
        {
            clock = bits;
            needsPlacement = 1;
            hasWaited = 0;
            waitedTime = 0.0f;
        }
        return 1;
    default:
        return EffectInstance::SetParameter(param, value);
    }
}

// 0x821F5D48. Kinds 0 to 2 queue their particles for the GPU unless spawning, boxed or sped (kind 2 also unless
// tinted by the screen); the rest are written one by one.
void GpuParticleInstance_Update(GpuParticleInstance* instance, GameWorld* world, float time)
{
    const float elapsed = time - instance->clock;
    Effect* effect = instance->ownerEffect;
    if (!effect->isActive && instance->activationDelay > 0.0f)
    {
        instance->activationDelay -= elapsed;
        if (instance->activationDelay <= 0.0f)
            effect->isActive = 1;
    }
    effect = instance->ownerEffect;
    if ((!effect->isActive || effect->strength < kQuiet) && instance->hasSound && AudioEmitter_IsPlaying(&instance->sound))
        AudioEmitter_Release(&instance->sound, true, 0);
    instance->waitedTime += elapsed;
    if (!instance->hasWaited)
    {
        if (instance->waitedTime <= instance->emitterDef->startDelay)
        {
            instance->clock = time;
            return;
        }
        instance->hasWaited = 1;
    }

    effect = instance->ownerEffect;
    const GpuParticleEmitterDef* def = instance->emitterDef;
    if ((!effect->wasPlaced && !effect->skipsPlacement && elapsed > 0.0f) || def->spawnRate == 0.0f || !effect->isActive ||
        effect->strength < kQuiet)
    {
        if (effect->wasPlaced || effect->skipsPlacement)
            instance->needsPlacement = 1;
        if (instance->isIdle)
            instance->needsPlacement = 1;
        instance->isIdle = 1;
        instance->clock = time;
        return;
    }
    instance->isIdle = 0;

    // Between bursts: count down the burst and the pause, and keep the spawned effects' locators exported.
    if (def->emitsInBursts && !instance->needsPlacement)
    {
        instance->clock = time;
        if (instance->emitTimeLeft > 0.0f)
        {
            instance->emitTimeLeft -= elapsed;
            if (instance->emitTimeLeft <= 0.0f)
                effect->isActive = 0;
        }
        if (instance->pauseTimeLeft > 0.0f)
        {
            instance->pauseTimeLeft -= elapsed;
            if (instance->pauseTimeLeft <= 0.0f)
            {
                instance->pauseTimeLeft = instance->emitterDef->pauseDuration;
                instance->emitTimeLeft = instance->emitterDef->emitDuration;
                instance->ownerEffect->isActive = 1;
                instance->needsPlacement = 1;
            }
        }
        if (!instance->locatorBuffer)
            return;
        if (time >= instance->particleBuffer->lastDeathTime && instance->emitTimeLeft == 0.0f && instance->pauseTimeLeft == 0.0f)
        {
            ClearLocatorRecords(instance);
            instance->ownerEffect->isActive = 0;
            instance->ownerEffect->isFinished = 1;
            return;
        }
        GpuParticleInstance_ExportLocators(instance, time);
        return;
    }
    if (def->tintsByScreen && (instance->needsColourExport || instance->needsColourReadback))
        return;

    bool placed = false;
    Vec4 followed = {};
    Vec4 followedAxis = {};
    if (const FollowedParticle::Record* const record = instance->followedParticle.record)
    {
        if (!record->isAlive)
        {
            effect->isFinished = 1;
            instance->ownerEffect->isActive = 0;
            return;
        }
        followed = Vec4{record->position[0], record->position[1], record->position[2], 0.0f};
        if (def->emitsAlongY)
            instance->emitAxis = kAxisY;
        else
            followedAxis = Vec4{record->direction[0], record->direction[1], record->direction[2], 0.0f};
        placed = true;
    }
    else
    {
        instance->emitPosition = effect->placedPosition;
        instance->emitAxis = def->emitsAlongY ? kAxisY : effect->placedAxis;
        if (def->axisOffset > 0.0f)
            instance->emitPosition = Add(Scale(instance->emitAxis, def->axisOffset), instance->emitPosition);
    }

    const float wanted = elapsed * def->spawnRate;
    const int32_t whole = static_cast<int32_t>(wanted);
    const int32_t count = static_cast<float>(whole) > wanted ? whole - 1 : whole;
    Vec4 motion = {};
    if (instance->locatorBuffer)
        GpuParticleInstance_ExportLocators(instance, time);

    // A fresh start takes the level's light for the buffer's pixel constants 195 and 196.
    if (instance->needsPlacement && !instance->particleBuffer->ignoresLight)
    {
        const LightProbes* const light = world->lightProbes;
        Vec4 colour = g_environmentConstants.ambientColor;
        if (const float amount = g_graphicsQuality.skyLight; light->isOn && light->isLoaded)
            colour = Vec4{light->baseRed * amount, light->baseGreen * amount, light->baseBlue * amount, 0.0f};
        const Vec4& second = g_environmentConstants.lightColor;
        instance->particleBuffer->lightColour = Vec4{colour.x, colour.y, colour.z, 1.0f};
        instance->particleBuffer->secondLightColour = Vec4{second.x, second.y, second.z, 0.0f};
    }
    if (placed)
    {
        def = instance->emitterDef;
        instance->emitPosition = followed;
        if (!def->emitsAlongY)
            instance->emitAxis = followedAxis;
        if (def->axisOffset > 0.0f)
            instance->emitPosition = Add(Scale(instance->emitAxis, def->axisOffset), instance->emitPosition);
    }

    def = instance->emitterDef;
    const Vec4 moved = Sub(instance->emitPosition, instance->lastEmitPosition);
    uint32_t total;
    float step;
    if (def->emitsInBursts)
    {
        total = static_cast<uint32_t>(static_cast<int64_t>(def->spawnRate));
        step = 0.0f;
        if (instance->locatorBuffer && total > kMaxLocatorParticles)
            total = kMaxLocatorParticles;
        if (def->pauseDuration == 0.0f && !instance->locatorBuffer)
            instance->ownerEffect->isFinished = 1;
    }
    else if (def->emitsByDistance && !instance->needsPlacement)
    {
        const float distance = std::sqrt(moved.x * moved.x + moved.y * moved.y + moved.z * moved.z);
        const uint32_t byDistance = static_cast<uint32_t>(
            static_cast<int64_t>(distance / ((def->startSizeMin + kDistanceBase) * kDistanceScale) * def->distanceRate));
        if (byDistance > static_cast<uint32_t>(count))
        {
            total = byDistance;
            step = elapsed / static_cast<float>(byDistance);
        }
        else
        {
            step = instance->spawnInterval;
            total = static_cast<uint32_t>(count);
        }
    }
    else
    {
        step = instance->spawnInterval;
        total = static_cast<uint32_t>(count);
    }

    if (total)
    {
        Vec4 start = instance->emitPosition;
        Vec4 stride = {};
        if (!instance->needsPlacement)
        {
            start = instance->lastEmitPosition;
            stride = Scale(moved, 1.0f / static_cast<float>(total));
        }
        if (def->inheritsMotion && elapsed > 0.0f && !instance->needsPlacement)
            motion = Scale(Sub(instance->emitPosition, instance->lastEmitPosition), 1.0f / elapsed);
        instance->needsPlacement = 0;
        instance->lastEmitPosition = instance->emitPosition;
        const float* const low = instance->usesOffsetBox ? instance->offsetBoxMin : def->offsetMin;
        const float* const high = instance->usesOffsetBox ? instance->offsetBoxMax : def->offsetMax;
        Basis(instance->emitAxis, &instance->sideAxis, &instance->upAxis);

        const uint32_t kind = def->vertexKind;
        GpuParticleBuffer* const buffer = instance->particleBuffer;
        const bool batched = kind <= 2 && !instance->usesOffsetBox && !instance->usesOverrideSpeed && !instance->locatorBuffer &&
                             (kind != 2 || !def->tintsByScreen);
        if (batched)
        {
            const Vec4 velocity = Add(motion, instance->wind);
            GpuParticleBuffer_QueueParticles(buffer, def, instance->ownerEffect->strength, instance->clock, step,
                                               static_cast<float>(total), &start, &stride, &instance->emitAxis,
                                               &instance->sideAxis, &instance->upAxis, &velocity);
        }
        else if (kind <= 3)
        {
            const float prev = instance->locatorBuffer ? kLocatorPrev : kNoPrev;
            const Vec4 gravity = {0.0f, -(def->scale * def->gravity), 0.0f, 0.0f};
            for (uint32_t i = 0; i < total; ++i)
            {
                def = instance->emitterDef;
                const float scale = def->scale;
                const float index = static_cast<float>(i);
                const Vec4 position = Add(Add(Scale(stride, index), start), RandomOffset(low, high, scale));
                const Vec4 direction = RandomDirection(instance);
                const float speed = (instance->usesOverrideSpeed ? instance->overrideSpeed : RandomRange(def->speedMin, def->speedMax)) * scale;
                Vec4 velocity = Scale(direction, speed);
                if (def->inheritsMotion && elapsed > 0.0f)
                    velocity = Add(velocity, motion);
                velocity = Add(velocity, instance->wind);
                const float strength = instance->ownerEffect->strength;
                const float t = index * step + instance->clock;
                int32_t written;
                if (kind == 0)
                {
                    Vec4 acceleration = Add(Scale(direction, RandomRange(def->accelerationMin, def->accelerationMax) * scale), gravity);
                    if (def->emitsInCone)
                    {
                        const float along = RandomRange(def->axisSpeedMin, def->axisSpeedMax);
                        const float pushed = RandomRange(def->axisAccelerationMin, def->axisAccelerationMax);
                        velocity = Add(Scale(instance->emitAxis, along), velocity);
                        acceleration = Add(Scale(instance->emitAxis, pushed), acceleration);
                    }
                    const float alpha = RandomRange(def->startAlphaMin, def->startAlphaMax) * strength;
                    const float alpha2 = RandomRange(def->endAlphaMin, def->endAlphaMax) * strength;
                    written = GpuParticleBuffer_EmitPosVelAccel(buffer, &position, &velocity, &acceleration,
                                                                def->startSizeMin * scale, def->startSizeMax * scale, def->lifeMin,
                                                                def->lifeMax, alpha, alpha2, t, prev);
                }
                else
                {
                    const auto byte =
                        static_cast<uint8_t>(Random_IntInRangeSeeded(&g_randomSeed, def->randomByteMin, def->randomByteMax));
                    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
                    const bool negative = static_cast<int32_t>(g_randomSeed) > 0;
                    float angle = RandomRange(def->angleMin, def->angleMax);
                    if (negative)
                        angle = -angle;
                    if (kind == 3)
                    {
                        const float alpha = RandomRange(def->startAlphaMin, def->startAlphaMax) * strength;
                        const float added = RandomRange(def->colourAddMin, def->colourAddMax);
                        const float scaled = RandomRange(def->colourScaleMin, def->colourScaleMax);
                        const uint32_t colour = TintColour(instance->tint, scaled, added);
                        const float pushed = def->emitsInCone ? RandomRange(def->axisAccelerationMin, def->axisAccelerationMax) : 0.0f;
                        const float along = def->emitsInCone ? RandomRange(def->axisSpeedMin, def->axisSpeedMax) : 0.0f;
                        written = GpuParticleBuffer_EmitThetaColouredRing(
                            buffer, &position, &velocity, byte, angle, def->startSizeMin * scale, def->startSizeMax * scale,
                            def->endSizeMin * scale, def->endSizeMax * scale, def->lifeMin, def->lifeMax, alpha, colour,
                            &instance->emitAxis, along, pushed, t, prev);
                    }
                    else
                    {
                        if (def->emitsInCone)
                            velocity = Add(Scale(instance->emitAxis, RandomRange(def->axisSpeedMin, def->axisSpeedMax)), velocity);
                        const float alpha = RandomRange(def->startAlphaMin, def->startAlphaMax) * strength;
                        if (kind == 1)
                        {
                            const float alpha2 = RandomRange(def->endAlphaMin, def->endAlphaMax) * strength;
                            written = GpuParticleBuffer_EmitTheta(buffer, &position, &velocity, byte, angle,
                                                                  def->startSizeMin * scale, def->startSizeMax * scale,
                                                                  def->endSizeMin * scale, def->endSizeMax * scale,
                                                                  def->lifeMin, def->lifeMax, alpha, alpha2, t, prev);
                        }
                        else
                        {
                            const float added = RandomRange(def->colourAddMin, def->colourAddMax);
                            const float scaled = RandomRange(def->colourScaleMin, def->colourScaleMax);
                            const uint32_t colour = TintColour(instance->tint, scaled, added);
                            written = GpuParticleBuffer_EmitThetaColoured(
                                buffer, &position, &velocity, byte, angle, def->startSizeMin * scale, def->startSizeMax * scale,
                                def->endSizeMin * scale, def->endSizeMax * scale, def->lifeMin, def->lifeMax, alpha, colour, t,
                                prev);
                        }
                    }
                }
                SpawnAtParticle(instance, written, t);
            }
        }
    }

    if (instance->emitterDef->emitsInBursts)
        instance->clock = time;
    else
        instance->clock += instance->spawnInterval * static_cast<float>(static_cast<uint32_t>(count));
    if (instance->hasSound)
    {
        if (!AudioEmitter_IsPlaying(&instance->sound))
            AudioEmitter_PlayCue(&instance->ownerWorld->audioWorkspace, &instance->sound, &instance->emitterDef->soundCue, nullptr, 4,
                                 &instance->ownerEffect->placedPosition, &instance->ownerEffect->placedAxis, 1.0f);
        AudioEmitter_SetPosition(&instance->sound, &instance->ownerEffect->placedPosition);
        Audio_SetSoundDirection(instance->sound.emitter, &instance->ownerEffect->placedAxis.x);
    }
    if (instance->emitTimeLeft > 0.0f)
    {
        instance->emitTimeLeft -= elapsed;
        if (instance->emitTimeLeft <= 0.0f)
            instance->ownerEffect->isActive = 0;
    }
}

// 0x821F5A68. The first record carries the emitter's index among the buffer's; the rest copy it, each a step later.
int32_t GpuParticleBuffer_QueueParticles(GpuParticleBuffer* buffer, const GpuParticleEmitterDef* def, float alpha,
                                           float time, float step, float count, const Vec4* start,
                                           const Vec4* stride, const Vec4* axis, const Vec4* side, const Vec4* up,
                                           const Vec4* velocity)
{
    if (buffer->isStopped)
        return 0;
    if (buffer->queuedCount >= buffer->maxQueuedCount || !buffer->queuedRecords)
        return 0;
    uint32_t emitter = 0;
    while (emitter < buffer->queuedEmitterCount && buffer->queuedEmitters[emitter] != def)
        ++emitter;
    if (emitter == buffer->queuedEmitterCount)
    {
        if (buffer->queuedEmitterCount >= kMaxEmitters)
            return 0;
        buffer->queuedEmitters[buffer->queuedEmitterCount++] = def;
    }

    const auto put = [](float* out, const Vec4* v) {
        out[0] = v->x;
        out[1] = v->y;
        out[2] = v->z;
    };
    GpuParticleRecord* const first = &buffer->queuedRecords[buffer->queuedCount];
    put(first->position, start);
    put(first->stride, stride);
    put(first->axis, axis);
    put(first->sideAxis, side);
    put(first->upAxis, up);
    put(first->velocity, velocity);
    first->emitterIndex = static_cast<float>(emitter);
    first->strength = alpha;
    first->time = time;
    first->batchIndex = 0.0f;
    ++buffer->queuedCount;
    for (float i = 1.0f; i < count && buffer->queuedCount < buffer->maxQueuedCount; i += 1.0f)
    {
        GpuParticleRecord* const record = &buffer->queuedRecords[buffer->queuedCount];
        std::memcpy(record, record - 1, offsetof(GpuParticleRecord, time));
        record->time = i * step + time;
        record->batchIndex = i;
        ++buffer->queuedCount;
    }
    const float death = buffer->queuedRecords[buffer->queuedCount - 1].time + def->lifeMax;
    if (buffer->lastDeathTime < death)
        buffer->lastDeathTime = death;
    return 1;
}

// 0x821F88B0. Vertex constants 132 on carry two seeds, the ring's place and each emitter's settings. Trap: the Xbox
// leaves the gaps between an emitter's settings uninitialised.
void GpuParticleBuffer_GenerateQueued(GpuParticleBuffer* buffer)
{
    if (!buffer->queuedCount || buffer->isStopped)
        return;
    const uint32_t kind = buffer->vertexKind;
    uint32_t vertices = 0;
    uint32_t floats = 32;
    uint32_t vectors = 8;
    uint32_t stride = 0;
    switch (kind)
    {
    case 0:
        vertices = 5 * buffer->vertexCount;
        floats = 28;
        vectors = 7;
        stride = sizeof(GpuParticleRecord);
        break;
    case 1:
        vertices = 4 * buffer->vertexCount;
        stride = sizeof(GpuParticleRecord);
        break;
    case 2:
        vertices = 4 * buffer->vertexCount;
        floats = 40;
        vectors = 10;
        stride = sizeof(GpuParticleRecord);
        break;
    default:
        break;
    }

    // Vertex constants 128 to 131 export the vertices as four streams.
    D3DDevice* device = Device();
    if (kind < 2)
        SetExportStream(device->vertexConstants128To131[0], buffer->vertices, vertices & 0x7FFFFF, 0x4B072502);
    else
        SetExportStream(device->vertexConstants128To131[0], buffer->vertices, (vertices >> 1) & 0x7FFFFF);
    device->dirtyVertexConstants |= 0x80000000;
    SetExportStream(device->vertexConstants128To131[1], buffer->vertices, vertices & 0x7FFFFF, 0x4B072002);
    device->dirtyVertexConstants |= 0x80000000;
    SetExportStream(device->vertexConstants128To131[2], buffer->vertices, (vertices << 1) & 0x7FFFFE, 0x4B020602);
    device->dirtyVertexConstants |= 0x80000000;
    SetExportStream(device->vertexConstants128To131[3], buffer->vertices, (vertices << 1) & 0x7FFFFE, 0x4B072402);
    device->dirtyVertexConstants |= 0x80000000;

    float constants[4 + kMaxEmitters * 40] = {};
    constants[0] = RandomUnit() * kFirstSeedScale + 1.0f;
    constants[1] = RandomUnit() * kSecondSeedScale;
    constants[2] = static_cast<float>(buffer->nextVertex);
    constants[3] = static_cast<float>(buffer->vertexCount);
    for (uint32_t i = 0; i < buffer->queuedEmitterCount; ++i)
    {
        const GpuParticleEmitterDef* const def = buffer->queuedEmitters[i];
        float* const p = constants + 4 + i * floats;
        p[0] = def->offsetMin[0];
        p[1] = def->offsetMin[1];
        p[2] = def->offsetMin[2];
        p[3] = def->spread;
        p[4] = def->offsetMax[0];
        p[5] = def->offsetMax[1];
        p[6] = def->offsetMax[2];
        p[7] = def->emitsInCone ? 1.0f : -1.0f;
        p[8] = def->speedMin;
        p[9] = def->speedMax;
        p[10] = def->accelerationMin;
        p[11] = def->accelerationMax;
        p[12] = def->startAlphaMin;
        p[13] = def->startAlphaMax;
        p[14] = def->endAlphaMin;
        p[15] = def->endAlphaMax;
        p[16] = def->startSizeMin;
        p[17] = def->startSizeMax;
        if (kind == 0)
        {
            p[18] = def->lifeMin;
            p[19] = def->lifeMax;
            if (def->emitsInCone)
            {
                p[20] = def->axisSpeedMin;
                p[21] = def->axisSpeedMax;
                p[22] = def->axisAccelerationMin;
                p[23] = def->axisAccelerationMax;
            }
            p[24] = def->gravity;
            p[25] = def->scale;
            continue;
        }
        p[18] = def->endSizeMin;
        p[19] = def->endSizeMax;
        p[20] = def->lifeMin;
        p[21] = def->lifeMax;
        p[22] = def->scale;
        if (def->emitsInCone)
        {
            p[24] = def->axisSpeedMin;
            p[25] = def->axisSpeedMax;
            p[26] = def->axisAccelerationMin;
            p[27] = def->axisAccelerationMax;
        }
        p[28] = static_cast<float>(def->randomByteMin);
        p[29] = static_cast<float>(def->randomByteMax);
        p[30] = def->angleMin;
        p[31] = def->angleMax;
        if (kind == 2)
        {
            p[32] = def->colour[0];
            p[33] = def->colour[1];
            p[34] = def->colour[2];
            p[36] = def->colourScaleMin;
            p[37] = def->colourScaleMax;
            p[38] = def->colourAddMin;
            p[39] = def->colourAddMax;
        }
    }
    const uint32_t count = buffer->queuedEmitterCount * vectors + 1;
    const uint64_t dirty = static_cast<uint64_t>(kTopBit >> ((131 + count) / 4 - 33)) >> 33;
    D3DDevice_SetVertexShaderConstantF(Device(), 132, constants, count, dirty);

    device = Device();
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(Device(), buffer->generationVertexShader);
    D3DDevice_SetPixelShader(Device(), buffer->generationPixelShader);
    D3DDevice_BeginExport(Device(), 0, buffer->vertexBuffer, 0);
    device = Device();
    if (void* const records = D3DDevice_BeginVertices(device, kPointList, buffer->queuedCount, stride))
    {
        std::memcpy(records, buffer->queuedRecords, buffer->queuedCount * stride);
        device->commandPosition = device->verticesEnd;
    }
    D3DDevice_EndExport(Device(), 0, buffer->vertexBuffer, 0);
    buffer->nextVertex += buffer->queuedCount;
    if (buffer->nextVertex >= buffer->vertexCount)
        buffer->nextVertex -= buffer->vertexCount;
    buffer->queuedCount = 0;
    buffer->queuedEmitterCount = 0;
}

// 0x8231F898. Draws the buffer's vertices once more, exporting each one's position and direction into the locator
// records. Trap: the Xbox leaves vertex constant 192's x, y and z uninitialised.
void GpuParticleInstance_ExportLocators(GpuParticleInstance* instance, float time)
{
    const GpuParticleBuffer* buffer = instance->particleBuffer;
    const float base = buffer->dragBase > kMaxFadeBase ? kMaxFadeBase : buffer->dragBase;
    const float fade = static_cast<float>(std::log(base));
    const float fades[8] = {0.0f,
                            0.0f,
                            0.0f,
                            time,
                            buffer->gravity * 0.5f,
                            1.0f / fade,
                            fade / static_cast<float>(std::log(2.0)),
                            buffer->gravity};
    D3DDevice_SetVertexShaderConstantF(Device(), 192, fades, 2, kVertexConstants192To195);
    D3DDevice* device = Device();
    SetExportStream(device->vertexConstant194, instance->locatorRecords, (2 * instance->locatorCount) & 0x7FFFFE);
    device->dirtyVertexConstants |= 0x8000;

    buffer = instance->particleBuffer;
    float wobble[8] = {};
    if (buffer->wobbles)
    {
        wobble[0] = buffer->wobbleFirstD;
        wobble[1] = buffer->wobbleFirstA;
        wobble[2] = buffer->wobbleFirstB;
        wobble[3] = buffer->wobbleFirstC;
        wobble[4] = buffer->wobbleSecondA;
        wobble[5] = buffer->wobbleSecondB;
        wobble[6] = buffer->wobbleSecondC;
        wobble[7] = buffer->wobbleSecondD;
    }
    D3DDevice_SetVertexShaderConstantF(Device(), 195, wobble, 2, kVertexConstants192To199);
    const int32_t flag = instance->particleBuffer->skipsAxisDrag;
    D3DDevice_SetShaderConstantB(Device(), 0, &flag, 1);
    D3DDevice_SetPredication(Device(), 3);
    device = Device();
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(Device(), instance->locatorVertexShader);
    D3DDevice_SetPixelShader(Device(), instance->locatorPixelShader);
    D3DDevice_BeginExport(Device(), 0, instance->locatorBuffer, 0);
    buffer = instance->particleBuffer;
    if (!buffer->isStopped)
    {
        D3DDevice_SetStreamSource(Device(), 0, buffer->vertexBuffer, 0, 0, 1);
        D3DDevice_DrawVertices(Device(), kPointList, 0, buffer->vertexCount);
    }
    D3DDevice_EndExport(Device(), 0, instance->locatorBuffer, 0);
    D3DDevice_ReadBackExport(Device(), instance->locatorBuffer);
    D3DDevice_SetPredication(Device(), 0);
}

// 0x822574F8
void GpuParticleInstance_SampleScreenColour(GpuParticleInstance* instance, uint32_t viewport)
{
    ScreenColourPass<GpuParticleInstance, &GpuParticleInstance::needsColourExport, &GpuParticleInstance::needsColourReadback>(instance, viewport);
}
