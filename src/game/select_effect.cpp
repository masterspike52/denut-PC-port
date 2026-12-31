#include "game/select_effect.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include "core/io/file_requests.h"
#include "core/memory.h"
#include "game/asset_handlers.h"
#include "game/depth_of_field.h"
#include "game/display.h"
#include "game/draw_context.h"
#include "game/fx_fog.h"
#include "game/global_shaders.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/player_camera.h"
#include "game/post_process.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"
#include "platform/platform.h"

namespace
{
constexpr int32_t kSelectBucket = 25;
constexpr uint32_t kBigSize = 512;
constexpr uint32_t kSmallSize = 352;
constexpr uint32_t kVehicleSize = 288;
constexpr uint32_t kFormatL8 = 0x28000102;
constexpr uint32_t kDepthFormat = 0x1A220197;
constexpr uint32_t kFormatA8R8G8B8 = 0x18280186;
constexpr uint32_t kNoMipOffset = 0xFFFFFFFF;
constexpr uint32_t kOutlineMemory = 0x100000;
constexpr uint32_t kBoneBufferSize = 0x1E00;
constexpr uint32_t kOutlineColour = 0xFFC000FF; // unk_82D8F504, 0xRRGGBBAA
constexpr uint32_t kOutlineBlend = 0x37u << 24; // byte_82D8F510
constexpr uint32_t kVehicleBlend = 0x37u << 24; // byte_82D8F511
constexpr float kTwoPi = 6.2831855f;

constexpr uint32_t kTriangleList = 4;
constexpr uint32_t kTriangleStrip = 6;
constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
constexpr uint64_t kPixelConstants8To11 = 1ull << 61;
constexpr uint64_t kColourWriteDirty = 1ull << 37;
constexpr uint64_t kHalfPixelOffsetDirty = 1ull << 35;

constexpr uint64_t SamplerBit(uint32_t sampler)
{
    return (1ull << 31) >> sampler;
}

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

Vec4 Scale(const Vec4& v, float s)
{
    return Vec4{v.x * s, v.y * s, v.z * s, v.w * s};
}

float Length3(const Vec4& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

Vec4 Offset(const Vec4& v, float d)
{
    return Vec4{v.x + d, v.y + d, v.z + d, v.w};
}

Vec4 Min(const Vec4& a, const Vec4& b)
{
    return Vec4{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w)};
}

Vec4 Max(const Vec4& a, const Vec4& b)
{
    return Vec4{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)};
}

// p through all four of m's rows.
Vec4 TransformPoint(const Matrix44& m, const Vec4& p)
{
    return Add(Add(Add(Scale(m.r[0], p.x), Scale(m.r[1], p.y)), Scale(m.r[2], p.z)), m.r[3]);
}

Matrix44 PlacedAt(const Vec4& rotation, const Vec4& position)
{
    Matrix44 out = Matrix44_RotationQuaternion(rotation);
    out.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    return out;
}

Vec4 UnpackColour(uint32_t rgba)
{
    constexpr float kByteScale = 1.0f / 255.0f;
    return Vec4{static_cast<float>(rgba >> 24) * kByteScale, static_cast<float>((rgba >> 16) & 0xFF) * kByteScale,
                static_cast<float>((rgba >> 8) & 0xFF) * kByteScale, static_cast<float>(rgba & 0xFF) * kByteScale};
}

float EntityScale(const Entity* entity)
{
    return entity->modelScale * entity->scaleZ;
}

void EntitySphere(const Entity* entity, Vec4* middle, float* radius)
{
    *middle = TransformPoint(entity->transform, entity->sphereCentre);
    *radius = entity->sphereRadius * EntityScale(entity);
}

ModelInstance* EntityModel(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

void FillEntry(ModelDrawEntry* entry, ModelInstance* model, const Matrix44& transform)
{
    entry->transform = transform;
    entry->model = model;
    entry->bone = -1;
    entry->tintPulse = 0.0f;
    entry->valueIndex = -1;
    entry->indexValue = -1;
}

// What the passes put back once they've drawn into a texture.
struct SavedTargets
{
    D3DSurface* target;
    D3DSurface* depth;
    D3DViewport viewport;
};

uint32_t TruncateToWord(float value)
{
    return static_cast<uint32_t>(static_cast<int64_t>(value));
}

SavedTargets SaveTargets(D3DDevice* device)
{
    SavedTargets saved{device->renderTarget, static_cast<D3DSurface*>(device->depthStencilSurface),
                       {TruncateToWord(device->viewport[0]), TruncateToWord(device->viewport[1]),
                        TruncateToWord(device->viewport[2]), TruncateToWord(device->viewport[3]), device->viewport[4],
                        device->viewport[5]}};
    if (saved.target)
        D3DResource_AddRef(saved.target);
    if (saved.depth)
        D3DResource_AddRef(saved.depth);
    return saved;
}

void RestoreTargets(D3DDevice* device, const SavedTargets& saved)
{
    D3DDevice_SetRenderTarget(device, 0, saved.target);
    D3DResource_Release(saved.target);
    D3DDevice_SetDepthStencilSurface(device, saved.depth);
    D3DResource_Release(saved.depth);
}

// The Xbox's 512 for its 720 lines, and as much more as the picture has, in whole 32s.
uint32_t SilhouetteSize()
{
    return (kBigSize * g_displaySettings.height / kLayoutHeight + 31) & ~31u;
}

uint32_t WidthOf(D3DTexture* texture)
{
    D3DSurfaceDesc desc;
    D3DTexture_GetLevelDesc(texture, 0, &desc);
    return desc.width;
}

void SetSquareViewport(D3DDevice* device, uint32_t size)
{
    const D3DViewport viewport{0, 0, size, size, 0.0f, 1.0f};
    D3DDevice_SetViewport(device, &viewport);
}

void SetTexture(D3DDevice* device, uint32_t sampler, D3DTexture* texture)
{
    D3DDevice_SetTexture(device, sampler, texture, SamplerBit(sampler));
}

void SetShaders(D3DDevice* device, D3DVertexDeclaration* declaration, D3DVertexShader* vertex, D3DPixelShader* pixel)
{
    device->vertexDeclaration = declaration;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, vertex);
    D3DDevice_SetPixelShader(device, pixel);
}

// A 3-bit clamp field of the sampler's fetch word 0, at bit 10, 13 or 16.
void SetClamp(D3DDevice* device, uint32_t sampler, uint32_t shift, uint32_t value)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~(7u << shift)) | (value << shift);
    device->dirtyFetchConstants |= SamplerBit(sampler);
}

void SetClamp2D(D3DDevice* device, uint32_t sampler, uint32_t value)
{
    SetClamp(device, sampler, 10, value);
    SetClamp(device, sampler, 13, value);
}

void SetPixelConstant0(D3DDevice* device, const Vec4& value)
{
    device->pixelConstant0[0] = value.x;
    device->pixelConstant0[1] = value.y;
    device->pixelConstant0[2] = value.z;
    device->pixelConstant0[3] = value.w;
    device->dirtyPixelConstants |= kPixelConstants0To3;
}

void ClearDepthTest(D3DDevice* device)
{
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
}

void SetCullBits(D3DDevice* device, uint32_t value)
{
    device->rasterMode = (device->rasterMode & ~7u) | value;
    device->dirtyStates |= 0x40;
}

void SetHalfPixelOffset(D3DDevice* device, bool on)
{
    device->halfPixelOffset = (device->halfPixelOffset & ~1u) | (on ? 1u : 0u);
    device->dirtyMiscStates |= kHalfPixelOffsetDirty;
}

// colourWriteMasks's low four bits follow colourWriteMask while renderTarget is set.
void SetColourWrite(D3DDevice* device, uint32_t value)
{
    device->colourWriteMask = value;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? value : 0u);
    device->dirtyStates |= kColourWriteDirty;
}

// No depth, blending, alpha test or culling, for a pass over a whole texture.
void SetPassState(D3DDevice* device)
{
    ClearDepthTest(device);
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    SetCullBits(device, 0);
}

void ResolveTo(D3DDevice* device, uint32_t flags, D3DTexture* dest)
{
    D3DDevice_Resolve(device, flags, nullptr, dest, nullptr, 0, 0, nullptr, 0.0f, 0, nullptr);
}

float* PutFloats(float* out, std::initializer_list<float> values)
{
    return std::copy(values.begin(), values.end(), out);
}

// The frame's corners in strip order, with the texcoords each has.
struct FrameCorner
{
    Vec4 position;
    float u;
    float v;
};

void FrameCorners(const Vec4* frame, FrameCorner* corners)
{
    const Vec4& middle = frame[0];
    const Vec4& across = frame[1];
    const Vec4& up = frame[2];
    corners[0] = {Sub(Sub(middle, across), up), 0.0f, 1.0f};
    corners[1] = {Sub(Add(middle, across), up), 1.0f, 1.0f};
    corners[2] = {Add(Sub(middle, across), up), 0.0f, 0.0f};
    corners[3] = {Add(Add(middle, across), up), 1.0f, 0.0f};
}

// The corners' texcoords turned about the texture's middle.
void RotatedCorners(float angle, float uv[4][2])
{
    float s = 0.0f;
    float c = 0.0f;
    Math_SinCos(angle, &s, &c);
    s *= 0.5f;
    c *= 0.5f;
    const float turned[4][2] = {{s + 0.5f, c + 0.5f}, {c + 0.5f, 0.5f - s}, {0.5f - c, s + 0.5f}, {0.5f - s, 0.5f - c}};
    std::copy(&turned[0][0], &turned[0][0] + 8, &uv[0][0]);
}

// Where the position lands on screen, 0 to 1 from the top left.
void ScreenPlace(const Matrix44& viewProjection, const Vec4& position, float* u, float* v)
{
    const Vec4 clip = TransformPoint(viewProjection, position);
    *u = clip.x / clip.w * 0.5f + 0.5f;
    *v = clip.y / clip.w * -0.5f + 0.5f;
}
} // namespace

// 0x8249BC38
SelectEffect::SelectEffect(GameWorld* world)
    : LinkedWorldObject(world, kSelectBucket), bodyModel(nullptr), modelBody(nullptr), outlinesBlocks(0), outlinedEntity(nullptr),
      outlinedVehicle(nullptr), secondVehicle(nullptr), outlinedAttachment(nullptr), drawsInColour(0), radialAngle(0.0f), outlineViewport(0), isFinished(0),
      shownVehicle(nullptr)
{
    outlineMemory = static_cast<uint8_t*>(XMem_AllocPhysical(kOutlineMemory, 0x1000, 0x404));
    XGSetTextureHeader(kBigSize, kBigSize, 1, 0, kFormatA8R8G8B8, 0, 0, kNoMipOffset, 0, &blocksOutlineTexture, nullptr, nullptr);
    XGOffsetResourceAddress(&blocksOutlineTexture, outlineMemory);
    XGSetTextureHeader(kSmallSize, kSmallSize, 1, 0, kFormatA8R8G8B8, 0, 0, kNoMipOffset, 0, &outlineTexture, nullptr,
                       nullptr);
    XGOffsetResourceAddress(&outlineTexture, outlineMemory);
    const uint32_t silhouetteSize = SilhouetteSize();
    silhouetteTexture = D3DDevice_CreateTexture(silhouetteSize, silhouetteSize, 1, 1, 0, kFormatL8, 0, 3);
    blocksSilhouetteTexture = D3DDevice_CreateTexture(kBigSize, kBigSize, 1, 1, 0, kFormatL8, 0, 3);

    AssetId id = 0;
    NamedAssets_Find("selectradial", &id);
    radialTexture = Asset_Get(&id, 0);
    NamedAssets_Find("fxFogWaterPerturbationTexture", &id);
    perturbationTexture = Asset_Get(&id, 0);
    boneBufferSize = kBoneBufferSize;
    for (D3DVertexBuffer*& buffer : boneBuffers)
        buffer = D3DDevice_CreateVertexBuffer(boneBufferSize, 4, 0);
    outlinedBody.bodyEntry = nullptr;
    outlinedBody.entity = nullptr;
    outlinedBody.body = nullptr;
    InlineArray_Init(&outlinedBlocks, sizeof(OutlinedBlock), 10, 0);
    center = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    flags |= 7;
    isShown = 0;
    isShownSecond = 0;

    D3DSurfaceParameters parameters{0x600, 0xD6E, 0};
    shownDepth = D3DDevice_CreateSurface(kVehicleSize, kVehicleSize, kDepthFormat, 0, &parameters);
    parameters.base = 0x648;
    shownTarget = D3DDevice_CreateSurface(kVehicleSize, kVehicleSize, kFormatA8R8G8B8, 0, &parameters);
}

// 0x8249BF50
// 0x8249BEF8 is its deleting form.
SelectEffect::~SelectEffect()
{
    Render_ResetDeviceState();
    if (silhouetteTexture)
        Resource_UnbindAndRelease(&silhouetteTexture);
    if (blocksSilhouetteTexture)
        Resource_UnbindAndRelease(&blocksSilhouetteTexture);
    if (outlineMemory)
        platform::PhysicalFree(outlineMemory);
    for (D3DVertexBuffer*& buffer : boneBuffers)
    {
        D3DResource_Release(buffer);
        buffer = nullptr;
    }
    if (radialTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, radialTexture);
    if (perturbationTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, perturbationTexture);
    if (shownTarget)
    {
        D3DResource_Release(shownTarget);
        shownTarget = nullptr;
    }
    if (shownDepth)
    {
        D3DResource_Release(shownDepth);
        shownDepth = nullptr;
    }
    InlineArray_Free(&outlinedBlocks);
}

// 0x82270CE0. Gathers the models of what it's on and the sphere around them, then forgets what that was, so its owner
// names it again each step.
int32_t SelectEffect::Update(float frameTime, int32_t index)
{
    Values& values = slotValues[index];
    values.outlinesBlocks = outlinesBlocks;
    values.shownPosition = shownPosition;
    values.shownRotation = shownRotation;
    values.shownFits = shownFits;
    values.drawsInColour = drawsInColour;
    if (outlinedEntity)
    {
        values.modelCount = outlinedEntity->world && ModelDrawEntry_FillFromEntity(values.models, outlinedEntity, 0.0f) ? 1 : 0;
        EntitySphere(outlinedEntity, &values.middle, &values.radius);
    }
    else if (outlinedVehicle)
    {
        values.modelCount = ModelDrawEntries_FillFromVehicle(values.models, outlinedVehicle, kSelectModels, 0.0f, nullptr);
        EntitySphere(outlinedVehicle, &values.middle, &values.radius);
    }
    else if (outlinedBody.bodyEntry || outlinedBody.entity)
    {
        values.modelCount = SelectEffect_FillBodyEntry(values.models, &outlinedBody) ? 1 : 0;
        values.middle = Scale(Add(outlinedBody.boxMin, outlinedBody.boxMax), 0.5f);
        values.radius = Length3(Sub(outlinedBody.boxMin, outlinedBody.boxMax)) * 0.5f;
    }
    else if (outlinesBlocks)
    {
        SelectEffect_GetBlocksSphere(&outlinedBlocks, &values.middle, &values.radius);
        values.modelCount = SelectEffect_GatherBlockModels(values.models, &outlinedBlocks, values.groupStarts, values.groupCounts,
                                                           values.groupColours, values.groupFlashes, outlineViewport);
    }
    else if (outlinedAttachment)
    {
        values.modelCount = 0;
        if (outlinedAttachment->instance)
        {
            FillEntry(values.models, outlinedAttachment->instance, *outlinedAttachment->firstFrame);
            values.modelCount = 1;
        }
        values.middle = outlinedAttachment->bufferCentres[world->bufferIndex];
        values.radius = outlinedAttachment->bufferRadii[world->bufferIndex];
    }
    else if (bodyModel)
    {
        FillEntry(values.models, bodyModel, bodyTransform);
        values.modelCount = 1;
        values.middle = Scale(Add(bodyBoxMin, bodyBoxMax), 0.5f);
        values.radius = Length3(Sub(bodyBoxMin, bodyBoxMax)) * 0.5f;
    }
    else
    {
        values.modelCount = 0;
    }

    if (shownVehicle)
    {
        const Matrix44 transform = PlacedAt(values.shownRotation, values.shownPosition);
        // The Xbox passes 256 for shownModels's 128, running on into secondModels, which is only filled after.
        values.shownModelCount = ModelDrawEntries_FillFromVehicle(values.shownModels, shownVehicle, kSelectModels, 0.0f, &transform);
        values.shownMiddle = TransformPoint(transform, Scale(shownVehicle->sphereCentre, EntityScale(shownVehicle)));
        values.shownRadius = shownVehicle->sphereRadius * EntityScale(shownVehicle);
    }
    else
    {
        values.shownModelCount = 0;
    }

    if (!secondVehicle || secondVehicle == outlinedVehicle)
    {
        values.secondModelCount = 0;
    }
    else
    {
        values.secondModelCount = ModelDrawEntries_FillFromVehicle(values.secondModels, secondVehicle, kSelectModels, 0.0f, nullptr);
        EntitySphere(secondVehicle, &values.middle, &values.radius);
    }
    if (values.secondModelCount > 0 && values.modelCount > 0)
        SelectEffect_GetCombinedSphere(&values.middle, &values.radius, outlinedEntity, &outlinedBody, outlinedVehicle, secondVehicle);

    if (outlinedEntity || outlinedBody.bodyEntry || outlinedBody.entity || outlinedVehicle || outlinesBlocks || secondVehicle || outlinedAttachment || bodyModel)
    {
        if (frameTime > 0.0f)
        {
            cyclePosition = static_cast<float>(frameTime * 1.45 + cyclePosition);
            if (cyclePosition >= 1.0f)
                cyclePosition = 0.0f;
            radialAngle += frameTime * 1.2f;
            if (radialAngle > kTwoPi)
                radialAngle -= kTwoPi;
            outlinedBody.bodyEntry = nullptr;
            outlinedBody.entity = nullptr;
            outlinedBody.body = nullptr;
            outlinesBlocks = 0;
            outlinedEntity = nullptr;
            outlinedVehicle = nullptr;
            shownVehicle = nullptr;
            secondVehicle = nullptr;
            unk124 = -1;
            outlinedAttachment = nullptr;
            bodyModel = nullptr;
            modelBody = nullptr;
            drawsInColour = 0;
        }
        values.hasOutline = 1;
    }
    else
    {
        cyclePosition = 0.0f;
        values.hasOutline = 0;
    }
    values.cyclePosition = cyclePosition;
    values.viewport = outlineViewport;
    values.radialAngle = radialAngle;
    values.worldTime = world->clock.time;
    for (int i = 0; i < 2; ++i)
        values.cameraUnderWater[i] = world->environment->isUnderwater[i];
    values.outlineColour = UnpackColour(kOutlineColour);
    return isFinished;
}

// 0x8249C028. Makes the silhouette and its outline; with secondModels's too, those are made apart and combined.
void SelectEffect::PrepareDraw(const RenderFrameMessage* message, int32_t slot)
{
    if (static_cast<int32_t>(message->viewport) != outlineViewport || !silhouetteTexture)
        return;
    D3DDevice* const device = message->drawContext->device;
    Values& values = slotValues[slot];
    if (values.outlinesBlocks)
    {
        SelectEffect_DrawBlockOutlines(this, message, slot);
        return;
    }
    if (values.modelCount <= 0 && values.secondModelCount <= 0)
    {
        if (values.shownModelCount == 0)
            (&isShown)[message->viewport] = 0;
        return;
    }

    const uint32_t flags = (values.drawsInColour == 0 ? 1u : 0u) | 4u;
    const uint32_t size = SilhouetteSize();
    if (WidthOf(silhouetteTexture) != size)
    {
        Resource_UnbindAndRelease(&silhouetteTexture);
        silhouetteTexture = D3DDevice_CreateTexture(size, size, 1, 1, 0, kFormatL8, 0, 3);
    }
    uint32_t baseSize = 0;
    D3DTexture silhouette;
    D3DTexture depth;
    PostProcess_LargeBufferTexture(&silhouette, size, size, kFormatL8, 0, &baseSize);
    PostProcess_LargeBufferTexture(&depth, size, size, kDepthFormat, baseSize, nullptr);
    const bool both = values.modelCount > 0 && values.secondModelCount > 0;
    DrawContext_GetSphereFrame(values.radius, 2.5f, message->drawContext, values.screenFrame, values.middle);
    if (values.modelCount)
        ModelDrawEntries_DrawToTexture(values.models, values.modelCount, values.screenFrame, message, &depth, flags, 0, boneBuffers[slot],
                           boneBufferSize);
    else if (values.secondModelCount)
        ModelDrawEntries_DrawToTexture(values.secondModels, values.secondModelCount, values.screenFrame, message, &depth, flags, 0, boneBuffers[slot],
                           boneBufferSize);
    SetHalfPixelOffset(device, true);
    SelectEffect_MakeSilhouette(device, &depth, silhouetteTexture, true);
    SelectEffect_MakeOutline(device, silhouetteTexture, &outlineTexture, baseSize, false, true, both, values.outlineColour);
    if (both)
    {
        D3DTexture outline;
        PostProcess_LargeBufferTexture(&outline, kSmallSize, kSmallSize, kFormatL8, 2 * baseSize, nullptr);
        ModelDrawEntries_DrawToTexture(values.secondModels, values.secondModelCount, values.screenFrame, message, &depth, flags, 0, boneBuffers[slot],
                           boneBufferSize);
        SelectEffect_MakeSilhouette(device, &depth, &silhouette, true);
        SelectEffect_MakeOutline(device, &silhouette, &outline, 3 * baseSize, false, false, true, values.outlineColour);
        SelectEffect_AddOutline(this, device, &silhouette, &outline, false, values.outlineColour);
    }
    SetHalfPixelOffset(device, false);
}

// 0x8249C350
void SelectEffect_DrawBlockOutlines(SelectEffect* effect, const RenderFrameMessage* message, int32_t slot)
{
    constexpr float kFlashScale = 1.6666666f;
    SelectEffect::Values& values = effect->slotValues[slot];
    D3DDevice* const device = message->drawContext->device;
    DrawContext_GetSphereFrame(values.radius, 4.0f, message->drawContext, values.screenFrame, values.middle);
    uint32_t baseSize = 0;
    D3DTexture outline;
    D3DTexture silhouette;
    D3DTexture depth;
    PostProcess_LargeBufferTexture(&outline, kBigSize, kBigSize, kFormatL8, 0, &baseSize);
    PostProcess_LargeBufferTexture(&silhouette, kBigSize, kBigSize, kFormatL8, baseSize, nullptr);
    const uint32_t offset = 2 * baseSize;
    PostProcess_LargeBufferTexture(&depth, kBigSize, kBigSize, kDepthFormat, offset, nullptr);
    SetHalfPixelOffset(device, true);
    for (int32_t i = 0; i < kSelectGroups && values.groupCounts[i] > 0; ++i)
    {
        const bool first = i == 0;
        D3DTexture* const target = first ? effect->blocksSilhouetteTexture : &silhouette;
        ModelDrawEntries_DrawToTexture(&values.models[values.groupStarts[i]], values.groupCounts[i], values.screenFrame, message, &depth,
                           (values.drawsInColour == 0 ? 1u : 0u) | 4u, 0, effect->boneBuffers[slot], effect->boneBufferSize);
        SelectEffect_MakeSilhouette(device, &depth, target, false);
        Vec4 colour = UnpackColour(values.groupColours[i]);
        if (values.groupFlashes[i])
        {
            const float turns = values.worldTime * kFlashScale;
            const float whole = static_cast<float>(std::llrint(static_cast<double>(turns) - 0.49999999));
            const float angle = (turns - whole) * 0.6f * kFlashScale * kTwoPi;
            const float white = (Math_PolynomialSin(angle) + 1.0f) * 0.35f;
            colour = Add(Scale(Sub(Vec4{1.0f, 1.0f, 1.0f, 1.0f}, colour), white), colour);
        }
        if (first)
        {
            SelectEffect_MakeOutline(device, target, &effect->blocksOutlineTexture, offset, true, true, false, colour);
        }
        else
        {
            SelectEffect_MakeOutline(device, target, &outline, offset, true, false, false, colour);
            SelectEffect_AddOutline(effect, device, target, &outline, true, colour);
        }
    }
    SetHalfPixelOffset(device, false);
}

// 0x8249CDA0
void SelectEffect_MakeOutline(D3DDevice* device, D3DTexture* source, D3DTexture* dest, uint32_t offset, bool big, bool tint,
                          bool narrow, const Vec4& colour)
{
    const SavedTargets saved = SaveTargets(device);
    D3DDevice_SetRenderTarget(device, 0, g_postColourTarget);
    D3DDevice_SetDepthStencilSurface(device, nullptr);
    const uint32_t size = big ? kBigSize : kSmallSize;
    SetSquareViewport(device, size);
    for (uint32_t sampler = 0; sampler < 4; ++sampler)
        SetClamp2D(device, sampler, 2);

    D3DPixelShader* shader = nullptr;
    if (big)
    {
        SetTexture(device, 0, source);
        SetShaders(device, g_positionTextureDecl, g_untransformedVertexShader, g_selectEdgeDetectPixelShader);
        SetPassState(device);
        for (uint32_t sampler = 0; sampler < 2; ++sampler)
        {
            D3DDevice_SetSamplerMagFilter(device, sampler, 1);
            D3DDevice_SetSamplerMinFilter(device, sampler, 1);
        }
        SelectEffect_DrawFullscreenTriangle(device);
        ResolveTo(device, 0x100, dest);
        SetTexture(device, 0, dest);
        shader = tint ? g_selectBlurCombinePixelShader : g_quickBlurPixelShader;
    }
    else
    {
        constexpr int kLevels = 4;
        D3DDevice_SetPixelShader(device, g_gaussianBlurGainPixelShader);
        D3DTexture levels[kLevels];
        uint32_t levelSize = size;
        for (D3DTexture& level : levels)
        {
            uint32_t baseSize = 0;
            PostProcess_LargeBufferTexture(&level, levelSize, levelSize, kFormatL8, offset, &baseSize);
            levelSize /= 2;
            offset += baseSize;
        }
        SelectEffect_BoxBlurPass(device, size, source, &levels[0], narrow);
        for (uint32_t i = 1; i < kLevels; ++i)
            SelectEffect_BoxBlurPass(device, size >> i, &levels[i - 1], &levels[i], narrow);
        for (uint32_t i = 0; i < kLevels; ++i)
            SetTexture(device, i, &levels[i]);
        SetSquareViewport(device, size);
        shader = tint ? g_selectCombineFirstPixelShader : g_addFourTexturesPixelShader;
    }
    if (tint)
        SetPixelConstant0(device, colour);
    D3DDevice_SetPixelShader(device, shader);
    SelectEffect_DrawFullscreenTriangle(device);
    ResolveTo(device, 0x100, dest);
    SetCullBits(device, 2);
    RestoreTargets(device, saved);
    D3DDevice_SetViewport(device, &saved.viewport);
    for (uint32_t sampler = 0; sampler < 4; ++sampler)
        SetTexture(device, sampler, nullptr);
}

// 0x8249D3C8
void SelectEffect_MakeSilhouette(D3DDevice* device, D3DTexture* source, D3DTexture* dest, bool isSoft)
{
    const SavedTargets saved = SaveTargets(device);
    D3DDevice_SetRenderTarget(device, 0, g_postColourTarget);
    D3DDevice_SetDepthStencilSurface(device, nullptr);
    SetSquareViewport(device, WidthOf(dest));
    SetPassState(device);
    SetClamp2D(device, 0, 2);
    SetTexture(device, 0, source);
    SetPixelConstant0(device, Vec4{isSoft ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f});
    SetShaders(device, g_positionTextureDecl, g_untransformedVertexShader, g_depthToSilhouettePixelShader);
    SelectEffect_DrawFullscreenTriangle(device);
    ResolveTo(device, 0x100, dest);
    RestoreTargets(device, saved);
    D3DDevice_SetViewport(device, &saved.viewport);
    SetTexture(device, 0, nullptr);
}

// 0x8249D658
void SelectEffect_AddOutline(SelectEffect* effect, D3DDevice* device, D3DTexture* source, D3DTexture* outline,
                                   bool big, const Vec4& colour)
{
    const SavedTargets saved = SaveTargets(device);
    D3DDevice_SetRenderTarget(device, 0, g_postColourTarget);
    D3DDevice_SetDepthStencilSurface(device, nullptr);
    SetPassState(device);
    SetShaders(device, g_positionTextureDecl, g_untransformedVertexShader, g_addTwoTexturesPixelShader);
    D3DTexture* const silhouette = big ? effect->blocksSilhouetteTexture : effect->silhouetteTexture;
    SetSquareViewport(device, WidthOf(silhouette));
    SetTexture(device, 0, source);
    SetTexture(device, 1, silhouette);
    SelectEffect_DrawFullscreenTriangle(device);
    ResolveTo(device, 0x100, silhouette);

    SetSquareViewport(device, big ? kBigSize : kSmallSize);
    SetTexture(device, 0, outline);
    SetPixelConstant0(device, colour);
    D3DDevice_SetPixelShader(device, g_selectCombinePixelShader);
    SetTexture(device, 1, big ? &effect->blocksOutlineTexture : &effect->outlineTexture);
    SetHalfPixelOffset(device, true);
    SelectEffect_DrawFullscreenTriangle(device);
    SetHalfPixelOffset(device, false);
    // The Xbox resolves into the 512 header even for the 352 outline; both start at outlineMemory.
    ResolveTo(device, 0x100, &effect->blocksOutlineTexture);
    SetCullBits(device, 2);
    RestoreTargets(device, saved);
    D3DDevice_SetViewport(device, &saved.viewport);
    SetTexture(device, 0, nullptr);
    SetTexture(device, 1, nullptr);
}

// 0x8249C680. Darkens the frame behind the outline, then draws that over it; both ripple while under water.
void SelectEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr float kRipple = 0.045f;
    constexpr uint32_t kFetch3Mask = 0x01800000;
    constexpr uint32_t kFetch3Value = 0x00800000;
    const Values& values = slotValues[slot];
    if (values.viewport != static_cast<int32_t>(message->viewport))
        return;
    D3DTexture depth;
    Render_GetDepthTextureAsColour(&depth);
    if (values.shownModelCount > 0)
        SelectEffect_DrawShownVehicle(this, message, slot, &depth);
    if (!values.hasOutline)
        return;

    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    DrawContext_SetWorldViewProjection(context, nullptr);
    ClearDepthTest(device);
    SetCullBits(device, 0);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 1.0f / 255.0f;
    device->dirtyStates |= 0x8000000;
    SetHalfPixelOffset(device, true);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOpAlpha(device, 4);
    D3DDevice_SetSrcBlendAlpha(device, 1);
    D3DDevice_SetDestBlendAlpha(device, 0);
    SetClamp2D(device, 0, 2);
    SetClamp2D(device, 1, 2);
    SetClamp(device, 1, 16, 2);
    SetClamp2D(device, 2, 2);
    SetClamp2D(device, 3, 2);
    SetClamp2D(device, 4, 0);
    for (uint32_t sampler = 0; sampler < 5; ++sampler)
    {
        D3DDevice_SetSamplerMinFilter(device, sampler, 1);
        D3DDevice_SetSamplerMagFilter(device, sampler, 1);
        device->fetchConstants[sampler][3] = (device->fetchConstants[sampler][3] & ~kFetch3Mask) | kFetch3Value;
        device->dirtyFetchConstants |= SamplerBit(sampler);
    }
    SetTexture(device, 0, values.outlinesBlocks ? blocksSilhouetteTexture : silhouetteTexture);
    SetTexture(device, 1, &depth);
    SetTexture(device, 2, values.outlinesBlocks ? &blocksOutlineTexture : &outlineTexture);
    TextureResource_BindToSampler(static_cast<const TextureAsset*>(radialTexture), 3, device);
    TextureResource_BindToSampler(static_cast<const TextureAsset*>(perturbationTexture), 4, device);
    SetPixelConstant0(device, Vec4{0.0f, 0.0f, 0.0f, 0.3f});
    SetColourWrite(device, 7);

    const bool underwater = values.cameraUnderWater[message->viewport] != 0;
    if (underwater)
    {
        SetShaders(device, g_positionTextureX2Decl, g_textureX2VertexShader, g_selectDarkenWaterPixelShader);
        float ripple[8];
        FxFog_GetRippleRotation(values.worldTime, ripple);
        D3DDevice_SetPixelShaderConstantF(device, 2, ripple, 2, kPixelConstants0To3);
        float vertices[4][7];
        SelectEffect_FillWaterVertices(&vertices[0][0], context, values.screenFrame);
        device->pixelConstant1[0] = static_cast<float>(g_displaySettings.width) * kRipple;
        device->pixelConstant1[1] = static_cast<float>(g_displaySettings.height) * kRipple;
        device->pixelConstant1[2] = kRipple / (vertices[1][5] - vertices[0][5]);
        device->pixelConstant1[3] = kRipple / (vertices[0][6] - vertices[2][6]);
        device->dirtyPixelConstants |= kPixelConstants0To3;
        D3DDevice_DrawVerticesUP(device, kTriangleStrip, 4, vertices, sizeof(vertices[0]));
    }
    else
    {
        SetShaders(device, g_positionTextureDecl, g_textureVertexShader, g_selectDarkeningPixelShader);
        SelectEffect_DrawQuad(device, values.screenFrame);
    }

    SetColourWrite(device, 15);
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 1);
    D3DDevice_SetBlendFactor(device, kOutlineBlend);
    if (underwater)
    {
        SetShaders(device, g_positionTextureX3Decl, g_textureX3VertexShader, g_selectOutlineWaterPixelShader);
        SelectEffect_DrawWaterOutlineQuad(context, values.screenFrame, values.radialAngle);
    }
    else
    {
        SetShaders(device, g_positionTextureX2Decl, g_textureX2VertexShader, values.outlinesBlocks ? g_selectOutlineSolidPixelShader : g_selectOutlinePixelShader);
        SelectEffect_DrawRotatedUVQuad(this, device, slot, values.screenFrame);
    }
    SetCullBits(device, 2);
    D3DDevice_SetBlendOp(device, 0);
    SetHalfPixelOffset(device, false);
    SetTexture(device, 0, nullptr);
    SetTexture(device, 1, nullptr);
}

// 0x8249DA30
void SelectEffect_DrawShownVehicle(SelectEffect* effect, const RenderFrameMessage* message, int32_t slot, D3DTexture* depth)
{
    const Vec4 blue{0.7f, 0.7f, 2.5f, 1.5f};
    const Vec4 red{2.5f, 0.7f, 0.7f, 1.5f};
    SelectEffect::Values& values = effect->slotValues[slot];
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    D3DTexture texture;
    PostProcess_LargeBufferTexture(&texture, kVehicleSize, kVehicleSize, kFormatA8R8G8B8, 0, nullptr);
    const SavedTargets saved = SaveTargets(device);
    D3DDevice_SetRenderTarget(device, 0, effect->shownTarget);
    D3DDevice_SetDepthStencilSurface(device, effect->shownDepth);
    Vec4 frame[3];
    DrawContext_GetSphereFrame(values.shownRadius, 1.5f, context, frame, values.shownMiddle);
    ModelDrawEntries_DrawToTexture(values.shownModels, values.shownModelCount, frame, message, &texture, 0, 1, effect->boneBuffers[slot],
                       effect->boneBufferSize);
    ClearDepthTest(device);
    SetCullBits(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    D3DDevice_SetAlphaBlendEnable(device, 0);
    SetClamp2D(device, 0, 2);
    SetPixelConstant0(device, values.shownFits ? blue : red);
    SetTexture(device, 0, &texture);
    SetShaders(device, g_positionTextureDecl, g_untransformedVertexShader, g_selectQuickFixPixelShader);
    SelectEffect_DrawFullscreenTriangle(device);
    ResolveTo(device, 0, &texture);
    RestoreTargets(device, saved);

    SetShaders(device, g_positionTextureX2Decl, g_textureX2VertexShader, g_selectFixApplyPixelShader);
    DrawContext_SetWorldViewProjection(context, nullptr);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 1);
    D3DDevice_SetBlendFactor(device, kVehicleBlend);
    for (uint32_t sampler = 0; sampler < 2; ++sampler)
    {
        D3DDevice_SetSamplerMinFilter(device, sampler, 1);
        D3DDevice_SetSamplerMagFilter(device, sampler, 1);
    }
    SetClamp2D(device, 2, 2);
    SetClamp(device, 2, 16, 2);
    TextureResource_BindToSampler(static_cast<const TextureAsset*>(effect->radialTexture), 1, device);
    SetTexture(device, 2, depth);
    SelectEffect_DrawRotatedUVQuad(effect, device, slot, frame);
    SetCullBits(device, 2);
    SetTexture(device, 0, nullptr);
}

// 0x8249DEB8
void SelectEffect_DrawQuad(D3DDevice* device, const Vec4* frame)
{
    auto* vertex = static_cast<float*>(D3DDevice_BeginVertices(device, kTriangleStrip, 4, 20));
    if (!vertex)
        return;
    FrameCorner corners[4];
    FrameCorners(frame, corners);
    for (const FrameCorner& corner : corners)
        vertex = PutFloats(vertex, {corner.position.x, corner.position.y, corner.position.z, corner.u, corner.v});
    device->commandPosition = device->verticesEnd;
}

// 0x8249E008. The second texcoord turns "selectradial".
void SelectEffect_DrawRotatedUVQuad(const SelectEffect* effect, D3DDevice* device, int32_t slot, const Vec4* frame)
{
    auto* vertex = static_cast<float*>(D3DDevice_BeginVertices(device, kTriangleStrip, 4, 28));
    if (!vertex)
        return;
    FrameCorner corners[4];
    FrameCorners(frame, corners);
    float turned[4][2];
    RotatedCorners(effect->slotValues[slot].radialAngle, turned);
    for (int i = 0; i < 4; ++i)
        vertex = PutFloats(vertex, {corners[i].position.x, corners[i].position.y, corners[i].position.z, corners[i].u,
                                    corners[i].v, turned[i][0], turned[i][1]});
    device->commandPosition = device->verticesEnd;
}

// 0x8249E388
void SelectEffect_DrawFullscreenTriangle(D3DDevice* device)
{
    auto* const vertices = static_cast<float*>(D3DDevice_BeginVertices(device, kTriangleList, 3, 20));
    if (!vertices)
        return;
    PutFloats(vertices, {-1.0f, -1.0f, 0.0f, 0.0f, 1.0f,  //
                         3.0f, -1.0f, 0.0f, 2.0f, 1.0f,   //
                         -1.0f, 3.0f, 0.0f, 0.0f, -1.0f});
    device->commandPosition = device->verticesEnd;
}

// 0x8249E440
void SelectEffect_BoxBlurPass(D3DDevice* device, uint32_t size, D3DTexture* source, D3DTexture* dest, bool narrow)
{
    constexpr float kGain = 1.1f; // flt_82D8F508
    constexpr float kStep = 1.0f; // flt_82D8F50C, in texels
    const D3DViewport viewport{0, 0, size, size, 1.0f, 0.0f}; // minZ 1, maxZ 0 as the Xbox has them
    D3DDevice_SetViewport(device, &viewport);
    SetTexture(device, 0, source);
    device->pixelConstant9[0] = kGain;
    device->pixelConstant9[1] = kGain;
    device->pixelConstant9[2] = kGain;
    device->pixelConstant9[3] = 1.0f;
    device->dirtyPixelConstants |= kPixelConstants8To11;
    float step = kStep / static_cast<float>(size);
    if (narrow)
        step *= 0.6f;
    PostProcess_SetBox3x3Constants(device, step, step);
    SelectEffect_DrawFullscreenTriangle(device);
    const D3DRect rect{0, 0, static_cast<int32_t>(size), static_cast<int32_t>(size)};
    D3DDevice_Resolve(device, 0, &rect, dest, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
}

// 0x8249E570
void SelectEffect_GetCombinedSphere(Vec4* middle, float* radius, const Entity* entity, const OutlinedBody* body,
                              const Entity* entity2, const Entity* entity3)
{
    bool grow = false;
    if (body->bodyEntry)
    {
        *middle = Scale(Add(body->boxMin, body->boxMax), 0.5f);
        *radius = Length3(Sub(body->boxMin, body->boxMax)) * 0.5f;
        grow = true;
    }
    for (const Entity* const each : {entity, entity2, entity3})
    {
        if (!each)
            continue;
        SelectEffect_AddEntityToSphere(middle, radius, each, grow);
        grow = true;
    }
}

// 0x8249E670
void SelectEffect_AddEntityToSphere(Vec4* middle, float* radius, const Entity* entity, bool grow)
{
    Vec4 other;
    float otherRadius = 0.0f;
    EntitySphere(entity, &other, &otherRadius);
    if (!grow)
    {
        *middle = other;
        *radius = otherRadius;
        return;
    }
    const Vec4 low = Min(Offset(*middle, -*radius), Offset(other, -otherRadius));
    const Vec4 high = Max(Offset(*middle, *radius), Offset(other, otherRadius));
    *middle = Scale(Add(low, high), 0.5f);
    *radius = Length3(Sub(low, high)) * 0.5f;
}

// 0x8249E890
void SelectEffect_FillWaterVertices(float* vertices, const DrawContext* context, const Vec4* frame)
{
    const Matrix44 viewProjection = Matrix44_Multiply(context->view, context->projection);
    FrameCorner corners[4];
    FrameCorners(frame, corners);
    for (const FrameCorner& corner : corners)
    {
        float u = 0.0f;
        float v = 0.0f;
        ScreenPlace(viewProjection, corner.position, &u, &v);
        vertices = PutFloats(vertices, {corner.position.x, corner.position.y, corner.position.z, corner.u, corner.v, u, v});
    }
}

// 0x8249EB68
void SelectEffect_DrawWaterOutlineQuad(const DrawContext* context, const Vec4* frame, float angle)
{
    D3DDevice* const device = context->device;
    const Matrix44 viewProjection = Matrix44_Multiply(context->view, context->projection);
    auto* vertex = static_cast<float*>(D3DDevice_BeginVertices(device, kTriangleStrip, 4, 36));
    if (!vertex)
        return;
    FrameCorner corners[4];
    FrameCorners(frame, corners);
    float turned[4][2];
    RotatedCorners(angle, turned);
    for (int i = 0; i < 4; ++i)
    {
        const FrameCorner& corner = corners[i];
        float u = 0.0f;
        float v = 0.0f;
        ScreenPlace(viewProjection, corner.position, &u, &v);
        vertex = PutFloats(vertex, {corner.position.x, corner.position.y, corner.position.z, corner.u, corner.v,
                                    turned[i][0], turned[i][1], u, v});
    }
    device->commandPosition = device->verticesEnd;
}

// 0x824A07C0
void SelectEffect_GetBlocksSphere(const InlineArray* blocks, Vec4* middle, float* radius)
{
    constexpr float kFar = 999999.9f;
    Vec4 low{kFar, kFar, kFar, 0.0f};
    Vec4 high{-kFar, -kFar, -kFar, 0.0f};
    const auto* const end = InlineArray_End<const OutlinedBlock>(*blocks);
    for (const auto* entry = InlineArray_Begin<const OutlinedBlock>(*blocks); entry < end; ++entry)
    {
        const Vec4& place = entry->block->transform.r[3];
        low = Min(low, Offset(place, -entry->block->boxReach));
        high = Max(high, Offset(place, entry->block->boxReach));
    }
    *middle = Scale(Add(low, high), 0.5f);
    *radius = Length3(Sub(low, high)) * 0.5f;
}

// 0x824A0BE8
bool SelectEffect_FillBodyEntry(ModelDrawEntry* entry, const OutlinedBody* body)
{
    if (const MovingPart* const handle = body->bodyEntry)
    {
        if (!handle->entity->world)
            return false;
        const ModelInstanceAttachment* const attachment = handle->attachment;
        entry->model = attachment ? attachment->instance : EntityModel(handle->entity);
        entry->bone = handle->hasBone ? static_cast<int32_t>(handle->bone) : -1;
        entry->transform = attachment ? *attachment->firstFrame : handle->entity->transform;
    }
    else
    {
        if (!body->entity->world)
            return false;
        entry->model = EntityModel(body->entity);
        entry->bone = body->bone;
        entry->transform = body->entity->transform;
    }
    return entry->model != nullptr;
}

// 0x824A0CE8. A colour whose blocks have no models leaves its place to the next.
int32_t SelectEffect_GatherBlockModels(ModelDrawEntry* entries, InlineArray* blocks, int32_t* starts,
                                          int32_t* counts, uint32_t* colours, int32_t* flags, int32_t viewport)
{
    int32_t group = 0;
    int32_t total = 0;
    while (blocks->count && total < kSelectModels)
    {
        if (group >= kSelectGroups)
            return total;
        auto* entry = InlineArray_Begin<OutlinedBlock>(*blocks);
        const auto* end = InlineArray_End<const OutlinedBlock>(*blocks);
        colours[group] = entry->colour;
        starts[group] = total;
        counts[group] = 0;
        flags[group] = 0;
        while (entry < end && total < kSelectModels)
        {
            flags[group] |= entry->flashes; // of every colour's, as on the Xbox
            if (entry->colour != colours[group])
            {
                ++entry;
                continue;
            }
            VehicleBlock* const block = entry->block;
            if (block->model)
            {
                WorldMessageEditHelperSwitch message{};
                WorldMessage_Init(&message, kObjMsgBanjoVehicleBlockGetEditHelperSwitch);
                message.modelValueIndex = -1;
                block->objectClass->handleMessage(block, &message);
                const float scale = entry->scales[viewport];
                ModelDrawEntry& out = entries[total];
                out.transform = Matrix44_Multiply(Matrix44_Scaling(scale, scale, scale), block->transform);
                out.model = block->model;
                out.bone = -1;
                out.tintPulse = 0.0f;
                out.valueIndex = message.modelValueIndex;
                out.indexValue = message.modelValue;
                ++total;
                ++counts[group];
            }
            InlineArray_Remove(blocks, entry);
            --end;
        }
        if (counts[group] > 0)
            ++group;
    }
    if (group < kSelectGroups)
        counts[group] = 0;
    return total;
}

// 0x82272888
void SelectEffect::QueryWorld()
{
    void* body = nullptr;
    if (outlinedBody.bodyEntry && HavokEntity_World(outlinedBody.bodyEntry->body))
        body = outlinedBody.bodyEntry->body;
    else if (outlinedBody.entity && outlinedBody.body && HavokEntity_World(outlinedBody.body))
        body = outlinedBody.body;
    if (body)
        HavokEntity_GetBox(body, &outlinedBody.boxMin, &outlinedBody.boxMax);
    if (bodyModel)
    {
        Vec4 position;
        Vec4 rotation;
        HavokRigidBody_GetCurrentPositionAndRotation(modelBody, &position, &rotation);
        bodyTransform = PlacedAt(rotation, position);
        HavokEntity_GetBox(modelBody, &bodyBoxMin, &bodyBoxMax);
    }
}

// 0x8249E1E0. Lets go of what's removed from the world.
void SelectEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type == kObjMsgSceneAvatarRemoved)
    {
        const void* const object = static_cast<const WorldMessageObject*>(base)->object;
        if (object == outlinedEntity)
            outlinedEntity = nullptr;
        if (object == outlinedVehicle)
            outlinedVehicle = nullptr;
        if (outlinedBody.bodyEntry)
        {
            if (object == outlinedBody.bodyEntry->entity)
                outlinedBody.bodyEntry = nullptr;
        }
        else if (outlinedBody.entity && outlinedBody.entity == object)
        {
            outlinedBody.body = nullptr;
            outlinedBody.entity = nullptr;
            outlinedBody.bone = -1;
        }
        if (outlinesBlocks)
        {
            auto* entry = InlineArray_Begin<OutlinedBlock>(outlinedBlocks);
            const auto* end = InlineArray_End<const OutlinedBlock>(outlinedBlocks);
            while (entry < end)
            {
                if (entry->block->vehicle != object)
                {
                    ++entry;
                    continue;
                }
                InlineArray_Remove(&outlinedBlocks, entry);
                --end;
            }
        }
        if (shownVehicle && object == shownVehicle)
            shownVehicle = nullptr;
    }
    else if (base->type == kObjMsgSceneRigidBodyRemoved)
    {
        // A message without a body is for all of them.
        const void* const body = static_cast<const WorldMessageRigidBody*>(base)->body;
        if (outlinedBody.bodyEntry && outlinedBody.bodyEntry->body && (!body || body == outlinedBody.bodyEntry->body))
            outlinedBody.bodyEntry = nullptr;
        if (outlinedBody.body && (!body || body == outlinedBody.body))
        {
            outlinedBody.body = nullptr;
            outlinedBody.entity = nullptr;
            outlinedBody.bone = -1;
        }
        if (modelBody && (!body || body == modelBody))
        {
            modelBody = nullptr;
            bodyModel = nullptr;
        }
    }
}
