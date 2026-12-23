#include "game/draw_context.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>

#include "core/bit_array.h"
#include "core/caff.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/asset_handlers.h"
#include "game/display.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/post_process.h"
#include "game/tone_mapping.h"
#include "game/worlds.h"
#include "libraries/d3d.h"

D3DTexture* g_sharedEnvMapTexture; // 0x82E1996C
TextureRecord* g_sharedEnvMap;     // 0x82E19970
int32_t dword_82E19974;
int32_t g_sharedEnvMapUsers; // 0x82E19978
void* g_heldAssets[6];       // 0x82E1997C
int32_t g_heldAssetFrames;   // 0x82E19994

namespace
{
constexpr uint32_t kDefaultTextureFormat = 0x28280186;
constexpr uint32_t kResourceTypeCubeTexture = 18; // D3DRTYPE_CUBETEXTURE
constexpr uint32_t kLayoutAlignment = 0x1000;

// The XDK's dirty bits for shader constants: one per group of four, from bit 63 down.
uint64_t ConstantBits(uint32_t first, uint32_t count)
{
    uint64_t bits = 0;
    for (uint32_t group = first / 4; group <= (first + count - 1) / 4; ++group)
        bits |= (1ull << 63) >> group;
    return bits;
}

uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 63) >> (sampler + 32);
}

void SetConstant(float* out, const Vec4& value)
{
    out[0] = value.x;
    out[1] = value.y;
    out[2] = value.z;
    out[3] = value.w;
}

Vec4 Negate(const Vec4& v)
{
    return Vec4{-v.x, -v.y, -v.z, -v.w};
}

// The fraction the Xbox gets by rounding value - 0.49999999 to nearest.
float Fraction(float value)
{
    constexpr double kJustUnderHalf = 0.49999999; // dbl_82109918
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(value) - kJustUnderHalf));
    return static_cast<float>(static_cast<double>(value) - whole);
}

// Sets the 3-bit fields at bits 10 and 13 of the sampler's fetch word 0, dirtying the sampler after each.
void SetFetchBits10And13(D3DDevice* device, uint32_t sampler, uint32_t first, uint32_t second)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | ((first & 7) << 10);
    device->dirtyFetchConstants |= SamplerBit(sampler);
    fetch = (fetch & ~0xE000u) | ((second & 7) << 13);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

template <typename T>
T* CaffAt(uint32_t address)
{
    return reinterpret_cast<T*>(Caff_Pointer(address));
}

// 16 bytes of a render graph texture set, after its count and a word.
struct TextureBinding
{
    uint32_t sampler;
    uint16_t texture;         // 0x04, a graph texture
    uint16_t fallbackTexture; // 0x06, the graph texture used unless texture's has as many levels
    uint32_t addressU;        // 0x08, sampler fetch bits 10 to 12
    uint32_t addressV;        // 0x0C, bits 13 to 15
};

// 12 bytes of a render graph constant set: count registers from reg.
struct ConstantBinding
{
    uint32_t reg;
    uint32_t data; // the values, or for the indirect ones a word holding their offset into the instance data
    uint32_t count;
};

constexpr uint32_t kNoRegister = 0xFFFF;
constexpr int32_t kNoPass = 255;
constexpr int32_t kMaxStreams = 16;

// What 82376300 and 82376368 clear before drawing a pass.
void ResetDrawBindings(DrawContext* context)
{
    context->unk10 = 0;
    context->boundStreamSet = 0;
    context->boundVertexShader = 0;
    context->boundPixelShader = 0;
    context->boundBlendColour = 0;
    context->boundConstantSet = 0;
    context->boundTextureSet = 0;
    context->boundMatrix = -1;
    D3DDevice* const device = context->device;
    device->vertexDeclaration = nullptr;
    device->dirtyStates |= 0x80000;
}

void SetBoolConstantCached(DrawContext* context, uint32_t reg, int32_t value)
{
    if (!Group821DFFF0_82333758(&context->boolConstantCache[reg], &value, sizeof(value)))
        return;
    context->boolConstantCache[reg] = value;
    D3DDevice_SetBoolConstants(context->device, reg, &value, 1);
}

// The blend colour: white with alpha min(value, 0.6) * 255.
void SetBlendAlpha(D3DDevice* device, float value)
{
    constexpr float kMaxAlpha = 0.6f;    // 0x82102F50
    constexpr float kAlphaScale = 255.0f; // 0x8210002C
    const float alpha = value - kMaxAlpha >= 0.0f ? kMaxAlpha : value;
    const auto byte = static_cast<uint8_t>(static_cast<int64_t>(alpha * kAlphaScale));
    Common_util_8223D118(device, (static_cast<uint32_t>(byte) << 24) | 0xFFFFFF);
}

// A batch's matrices, three vertex constants each from 133, unless boundMatrix says they're there already.
void SetBatchMatrices(DrawContext* context, int32_t first, int32_t count)
{
    constexpr uint32_t kFirstRegister = 133;
    if (context->boundMatrix == first)
        return;
    context->boundMatrix = first;
    uint32_t reg = kFirstRegister;
    for (int32_t i = 0; i < count; ++i, reg += 3)
        D3DDevice_SetVertexShaderConstantF(context->device, reg, &context->matrices[first + i].r[0].x, 3,
                                           ConstantBits(reg, 3));
}

const RenderGraphPasses* Passes(const RenderGraphInstance* graph)
{
    return static_cast<const RenderGraphPasses*>(graph->passes);
}

bool PassHasEntries(const RenderGraphPasses* passes, int32_t pass)
{
    return passes->passes[pass].entryCount != 0;
}
} // namespace

// 0x82BC64E8
uint16_t GetU16_24(const TextureRecord* texture)
{
    return texture->width;
}

// 0x82BC64F0
uint16_t GetU16_26(const TextureRecord* texture)
{
    return texture->height;
}

// 0x82BC5998
void StatusDial_util_82BC5998(const TextureRecord* texture, uint32_t* format)
{
    *format = texture->format;
}

// 0x821EC7E8. Binds the record's texture to the sampler; kind 4 keeps a list and binds its first entry.
void Common_util_821EC7E8(const TextureRecord* texture, uint32_t sampler)
{
    const uint64_t mask = (1ull << 63) >> (sampler + 32);
    switch (texture->kind)
    {
    case 0:
    case 2:
    case 3:
    case 5:
        D3DDevice_SetTexture(g_device, sampler, CaffAt<D3DTexture>(texture->texture), mask);
        break;
    case 4:
        D3DDevice_SetTexture(g_device, sampler, CaffAt<D3DTexture>(*CaffAt<const uint32_t>(texture->texture)),
                             mask);
        break;
    default:
        break;
    }
}

// 0x82BC6B00
void DrawSettings_Init(DrawSettings* settings)
{
    settings->scalesPass = 1;
    settings->unk0C = 1.0f;
    settings->passCount = 16;
    settings->passSpread = 1.0f;
    settings->pass = 255;
    settings->unk18 = 0.2f;
    settings->unk14 = 0;
    settings->unk1C = 0.5f;
    settings->unk20 = -0.5f;
    settings->unk24 = 1.0f;
    settings->passOffset = 0.0f;
    settings->unk34 = 0.75f;
    settings->unk38 = 0.25f;
    settings->unk3C = 1.0f;
}

// 0x82373AA8
void Render_CreateDefaultTexture()
{
    D3DTexture* texture = D3DDevice_CreateTexture(128, 128, 6, 1, 0, kDefaultTextureFormat, 0,
                                                  kResourceTypeCubeTexture);
    g_sharedEnvMapTexture = texture;

    auto* record = static_cast<TextureRecord*>(Mem_Alloc(sizeof(TextureRecord)));
    std::memset(record, 0, sizeof(TextureRecord));
    XGGetTextureLayout(texture, &record->baseData, nullptr, nullptr, nullptr, kLayoutAlignment, &record->mipData,
                       nullptr, nullptr, nullptr, kLayoutAlignment);
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(texture, 0, &desc);
    std::strncpy(record->name, "texture", sizeof(record->name) - 1);
    record->name[7] = '\0';

    record->texture = Caff_Address(texture);
    record->kind = 2;
    record->format = desc.format;
    record->width = static_cast<uint16_t>(desc.width);
    record->height = static_cast<uint16_t>(desc.height);
    record->levelCount = static_cast<uint8_t>(D3DTexture_GetLevelCount(texture));
    g_sharedEnvMap = record;

    g_sharedEnvMapUsers = 0;
    for (void*& value : g_heldAssets)
        value = nullptr;
    g_heldAssetFrames = 0;
}

// 0x82373BE0. Once the loading screen is up, draws each of the six textures into a 128 square and resolves it to
// that face of g_sharedEnvMapTexture; they're held in g_heldAssets for three more frames.
void World_util_82373BE0(const AssetId* ids)
{
    constexpr int kFaces = 6;
    if (!g_loadingScreenReady)
        return;
    void* textures[kFaces];
    for (int i = 0; i < kFaces; ++i)
        textures[i] = Asset_Get(&ids[i], 0);
    D3DDevice* device = g_device;
    D3DSurface* const target = device->renderTarget;
    if (target)
        D3DResource_AddRef(target);
    D3DViewport saved;
    saved.x = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[0]));
    saved.y = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[1]));
    saved.width = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[2]));
    saved.height = static_cast<uint32_t>(static_cast<int64_t>(device->viewport[3]));
    saved.minZ = device->viewport[4];
    saved.maxZ = device->viewport[5];
    D3DDevice_SetRenderTarget(g_device, 0, g_postColourTarget);
    const D3DViewport face{0, 0, 128, 128, 0.0f, 1.0f};
    D3DDevice_SetViewport(g_device, &face);
    for (int axis = 0; axis < 2; ++axis)
    {
        device = g_device;
        uint32_t& fetch = device->fetchConstants[0][0];
        fetch = axis == 0 ? (fetch & ~0x1C00u) | (1u << 11) : (fetch & ~0xE000u) | (1u << 14);
        device->dirtyFetchConstants |= 1ull << 31;
    }
    // unk_82DA2230's entries name the faces 0 to 5 in order.
    for (int i = 0; i < kFaces; ++i)
    {
        D3DTexture* d3dTexture = nullptr;
        TextureResource_D3DTexture(static_cast<const TextureAsset*>(textures[i]), &d3dTexture);
        Render_DrawFullscreenTexture(d3dTexture);
        D3DDevice_Resolve(g_device, 0, nullptr, g_sharedEnvMapTexture, nullptr, 0, static_cast<uint32_t>(i), nullptr,
                          1.0f, 0, nullptr);
        if (g_heldAssets[i])
            Asset_Release(g_heldAssets[i]);
        g_heldAssets[i] = textures[i];
    }
    g_heldAssetFrames = 3;
    D3DDevice_SetRenderTarget(g_device, 0, target);
    D3DDevice_SetViewport(g_device, &saved);
}

// 0x82373E00
DrawContext* DrawContext_Create(D3DDevice* device)
{
    auto* context = static_cast<DrawContext*>(Mem_AllocAligned(sizeof(DrawContext), 16));
    std::memset(context, 0, sizeof(DrawContext));
    context->device = device;
    DrawSettings_Init(&context->settings);
    context->unkA854 = 0xFFFFFFFF;
    context->shadowConstants.x = 0.0002f;
    context->unkA850 = 0x808080FF;
    context->filtersAnisotropic = 1;
    return context;
}

// 0x823743A0. Sets usesOwnLights; each block whose source isn't null is copied in.
void Class82159308_util_823743A0(DrawContext* context, int32_t usesOwnLights, const Vec4* viewLightDirection, const Vec4* lightDirection,
                                 const Vec4* lightColour, const Vec4* secondLightDirection, const Vec4* secondLightColour, const void* ambientRed,
                                 const void* ambientGreen, const void* ambientBlue, const Vec4* ambientRest)
{
    context->usesOwnLights = usesOwnLights;
    if (lightDirection)
        context->lightDirection = *lightDirection;
    if (viewLightDirection)
        context->viewLightDirection = *viewLightDirection;
    if (secondLightColour)
        context->secondLightColour = *secondLightColour;
    if (secondLightDirection)
        context->secondLightDirection = *secondLightDirection;
    if (lightColour)
        context->lightColour = *lightColour;
    if (ambientRed)
        std::memcpy(context->ambientRed, ambientRed, sizeof(context->ambientRed));
    if (ambientGreen)
        std::memcpy(context->ambientGreen, ambientGreen, sizeof(context->ambientGreen));
    if (ambientBlue)
        std::memcpy(context->ambientBlue, ambientBlue, sizeof(context->ambientBlue));
    if (ambientRest)
        std::memcpy(context->ambientRest, ambientRest, sizeof(context->ambientRest));
}

// 0x824A0F50
void Class82159308_util_824A0F50(DrawContext* context, const Vec4* lightDirection)
{
    static const Vec4 kTop = {0.08f, 0.08f, 0.08f, 1.0f};           // flt_82E2DD30
    static const Vec4 kBottom = {0.02f, 0.02f, 0.02f, 1.0f};        // flt_82E2DD20
    static const Vec4 kOnes = {1.0f, 1.0f, 1.0f, 1.0f};             // unk_82E2DD10
    static const Vec4 kDefault = {-1.0f, 0.4f, 0.7f, 0.0f};         // unk_82E2DD00
    static const Vec4 kZero = {0.0f, 0.0f, 0.0f, 0.0f};             // unk_82E2DCF0
    static const Vec4 kSecondDirection = {1.0f, 0.4f, -0.7f, 0.0f}; // unk_82E2DCE0
    static const Vec4 kDown = {0.0f, -1.0f, 0.0f, 0.0f};            // unk_82105EB0
    static const Vec4 kScale = {0.88611615f, 1.0229647f, 1.0229647f, 1.0229647f}; // kColourCoefficientScales

    float red[16];
    float green[16];
    float blue[16];
    WorldEnvironment_util(4, &kDown, Vec4{kTop.x, kTop.y, kTop.z, 0.0f}, Vec4{kBottom.x, kBottom.y, kBottom.z, 0.0f},
                          red, green, blue);
    // The Xbox scales only the first four of each into blocks of eight and leaves the rest, and ambientRest's block,
    // as stack garbage; here they're zero.
    Vec4 scaled[3][2] = {};
    const float* const sources[3] = {red, green, blue};
    for (int32_t i = 0; i < 3; ++i)
        scaled[i][0] = Vec4{sources[i][0] * kScale.x, sources[i][1] * kScale.y, sources[i][2] * kScale.z,
                            sources[i][3] * kScale.w};
    const Vec4 unused = {};
    const Vec4* const vector = lightDirection ? lightDirection : &kDefault;
    Class82159308_util_823743A0(context, 1, vector, vector, &kOnes, &kSecondDirection, &kZero, scaled[0], scaled[1],
                                scaled[2], &unused);
}

// 0x82374570. Puts the object matrix times view and projection, transposed, in vertex constants 0 to 3; null means
// no object matrix.
void Common_util_82374570(DrawContext* context, const Matrix44* matrix)
{
    constexpr uint64_t kVertexConstants0To3 = 1ull << 63;
    Matrix44 product = Matrix44_Multiply(context->view, context->projection);
    if (matrix)
        product = Matrix44_Multiply(Matrix44_Multiply(*matrix, context->view), context->projection);
    const Matrix44 constants = Matrix44_Transpose(product);
    D3DDevice_SetVertexShaderConstantF(context->device, 0, &constants.r[0].x, 4, kVertexConstants0To3);
}

// 0x82200498. Sets view and the matrices built from it and projection.
void Common_util_82200498(DrawContext* context, const Matrix44* matrix)
{
    context->view = *matrix;
    const Matrix44 inverse = Matrix_Inverse(*matrix);
    context->inverseViewTransposed = Matrix44_Transpose(inverse);
    context->viewTransposed = Matrix44_Transpose(*matrix);
    context->viewProjectionTransposed = Matrix44_Transpose(Matrix44_Multiply(*matrix, context->projection));
    // The Xbox dots inverseViewTransposed's rows with v76 (0, 0, 0, 1) and v68 (0, 0, -1, 0).
    context->eye = inverse.r[3];
    context->viewDirection = Vec4{-inverse.r[2].x, -inverse.r[2].y, -inverse.r[2].z, -inverse.r[2].w};
}

// 0x82239C18. Sets projection and the product with view.
void Common_util_82239C18(DrawContext* context, const Matrix44* matrix)
{
    context->projection = *matrix;
    context->viewProjectionTransposed = Matrix44_Transpose(Matrix44_Multiply(context->view, context->projection));
}

// 0x82373EB8
void Common_util_82373EB8(const D3DViewport* viewport, DrawContext* context, int32_t mode)
{
    constexpr float kMaxTessellationLevel = 14.0f; // flt_820FEF74
    Common_util_helper_82374B18(context);
    Common_util_helper_82374C90(context, mode);
    const uint32_t bits = mode == 16 || mode == 1 ? 6 : 2;
    D3DDevice* const device = context->device;
    device->rasterMode = (device->rasterMode & ~7u) | bits;
    device->dirtyStates |= 0x40;
    device->maxTessellationLevel = kMaxTessellationLevel;
    device->dirtyFetchConstants |= 1ull << 48;
    Common_util_helper_82374E48(viewport, context, mode);
    Common_util_helper_82375518(context, mode);
    Common_util_helper_82375638(context);
    Render_InvalidateShaderConstantCaches(context);
}

// 0x823744C0. Keeps the time and puts three sine waves of it in sineWaves, the middle one halved.
void Group823744C0(DrawContext* context, float time)
{
    context->time = time;
    const float first = Math_Sin_8221C130(time * 7.83f);                     // flt_82109B14
    const float second = Math_Sin_8221C130(context->time * 11.17f) * 0.5f; // flt_82109B18
    const float third = Math_Sin_8221C130(context->time * 5.01f);         // flt_82109B1C
    context->sineWaves = Vec4{third, second, first, 0.0f};
}

// 0x82374858. Vertex constant 33 is the point with its speed over 6, clamped to 0 to 1, times 0.05; constant 35 is
// (3, size, 1 / size or 0, 0).
void Group82374858(DrawContext* context, const Vec4& point, float speed, float size)
{
    D3DDevice* const device = context->device;
    device->vertexConstant33[0] = point.x;
    device->vertexConstant33[1] = point.y;
    device->vertexConstant33[2] = point.z;
    const float scaled = std::clamp(speed * (1.0f / 6.0f), 0.0f, 1.0f); // flt_821098A0
    device->vertexConstant33[3] = scaled * 0.05f;                       // flt_82108A2C
    device->dirtyVertexConstants |= 1ull << 55;
    device->vertexConstant35[0] = 3.0f; // 0x8210219C
    device->vertexConstant35[1] = size;
    device->vertexConstant35[2] = size > 0.0f ? 1.0f / size : 0.0f;
    device->vertexConstant35[3] = 0.0f;
    device->dirtyVertexConstants |= 1ull << 55;
}

// 0x82374B18. Rebuilds viewProjection and viewProjectionTransposed from view and projection, then hands the latter to
// vertex constant 114.
void Common_util_helper_82374B18(DrawContext* context)
{
    context->viewProjection = Matrix44_Multiply(context->view, context->projection);
    context->viewProjectionTransposed = Matrix44_Transpose(context->viewProjection);
    D3DDevice_SetVertexShaderConstantF(context->device, 114, &context->viewProjectionTransposed.r[0].x, 4, ConstantBits(114, 4));
}

// 0x82374C90. The mode's state bits, then the same filters and fetch bits for samplers 0 to 15.
void Common_util_helper_82374C90(DrawContext* context, int32_t mode)
{
    constexpr float kAlphaReference = 0.0f; // flt_82000C20
    D3DDevice* const device = context->device;
    if (mode == 8)
    {
        D3DDevice_SetStateBit31(device, 1);
        D3DDevice_SetStateBits0(device, 6);
        D3DDevice_SetStateBits8(device, 7);
        device->alphaTest |= 8;
        device->dirtyStates |= 0x40200;
        device->alphaReference = kAlphaReference;
        device->dirtyStates |= 0x8000000;
        device->alphaTest = (device->alphaTest & ~7u) | 4;
        device->dirtyStates |= 0x200;
        device->alphaTest &= ~0x10u;
        device->dirtyStates |= 0x200;
    }
    else if (mode == 4 || mode == 16)
    {
        device->alphaTest &= ~8u;
        device->dirtyStates |= 0x40200;
        device->alphaTest &= ~0x10u;
        device->dirtyStates |= 0x200;
    }
    else if (mode == 1 || mode == 128)
    {
        D3DDevice_SetPixelShader(device, nullptr);
    }

    const uint32_t filter = context->filtersAnisotropic ? 4 : 1;
    for (uint32_t sampler = 0; sampler < 16; ++sampler)
    {
        D3DDevice_SetSamplerMinFilter(device, sampler, filter);
        D3DDevice_SetSamplerMagFilter(device, sampler, filter);
        GameFontRenderer_util_82636938(device, sampler, 2);
        uint32_t& fetch = device->fetchConstants[sampler][0];
        fetch = (fetch & ~0x70000u) | 0x20000u;
        device->dirtyFetchConstants |= SamplerBit(sampler);
        Common_util_helper_826367D8(device, sampler, 0);
        Common_util_helper_826366F8(device, sampler, 0);
    }
}

// 0x82374E48. The camera matrices and the context's constants, samplers 12 to 15 (and 9 for mode 8), bool constant
// 2 and the time constant 74. Modes 1, 32 and 128 set none of it.
void Common_util_helper_82374E48(const D3DViewport* viewport, DrawContext* context, int32_t mode)
{
    constexpr float flt_82D90C14 = 50.0f;
    constexpr float flt_82D90C18 = 85.0f;
    constexpr float kTimeScaleX = 100.0f; // flt_82000AD8
    constexpr float kTimeScaleY = 2.3f;   // flt_82102A0C
    constexpr float kTimeZ = 0.14f;       // flt_82106E74
    if (mode == 1 || mode == 32 || mode == 128)
        return;
    D3DDevice* const device = context->device;
    for (int row = 0; row < 3; ++row)
    {
        SetConstant(device->pixelConstants29To31[row], context->inverseViewTransposed.r[row]);
        device->dirtyPixelConstants |= 1ull << 56;
    }
    for (int row = 0; row < 3; ++row)
    {
        SetConstant(device->vertexConstants29To31[row], context->inverseViewTransposed.r[row]);
        device->dirtyVertexConstants |= 1ull << 56;
    }
    SetConstant(device->pixelConstant52, context->eye);
    device->dirtyPixelConstants |= 1ull << 50;
    SetConstant(device->vertexConstant25, context->eye);
    device->dirtyVertexConstants |= 1ull << 57;
    D3DDevice_SetVertexShaderConstantF(device, 128, &context->viewTransposed.r[0].x, 4, ConstantBits(128, 4));
    D3DDevice_SetPixelShaderConstantF(device, 53, &context->viewTransposed.r[0].x, 4, ConstantBits(53, 4));
    D3DDevice_SetPixelShaderConstantF(device, 24, &context->viewProjectionTransposed.r[0].x, 4, ConstantBits(24, 4));
    SetConstant(device->pixelConstants46To47[0], context->shadowConstants);
    device->dirtyPixelConstants |= 1ull << 52;
    SetConstant(device->pixelConstants46To47[1], context->cascadeStarts);
    device->dirtyPixelConstants |= 1ull << 52;

    for (uint32_t i = 0; i < 3; ++i)
    {
        const uint32_t reg = 60 + i * 4;
        const Matrix44 constants = Matrix44_Transpose(context->cascadeMatrices[i]);
        D3DDevice_SetVertexShaderConstantF(device, reg, &constants.r[0].x, 4, ConstantBits(reg, 4));
        D3DDevice_SetPixelShaderConstantF(device, reg - 3, &constants.r[0].x, 4, ConstantBits(reg - 3, 4));
    }

    // The Xbox leaves z and w as whatever was on its stack; the port writes 0.
    const float upper = flt_82D90C18 > flt_82D90C14 ? flt_82D90C18 : flt_82D90C14 + 1.0f;
    device->pixelConstant48[0] = upper;
    device->pixelConstant48[1] = 1.0f / (upper - flt_82D90C14);
    device->pixelConstant48[2] = 0.0f;
    device->pixelConstant48[3] = 0.0f;
    device->dirtyPixelConstants |= 1ull << 51;

    for (uint32_t i = 0; i < 3; ++i)
    {
        const uint32_t sampler = 13 + i;
        D3DDevice_SetTexture(device, sampler, context->shadowMaps[i], SamplerBit(sampler));
        SetFetchBits10And13(device, sampler, 2, 2);
        D3DDevice_SetSamplerMinFilter(device, sampler, 0);
        device->fetchConstants[sampler][3] &= ~0x01800000u;
        device->dirtyFetchConstants |= SamplerBit(sampler);
        D3DDevice_SetSamplerMagFilter(device, sampler, 0);
    }
    D3DDevice_SetTexture(device, 12, context->rotationNoise, SamplerBit(12));
    SetFetchBits10And13(device, 12, 1, 1);
    D3DDevice_SetSamplerMinFilter(device, 12, 0);
    device->fetchConstants[12][3] &= ~0x01800000u;
    device->dirtyFetchConstants |= SamplerBit(12);
    D3DDevice_SetSamplerMagFilter(device, 12, 0);
    Device_util(device, 12, 0);
    Common_util_helper_82636B10(device, 12, 0);

    if (mode == 8)
    {
        D3DTexture* const screen = viewport ? ScreenCorruptionEffect_util(viewport) : &g_fullScreenCopy;
        D3DDevice_SetTexture(device, 9, screen, SamplerBit(9));
        SetFetchBits10And13(device, 9, 2, 2);
    }

    const int32_t toneMapped = g_secondToneSwitch || g_adaptsExposure ? 1 : 0;
    D3DDevice_SetBoolConstants(device, 2, &toneMapped, 1);
    const float time = context->time;
    device->pixelConstant74[0] = Fraction(time * kTimeScaleX);
    device->pixelConstant74[1] = Fraction(time * kTimeScaleY);
    device->pixelConstant74[2] = kTimeZ;
    device->pixelConstant74[3] = 0.0f;
    device->dirtyPixelConstants |= 1ull << 45;
}

// 0x82375518. The context's colours and directions when usesOwnLights is set, else the world environment's.
void Common_util_helper_82375518(DrawContext* context, int32_t mode)
{
    if (mode == 1 || mode == 128)
        return;
    if (!context->usesOwnLights)
    {
        Common_util_helper_823776A0(context->device);
        return;
    }
    D3DDevice* const device = context->device;
    SetConstant(device->pixelConstant32, context->lightColour);
    device->dirtyPixelConstants |= 1ull << 55;
    SetConstant(device->pixelConstant51, context->lightDirection);
    device->dirtyPixelConstants |= 1ull << 51;
    SetConstant(device->pixelConstants81To82[0], context->secondLightColour);
    device->dirtyPixelConstants |= 1ull << 43;
    SetConstant(device->pixelConstants81To82[1], context->secondLightDirection);
    device->dirtyPixelConstants |= 1ull << 43;
}

// 0x823776A0. g_environmentConstants's colours, the first scaled by g_environmentColorScales[0], and its two directions
// normalised and negated, in pixel constants 32, 51, 81 and 82.
void Common_util_helper_823776A0(D3DDevice* device)
{
    const EnvironmentConstants& constants = g_environmentConstants;
    Vec4 colour = constants.lightColor;
    ColorRGB_ScaleHSVValue(&colour.x, g_environmentColorScales[0]);
    SetConstant(device->pixelConstant32, colour);
    device->dirtyPixelConstants |= 1ull << 55;
    // v65 is the sign mask (kVecSignMask), so the Xbox's XOR negates all four.
    SetConstant(device->pixelConstant51, Negate(Vec3_Normalize(constants.lightDirection)));
    device->dirtyPixelConstants |= 1ull << 51;
    SetConstant(device->pixelConstants81To82[0], constants.secondLightColor);
    device->dirtyPixelConstants |= 1ull << 43;
    SetConstant(device->pixelConstants81To82[1], Negate(Vec3_Normalize(constants.secondLightDirection)));
    device->dirtyPixelConstants |= 1ull << 43;
}

// 0x82375638. Vertex constants 24 and 32 from the time in time.
void Common_util_helper_82375638(DrawContext* context)
{
    constexpr double kScale = 1.173; // dbl_82109FE8
    D3DDevice* const device = context->device;
    const float time = context->time;
    const float scaled = context->animationSpeed * time;
    device->vertexConstant24[0] = scaled;
    device->vertexConstant24[1] = static_cast<float>(scaled * kScale);
    device->vertexConstant24[2] = context->unkA864;
    device->vertexConstant24[3] = context->unkA868;
    device->dirtyVertexConstants |= 1ull << 57;
    device->vertexConstant32[0] = time;
    device->vertexConstant32[1] = static_cast<float>(time * kScale);
    device->vertexConstant32[2] = 1.0f;
    device->vertexConstant32[3] = 1.0f;
    device->dirtyVertexConstants |= 1ull << 55;
}

// 0x82376DC8
void Render_InvalidateShaderConstantCaches(DrawContext* context)
{
    std::memset(context->pixelConstantCache, 0xFF, sizeof(context->pixelConstantCache));
    std::memset(context->vertexConstantCache, 0xFF, sizeof(context->vertexConstantCache));
    std::memset(context->boolConstantCache, 0xFE, sizeof(context->boolConstantCache));
}

// 0x822E4EE0. Hands the graph the membranes' buffer (or the bone slot's), draws the attachments when the message
// allows, then draws the graph with count matrices.
void Common_util_822E4EE0(ModelInstance* model, const RenderFrameMessage* message, const Matrix44* matrices,
                          int32_t count, int32_t needsId, int32_t requiredId)
{
    if (model->membranes.matrixBuffer)
        Group82BC3470(model->renderGraph->graphData, Caff_Address(model->membranes.matrixBuffer));
    else if (const auto* bones = static_cast<const EntityBones*>(model->boneSlots[message->boneSlot]))
        Group82BC3470(model->renderGraph->graphData, bones->vertexBuffer);
    if (!message->skipsAttachments)
        Group821DFFF0_822E7150(model, message);
    Group821DFFF0_82373F70(message->drawContext, model->renderGraph, message->drawMode, matrices, count, needsId, requiredId,
                           static_cast<uint32_t>(message->drawFlags), message->unk24, message->color);
}

// 0x822E4F98. As Common_util_822E4EE0 without the buffers, tinted by colour unless the message's flag 2 asks for
// its own.
void Group821DFFF0_822E4F98(ModelInstance* model, const RenderFrameMessage* message, const Matrix44* matrices,
                            const Vec4* colour, int32_t count, int32_t needsId, int32_t requiredId)
{
    if (!message->skipsAttachments)
        Group821DFFF0_822E7150(model, message);
    const uint32_t flags = static_cast<uint32_t>(message->drawFlags);
    Group821DFFF0_82373F70(message->drawContext, model->renderGraph, message->drawMode, matrices, count, needsId, requiredId, flags,
                           message->unk24, (flags & 2) ? message->color : *colour);
}

// 0x82BC3470
void Group82BC3470(RenderGraphInstanceData* data, uint32_t buffer)
{
    CaffAt<uint32_t>(data->vertexBufferBlock)[0x38 / 4] = buffer;
}

// 0x822E7150. Draws each stepped attachment but those flagged 0x10000000 or 0x08000000, at its first level.
void Group821DFFF0_822E7150(const ModelInstance* model, const RenderFrameMessage* message)
{
    constexpr float kScale = 1.0f; // flt_82000C1C
    for (int32_t i = 0; i < model->steppedCount; ++i)
    {
        const ModelInstanceAttachment* attachment = model->steppedAttachments[i];
        if ((attachment->flags & 0x10000000) || (attachment->flags & 0x08000000))
            continue;
        World_util_822E8338(&attachment->instance->objectState, 0);
        Class82159308_util(&attachment->instance->objectState, 0, Matrix4_GetIdentity(), Matrix4_GetIdentity(), kScale, 0, 0);
        Common_util_822E4EE0(attachment->instance, message, attachment->firstFrame,
                             static_cast<int32_t>(attachment->lastFrame - attachment->firstFrame) + 1, 0, -1);
    }
}

// 0x82373F70. Draws the graph's passes for the mode. Flags: 1, 2 and 4 pick the blending and value, 8 skips the
// state, 0x10 draws pass 1 of mode 4 as is.
void Group821DFFF0_82373F70(DrawContext* context, RenderGraphInstance* graph, int32_t mode, const Matrix44* matrices,
                            int32_t count, int32_t needsId, int32_t requiredId, uint32_t flags, float value, Vec4 colour)
{
    constexpr uint32_t kDrawable = 7;
    constexpr float kOpaque = 1.0f; // flt_82000C1C
    const RenderGraphPasses* const passes = Passes(graph);
    if (!passes || passes->drawableMarker != kDrawable)
        return;
    bool any = false;
    switch (mode)
    {
    case 1:
        any = PassHasEntries(passes, 5) || PassHasEntries(passes, 6);
        break;
    case 4:
        any = PassHasEntries(passes, 0) || PassHasEntries(passes, 1);
        break;
    case 64:
        any = PassHasEntries(passes, 0);
        break;
    case 8:
        any = PassHasEntries(passes, 2) || PassHasEntries(passes, 3) || PassHasEntries(passes, 4);
        break;
    case 128:
        any = PassHasEntries(passes, 2) || PassHasEntries(passes, 3);
        break;
    case 16:
        any = PassHasEntries(passes, 7);
        break;
    default:
        break;
    }
    if (!any)
        return;

    context->needsId = needsId;
    context->requiredId = requiredId;
    Group821DFFF0_82375F98(context, graph, matrices, count);
    if (!(flags & 8))
    {
        if (!(flags & 4))
            value = graph->tintPulse;
        const int32_t tinted = ((graph->flags & 0x20000000) ? -1 : 0) | static_cast<int32_t>(flags & 2);
        if (context->batchesMatrices)
            Group821DFFF0_82375768(context, graph, &g_identityMatrix, 0);
        const int32_t flag = static_cast<int32_t>(flags & 1);
        Group821DFFF0_82375CE0(context, graph, mode, flag, value, tinted);
        Group821DFFF0_82375928(context, mode, flag, value, tinted, colour.w < kOpaque);
        Render_SetPixelShaderConstantsCached(context, 45, &colour.x, 1);
        if (graph->flags & 0x08000000)
        {
            Render_SetPixelShaderConstantsCached(context, 42, graph->slotColourHsl[0], 1);
            Render_SetPixelShaderConstantsCached(context, 56, graph->lastColour, 1);
        }
        Render_SetPixelShaderConstantsCached(context, 28, graph->backgroundTint, 1);
        if (const uint32_t block = graph->graphData->vertexBufferBlock)
        {
            if (const uint32_t buffer = CaffAt<const uint32_t>(block)[0x38 / 4])
                Group821DFFF0_82637138(context->device, 10, Caff_Pointer(buffer), 0);
        }
        Group821DFFF0_82375C38(context, graph);
        if (mode != 1 && mode != 128)
        {
            if (context->usesOwnLights)
                Group821DFFF0(context, reinterpret_cast<const Vec4*>(context->ambientRed),
                              reinterpret_cast<const Vec4*>(context->ambientGreen),
                              reinterpret_cast<const Vec4*>(context->ambientBlue),
                              reinterpret_cast<const Vec4*>(context->ambientRest));
            else if (graph->flags & 0x40000000)
                Group821DFFF0(context, graph->ambientRed, graph->ambientGreen, graph->ambientBlue, &graph->ambientRest);
            else
                Group821DFFF0(context, g_environmentConstants.scaledAmbientRed, g_environmentConstants.scaledAmbientGreen, g_environmentConstants.scaledAmbientBlue,
                              &g_environmentConstants.unk130);
        }
        Group821DFFF0_82376E30(context, 34, &context->sineWaves.x);
        DrawSettings* const settings = &context->settings;
        Set32_0(settings, 0);
        Set32_4(settings, graph->passCount);
        Group821DFFF0_82BC6B88(settings, kNoPass);
        Group821DFFF0_82BC6C08(settings);
        Group821DFFF0_82BC6C98(settings, graph->graph, context->device);
    }
    Group821DFFF0_82376128(context, graph, mode, static_cast<int32_t>(flags & 0x10), static_cast<int32_t>(flags & 1));
}

// 0x82375F98. Takes the matrices into matrices, transposed when the graph draws several at a time, and splits them into
// draws of the graph's matricesPerDraw.
void Group821DFFF0_82375F98(DrawContext* context, const RenderGraphInstance* graph, const Matrix44* matrices,
                            int32_t count)
{
    constexpr float kBatchW = 3.0f;
    const auto perDraw = static_cast<int32_t>(Passes(graph)->matricesPerDraw);
    context->boundMatrix = -1;
    context->matrixCount = count;
    context->batchesMatrices = Passes(graph)->matricesPerDraw > 1;
    context->matricesPerDraw = perDraw;
    // The Xbox divides by matricesPerDraw as is; the port takes 0 there as no draws rather than faulting.
    context->fullDrawCount = perDraw ? count / perDraw : 0;
    context->leftoverMatrices = perDraw ? count % perDraw : 0;
    if (perDraw <= 1)
    {
        for (int32_t i = 0; i < count; ++i)
            context->matrices[i] = matrices[i];
        return;
    }
    for (int32_t i = 0; i < count; ++i)
        context->matrices[i] = Matrix44_Transpose(matrices[i]);
    const auto n = static_cast<float>(perDraw);
    const float constant[4] = {1.0f / n, n * -1.0f, 0.0f, kBatchW};
    Group821DFFF0_82376E30(context, 132, constant);
}

// 0x82376E30. Sets the vertex constant unless the cache at vertexConstantCache already holds it.
void Group821DFFF0_82376E30(DrawContext* context, uint32_t reg, const float* data)
{
    if (!Group821DFFF0_82333758(context->vertexConstantCache[reg], data, sizeof(context->vertexConstantCache[reg])))
        return;
    std::memcpy(context->vertexConstantCache[reg], data, sizeof(context->vertexConstantCache[reg]));
    // The Xbox writes the device's copy of the constant and its dirty bit itself.
    D3DDevice_SetVertexShaderConstantF(context->device, reg, data, 1, ConstantBits(reg, 1));
}

// 0x82376ED8. Sets the pixel constants unless the cache at pixelConstantCache already holds them.
void Render_SetPixelShaderConstantsCached(DrawContext* context, uint32_t reg, const float* data, uint32_t count)
{
    const size_t size = sizeof(context->pixelConstantCache[0]) * count;
    if (!Group821DFFF0_82333758(context->pixelConstantCache[reg], data, static_cast<uint32_t>(size)))
        return;
    std::memcpy(context->pixelConstantCache[reg], data, size);
    D3DDevice_SetPixelShaderConstantF(context->device, reg, data, count, ConstantBits(reg, count));
}

// 0x82333758
bool Group821DFFF0_82333758(const void* a, const void* b, uint32_t size)
{
    return std::memcmp(a, b, size) != 0;
}

// 0x8226AB28. Pixel constants 35 to 41 from the four blocks, and 49 from the first three's x.
void Group821DFFF0(DrawContext* context, const Vec4* ambientRed, const Vec4* ambientGreen, const Vec4* ambientBlue, const Vec4* ambientRest)
{
    constexpr float kZero = 0.0f; // flt_82000C20
    Render_SetPixelShaderConstantsCached(context, 35, &ambientRed->x, 2);
    Render_SetPixelShaderConstantsCached(context, 37, &ambientGreen->x, 2);
    Render_SetPixelShaderConstantsCached(context, 39, &ambientBlue->x, 2);
    Render_SetPixelShaderConstantsCached(context, 41, &ambientRest->x, 1);
    const Vec4 firsts{ambientRed->x, ambientGreen->x, ambientBlue->x, kZero};
    Render_SetPixelShaderConstantsCached(context, 49, &firsts.x, 1);
}

// 0x82375CE0. Bool constants 1, 3 and 4 and pixel constant 69.
void Group821DFFF0_82375CE0(DrawContext* context, const RenderGraphInstance* graph, int32_t mode, int32_t flag,
                            float value, int32_t tinted)
{
    constexpr float kHalf = 0.5f;
    const bool blended = (tinted || value > 0.0f) && (!flag || mode != 8);
    SetBoolConstantCached(context, 1, blended ? 1 : 0);
    const float x = graph->overlayAmount;
    const float half = x * kHalf;
    const float constant[4] = {x, 1.0f - x, half, 1.0f - half};
    Render_SetPixelShaderConstantsCached(context, 69, constant, 1);
    SetBoolConstantCached(context, 4, graph->usesExtraTexture);
    SetBoolConstantCached(context, 3, (graph->flags & 0x04000000) ? -1 : 0);
}

// 0x82375928. The blend states for modes 4, 8 and 64, and pixel constant 50: (1, 0, 0, 0) or zeros.
void Group821DFFF0_82375928(DrawContext* context, int32_t mode, int32_t flag, float value, int32_t tinted,
                            bool translucent)
{
    static constexpr float kOne[4] = {1.0f, 0.0f, 0.0f, 0.0f};  // unk_82105150
    static constexpr float kZero[4] = {0.0f, 0.0f, 0.0f, 0.0f}; // unk_82105160
    D3DDevice* const device = context->device;
    if (mode == 8 || mode == 64)
    {
        if (mode == 8)
            device->depthStencil &= ~4u;
        else
            device->depthStencil |= 4;
        device->dirtyStates |= 0x800;
        D3DDevice_SetStateBits0(device, 6);
        if (value > 0.0f && !flag)
        {
            D3DDevice_SetStateBit30(device, 1);
            D3DDevice_SetStateBits21(device, 0);
            D3DDevice_SetStateBits16(device, 14);
            D3DDevice_SetStateBits24(device, 7);
            SetBlendAlpha(device, value);
        }
        else if (flag)
        {
            D3DDevice_SetStateBit30(device, 1);
            D3DDevice_SetStateBits21(device, 0);
            D3DDevice_SetStateBits16(device, 6);
            D3DDevice_SetStateBits24(device, 1);
        }
        else
        {
            D3DDevice_SetStateBit30(device, 1);
            D3DDevice_SetStateBits21(device, 0);
            D3DDevice_SetStateBits16(device, 0);
            D3DDevice_SetStateBits24(device, 7);
            D3DDevice_SetStateBit31(device, 1);
        }
        Render_SetPixelShaderConstantsCached(context, 50, kOne, 1);
        return;
    }
    if (mode != 4)
        return;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    if (value > 0.0f && !flag)
    {
        D3DDevice_SetStateBit31(device, 1);
        D3DDevice_SetStateBit30(device, 1);
        D3DDevice_SetStateBits0(device, 1);
        D3DDevice_SetStateBits8(device, 0);
        D3DDevice_SetStateBits16(device, 14);
        D3DDevice_SetStateBits24(device, 0);
        D3DDevice_SetStateBits5(device, 0);
        D3DDevice_SetStateBits21(device, 0);
        SetBlendAlpha(device, value);
        Render_SetPixelShaderConstantsCached(context, 50, kZero, 1);
    }
    else if (tinted && !flag)
    {
        D3DDevice_SetStateBit31(device, 1);
        D3DDevice_SetStateBit30(device, 1);
        D3DDevice_SetStateBits21(device, 4);
        D3DDevice_SetStateBits16(device, 1);
        D3DDevice_SetStateBits24(device, 1);
        D3DDevice_SetStateBits5(device, 0);
        D3DDevice_SetStateBits0(device, translucent ? 6 : 1);
        D3DDevice_SetStateBits8(device, translucent ? 7 : 0);
        Render_SetPixelShaderConstantsCached(context, 50, kZero, 1);
    }
    else
    {
        D3DDevice_SetStateBit31(device, 0);
        D3DDevice_SetStateBit30(device, 0);
        Render_SetPixelShaderConstantsCached(context, 50, flag ? kOne : kZero, 1);
    }
}

// 0x82375C38. The instance's own textures for samplers 11, 10 and (while usesExtraTexture is set) 9.
void Group821DFFF0_82375C38(DrawContext* context, const RenderGraphInstance* graph)
{
    D3DDevice* const device = context->device;
    if (graph->attachmentTexture)
        D3DDevice_SetTexture(device, 11, graph->attachmentTexture, SamplerBit(11));
    if (graph->overlayTexture)
        D3DDevice_SetTexture(device, 11, graph->overlayTexture, SamplerBit(11));
    if (graph->overlayNormalTexture)
        D3DDevice_SetTexture(device, 10, graph->overlayNormalTexture, SamplerBit(10));
    if (graph->usesExtraTexture)
        D3DDevice_SetTexture(device, 9, graph->extraTexture, SamplerBit(9));
}

// 0x82375768. Matrix index, transposed, in vertex constants 120 to 123, and times viewProjection at the graph's
// worldViewRegister.
void Group821DFFF0_82375768(DrawContext* context, const RenderGraphInstance* graph, const Matrix44* matrices,
                            int32_t index)
{
    if (context->boundMatrix == index)
        return;
    context->boundMatrix = index;
    const Matrix44& matrix = matrices[index];
    const Matrix44 transposed = Matrix44_Transpose(matrix);
    D3DDevice_SetVertexShaderConstantF(context->device, 120, &transposed.r[0].x, 4, ConstantBits(120, 4));
    const Matrix44 combined = Matrix44_Transpose(Matrix44_Multiply(matrix, context->viewProjection));
    const uint32_t reg = graph->graph->worldViewRegister;
    D3DDevice_SetVertexShaderConstantF(context->device, reg, &combined.r[0].x, 4, ConstantBits(reg, 4));
}

// 0x82376128. Draws the mode's passes: mode 4 passes 0 and 1, 64 pass 0, 8 passes 2, 4 (once per draw setting) and
// 3, 128 passes 2 and 3, 1 passes 5 and 6, 16 pass 7.
void Group821DFFF0_82376128(DrawContext* context, const RenderGraphInstance* graph, int32_t mode, int32_t flag10,
                            int32_t flag1)
{
    const RenderGraphPasses* const passes = Passes(graph);
    D3DDevice* const device = context->device;
    if ((mode == 4 || mode == 64) && PassHasEntries(passes, 0))
        Group821DFFF0_82376300(context, graph, 0);
    if (mode == 4)
    {
        if (!PassHasEntries(passes, 1))
            return;
        if (flag10)
        {
            Group821DFFF0_82376300(context, graph, 1);
            return;
        }
        Group821DFFF0_82374A08(context, flag1);
        Group821DFFF0_82376300(context, graph, 1);
        device->alphaTest &= ~0x10u;
        device->dirtyStates |= 0x200;
        D3DDevice_SetStateBit31(device, 0);
        D3DDevice_SetStateBit30(device, 0);
    }
    if ((mode == 8 || mode == 128) && PassHasEntries(passes, 2))
        Group821DFFF0_82376300(context, graph, 2);
    if (mode == 8 && PassHasEntries(passes, 4))
    {
        Group821DFFF0_82375EE8(context);
        Group821DFFF0_82376368(context, graph);
        Group821DFFF0_82375F28(context);
    }
    if ((mode == 8 || mode == 128) && PassHasEntries(passes, 3))
    {
        Group821DFFF0_82375E98(context);
        Group821DFFF0_82376300(context, graph, 3);
        D3DDevice_SetStateBit30(device, 0);
    }
    if (mode == 1)
    {
        if (!PassHasEntries(passes, 5) && !PassHasEntries(passes, 6))
            return;
        Group821DFFF0_82376300(context, graph, 5);
        Group821DFFF0_82376300(context, graph, 6);
    }
    if (mode == 16 && PassHasEntries(passes, 7))
        Group821DFFF0_82376300(context, graph, 7);
}

// 0x82374A08. The states pass 1 of mode 4 draws with; flag drops Bits21 from 4 to 0.
void Group821DFFF0_82374A08(DrawContext* context, int32_t flag)
{
    D3DDevice* const device = context->device;
    device->alphaTest |= 0x10;
    device->dirtyStates |= 0x200;
    device->alphaTest = (device->alphaTest & 0x00FFFFFFu) | 0xAA000000u; // the Xbox stores the byte at 0x293C
    device->dirtyStates |= 0x200;
    D3DDevice_SetStateBit31(device, 1);
    D3DDevice_SetStateBit30(device, 1);
    D3DDevice_SetStateBits5(device, 0);
    D3DDevice_SetStateBits0(device, 1);
    D3DDevice_SetStateBits8(device, 0);
    D3DDevice_SetStateBits21(device, flag ? 0 : 4);
    D3DDevice_SetStateBits16(device, 6);
    D3DDevice_SetStateBits24(device, 1);
}

// 0x82374958. Vertex constant 24 from animationSpeed to unkA868 and the time: (animationSpeed * time, that * 1.173,
// unkA864, unkA868).
void DataRef_helper_82374958(DrawContext* context)
{
    constexpr double kScale = 1.173; // dbl_82109FE8
    D3DDevice* const device = context->device;
    const float x = context->animationSpeed * context->time;
    device->vertexConstant24[0] = x;
    device->vertexConstant24[1] = static_cast<float>(static_cast<double>(x) * kScale);
    device->vertexConstant24[2] = context->unkA864;
    device->vertexConstant24[3] = context->unkA868;
    device->dirtyVertexConstants |= 1ull << 57;
}

// 0x82374AC8. Undoes 82374A08's states.
void DataRef_helper_82374AC8(DrawContext* context)
{
    D3DDevice* const device = context->device;
    device->alphaTest &= ~0x10u;
    device->dirtyStates |= 0x200;
    D3DDevice_SetStateBit31(device, 0);
    D3DDevice_SetStateBit30(device, 0);
}

// 0x82375E98. The states pass 3 draws with.
void Group821DFFF0_82375E98(DrawContext* context)
{
    D3DDevice* const device = context->device;
    D3DDevice_SetStateBit30(device, 1);
    D3DDevice_SetStateBits16(device, 12);
    D3DDevice_SetStateBits24(device, 7);
    D3DDevice_SetStateBits21(device, 0);
}

// 0x82375EE8. The states pass 4 draws with.
void Group821DFFF0_82375EE8(DrawContext* context)
{
    constexpr float kAlphaReference = 16.0f / 255.0f; // flt_820FE48C
    D3DDevice* const device = context->device;
    device->alphaReference = kAlphaReference;
    device->dirtyStates |= 0x8000000;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
}

// 0x82375F28. Undoes 82375EE8 after pass 4.
void Group821DFFF0_82375F28(DrawContext* context)
{
    constexpr float kAlphaReference = 0.0f; // flt_82000C20
    D3DDevice* const device = context->device;
    D3DDevice_SetStateBits0(device, 6);
    D3DDevice_SetStateBits8(device, 7);
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    device->alphaReference = kAlphaReference;
    device->dirtyStates |= 0x8000000;
}

// 0x82376300
void Group821DFFF0_82376300(DrawContext* context, const RenderGraphInstance* graph, int32_t pass)
{
    const RenderGraphPasses* const passes = Passes(graph);
    if (!passes || !PassHasEntries(passes, pass))
        return;
    ResetDrawBindings(context);
    Group821DFFF0_82376450(context, graph, pass);
}

// 0x82376368. Pass 4 once for each of the draw settings' passes, then the settings back to none.
void Group821DFFF0_82376368(DrawContext* context, const RenderGraphInstance* graph)
{
    const RenderGraphPasses* const passes = Passes(graph);
    if (!passes || !PassHasEntries(passes, 4))
        return;
    ResetDrawBindings(context);
    DrawSettings* const settings = &context->settings;
    // The Xbox reads passCount through the folded getter at 0x828C35C8.
    for (int32_t i = 0; i < settings->passCount; ++i)
    {
        Group821DFFF0_82BC6B88(settings, static_cast<uint32_t>(i));
        Group821DFFF0_82BC6C08(settings);
        Group821DFFF0_82BC6C98(settings, graph->graph, context->device);
        Group821DFFF0_82376450(context, graph, 4);
    }
    Group821DFFF0_82BC6B88(settings, kNoPass);
    Group821DFFF0_82BC6C08(settings);
}

// 0x82376450. Draws the items of each of the pass's entries 82376510 lets through.
void Group821DFFF0_82376450(DrawContext* context, const RenderGraphInstance* graph, int32_t pass)
{
    const RenderGraphPass& entries = Passes(graph)->passes[pass];
    for (uint32_t i = 0; i < entries.entryCount; ++i)
    {
        const RenderGraphDrawEntry& entry = CaffAt<const RenderGraphDrawEntry>(entries.entries)[i];
        if (!Group821DFFF0_82376510(context, graph, &entry))
            continue;
        const auto* items = CaffAt<const RenderGraphDrawItem>(entry.items);
        for (uint32_t j = 0; j < entry.itemCount; ++j)
            Group821DFFF0_82376630(context, graph, &items[j], pass);
    }
}

// 0x82376510. While needsId is set an entry needs requiredId among its ids; any other id (but -1) must have its bit set
// in the slot objectBitsSlot. Otherwise a first id of -1 always draws, else every id needs its bit.
bool Group821DFFF0_82376510(const DrawContext* context, const RenderGraphInstance* graph,
                            const RenderGraphDrawEntry* entry)
{
    constexpr uint32_t kNoId = 0xFFFFFFFF;
    const uint8_t* const bits = Caff_Pointer(graph->graphData->objectBits[context->objectBitsSlot]);
    const auto* ids = CaffAt<const uint32_t>(entry->ids);
    if (context->needsId)
    {
        bool found = false;
        for (uint32_t i = 0; i < entry->idCount; ++i)
        {
            if (ids[i] == static_cast<uint32_t>(context->requiredId))
                found = true;
            else if (ids[i] != kNoId && !Presence_Test(bits, ids[i]))
                return false;
        }
        return found;
    }
    if (ids[0] == kNoId)
        return true;
    for (uint32_t i = 0; i < entry->idCount; ++i)
    {
        if (!Presence_Test(bits, ids[i]))
            return false;
    }
    return true;
}

// 0x82376630. Binds what differs from the last item, then draws it; the blend colour is only set in pass 3.
void Group821DFFF0_82376630(DrawContext* context, const RenderGraphInstance* graph, const RenderGraphDrawItem* item,
                            int32_t pass)
{
    D3DDevice* const device = context->device;
    if (context->boundPixelShader != item->pixelShader)
    {
        D3DDevice_SetPixelShader(device, CaffAt<D3DPixelShader>(*CaffAt<const uint32_t>(item->pixelShader)));
        context->boundPixelShader = item->pixelShader;
    }
    if (context->boundTextureSet != item->textures)
    {
        Group821DFFF0_82376878(context, graph, item->textures);
        context->boundTextureSet = item->textures;
    }
    if (context->boundBlendColour != item->blendColour)
    {
        if (pass == 3)
            Common_util_8223D118(device, *CaffAt<const uint32_t>(item->blendColour));
        context->boundBlendColour = item->blendColour;
    }
    if (context->boundConstantSet != item->shaderConstants)
    {
        Group821DFFF0_823769E8(context, graph, item->shaderConstants);
        context->boundConstantSet = item->shaderConstants;
    }
    if (context->boundVertexShader != item->vertexShader)
    {
        D3DDevice_SetVertexShader(device, CaffAt<D3DVertexShader>(*CaffAt<const uint32_t>(item->vertexShader)));
        context->boundVertexShader = item->vertexShader;
    }
    if (context->boundStreamSet != item->extraStreams)
    {
        Group821DFFF0_82376768(context, graph, item->extraStreams);
        context->boundStreamSet = item->extraStreams;
    }
    const auto* stream = CaffAt<const uint32_t>(item->vertexStream);
    D3DDevice_SetStreamSource(device, 0, Caff_Pointer(stream[0]), 0, stream[1], 1);
    Group821DFFF0_82376B98(context, graph, item->indexBuffer);
}

// 0x82376768. The stream set {total, count, weights, register, then a buffer and stride per stream}: the count
// heaviest of the total weights pick streams 1 on, and the weights go in the vertex constants from the register.
void Group821DFFF0_82376768(DrawContext* context, const RenderGraphInstance* graph, uint32_t set)
{
    const auto* words = CaffAt<const uint32_t>(set);
    const auto count = static_cast<int32_t>(words[1]);
    if (!count)
    {
        context->boundStreamSet = set;
        return;
    }
    uint32_t indices[kMaxStreams];
    float values[kMaxStreams];
    const uint32_t weights = *CaffAt<const uint32_t>(words[2]) + Caff_Address(graph->graphData);
    Group821DFFF0_82BC42A0(indices, CaffAt<const uint32_t>(weights), values, count,
                           static_cast<int32_t>(words[0]));
    D3DDevice* const device = context->device;
    for (uint32_t stream = 1; stream <= static_cast<uint32_t>(count); ++stream)
    {
        const uint32_t index = indices[stream - 1];
        const uint32_t group = ((95 - stream) * 0x5556u) >> 16; // (95 - stream) / 3
        D3DDevice_SetStreamSource(device, stream, Caff_Pointer(words[4 + 2 * index]), 0, words[5 + 2 * index],
                                  (1ull << 63) >> (group + 32));
    }
    const uint32_t reg = words[3];
    if (reg != kNoRegister)
    {
        const uint32_t registers = (static_cast<uint32_t>(count) - 1) / 4 + 1;
        D3DDevice_SetVertexShaderConstantF(device, reg, values, registers, ConstantBits(reg, registers));
    }
}

// 0x82376878. The texture set {count, an offset holder, TextureBindings}. A frame list texture takes its frame from
// the instance data's byte for the sampler.
void Group821DFFF0_82376878(DrawContext* context, const RenderGraphInstance* graph, uint32_t set)
{
    constexpr int32_t kFrameList = 4;
    const auto* words = CaffAt<const uint32_t>(set);
    const auto* bindings = reinterpret_cast<const TextureBinding*>(words + 2);
    const auto* textures = CaffAt<const uint32_t>(graph->graph->textures);
    D3DDevice* const device = context->device;
    for (uint32_t i = 0; i < words[0]; ++i)
    {
        const TextureBinding& binding = bindings[i];
        SetFetchBits10And13(device, binding.sampler, binding.addressU, binding.addressV);
        const auto* first = CaffAt<const TextureAsset>(textures[binding.texture]);
        const auto* chosen = CaffAt<const TextureAsset>(textures[binding.fallbackTexture]);
        uint32_t value = 1;
        if (first && first->levelCount == chosen->levelCount)
        {
            chosen = first;
            value = 0;
        }
        Device_util(device, binding.sampler, value);
        D3DTexture* texture;
        if (chosen->kind == kFrameList)
        {
            const uint32_t block = *CaffAt<const uint32_t>(words[1]) + Caff_Address(graph->graphData);
            const uint8_t frame = CaffAt<const uint8_t>(CaffAt<const uint32_t>(block)[3])[binding.sampler];
            texture = CaffAt<D3DTexture>(CaffAt<const uint32_t>(chosen->textureHeader)[frame]);
        }
        else
        {
            texture = CaffAt<D3DTexture>(chosen->textureHeader);
        }
        D3DDevice_SetTexture(device, binding.sampler, texture, SamplerBit(binding.sampler));
    }
}

// 0x823769E8. The constant set: counts of direct vertex, indirect vertex, direct pixel and indirect pixel
// ConstantBindings, which sit at 0x10, 0x70, 0xD0 and 0x130.
void Group821DFFF0_823769E8(DrawContext* context, const RenderGraphInstance* graph, uint32_t set)
{
    const auto* counts = CaffAt<const uint32_t>(set);
    const uint32_t base = Caff_Address(graph->graphData);
    D3DDevice* const device = context->device;
    const auto* vertex = CaffAt<const ConstantBinding>(set + 0x10);
    for (uint32_t i = 0; i < counts[0]; ++i)
        D3DDevice_SetVertexShaderConstantF(device, vertex[i].reg, CaffAt<const float>(vertex[i].data), vertex[i].count,
                                           ConstantBits(vertex[i].reg, vertex[i].count));
    const auto* vertexIndirect = CaffAt<const ConstantBinding>(set + 0x70);
    for (uint32_t i = 0; i < counts[1]; ++i)
    {
        const ConstantBinding& binding = vertexIndirect[i];
        const uint32_t data = *CaffAt<const uint32_t>(binding.data) + base;
        D3DDevice_SetVertexShaderConstantF(device, binding.reg, CaffAt<const float>(data), binding.count,
                                           ConstantBits(binding.reg, binding.count));
    }
    const auto* pixel = CaffAt<const ConstantBinding>(set + 0xD0);
    for (uint32_t i = 0; i < counts[2]; ++i)
        D3DDevice_SetPixelShaderConstantF(device, pixel[i].reg, CaffAt<const float>(pixel[i].data), pixel[i].count,
                                          ConstantBits(pixel[i].reg, pixel[i].count));
    const auto* pixelIndirect = CaffAt<const ConstantBinding>(set + 0x130);
    for (uint32_t i = 0; i < counts[3]; ++i)
    {
        const ConstantBinding& binding = pixelIndirect[i];
        const uint32_t data = *CaffAt<const uint32_t>(binding.data) + base;
        D3DDevice_SetPixelShaderConstantF(device, binding.reg, CaffAt<const float>(data), binding.count,
                                          ConstantBits(binding.reg, binding.count));
    }
}

// 0x82376B98. Draws the index buffer {buffer, count} once per batch of matrices, or once per matrix.
void Group821DFFF0_82376B98(DrawContext* context, const RenderGraphInstance* graph, uint32_t index)
{
    constexpr uint32_t kTriangleList = 4; // D3DPT_TRIANGLELIST
    const auto* buffer = CaffAt<const uint32_t>(index);
    const uint32_t indexCount = buffer[1];
    context->indicesDrawn += static_cast<uint32_t>(context->matrixCount) * indexCount;
    context->drawCallCount += static_cast<uint32_t>(context->fullDrawCount + (context->leftoverMatrices > 0 ? 1 : 0));
    D3DDevice* const device = context->device;
    Class8206BFB0_util_821DE438(device, Caff_Pointer(buffer[0]));
    if (context->batchesMatrices)
    {
        int32_t first = 0;
        for (int32_t i = 0; i < context->fullDrawCount; ++i)
        {
            SetBatchMatrices(context, first, context->matricesPerDraw);
            D3DDevice_DrawIndexedVertices(device, kTriangleList, 0, 0,
                                          indexCount * static_cast<uint32_t>(context->matricesPerDraw));
            first += context->matricesPerDraw;
        }
        if (context->leftoverMatrices > 0)
        {
            SetBatchMatrices(context, first, context->leftoverMatrices);
            D3DDevice_DrawIndexedVertices(device, kTriangleList, 0, 0,
                                          static_cast<uint32_t>(context->leftoverMatrices) * indexCount);
        }
        return;
    }
    for (int32_t i = 0; i < context->fullDrawCount; ++i)
    {
        Group821DFFF0_82375768(context, graph, context->matrices, i);
        D3DDevice_DrawIndexedVertices(device, kTriangleList, 0, 0, indexCount * static_cast<uint32_t>(context->matricesPerDraw));
    }
}

// 0x82BC42A0. Each weight (an address of a float, 0 for none) and its index; with more weights than count they're
// sorted heaviest first.
void Group821DFFF0_82BC42A0(uint32_t* indices, const uint32_t* weights, float* values, int32_t count, int32_t total)
{
    if (total > count)
    {
        Group821DFFF0_82BC41A8(weights, indices, values, total);
        return;
    }
    for (int32_t i = 0; i < count; ++i)
    {
        indices[i] = static_cast<uint32_t>(i);
        values[i] = weights[i] ? *CaffAt<const float>(weights[i]) : 0.0f;
    }
}

// 0x82BC41A8. Swaps the first neighbours out of order by size until none are; with total 0 it never ends, though
// 82BC42A0 only calls it with two or more.
void Group821DFFF0_82BC41A8(const uint32_t* weights, uint32_t* indices, float* values, int32_t total)
{
    for (int32_t i = 0; i < total; ++i)
    {
        indices[i] = static_cast<uint32_t>(i);
        values[i] = weights[i] ? *CaffAt<const float>(weights[i]) : 0.0f;
    }
    const int32_t last = total - 1;
    int32_t i;
    do
    {
        for (i = 0; i < last; ++i)
        {
            if (Math_Fabs(values[i]) < Math_Fabs(values[i + 1]))
                break;
        }
        if (i < last)
        {
            std::swap(values[i], values[i + 1]);
            std::swap(indices[i], indices[i + 1]);
        }
    } while (i != last);
}

// 0x82B6DBF0
void Set32_0(DrawSettings* settings, uint32_t value)
{
    settings->scalesPass = value;
}

// 0x82B6DC18
void Set32_4(DrawSettings* settings, int32_t value)
{
    settings->passCount = value;
}

// 0x82BC6B88. With scalesPass 1 and passes to draw, the pass is scaled from 16 to passCount.
void Group821DFFF0_82BC6B88(DrawSettings* settings, uint32_t pass)
{
    constexpr float kSixteen = 16.0f;
    constexpr float kHalf = 0.5f;
    if (settings->scalesPass == 1 && settings->passCount && pass != static_cast<uint32_t>(kNoPass))
        settings->pass = static_cast<uint32_t>(static_cast<int32_t>(
            static_cast<float>(pass) * kSixteen / static_cast<float>(settings->passCount) + kHalf));
    else
        settings->pass = pass;
}

// 0x82BC6C08. The vertex constants from passOffset: the pass's offset, then copies of the settings.
void Group821DFFF0_82BC6C08(DrawSettings* settings)
{
    constexpr float kSixteenth = 0.0625f;
    settings->passOffset = settings->pass == static_cast<uint32_t>(kNoPass)
                          ? 0.0f
                          : settings->passSpread * kSixteenth * static_cast<float>(static_cast<int32_t>(settings->pass) + 1);
    settings->unk40[0] = settings->unk18;
    settings->unk40[1] = settings->unk1C;
    settings->unk40[2] = settings->unk20;
    settings->unk40[3] = settings->unk24;
    settings->unk50 = settings->unk0C;
    settings->unk54 = 1.0f - settings->unk28;
    settings->unk5C = settings->unk2C;
}

// 0x82BC6C98. Vertex constants from passOffset at the graph's settingsVertexRegister, and the pass's pixel constant at
// its settingsPixelRegister.
void Group821DFFF0_82BC6C98(const DrawSettings* settings, const ModelAsset_10_54* graph, D3DDevice* device)
{
    constexpr float kSixteenth = 0.0625f;
    constexpr float kHalfSixteenth = 0.03125f;
    if (graph->settingsVertexRegister != kNoRegister)
        D3DDevice_SetVertexShaderConstantF(device, graph->settingsVertexRegister, &settings->passOffset, 3, ConstantBits(graph->settingsVertexRegister, 3));
    if (graph->settingsPixelRegister == kNoRegister)
        return;
    const bool none = settings->pass == static_cast<uint32_t>(kNoPass);
    const int32_t passes = none ? 0 : static_cast<int32_t>(settings->pass) + 1;
    const float offset = none ? 0.0f : settings->passSpread * kSixteenth * static_cast<float>(passes);
    const float constant[4] = {-(static_cast<float>(settings->passCount - passes) * kSixteenth - 1.0f), none ? 1.0f : 0.0f,
                               offset - kHalfSixteenth, 0.0f};
    // The Xbox writes the device's copy of the constant and its dirty bit itself.
    D3DDevice_SetPixelShaderConstantF(device, graph->settingsPixelRegister, constant, 1, ConstantBits(graph->settingsPixelRegister, 1));
}
