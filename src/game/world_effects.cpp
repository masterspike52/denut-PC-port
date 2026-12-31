#include "game/world_effects.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/vector_constants.h"
#include "game/anim_events.h"
#include "game/anim_player.h"
#include "game/asset_handlers.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/dialog_camera.h"
#include "game/draw_context.h"
#include "game/display.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/global_shaders.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/post_process.h"
#include "game/replay_recorder.h"
#include "game/screen_effects.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/vehicle_block_grid.h"
#include "game/vertex_word.h"
#include "game/world_query.h"
#include "libraries/d3d.h"

namespace
{
constexpr int32_t kScorePopupBucket = 2;
constexpr int32_t kBlurType = 30; // ScreenBlurEffect's bucket, which is its effect type too
constexpr int kModelBoundsSlot = 5; // chunk 5; 0x10 is what the popup keeps as radius
constexpr float kPi = 3.1415927f;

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

Vec4 Cross(const Vec4& a, const Vec4& b)
{
    return Vec4{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x, 0.0f};
}
} // namespace

// Inlined in 0x823DD030.
ScorePopupEffect::ScorePopupEffect(GameWorld* world, ModelInstance* model, const Vec4& position)
    : LinkedWorldObject(world, kScorePopupBucket), digitModel(model), unk54(0), timeLeft(1.5f), digitScale(4.0f), slotEntries{}
{
    center = position;
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
    radius = static_cast<const float*>(chunks->chunks[kModelBoundsSlot])[4];
}

// 0x82314770
ScorePopupEffect::~ScorePopupEffect() = default;

// 0x823147C8. Turns to face the camera about the up axis and bobs; done once its time runs out.
int32_t ScorePopupEffect::Update(float frameTime, int32_t index)
{
    timeLeft -= frameTime;
    if (timeLeft <= 0.0f)
        return 1;
    float yaw = 0.0f;
    Vector3_ToYaw(&yaw, g_cameraForward);
    float s = 0.0f;
    float c = 0.0f;
    Math_SinCos((yaw + kPi) * 0.5f, &s, &c);
    Vec4 position = center;
    position.y += std::fabs(Math_PolynomialSin(timeLeft * 10.0f) * 0.8f);
    const Matrix44 rotation = Matrix44_RotationQuaternion(Vec4{0.0f, s, 0.0f, c});
    ModelDrawEntry& entry = slotEntries[index];
    entry.transform = Matrix44_Multiply(Matrix44_Scaling(digitScale, digitScale, digitScale), rotation);
    entry.transform.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    entry.model = digitModel;
    entry.bone = -1;
    entry.tintPulse = 0.0f;
    entry.valueIndex = -1;
    entry.indexValue = -1;
    return 0;
}

// 0x82314A88
void ScorePopupEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    ModelDrawEntries_Draw(&slotEntries[slot], 1, message, message->drawContext->view, 0, nullptr, 0, 0);
}

// 0x824A0910
void ModelDrawEntries_Draw(ModelDrawEntry* entries, int32_t count, const RenderFrameMessage* message,
                          const Matrix44& view, uint32_t flags, D3DVertexBuffer* buffer, uint32_t size, int32_t unk)
{
    for (int32_t i = 0; i < count; ++i)
    {
        ModelDrawEntry& entry = entries[i];
        if (entry.bone == -1 || !buffer)
            ModelInstance_DrawInTwoModes(entry.model, message, view, entry.transform, flags, entry.tintPulse, unk, entry.valueIndex,
                                   entry.indexValue);
        else
            ModelDrawEntry_DrawSingleBone(&entry, message, buffer, size, view, flags, unk);
    }
}

// 0x824A14C8. Sets the model's value index for the draw, picks its levels from 6 (flags 8) or 0 at a scale of 10,
// then draws it in the flags' two modes; the value goes back after.
void ModelInstance_DrawInTwoModes(ModelInstance* model, const RenderFrameMessage* message, const Matrix44& view,
                            const Matrix44& world, uint32_t flags, float value, int32_t unk, int32_t index,
                            int32_t indexValue)
{
    constexpr float kLevelScale = 10.0f; // flt_821089C0
    const int32_t slot = static_cast<int32_t>(message->viewport);
    uint8_t old = 0;
    if (index != -1)
    {
        const auto nibble = static_cast<uint8_t>(index);
        old = (model->objectValues.firstSlotValues[nibble / 2] >> ((nibble & 1) * 4)) & 0xF;
        ModelObjectValues_Set(&model->objectValues, nibble, static_cast<uint8_t>(indexValue));
    }
    ModelObjectState_UpdateShownObjects(&model->objectState, slot);
    ModelObjectState_SelectLods(&model->objectState, slot, &view, &world, kLevelScale, (flags & 8) ? 6 : 0, 0xFFFFFFFF);

    const int32_t drawFlags = (unk ? 3 : 0) | 4;
    // v75 is (1, 1, 1, 1) (kVecOne).
    RenderFrameMessage first{};
    first.drawContext = message->drawContext;
    first.drawMode = (flags & 1) ? 1 : ((flags & 2) ? 16 : 4);
    first.boneSlot = message->boneSlot;
    first.viewport = message->viewport;
    first.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
    first.skipsAttachments = 1;
    first.tintPulse = value;
    first.drawFlags = drawFlags;
    RenderFrameMessage second = first;
    second.drawMode = (flags & 1) ? 128 : 8;
    if (flags & 1)
    {
        DrawContext_PrepareForMode(nullptr, message->drawContext, 128);
        ModelInstance_Draw(model, &first, &world, 1, 0, -1);
    }
    else
    {
        DrawContext_PrepareForMode(nullptr, message->drawContext, 4);
        ModelInstance_Draw(model, &first, &world, 1, 0, -1);
        DrawContext_PrepareForMode(nullptr, message->drawContext, 8);
    }
    ModelInstance_Draw(model, &second, &world, 1, 0, -1);
    if (index != -1)
        ModelObjectValues_Set(&model->objectValues, static_cast<uint8_t>(index), old);
}

// 0x824A16F0. Writes only the entry's bone matrix into the buffer, stands the buffer in for the slot's bones with
// value 30 set, and draws; then restores the bones and value and frees the slot.
void ModelDrawEntry_DrawSingleBone(const ModelDrawEntry* entry, const RenderFrameMessage* message,
                                 D3DVertexBuffer* buffer, uint32_t size, const Matrix44& view, uint32_t flags,
                                 int32_t unk)
{
    constexpr uint32_t kLockFlags = 0x3000000;
    constexpr uint8_t kBoneValue = 30;
    ModelInstance* const model = entry->model;
    auto* const bones = static_cast<EntityBones*>(model->boneSlots[message->boneSlot]);
    const uint32_t saved = bones->vertexBuffer;
    const uint32_t base = Caff_Address(buffer->data);
    auto* const data =
        static_cast<uint8_t*>(D3DResource_Lock(buffer, 10, 0, base, 0, base, buffer->size, 0, kLockFlags));
    std::memset(data, 0, size);
    Matrix44 bone;
    EntityBones_GetMatrix(&bone, bones, entry->bone);
    const Matrix44 transposed = Matrix44_Transpose(bone);
    std::memcpy(data + static_cast<size_t>(entry->bone) * sizeof(Matrix44), &transposed, sizeof(transposed));
    D3DResource_Unlock(buffer, Caff_Address(buffer->data), 0);

    ModelObjectValues_Set(&model->objectValues, kBoneValue, 1);
    bones->vertexBuffer = Caff_Address(buffer);
    ModelInstance_DrawInTwoModes(model, message, view, entry->transform, flags, entry->tintPulse, unk, entry->valueIndex, entry->indexValue);
    bones->vertexBuffer = saved;
    ModelObjectValues_Set(&model->objectValues, kBoneValue, 0);
    ModelObjectState_UpdateShownObjects(&model->objectState, 0);
}

// 0x823A8E90
void ModelEffects_StopByName(GameWorld* world, ModelInstance* model, const char* name)
{
    if (!world->effectManager)
        return;
    for (EffectInstance* target = LocatorList_FindInstanceByName(&model->effects, name); target;)
    {
        target->SetParameter(5, 0);
        Effect_Deactivate(target->ownerEffect);
        Effect* const next = LocatorList_FindNextByName(&model->effects, name, target->ownerEffect);
        target = next ? next->instance : nullptr;
    }
}

// 0x82308350. Puts the entity's wrenches back to idle and marks the effect stopped.
void GravityGunBeam_Stop(void* effect)
{
    auto* const self = static_cast<GravityGunBeam*>(effect);
    if (self->fromEntity && self->fromEntity->model)
        ModelEffects_StopByName(self->world, reinterpret_cast<ModelInstance*>(self->fromEntity->model), "wrenchidle1");
    self->isStopped = 1;
}

// 0x82311828. A negative length holds the values from the start; slotValues is left as Mem_Alloc gave it.
ScreenBlurEffect::ScreenBlurEffect(GameWorld* world, float length, float scale, bool rising)
    : LinkedWorldObject(world, kBlurType), fade(0.0f), elapsedTime(0.0f), duration(length), scale(scale), secondFade(0.0f), isStopped(0),
      isRising(rising), holdsValues(length < 0.0f), secondFollowsFade(0)
{
    flags |= 3;
    FxRecordValues values{};
    values.floatCount = 2;
    values.floats[0] = length;
    values.floats[1] = scale;
    values.wordCount = 1;
    values.words[0] = rising;
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x82311910
ScreenBlurEffect::~ScreenBlurEffect() = default;

// 0x82311968. Done once its time reaches the length; held values end only when a replay stops it.
int32_t ScreenBlurEffect::Update(float frameTime, int32_t index)
{
    int32_t done = isStopped;
    if (!holdsValues)
    {
        elapsedTime += frameTime;
        done = !(elapsedTime < duration);
        fade = isRising ? Math_Remap(elapsedTime, 0.0f, duration, 0.0f, 1.0f) : Math_Remap(elapsedTime, 0.0f, duration, 1.0f, 0.0f);
        if (secondFollowsFade)
            secondFade = fade;
    }
    slotValues[index] = Values{fade, scale, secondFade};
    return done;
}

namespace
{
// The fetch constant's clamp fields for both axes set to 1, as the Xbox's inline sampler state setters do.
void SetSamplerClamp1(D3DDevice* device, uint32_t sampler, uint64_t pendingMask)
{
    uint32_t& fetch = device->fetchConstants[sampler][0];
    fetch = (fetch & ~0x1C00u) | (1u << 11);
    device->dirtyFetchConstants |= pendingMask;
    fetch = (fetch & ~0xE000u) | (1u << 14);
    device->dirtyFetchConstants |= pendingMask;
}

// The Xbox's fctidz: truncated to 64 bits, then the low word kept.
uint32_t TruncateToWord(float value)
{
    return static_cast<uint32_t>(static_cast<int64_t>(value));
}
} // namespace

const TextureAsset* g_boundPerturbSecondTexture = nullptr; // 0x82DF0BF0
const TextureAsset* g_boundPerturbTexture = nullptr;       // 0x82DF0BF4
int32_t g_perturbShadersBound = 0;                         // 0x82DF0BF8

// 0x8230C608. Alpha tested over 4/255 with the frame on sampler 1; with skipsFrameCopy 0 the frame is copied first.
// The bound-texture caches are cleared, and the declaration is set to kPositionTextureColourX2Elements's.
void CalloutSpriteEffect_ResolveAndSetRenderState(D3DDevice* device, int32_t skipsFrameCopy, const D3DViewport* viewport)
{
    constexpr float kAlphaRef = 4.0f / 255.0f; // flt_82109D50
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint64_t kSampler1 = 1ull << 30;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = kAlphaRef;
    device->dirtyStates |= 0x8000000;
    if (skipsFrameCopy)
    {
        device->depthEnabled = 0;
        device->depthStencil &= ~2u;
        device->dirtyStates |= 0x20800;
        device->depthStencil &= ~4u;
        device->dirtyStates |= 0x800;
    }
    else
    {
        device->depthEnabled = 1;
        device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
        device->dirtyStates |= 0x20800;
        device->depthStencil &= ~4u;
        device->dirtyStates |= 0x800;
        // Both the tiled and the untiled branch on the Xbox make the same call.
        Display_GetTileCount();
        D3DDevice_Resolve(device, 0, nullptr, viewport ? PostProcess_GetViewportCopy(viewport) : &g_fullScreenCopy, nullptr, 0,
                          0, nullptr, 1.0f, 0, nullptr);
    }
    D3DDevice_SetTexture(device, 1, viewport ? PostProcess_GetViewportCopy(viewport) : &g_fullScreenCopy, kSampler1);
    SetSamplerClamp1(device, 0, kSampler0);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    SetSamplerClamp1(device, 1, kSampler1);
    D3DDevice_SetSamplerMagFilter(device, 1, 0);
    D3DDevice_SetSamplerMinFilter(device, 1, 0);
    SetSamplerClamp1(device, 1, kSampler1);
    D3DDevice_SetSamplerMagFilter(device, 1, 1);
    D3DDevice_SetSamplerMinFilter(device, 1, 1);
    g_perturbShadersBound = 0;
    g_boundPerturbSecondTexture = nullptr;
    g_boundPerturbTexture = nullptr;
    device->vertexDeclaration = g_positionTextureColourX2Decl;
    device->dirtyStates |= 0x80000;
}

namespace
{
// The Xbox's vctuxs: truncated toward zero and saturated to the unsigned range, NaN giving 0.
uint32_t ToUint32Saturated(float value)
{
    if (!(value > 0.0f))
        return 0;
    if (value >= 4294967296.0f)
        return 0xFFFFFFFFu;
    return static_cast<uint32_t>(value);
}

// A texture coordinate as its whole part and its fraction in 128ths, each kept to a byte.
void PackQuadCoord(float value, uint8_t& whole, uint8_t& fraction)
{
    const uint32_t part = ToUint32Saturated(value);
    whole = static_cast<uint8_t>(part);
    fraction = static_cast<uint8_t>(ToUint32Saturated((value - static_cast<float>(part)) * 128.0f));
}

// A direction in 10:11:11 bits: x scaled by 511 in the low bits, y and z by 1023.
uint32_t PackQuadDirection(const Vec4& direction)
{
    constexpr float kScale10 = 511.0f;  // flt_8210994C
    constexpr float kScale11 = 1023.0f; // flt_82109948
    const auto x = static_cast<uint32_t>(static_cast<int32_t>(direction.x * kScale10));
    const auto y = static_cast<uint32_t>(static_cast<int32_t>(direction.y * kScale11));
    const auto z = static_cast<uint32_t>(static_cast<int32_t>(direction.z * kScale11));
    return (z << 21) | ((y & 0x7FF) << 10) | (x & 0x3FF);
}

// The Xbox clamps the directions to registers v74 and v75, which nothing sets; taken as -1 and 1.
Vec4 ClampQuadDirection(const Vec4& v)
{
    return Vec4{std::clamp(v.x, -1.0f, 1.0f), std::clamp(v.y, -1.0f, 1.0f), std::clamp(v.z, -1.0f, 1.0f),
                std::clamp(v.w, -1.0f, 1.0f)};
}

Vec4 Subtract(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

// Scaled by the reciprocal of the length, with no guard for a zero vector.
Vec4 ScaleByInverseLength(const Vec4& v, float lengthSq)
{
    const float scale = 1.0f / std::sqrt(lengthSq);
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

// Port-only: what both corner writers inline; middle takes the place of v's whole part when given.
void WriteCornerQuad(const GameWorld* world, QuadList* list, const Vec4* corners, const float* value,
                     const float* uvs, float duration, const uint8_t* middle)
{
    constexpr float kByteScale = 255.0f; // 0x8210002C
    constexpr int32_t kByteBias = 128;
    constexpr uint8_t kCoordU[4] = {0, 0x7F, 0x7F, 0};
    const uint32_t index = list->nextSlot;
    QuadListVertex* const vertices = &list->vertices[index * 4];
    QuadListRecord& record = list->records[index];
    const float time = world->clock.time;

    const Vec4 along = Subtract(corners[1], corners[0]);
    const Vec4 across = Subtract(corners[1], corners[2]);
    const float alongSq = along.x * along.x + along.y * along.y + along.z * along.z;
    const float acrossSq = across.x * across.x + across.y * across.y + across.z * across.z;
    const Vec4 alongDir = ScaleByInverseLength(along, alongSq);
    const Vec4 acrossDir = ScaleByInverseLength(across, acrossSq);
    const uint32_t packedAlong = PackQuadDirection(ClampQuadDirection(alongDir));
    const uint32_t packedAcross = PackQuadDirection(ClampQuadDirection(acrossDir));
    const Vec4 normal{across.y * along.z - across.z * along.y, across.z * along.x - across.x * along.z,
                      across.x * along.y - across.y * along.x, 0.0f};
    for (int i = 0; i < 4; ++i)
    {
        QuadListVertex& vertex = vertices[i];
        Vector3_Set(vertex.position, corners[i].x, corners[i].y, corners[i].z);
        vertex.packedAlong = packedAlong;
        vertex.packedAcross = packedAcross;
        const auto valueByte = static_cast<uint8_t>(ToUint32Saturated(value[i] * kByteScale) - kByteBias);
        uint8_t whole = 0;
        uint8_t fraction = 0;
        PackQuadCoord(uvs[i * 2 + 1], whole, fraction);
        vertex.packedCorner = VertexBytes(valueByte, middle ? *middle : whole, fraction, kCoordU[i]);
        vertex.addedTime = time;
        vertex.duration = duration;
    }

    record.addedTime = time;
    record.duration = duration;
    record.alongLength = std::sqrt(alongSq);
    record.acrossLength = std::sqrt(acrossSq);
    record.centre = Vec4{(corners[0].x + corners[1].x + corners[2].x + corners[3].x) * 0.25f,
                        (corners[0].y + corners[1].y + corners[2].y + corners[3].y) * 0.25f,
                        (corners[0].z + corners[1].z + corners[2].z + corners[3].z) * 0.25f,
                        (corners[0].w + corners[1].w + corners[2].w + corners[3].w) * 0.25f};
    record.alongDirection = alongDir;
    record.acrossDirection = acrossDir;
    record.normal = ScaleByInverseLength(normal, normal.x * normal.x + normal.y * normal.y + normal.z * normal.z);
    if (++list->nextSlot == list->slotCount)
        list->nextSlot = 0;
}
} // namespace

// 0x822FFE58
int32_t DecalBatch_AddCornerQuad(GameWorld* world, QuadList* list, const Vec4* corners,
                                      const Vec4* values, const float* uvs, float duration)
{
    if (list->isSuspended)
        return 0;
    WriteCornerQuad(world, list, corners, &values->x, uvs, duration, nullptr);
    return 1;
}

// 0x82300900. v's whole part is dropped and the value goes in its byte.
int32_t DecalBatch_AddSizedCornerQuad(GameWorld* world, QuadList* list,
                                                             const Vec4* corners, const float* uvs,
                                                             const float* values, float a, float b, float value,
                                                             uint32_t* index)
{
    constexpr float kTime = 5.0f;
    constexpr float kValueScale = 64.0f;
    constexpr float kValueMax = 127.0f;
    if (list->isSuspended)
        return 0;
    list->quadLength = a * 2.0f;
    list->quadWidth = b * 2.0f;
    list->quadDepth = value;
    *index = list->nextSlot;
    const auto middle = static_cast<uint8_t>(static_cast<int32_t>(std::min(value * kValueScale, kValueMax)));
    WriteCornerQuad(world, list, corners, values, uvs, kTime, &middle);
    return 1;
}

// 0x82300560. The Xbox scales both axes by the reciprocal square root estimate, unrefined; v's whole part is
// dropped and the value goes in its byte.
int32_t DecalBatch_AddFacingQuadWithUvs(GameWorld* world, QuadList* list, const Vec4* normal,
                                          const Vec4* direction, const Vec4* point, const float* uvs, float a,
                                          float b, float value, float duration)
{
    constexpr float kValueScale = 64.0f; // flt_82109960
    constexpr float kValueMax = 127.0f;  // flt_82109E28
    constexpr uint8_t kCoordU[4] = {0, 0x7F, 0x7F, 0};
    if (list->isSuspended)
        return 0;
    const float time = world->clock.time;
    list->quadDepth = value;
    list->quadLength = a * 2.0f;
    list->quadWidth = b * 2.0f;
    const uint32_t index = list->nextSlot;
    QuadListVertex* const vertices = &list->vertices[index * 4];
    QuadListRecord& record = list->records[index];

    const Vec4 first = Cross(*direction, *normal);
    const Vec4 second = Cross(*normal, first);
    const Vec4 firstDir = ScaleByInverseLength(first, first.x * first.x + first.y * first.y + first.z * first.z);
    const Vec4 secondDir =
        ScaleByInverseLength(second, second.x * second.x + second.y * second.y + second.z * second.z);
    const uint32_t packedFirst = PackQuadDirection(ClampQuadDirection(firstDir));
    const uint32_t packedSecond = PackQuadDirection(ClampQuadDirection(secondDir));
    float scaled = value * kValueScale;
    if (scaled > kValueMax)
        scaled = kValueMax;
    const auto valueByte = static_cast<uint8_t>(static_cast<int32_t>(scaled));

    const Vec4 high = Add(*point, Scale(secondDir, b));
    const Vec4 low = Add(*point, Scale(secondDir, -b));
    const Vec4 corners[4] = {Add(high, Scale(firstDir, -a)), Add(high, Scale(firstDir, a)),
                             Add(low, Scale(firstDir, a)), Add(low, Scale(firstDir, -a))};
    for (int i = 0; i < 4; ++i)
    {
        QuadListVertex& vertex = vertices[i];
        Vector3_Set(vertex.position, corners[i].x, corners[i].y, corners[i].z);
        vertex.packedAlong = packedFirst;
        vertex.packedAcross = packedSecond;
        uint8_t whole = 0;
        uint8_t fraction = 0;
        PackQuadCoord(uvs[i * 2 + 1], whole, fraction);
        vertex.packedCorner = VertexBytes(0x7F, valueByte, fraction, kCoordU[i]);
        vertex.addedTime = time;
        vertex.duration = duration;
    }

    record.addedTime = time;
    record.duration = duration;
    record.alongLength = a;
    record.acrossLength = b;
    record.centre = *point;
    record.alongDirection = firstDir;
    record.acrossDirection = secondDir;
    record.normal = *normal;
    if (++list->nextSlot == list->slotCount)
        list->nextSlot = 0;
    return 1;
}

// 0x82300200. As 0x82300560 with the whole texture and a 16th of the first half size for the value.
int32_t DecalBatch_AddFacingQuad(GameWorld* world, QuadList* list, bool write, const Vec4* normal,
                             const Vec4* direction, const Vec4* point, float a, float b, float duration)
{
    constexpr float kValueScale = 16.0f; // flt_82109990
    constexpr float kValueMax = 127.0f;  // flt_82109E28
    constexpr uint8_t kCoordU[4] = {0, 0x7F, 0x7F, 0};
    constexpr uint8_t kCoordV[4] = {0, 0, 0x7F, 0x7F};
    if (list->isSuspended)
        return 0;
    list->quadLength = a * 2.0f;
    list->quadWidth = b * 2.0f;
    if (!write)
        return 0;
    const float time = world->clock.time;
    const uint32_t index = list->nextSlot;
    QuadListVertex* const vertices = &list->vertices[index * 4];
    QuadListRecord& record = list->records[index];

    const Vec4 first = Cross(*direction, *normal);
    const Vec4 second = Cross(*normal, first);
    const Vec4 firstDir = ScaleByInverseLength(first, first.x * first.x + first.y * first.y + first.z * first.z);
    const Vec4 secondDir =
        ScaleByInverseLength(second, second.x * second.x + second.y * second.y + second.z * second.z);
    const uint32_t packedFirst = PackQuadDirection(ClampQuadDirection(firstDir));
    const uint32_t packedSecond = PackQuadDirection(ClampQuadDirection(secondDir));
    float scaled = a * kValueScale;
    if (scaled > kValueMax)
        scaled = kValueMax;
    const auto valueByte = static_cast<uint8_t>(static_cast<int32_t>(scaled));

    const Vec4 high = Add(*point, Scale(secondDir, b));
    const Vec4 low = Add(*point, Scale(secondDir, -b));
    const Vec4 corners[4] = {Add(high, Scale(firstDir, -a)), Add(high, Scale(firstDir, a)),
                             Add(low, Scale(firstDir, a)), Add(low, Scale(firstDir, -a))};
    for (int i = 0; i < 4; ++i)
    {
        QuadListVertex& vertex = vertices[i];
        Vector3_Set(vertex.position, corners[i].x, corners[i].y, corners[i].z);
        vertex.packedAlong = packedFirst;
        vertex.packedAcross = packedSecond;
        vertex.packedCorner = VertexBytes(0x7F, valueByte, kCoordV[i], kCoordU[i]);
        vertex.addedTime = time;
        vertex.duration = duration;
    }

    record.addedTime = time;
    record.duration = duration;
    record.alongLength = a;
    record.acrossLength = b;
    record.centre = *point;
    record.alongDirection = firstDir;
    record.acrossDirection = secondDir;
    record.normal = *normal;
    if (++list->nextSlot == list->slotCount)
        list->nextSlot = 0;
    return 1;
}

namespace
{
constexpr uint32_t kDecalLockFlags = 0x3000000;
constexpr uint32_t kDecalPacked3 = 0x2A2191; // the 10:11:11 directions
constexpr uint32_t kDecalBytes4 = 0x1A2186;
constexpr uint32_t kDecalFloat2 = 0x2C23A5;
constexpr uint32_t kDecalFloat3 = 0x2A23B9;

// 0x82D9B000, a quad list's declaration.
constexpr D3DVertexElement kDecalElements[] = {{0, 0, kDecalFloat3, 0, 0, 0, 0},
                                               {0, 12, kDecalPacked3, 0, 6, 0, 0},
                                               {0, 16, kDecalPacked3, 0, 7, 0, 0},
                                               {0, 20, kDecalBytes4, 0, 5, 0, 0},
                                               {0, 24, kDecalFloat2, 0, 5, 1, 0},
                                               {0xFF, 0, 0xFFFFFFFF, 0, 0, 0, 0}};

// The texture the id names, or none for a null or zero id.
void LoadDecalTexture(const AssetId* id, TextureAsset*& asset, D3DTexture*& texture)
{
    if (!id || !*id)
    {
        asset = nullptr;
        texture = nullptr;
        return;
    }
    asset = static_cast<TextureAsset*>(Asset_Get(id, 0));
    TextureResource_D3DTexture(asset, &texture);
}

void ReleaseDecalTexture(TextureAsset*& asset, D3DTexture*& texture)
{
    if (!asset)
        return;
    Asset_Release(asset);
    asset = nullptr;
    texture = nullptr;
}

// Makes the list's vertex buffer for its slots and zeroes it, keeping its memory in vertices.
bool CreateDecalBuffer(QuadList* list)
{
    const uint32_t size = list->slotCount * 4 * sizeof(QuadListVertex);
    list->vertexBuffer = D3DDevice_CreateVertexBuffer(size, 0, 0);
    if (!list->vertexBuffer)
        return false;
    const uint32_t base = Caff_Address(list->vertexBuffer->data);
    list->vertices = static_cast<QuadListVertex*>(
        D3DResource_Lock(list->vertexBuffer, 10, 0, base, 0, base, list->vertexBuffer->size, 0, kDecalLockFlags));
    std::memset(list->vertices, 0, size);
    D3DResource_Unlock(list->vertexBuffer, Caff_Address(list->vertexBuffer->data), 0);
    return true;
}
} // namespace

// 0x82300CD8
QuadList* DecalBatch_Create(int32_t kind, uint32_t slots, const AssetId* vertexShader, const AssetId* pixelShader,
                            const AssetId* texture, const AssetId* texture2, const AssetId* texture3)
{
    auto* const list = static_cast<QuadList*>(Mem_Alloc(sizeof(QuadList)));
    if (!list)
        return nullptr;
    list->records = static_cast<QuadListRecord*>(Mem_Alloc(sizeof(QuadListRecord) * slots));
    if (!list->records)
    {
        Mem_Free(list);
        return nullptr;
    }
    std::memset(list->records, 0, sizeof(QuadListRecord) * slots);
    list->slotCount = slots;
    list->kind = kind;
    list->nextSlot = 0;
    list->blendMode = 0;
    list->next = nullptr;
    list->quadLength = 1.0f;
    list->quadWidth = 1.0f;
    list->quadDepth = 1.0f;
    if (!CreateDecalBuffer(list))
    {
        Mem_Free(list->records);
        Mem_Free(list);
        return nullptr;
    }
    LoadDecalTexture(texture, list->textureAsset, list->texture);
    LoadDecalTexture(texture2, list->secondTextureAsset, list->secondTexture);
    LoadDecalTexture(texture3, list->thirdTextureAsset, list->thirdTexture);

    void* const vertexCode = Asset_Get(vertexShader, 0);
    list->vertexShader = D3DDevice_CreateVertexShader(vertexCode);
    Asset_Release(vertexCode);
    void* const pixelCode = Asset_Get(pixelShader, 0);
    list->pixelShader = D3DDevice_CreatePixelShader(pixelCode);
    Asset_Release(pixelCode);
    const uint32_t strides[1] = {sizeof(QuadListVertex)};
    D3DVertexDeclaration* const declaration = D3DDevice_CreateVertexDeclaration(kDecalElements);
    D3DVertexShader_Bind(list->vertexShader, declaration, strides);
    D3DResource_Release(declaration);
    list->isSuspended = 0;
    return list;
}

// 0x82300F48
void DecalBatch_Destroy(QuadList* list)
{
    if (list->pixelShader)
        Resource_UnbindPixelShaderAndRelease(&list->pixelShader);
    if (list->vertexShader)
        Resource_UnbindVertexShaderAndRelease(&list->vertexShader);
    ReleaseDecalTexture(list->thirdTextureAsset, list->thirdTexture);
    ReleaseDecalTexture(list->secondTextureAsset, list->secondTexture);
    ReleaseDecalTexture(list->textureAsset, list->texture);
    if (list->vertexBuffer)
    {
        D3DResource_Release(list->vertexBuffer);
        list->vertexBuffer = nullptr;
        list->vertices = nullptr;
    }
    if (list->records)
    {
        Mem_Free(list->records);
        list->records = nullptr;
    }
    Mem_Free(list);
}

// 0x82301020. A failed buffer frees the records and leaves isSuspended set.
void DecalBatch_RecreateBuffers(QuadList* list)
{
    if (!list->isSuspended)
        return;
    if (!list->records)
    {
        list->records = static_cast<QuadListRecord*>(Mem_Alloc(sizeof(QuadListRecord) * list->slotCount));
        if (!list->records)
            return;
        std::memset(list->records, 0, sizeof(QuadListRecord) * list->slotCount);
    }
    if (!CreateDecalBuffer(list))
    {
        Mem_Free(list->records);
        list->records = nullptr;
        return;
    }
    list->nextSlot = 0;
    list->isSuspended = 0;
}

// 0x823011D0
QuadList* DecalBatch_CreateAppend(QuadList** chain, int32_t kind, uint32_t slots, const AssetId* vertexShader,
                                  const AssetId* pixelShader, const AssetId* texture, const AssetId* texture2,
                                  const AssetId* texture3)
{
    QuadList* const list =
        DecalBatch_Create(kind, slots, vertexShader, pixelShader, texture, texture2, texture3);
    if (!list)
        return nullptr;
    QuadList** link = chain;
    while (*link)
        link = &(*link)->next;
    *link = list;
    return list;
}

// 0x82311A30. Outside split screen: copies the frame, box blurs it down to half then a quarter of the viewport, and
// draws that over the screen with the copy through "textureblendtowhite" and the slot's values.
void ScreenBlurEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kBlurFormat = 0x18280186;
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint64_t kSampler1 = 1ull << 30;
    constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
    constexpr float kHalfTexel = 0.5f; // flt_82000B88
    if (CameraSystem_IsSplitScreen())
        return;
    D3DDevice* const device = message->drawContext->device;
    const D3DViewport screen{TruncateToWord(device->viewport[0]), TruncateToWord(device->viewport[1]),
                             TruncateToWord(device->viewport[2]), TruncateToWord(device->viewport[3]),
                             device->viewport[4], device->viewport[5]};
    D3DDevice_Resolve(device, 0, nullptr, PostProcess_GetViewportCopy(&screen), nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    D3DViewport target{0, 0, 0, 0, 0.0f, 1.0f};
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    device->depthEnabled = 0;
    device->depthStencil &= ~2u;
    device->dirtyStates |= 0x20800;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetTexture(device, 0, PostProcess_GetViewportCopy(&screen), kSampler0);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    SetSamplerClamp1(device, 0, kSampler0);
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_gaussianBlurPixelShader);
    // Port only: the small copies are drawn on the screen itself, so they'd be seen without the last draw over them.
    D3DDevice_SetDrawsTogether(device, true);
    const uint32_t halfWidth = screen.width >> 1;
    const uint32_t halfHeight = screen.height >> 1;
    const int32_t quarterWidth = static_cast<int32_t>(halfWidth) / 2;
    const int32_t quarterHeight = static_cast<int32_t>(halfHeight) / 2;
    D3DTexture half{};
    D3DTexture quarter{};
    uint32_t baseSize = 0;
    PostProcess_LargeBufferTexture(&half, halfWidth, halfHeight, kBlurFormat, 0, &baseSize);
    PostProcess_LargeBufferTexture(&quarter, quarterWidth, quarterHeight, kBlurFormat, 0, &baseSize);

    PostProcess_SetBox3x3Constants(device, kHalfTexel / static_cast<float>(static_cast<int32_t>(halfWidth)),
                                   kHalfTexel / static_cast<float>(static_cast<int32_t>(halfHeight)));
    target.width = halfWidth;
    target.height = halfHeight;
    D3DDevice_SetViewport(device, &target);
    Render_DrawFullscreenTriangleUnitUV(halfWidth, halfHeight, device);
    D3DDevice_Resolve(device, 0, nullptr, &half, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DDevice_SetTexture(device, 0, &half, kSampler0);
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_gaussianBlurPixelShader);
    PostProcess_SetBox3x3Constants(device, kHalfTexel / static_cast<float>(quarterWidth),
                                   kHalfTexel / static_cast<float>(quarterHeight));
    target.width = static_cast<uint32_t>(quarterWidth);
    target.height = static_cast<uint32_t>(quarterHeight);
    D3DDevice_SetViewport(device, &target);
    Render_DrawFullscreenTriangleUnitUV(quarterWidth, quarterHeight, device);
    D3DDevice_Resolve(device, 0, nullptr, &quarter, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);

    D3DDevice_SetViewport(device, &screen);
    uint32_t& fetch3 = device->fetchConstants[1][3];
    fetch3 = (fetch3 & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= kSampler1;
    D3DDevice_SetSamplerMinFilter(device, 1, 1);
    D3DDevice_SetSamplerMagFilter(device, 1, 1);
    SetSamplerClamp1(device, 1, kSampler1);
    D3DDevice_SetPixelShader(device, g_blendToWhitePixelShader);
    D3DDevice_SetTexture(device, 0, &quarter, kSampler0);
    D3DDevice_SetTexture(device, 1, &g_fullScreenCopy, kSampler1);
    const Values& values = slotValues[slot];
    device->pixelConstant0[0] = values.scale * values.fade;
    device->pixelConstant0[1] = 1.0f - values.fade;
    device->pixelConstant0[2] = 1.0f;
    device->pixelConstant0[3] = 1.0f;
    device->dirtyPixelConstants |= kPixelConstants0To3;
    device->pixelConstant1[0] = values.secondFade;
    device->pixelConstant1[1] = 1.0f - values.secondFade;
    device->pixelConstant1[2] = 0.0f;
    device->pixelConstant1[3] = 0.0f;
    device->dirtyPixelConstants |= kPixelConstants0To3;
    Render_DrawFullscreenTriangleUnitUV(g_displaySettings.width, g_displaySettings.height, device);
    D3DDevice_SetDrawsTogether(device, false);
}

namespace
{
constexpr int32_t kCorruptionType = 29;

float RandomUnit();

TextureAsset* LoadCorruptionStatic()
{
    AssetId texture = 0;
    NamedAssets_Find("corruptionstatic", &texture);
    return static_cast<TextureAsset*>(Asset_Get(&texture, 0));
}

// Keeps a line's centre within -1 to 1 by moving it a whole screen.
void WrapLine(ScreenCorruptionEffect::Line& line)
{
    if (line.centre > 1.0f)
        line.centre -= 2.0f;
    if (line.centre < -1.0f)
        line.centre += 2.0f;
}

// A vertex of the 0x82D9BA04 declaration: position, colour, texture coordinates.
struct ScreenVertex
{
    float x;
    float y;
    uint32_t colour;
    float u;
    float v;
};

// A vertex of the 0x82D9BA44 declaration: position and two sets of texture coordinates.
struct TwoUvVertex
{
    float x;
    float y;
    float u0;
    float v0;
    float u1;
    float v1;
};
} // namespace

// 0x82311F68. Kind 1 has ten thin lines at random heights, kind 2 four thick ones spread down the screen; kinds past
// 2 leave staticTexture as Mem_Alloc gave it on the Xbox, which the port makes null.
ScreenCorruptionEffect::ScreenCorruptionEffect(GameWorld* world, bool endsWhenTold, float length, uint32_t kind, int32_t slot)
    : LinkedWorldObject(world, kCorruptionType), timeLeft(length), elapsedTime(0.0f), staticTexture(nullptr), corruptionKind(kind),
      onlySlot(slot), endsWhenTold(endsWhenTold), isStopped(0)
{
    for (Block& block : blockState.blocks)
        RandomizeBlock(&block, true);
    blockState.tintTimeLeft = 0.0f;
    lineState.shakeX = 0.0f;
    lineState.shakeY = 0.0f;
    if (kind == 1)
    {
        // The Xbox first sets line 0 to (0, 0.09, 0), which the loop then writes over.
        staticTexture = LoadCorruptionStatic();
        lineState.lineCount = 10.0f;
        int32_t i = 0;
        do
        {
            Line& line = lineState.lines[i];
            line.halfHeight = 0.025f;
            ++i;
            line.uStart = 0.0f;
            line.centre = RandomUnit() * 2.0f - 1.0f;
            line.isThin = 1;
        } while (static_cast<float>(i) < lineState.lineCount);
    }
    else if (kind == 2)
    {
        staticTexture = LoadCorruptionStatic();
        lineState.lineCount = 4.0f;
        int32_t i = 0;
        do
        {
            Line& line = lineState.lines[i];
            line.halfHeight = 0.12f;
            line.centre = 2.0f / lineState.lineCount * static_cast<float>(i) - 0.9f;
            line.uStart = 0.0f;
            line.isThin = 0;
            ++i;
            lineState.drift = RandomUnit() * 0.04f - 0.02f;
        } while (static_cast<float>(i) < lineState.lineCount);
    }
    flags |= 3;

    if (!g_session.hasFirstPlayer)
        return;
    if (Player_SlotFromController(g_session.players[0]) != static_cast<uint32_t>(slot) && slot != -1)
        return;
    FxRecordValues values{};
    values.floatCount = 1;
    values.floats[0] = length;
    values.wordCount = 3;
    values.words[0] = endsWhenTold ? 1u : 0u;
    values.words[1] = kind;
    values.words[2] = static_cast<uint32_t>(slot);
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x823122D0
ScreenCorruptionEffect::~ScreenCorruptionEffect()
{
    if (staticTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, staticTexture);
}

// 0x82312328. Places the block at random, an opaque or clear random colour; a first placement waits less.
void ScreenCorruptionEffect::RandomizeBlock(Block* block, bool first)
{
    block->width = RandomUnit() * 0.79999995f + 0.1f;
    block->height = (RandomUnit() * 0.05f + 0.025f) / block->width;
    block->x = RandomUnit() - block->width * 0.5f;
    block->y = RandomUnit() - block->height * 0.5f;
    block->uOffset = RandomUnit() * 0.06f - 0.03f;
    block->vOffset = RandomUnit() * 0.1f - 0.05f;

    // Three channels from 75 to 255, then the next step's sign picks the alpha.
    uint32_t colour = 0;
    for (int channel = 0; channel < 3; ++channel)
    {
        const auto value = static_cast<uint32_t>(static_cast<int32_t>(RandomUnit() * 180.0f + 75.0f)) & 0xFF;
        colour = colour << 8 | value;
    }
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t alpha = static_cast<int32_t>(g_randomSeed) > 0 ? 0xFFu : 0u;
    block->colour = alpha << 24 | colour;

    block->timeLeft = first ? RandomUnit() * 0.6f : RandomUnit() * 0.5f + 0.5f;
}

// 0x823126D0. While time passes, kind 0 retints now and then and moves blocks whose time is up, and kinds 1 and 2
// shake, more weakly in the last two seconds, and move their lines. Then the state goes to the slot.
int32_t ScreenCorruptionEffect::Update(float frameTime, int32_t index)
{
    elapsedTime += frameTime;
    timeLeft -= frameTime;
    const bool running = frameTime > 0.0f;
    Values& values = slotValues[index];
    if (corruptionKind == 0)
    {
        blockState.tintTimeLeft -= frameTime;
        if (running)
        {
            if (!(blockState.tintTimeLeft > 0.0f))
            {
                const float first = RandomUnit() * 0.85f + 0.65f;
                const float second = RandomUnit() * 0.85f + 0.65f;
                const float third = RandomUnit() * 0.85f + 0.65f;
                blockState.tint = Vec4{third, second, first, 0.0f};
                blockState.tintTimeLeft = RandomUnit() * 0.4f + 0.1f;
            }
            for (Block& block : blockState.blocks)
            {
                block.timeLeft -= frameTime;
                if (!(block.timeLeft > 0.0f))
                    RandomizeBlock(&block, false);
            }
        }
        values.corruptionKind = 0;
        values.blockValues = blockState;
    }
    else if (corruptionKind < 3)
    {
        if (running)
        {
            const float strength = 2.0f - timeLeft >= 0.0f ? timeLeft : 2.0f;
            lineState.shakeY = Math_PolynomialSin(elapsedTime * 1.5f) * strength * 0.03f;
            const float roll = RandomUnit() * 2.0f - 1.0f;
            if (roll < -0.9f)
                lineState.shakeX = (roll + 0.9f) * strength * 0.1f;
            else if (roll > 0.9f)
                lineState.shakeX = (roll - 0.9f) * strength * 0.1f;
            else
                lineState.shakeX = 0.0f;

            if (corruptionKind == 1)
            {
                if (lineState.lineCount > 0.0f)
                {
                    int32_t i = 0;
                    do
                    {
                        Line& line = lineState.lines[i];
                        line.uStart = RandomUnit();
                        line.centre = RandomUnit() * 0.16f + line.centre - 0.08f;
                        WrapLine(line);
                        ++i;
                    } while (static_cast<float>(i) < lineState.lineCount);
                }
            }
            else
            {
                const float drift = RandomUnit() * 0.01f + lineState.drift - 0.005f;
                const float low = drift - -0.05f >= 0.0f ? drift : -0.05f;
                lineState.drift = low - 0.05f >= 0.0f ? 0.05f : low;
                if (lineState.lineCount > 0.0f)
                {
                    int32_t i = 0;
                    do
                    {
                        Line& line = lineState.lines[i];
                        line.uStart = RandomUnit();
                        line.centre = lineState.drift + line.centre;
                        WrapLine(line);
                        ++i;
                    } while (static_cast<float>(i) < lineState.lineCount);
                }
            }
        }
        values.corruptionKind = corruptionKind;
        values.lineValues = lineState;
    }
    if (endsWhenTold)
        return isStopped;
    return timeLeft <= 0.0f ? 1 : 0;
}

// 0x82312B98. Both samplers point filtered and wrapping, with alpha testing off.
void ScreenCorruptionEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint64_t kSampler1 = 1ull << 30;
    D3DDevice* const device = message->drawContext->device;
    device->fetchConstants[0][3] &= ~0x01800000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetSamplerMinFilter(device, 0, 0);
    D3DDevice_SetSamplerMagFilter(device, 0, 0);
    device->fetchConstants[1][3] &= ~0x01800000u;
    device->dirtyFetchConstants |= kSampler1;
    D3DDevice_SetSamplerMinFilter(device, 1, 0);
    D3DDevice_SetSamplerMagFilter(device, 1, 0);
    device->fetchConstants[0][0] &= ~0x1C00u;
    device->dirtyFetchConstants |= kSampler0;
    device->fetchConstants[0][0] &= ~0xE000u;
    device->dirtyFetchConstants |= kSampler0;
    device->fetchConstants[1][0] &= ~0x1C00u;
    device->dirtyFetchConstants |= kSampler1;
    device->fetchConstants[1][0] &= ~0xE000u;
    device->dirtyFetchConstants |= kSampler1;
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x200;
    device->dirtyStates |= 0x40000;
}

// 0x82312CA0. Copies the viewport's part of the frame. Kind 0 draws it tinted with the blocks over it; kinds 1 and
// 2 draw it shaken and lay the lines over it, which fade over the last third of a second.
void ScreenCorruptionEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kQuadList = 13;
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint64_t kSampler1 = 1ull << 30;
    constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
    constexpr uint64_t kPrimitiveDirty = 1ull << 35;
    constexpr float kFadeRate = 765.0f; // flt_8210A390, three times full alpha a second
    constexpr float kLineRepeat = 6.0f; // flt_82108A18, the u across the screen
    if (onlySlot != -1 && static_cast<int32_t>(message->viewport) != onlySlot)
        return;

    D3DDevice* const device = message->drawContext->device;
    const D3DViewport screen{TruncateToWord(device->viewport[0]), TruncateToWord(device->viewport[1]),
                             TruncateToWord(device->viewport[2]), TruncateToWord(device->viewport[3]),
                             device->viewport[4], device->viewport[5]};
    D3DTexture* const copy = PostProcess_GetViewportCopy(&screen);
    D3DRect rect;
    Viewport_GetSplitScreenPixelRect(message->viewport, &rect, copy);
    D3DDevice_Resolve(device, 0, &rect, copy, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
    D3DDevice_SetAlphaBlendEnable(device, 0);
    D3DViewport viewport;
    D3DDevice_GetViewport(device, &viewport);
    const Values& values = slotValues[slot];

    if (values.corruptionKind == 0)
    {
        D3DDevice_SetPixelShader(device, g_corruptFullscreenPixelShader);
        D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
        device->vertexDeclaration = g_position2ColourTextureDecl;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetTexture(device, 0, PostProcess_GetViewportCopy(&viewport), kSampler0);
        const Vec4& tint = values.blockValues.tint;
        device->pixelConstant0[0] = tint.x;
        device->pixelConstant0[1] = tint.y;
        device->pixelConstant0[2] = tint.z;
        device->pixelConstant0[3] = tint.w;
        device->dirtyPixelConstants |= kPixelConstants0To3;
        Render_DrawFullscreenTriangleUnitUV(viewport.width, viewport.height, device);

        device->halfPixelOffset |= 1;
        device->dirtyMiscStates |= kPrimitiveDirty;
        device->rasterMode &= ~7u;
        device->dirtyStates |= 0x40;
        device->depthEnabled = 0;
        device->depthStencil &= ~2u;
        device->dirtyStates |= 0x20800;
        D3DDevice_SetPixelShader(device, g_corruptBlockPixelShader);
        constexpr int kBlockCount = 16;
        auto* vertex = static_cast<ScreenVertex*>(
            D3DDevice_BeginVertices(device, kQuadList, kBlockCount * 4, sizeof(ScreenVertex)));
        if (vertex)
        {
            const float width = static_cast<float>(viewport.width);
            const float height = static_cast<float>(viewport.height);
            for (const Block& block : values.blockValues.blocks)
            {
                const float u = block.x + block.uOffset;
                const float v = block.y + block.vOffset;
                *vertex++ = {block.x * width, block.y * height, block.colour, u, v};
                *vertex++ = {(block.x + block.width) * width, block.y * height, block.colour, u + block.width,
                             v};
                *vertex++ = {(block.x + block.width) * width, (block.y + block.height) * height, block.colour,
                             u + block.width, v + block.height};
                *vertex++ = {block.x * width, (block.y + block.height) * height, block.colour, u,
                             v + block.height};
            }
            device->commandPosition = device->verticesEnd;
        }
    }
    else
    {
        device->rasterMode &= ~7u;
        device->dirtyStates |= 0x40;
        device->halfPixelOffset |= 1;
        device->dirtyMiscStates |= kPrimitiveDirty;
        D3DDevice_SetTexture(device, 0, PostProcess_GetViewportCopy(&viewport), kSampler0);
        D3DDevice_SetTexture(device, 1, PostProcess_GetViewportCopy(&viewport), kSampler1);
        D3DDevice_SetPixelShader(device, g_blendConst2UvsPixelShader);
        D3DDevice_SetVertexShader(device, g_textureX2VertexShader);
        device->vertexDeclaration = g_position2TextureX2Decl;
        device->dirtyStates |= 0x80000;
        device->pixelConstant0[0] = 0.5f;
        device->pixelConstant0[1] = 0.5f;
        device->pixelConstant0[2] = 0.0f;
        device->pixelConstant0[3] = 0.0f;
        device->dirtyPixelConstants |= kPixelConstants0To3;

        // The frame over the whole viewport, its two copies shifted by the shake in opposite directions.
        auto* quad = static_cast<TwoUvVertex*>(D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(TwoUvVertex)));
        if (quad)
        {
            const float a = values.lineValues.shakeX;
            const float b = values.lineValues.shakeY;
            quad[0] = {-1.0f, -1.0f, a, b + 1.0f, -a, 1.0f - b};
            quad[1] = {1.0f, -1.0f, a + 1.0f, b + 1.0f, 1.0f - a, 1.0f - b};
            quad[2] = {1.0f, 1.0f, a + 1.0f, b, 1.0f - a, -b};
            quad[3] = {-1.0f, 1.0f, a, b, -a, -b};
            device->commandPosition = device->verticesEnd;
        }

        TextureResource_BindToSampler(staticTexture, 0, device);
        D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);
        D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
        device->vertexDeclaration = g_position2ColourTextureDecl;
        device->dirtyStates |= 0x80000;
        D3DDevice_SetAlphaBlendEnable(device, 1);
        D3DDevice_SetSrcBlend(device, 6);
        D3DDevice_SetDestBlend(device, 7);

        // The fade and the vertex count come from the object, the lines from the slot.
        int32_t alpha = static_cast<int32_t>(timeLeft * kFadeRate);
        if (alpha > 0xFF)
            alpha = 0xFF;
        const uint32_t colour = static_cast<uint32_t>(alpha) << 24 | 0xFFFFFFu;
        auto* vertex = static_cast<ScreenVertex*>(D3DDevice_BeginVertices(
            device, kQuadList, TruncateToWord(lineState.lineCount * 4.0f), sizeof(ScreenVertex)));
        if (vertex)
        {
            if (lineState.lineCount > 0.0f)
            {
                int32_t i = 0;
                do
                {
                    const Line& line = values.lineValues.lines[i];
                    const float top = line.halfHeight + line.centre;
                    const float bottom = line.centre - line.halfHeight;
                    *vertex++ = {-1.0f, top, colour, line.uStart, 0.0f};
                    *vertex++ = {-1.0f, bottom, colour, line.uStart, 1.0f};
                    *vertex++ = {1.0f, bottom, colour, line.uStart + kLineRepeat, 1.0f};
                    *vertex++ = {1.0f, top, colour, line.uStart + kLineRepeat, 0.0f};
                    ++i;
                } while (static_cast<float>(i) < lineState.lineCount);
            }
            device->commandPosition = device->verticesEnd;
        }
    }

    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    device->halfPixelOffset &= ~1u;
    device->dirtyMiscStates |= kPrimitiveDirty;
}

namespace
{
constexpr int32_t kCircleBucket = 7;
constexpr int kCircleSprites = 6;

// The quad of a sprite centred on centre, from -right - up round to right - up.
struct SpriteVertex
{
    float position[3];
    float uv[2];
};

void PutSpriteVertex(SpriteVertex* vertex, const Vec4& position, float u, float v)
{
    vertex->position[0] = position.x;
    vertex->position[1] = position.y;
    vertex->position[2] = position.z;
    vertex->uv[0] = u;
    vertex->uv[1] = v;
}

void PutSpriteQuad(SpriteVertex* vertices, const Vec4& centre, const Vec4& right, const Vec4& up)
{
    const Vec4 left{centre.x - right.x, centre.y - right.y, centre.z - right.z, centre.w - right.w};
    const Vec4 across{centre.x + right.x, centre.y + right.y, centre.z + right.z, centre.w + right.w};
    PutSpriteVertex(&vertices[0], Vec4{left.x - up.x, left.y - up.y, left.z - up.z, 0.0f}, 0.0f, 0.0f);
    PutSpriteVertex(&vertices[1], Vec4{left.x + up.x, left.y + up.y, left.z + up.z, 0.0f}, 0.0f, 1.0f);
    PutSpriteVertex(&vertices[2], Vec4{across.x + up.x, across.y + up.y, across.z + up.z, 0.0f}, 1.0f, 1.0f);
    PutSpriteVertex(&vertices[3], Vec4{across.x - up.x, across.y - up.y, across.z - up.z, 0.0f}, 1.0f, 0.0f);
}

// The sprite's centre: the slot's point, moved round the circle by the sprite's angle.
Vec4 CircleSpriteCentre(const CirclingSpritesEffect::Values& values, int32_t sprite, float radius)
{
    constexpr float kSpriteAngle = 1.0471976f; // flt_82109DAC, a sixth of a turn
    float s = 0.0f;
    float c = 0.0f;
    Math_SinCos(static_cast<float>(sprite) * kSpriteAngle + values.circleAngle, &s, &c);
    Vec4 centre = values.position;
    centre.x = s * radius + centre.x;
    centre.z = c * radius + centre.z;
    return centre;
}
} // namespace

// 0x82303798
CirclingSpritesEffect::CirclingSpritesEffect(GameWorld* world, Entity* target, const AssetId* texture, int32_t unk)
    : LinkedWorldObject(world, kCircleBucket), followedEntity(target), isStopped(0), unk5C(unk), fadeLevel(0.0f), circleAngle(0.0f)
{
    spriteTexture = static_cast<TextureAsset*>(Asset_Get(texture, 0));
    entityHeight = target->modelScale * target->sphereRadius * target->scaleZ;
    circleScale = entityHeight * 0.7f + 0.5f;
    FxRecordValues values{};
    values.objectCount = 1;
    values.objects[0] = target;
    values.assetCount = 1;
    values.assets[0] = texture;
    values.wordCount = 1;
    values.words[0] = static_cast<uint32_t>(unk);
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x823038F8
CirclingSpritesEffect::~CirclingSpritesEffect()
{
    if (spriteTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, spriteTexture);
}

// 0x82303950. Follows the entity's point, raised by entityHeight, and turns the circle; done once faded out.
int32_t CirclingSpritesEffect::Update(float frameTime, int32_t index)
{
    constexpr float kTwoPi = 6.2831855f; // flt_8210987C
    if (isStopped)
    {
        fadeLevel -= frameTime;
        if (!(fadeLevel > 0.0f))
            return 1;
    }
    else
    {
        const float fade = frameTime * 2.0f + fadeLevel;
        fadeLevel = 1.0f - fade >= 0.0f ? fade : 1.0f;
    }
    if (followedEntity)
    {
        const Matrix44& m = followedEntity->transform;
        const Vec4& p = followedEntity->sphereCentre;
        center = Vec4{m.r[0].x * p.x + (m.r[1].x * p.y + (m.r[2].x * p.z + m.r[3].x)),
                     m.r[0].y * p.x + (m.r[1].y * p.y + (m.r[2].y * p.z + m.r[3].y)),
                     m.r[0].z * p.x + (m.r[1].z * p.y + (m.r[2].z * p.z + m.r[3].z)),
                     m.r[0].w * p.x + (m.r[1].w * p.y + (m.r[2].w * p.z + m.r[3].w))};
        center.y = entityHeight + center.y;
    }
    circleAngle = frameTime * 3.5f + circleAngle;
    if (circleAngle > kTwoPi)
        circleAngle -= kTwoPi;
    Values& values = slotValues[index];
    values.fadeLevel = fadeLevel;
    values.position = center;
    values.circleAngle = circleAngle;
    return 0;
}

// 0x82303A70. Alpha tested over 1/255 through the "texture" vertex shader.
void CirclingSpritesEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 0);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 1.0f / 255.0f; // flt_82109874
    device->dirtyStates |= 0x8000000;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetSamplerClamp1(device, 0, kSampler0);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    uint32_t& fetch3 = device->fetchConstants[0][3];
    fetch3 = (fetch3 & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    device->vertexDeclaration = g_positionTextureDecl;
    device->dirtyStates |= 0x80000;
    DrawContext_SetWorldViewProjection(context, nullptr);
}

// 0x82303BC8. Six camera-facing quads round the slot's point; a texture of several frames gives each the next one
// and writes colour only while it draws.
void CirclingSpritesEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kQuadList = 13;
    constexpr uint32_t kQuadVertices = 4;
    constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
    constexpr uint64_t kColourWriteDirty = 1ull << 37;
    constexpr Vec4 kUp{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // v72
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    const Values& values = slotValues[slot];
    const Vec4 right = Cross(context->viewDirection, kUp);
    const Vec4 up = Cross(context->viewDirection, right);
    const float size = values.fadeLevel * circleScale * 0.1f; // flt_820FF3BC
    const float radius = circleScale * 0.3f;                  // flt_821003F8
    const Vec4 rightStep = Scale(right, size);
    const Vec4 upStep = Scale(up, size);
    const uint8_t frames = static_cast<uint8_t>(TextureAsset_GetFrameCount(spriteTexture));
    if (frames == 1)
    {
        D3DDevice_SetPixelShader(device, g_alphaConstColourPixelShader);
        TextureResource_BindToSampler(spriteTexture, 0, device);
        device->pixelConstant0[3] = 0.4f; // flt_82100528
        device->pixelConstant0[0] = 1.0f;
        device->pixelConstant0[1] = 1.0f;
        device->pixelConstant0[2] = 0.0f;
        device->dirtyPixelConstants |= kPixelConstants0To3;
        auto* vertex = static_cast<SpriteVertex*>(
            D3DDevice_BeginVertices(device, kQuadList, kQuadVertices * kCircleSprites, sizeof(SpriteVertex)));
        if (!vertex)
            return;
        for (int i = 0; i < kCircleSprites; ++i, vertex += kQuadVertices)
            PutSpriteQuad(vertex, CircleSpriteCentre(values, i, radius), rightStep, upStep);
        device->commandPosition = device->verticesEnd;
        return;
    }
    D3DDevice_SetPixelShader(device, g_texturePixelShader);
    device->colourWriteMask = 7;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 7u : 0u);
    device->dirtyStates |= kColourWriteDirty;
    int32_t frame = 0;
    for (int i = 0; i < kCircleSprites; ++i)
    {
        TextureResource_BindSubTextureToSampler(spriteTexture, 0, frame, device);
        if (auto* const vertices = static_cast<SpriteVertex*>(
                D3DDevice_BeginVertices(device, kQuadList, kQuadVertices, sizeof(SpriteVertex))))
        {
            PutSpriteQuad(vertices, CircleSpriteCentre(values, i, radius), rightStep, upStep);
            device->commandPosition = device->verticesEnd;
        }
        frame = frame + 1 == frames ? 0 : frame + 1;
    }
    device->colourWriteMask = 15;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 15u : 0u);
    device->dirtyStates |= kColourWriteDirty;
}

// 0x823040A8. Fades out on objMsgId_Effect_Kill, or once its entity is removed, which it then lets go.
void CirclingSpritesEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type == kObjMsgSceneAvatarRemoved)
    {
        if (static_cast<const WorldMessageObject*>(base)->object == followedEntity)
        {
            followedEntity = nullptr;
            isStopped = 1;
        }
    }
    else if (base->type == kObjMsgEffectKill)
    {
        isStopped = 1;
    }
}

namespace
{
constexpr int32_t kTrailType = 14;

// The game's inlined random number: an LCG step, its low 23 bits as a float in [0, 1).
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value - 1.0f;
}

// A vertex of "modulatetexturediffuse"'s declaration: position, texture coordinates and colour.
struct ColourVertex
{
    float position[3];
    float uv[2];
    uint32_t colour;
};

// Writes count copies of one vertex and returns the next.
ColourVertex* PutColourVertices(ColourVertex* vertex, int count, const Vec4& position, float u, float v,
                                uint32_t colour)
{
    for (int i = 0; i < count; ++i, ++vertex)
    {
        vertex->position[0] = position.x;
        vertex->position[1] = position.y;
        vertex->position[2] = position.z;
        vertex->colour = colour;
        vertex->uv[0] = u;
        vertex->uv[1] = v;
    }
    return vertex;
}
} // namespace

// 0x823045C0. Walks the entity's nodes once to start from the first.
WispTrailEffect::WispTrailEffect(GameWorld* world, Entity* target, const AssetId* texture)
    : LinkedWorldObject(world, kTrailType), followedEntity(target), bankedTime(0.25f), lastNode(nullptr), oldestWisp(0), nextWisp(0),
      isStopped(0)
{
    float reach = 0.0f;
    Vec4 point{};
    Entity_GetNextModelSphere(target, &reach, &point, 0xFFFFFFFFu, &lastNode);
    center = target->position;
    lastPosition = center;
    wispTexture = static_cast<TextureAsset*>(Asset_Get(texture, 0));
    radius = target->modelScale * target->sphereRadius * target->scaleZ * 2.0f;
    flags |= 2;
    FxRecordValues values{};
    values.objectCount = 1;
    values.objects[0] = target;
    values.assetCount = 1;
    values.assets[0] = texture;
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x82304750
WispTrailEffect::~WispTrailEffect()
{
    if (wispTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, wispTexture);
}

// 0x823047A8. While time runs it follows the entity and drops a wisp from its next node every 40th of a second; then
// ages the wisps, jittering their angles, and keeps them for the slot. Done once stopped and the last wisp goes.
int32_t WispTrailEffect::Update(float frameTime, int32_t index)
{
    constexpr float kWispInterval = 0.025f; // flt_820FF57C
    constexpr float kWispLife = 0.5f;       // flt_82000B88
    constexpr float kLean = 0.3f;           // flt_821003F8
    constexpr float kTwoPi = 6.2831855f;    // flt_8210987C
    constexpr float kHalfPi = 1.5707964f;   // flt_82109808
    constexpr Vec4 kZero{kVecZero.x, kVecZero.y, kVecZero.z, kVecZero.w}; // v77
    const bool moving = frameTime > 0.0f;
    lastPosition = center;
    if (followedEntity && moving)
    {
        center = followedEntity->position;
        if (!isStopped)
        {
            bankedTime += frameTime;
            while (bankedTime > kWispInterval)
            {
                Wisp& wisp = wisps[nextWisp];
                wisp.timeLeft = kWispLife;
                wisp.sourceNode = lastNode;
                float reach = 0.0f;
                Vec4 point{};
                Entity_GetNextModelSphere(followedEntity, &reach, &point, 0xFFFFFFFFu, &lastNode);
                wisp.reach = reach;
                wisp.isNew = 1;
                wisp.position = point;
                float first = RandomUnit() * kPi - kHalfPi;
                float second = RandomUnit() * kTwoPi;
                float s = 0.0f;
                float c = 0.0f;
                Math_SinCos(RandomUnit() * kTwoPi, &s, &c);
                s *= kLean;
                c *= kLean;
                for (int k = 0; k < kWispPoints; ++k)
                {
                    wisp.pitches[k] = first;
                    first = s + first;
                    wisp.yaws[k] = second;
                    second = c + second;
                }
                if (++nextWisp == kWisps)
                    nextWisp = 0;
                if (nextWisp == oldestWisp && ++oldestWisp == kWisps)
                    oldestWisp = 0;
                bankedTime -= kWispInterval;
            }
        }
    }

    const Vec4 moved = Sub(center, lastPosition);
    const float jitter = frameTime * 0.4f; // flt_82100528
    SlotValues& slot = slotValues[index];
    for (int32_t i = oldestWisp; i != nextWisp; ++i)
    {
        if (i < 0 || i >= kWisps)
            continue;
        Wisp& wisp = wisps[i];
        wisp.timeLeft -= frameTime;
        if (!(wisp.timeLeft > 0.0f))
        {
            if (++oldestWisp >= kWisps)
                oldestWisp = 0;
            if (isStopped && oldestWisp == nextWisp)
                return 1;
        }
        else
        {
            if (wisp.isNew)
                wisp.isNew = 0;
            else
                wisp.position = Add(wisp.position, moved);
            WispValues& values = slot.wisps[i];
            for (int k = 0; k < kWispPoints; ++k)
            {
                const float spread = k > 0 && k < 3 ? jitter * 3.0f : jitter;
                wisp.pitches[k] = (spread - -spread) * RandomUnit() + wisp.pitches[k] + -spread;
                wisp.yaws[k] = (spread - -spread) * RandomUnit() + wisp.yaws[k] + -spread;
                const float reach = k == 0 || k == 3 ? wisp.reach * 0.8f : wisp.reach;
                const Vec4 lean = Vector3_MoveAlongAngles(kZero, wisp.pitches[k], wisp.yaws[k], reach);
                values.points[k] = Add(lean, wisp.position);
            }
            values.alpha =
                static_cast<uint8_t>(TruncateToWord((1.0f - std::fabs(wisp.timeLeft - 0.25f) * 4.0f) * 255.0f));
            values.halfWidth = wisp.reach;
            values.textureOffset = moving ? RandomUnit() : 0.0f;
        }
        if (i == kWisps - 1)
            i = -1;
    }
    slot.oldestWisp = oldestWisp;
    slot.nextWisp = nextWisp;
    return 0;
}

// 0x82304CB8. Alpha tested over 5/255 and blended through "modulatetexturediffuse" with the vertex colour.
void WispTrailEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint32_t kBlendFactor = 0x50FFFFFF;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->vertexDeclaration = g_positionTextureColourDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 5.0f / 255.0f; // flt_8210A24C
    device->dirtyStates |= 0x8000000;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 7);
    D3DDevice_SetBlendFactor(device, kBlendFactor);
    uint32_t& fetch = device->fetchConstants[0][0];
    fetch &= ~0x1C00u;
    device->dirtyFetchConstants |= kSampler0;
    fetch = (fetch & ~0xE000u) | (1u << 14);
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    TextureResource_BindToSampler(wispTexture, 0, device);
    DrawContext_SetWorldViewProjection(context, nullptr);
}

// 0x82304E48. One strip through the slot's wisps, ten vertices each: the points pushed out both ways across the view,
// faded at the ends, whose doubled vertices keep the wisps apart.
void WispTrailEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kTriangleStrip = 6;
    constexpr int32_t kWispVertices = 10;
    constexpr float kWidth = 0.05f;    // flt_82108A2C
    constexpr float kPointStep = 0.7f; // flt_8210050C
    constexpr uint32_t kClearWhite = 0x00FFFFFF;
    const SlotValues& values = slotValues[slot];
    int32_t count = values.nextWisp - values.oldestWisp;
    if (count == 0)
        return;
    if (count < 0)
        count += kWisps;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    const Vec4 eye = context->eye;
    auto* vertex = static_cast<ColourVertex*>(
        D3DDevice_BeginVertices(device, kTriangleStrip, count * kWispVertices, sizeof(ColourVertex)));
    if (!vertex)
        return;
    for (int32_t i = values.oldestWisp; i != values.nextWisp; ++i)
    {
        const WispValues& wisp = values.wisps[i];
        for (int k = 0; k < kWispPoints; ++k)
        {
            const Vec4& point = wisp.points[k];
            const Vec4 along = k < kWispPoints - 1 ? Sub(wisp.points[k + 1], point) : Sub(point, wisp.points[k - 1]);
            const Vec4 side = Cross(along, Sub(point, eye));
            const float lengthSq = side.x * side.x + side.y * side.y + side.z * side.z;
            const float length = lengthSq == 0.0f ? 0.0f : std::sqrt(lengthSq);
            const Vec4 offset = Scale(side, wisp.halfWidth / length * kWidth);
            uint32_t colour = kClearWhite;
            int before = 1;
            int after = 1;
            if (k == 0)
                before = 2;
            else if (k == kWispPoints - 1)
                after = 2;
            else
                colour = (static_cast<uint32_t>(wisp.alpha) << 24) | kClearWhite;
            const float u = wisp.textureOffset + static_cast<float>(k) * kPointStep;
            vertex = PutColourVertices(vertex, before, Add(point, offset), u, 0.0f, colour);
            vertex = PutColourVertices(vertex, after, Sub(point, offset), u, 1.0f, colour);
        }
        if (i == kWisps - 1)
            i = -1;
    }
    device->commandPosition = device->verticesEnd;
}

// 0x82304C68. Stops dropping wisps on objMsgId_Effect_Kill, or once its entity is removed, which it then lets go.
void WispTrailEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type == kObjMsgSceneAvatarRemoved)
    {
        if (static_cast<const WorldMessageObject*>(base)->object == followedEntity)
        {
            followedEntity = nullptr;
            isStopped = 1;
            lastNode = nullptr;
        }
    }
    else if (base->type == kObjMsgEffectKill)
    {
        isStopped = 1;
        lastNode = nullptr;
    }
}

namespace
{
constexpr int32_t kFlameType = 20;
constexpr int32_t kEmissionEvent = 83;

// What SetEmission hands with event 83: the type 0 handle's id, then what 8252FAA0 packed.
struct EmissionEvent
{
    uint32_t id;
    uint32_t unk04;
    uint8_t values[0x45];
    uint8_t unused[3];
};

// The length of x to z; 0 for a zero vector, as the Xbox's refined reciprocal square root gives.
float Length3(const Vec4& v)
{
    const float lengthSq = v.x * v.x + v.y * v.y + v.z * v.z;
    return lengthSq == 0.0f ? 0.0f : std::sqrt(lengthSq);
}

// v over its x to z length; zero for a zero vector.
Vec4 Normalise3(const Vec4& v)
{
    const float lengthSq = v.x * v.x + v.y * v.y + v.z * v.z;
    return lengthSq == 0.0f ? Vec4{0.0f, 0.0f, 0.0f, 0.0f} : Scale(v, 1.0f / std::sqrt(lengthSq));
}

// The Xbox's fsel pair: below 0 gives 0, 1 or more gives 1.
float Clamp01(float value)
{
    const float low = value >= 0.0f ? value : 0.0f;
    return low - 1.0f >= 0.0f ? 1.0f : low;
}
} // namespace

// 0x823050F0. Idle until SetEmission; its first light and record come from there.
FlameParticlesEffect::FlameParticlesEffect(GameWorld* world)
    : LinkedWorldObject(world, kFlameType), wantsTrace(0), isActive(0), isStopped(0), lightHandle(-1), emissionTimeLeft(0.0f), oldestParticle(0),
      nextParticle(0), maxDistance(100.0f)
{
    AssetId texture = 0;
    flameTexture = NamedAssets_Find("flameParticleTexture", &texture)
                  ? static_cast<TextureAsset*>(Asset_Get(&texture, 0))
                  : nullptr;
    flags |= 2;
    radius = 10.0f;
    LevelScript_AddWorldEffect(nullptr, this, FxRecordValues{});
}

// 0x82305278
FlameParticlesEffect::~FlameParticlesEffect()
{
    if (flameTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, flameTexture);
    if (lightHandle != -1)
        FxGravityGun_RemoveEntry(world->environment, lightHandle);
}

// 0x823052E8. Emits 90 particles a second while its time lasts, moves and ages them, fits its bounds round them and
// eases its light after them; the light goes once the time is up and the last particle gone.
int32_t FlameParticlesEffect::Update(float frameTime, int32_t index)
{
    constexpr float kRate = 90.0f;         // flt_821080C0
    constexpr float kStep = 0.011111111f;  // flt_82109F50, a 90th
    constexpr float kTwoPi = 6.2831855f;   // flt_8210987C
    constexpr float kLifeSpread = 0x1.eb851p-4f; // flt_82109F54, just under 0.12
    constexpr Vec4 kFlameColours[2] = {{1.0f, 0.65f, 0.08f, 1.0f}, {1.0f, 0.8f, 0.12f, 1.0f}}; // unk_82D9AFE0
    if (!isActive)
    {
        flags |= 4;
        isShown = 0;
        isShownSecond = 0;
        return isStopped;
    }
    int32_t live = nextParticle - oldestParticle;
    if (live < 0)
        live += kParticles;

    if (emissionTimeLeft > 0.0f)
    {
        const float banked = bankedTime + frameTime;
        int32_t count = static_cast<int32_t>(banked * kRate);
        if (count >= kParticles - live)
            count = kParticles - live;
        const float countF = static_cast<float>(count);
        bankedTime = banked - countF * kStep;
        const Vec4 spacing = Scale(emitVelocity, kStep);
        Vec4 back = Scale(spacing, countF);
        for (int32_t n = 0; n < count; ++n)
        {
            back = Sub(back, spacing);
            emitPosition = Add(Scale(emitDrift, kStep), emitPosition);
            Particle& particle = particles[nextParticle];
            particle.position = Add(emitPosition, back);
            particle.angle = RandomUnit() * kTwoPi;
            particle.timeLeft = (RandomUnit() * kLifeSpread + 0.93f) * particleLife;
            ParticleMotion& motion = particleMotions[nextParticle];
            motion.angularSpeed = RandomUnit() * 14.0f - 7.0f;
            motion.velocity = emitVelocity;
            motion.velocity.x = (RandomUnit() * 0.2f - 0.1f) * emitSpeed + motion.velocity.x;
            motion.velocity.y = (RandomUnit() * 0.2f - 0.1f) * emitSpeed + motion.velocity.y;
            motion.velocity.z = (RandomUnit() * 0.2f - 0.1f) * emitSpeed + motion.velocity.z;
            const float reach = maxDistance / Length3(motion.velocity);
            const float over = particle.timeLeft - reach;
            particle.cutLife = over > 0.0f ? over : 0.0f;
            particle.timeLeft = particle.timeLeft - reach >= 0.0f ? reach : particle.timeLeft;
            if (++nextParticle >= kParticles)
                nextParticle = 0;
        }
    }

    int32_t i = oldestParticle;
    for (int32_t n = 0; n < live; ++n)
    {
        Particle& particle = particles[i];
        const ParticleMotion& motion = particleMotions[i];
        particle.timeLeft -= frameTime;
        particle.position = Add(Scale(motion.velocity, frameTime), particle.position);
        particle.angle = motion.angularSpeed * frameTime + particle.angle;
        if (!(particle.timeLeft > 0.0f) && ++oldestParticle >= kParticles)
            oldestParticle = 0;
        i = i + 1 < kParticles ? i + 1 : 0;
    }

    if (oldestParticle != nextParticle && nextParticle > 0)
    {
        const Vec4& first = particles[oldestParticle].position;
        const Vec4& last = particles[nextParticle - 1].position;
        center = Scale(Add(first, last), 0.5f);
        radius = Length3(Sub(last, first)) + 3.0f;
    }
    else
    {
        radius = 0.0f;
    }

    if (lightHandle != -1)
    {
        WorldEnvironment* const environment = world->environment;
        const float pick = RandomUnit();
        const Vec4 colour = Add(Scale(Sub(kFlameColours[1], kFlameColours[0]), pick), kFlameColours[0]);
        float strength = static_cast<float>(live) * 0.02f; // flt_82100640
        if (strength - 1.0f >= 0.0f)
            strength = 1.0f;
        lightPosition = Add(Scale(Sub(center, lightPosition), Frame_ShareOver(0.4f, frameTime)), lightPosition);
        WorldEnvironmentLight& light = environment->lights[environment->lightOfHandle[lightHandle]];
        light.position = lightPosition;
        light.hasChanged = 1;
        light.color = Scale(colour, strength);
        light.hasChanged = 1;
        light.radius = strength * 30.0f; // flt_821024E0
        light.hasChanged = 1;
    }

    emissionTimeLeft -= frameTime;
    if (live == 0 && !(emissionTimeLeft > 0.0f))
    {
        isActive = 0;
        if (lightHandle != -1)
        {
            FxGravityGun_RemoveEntry(world->environment, lightHandle);
            lightHandle = -1;
        }
    }
    flags &= ~4u;
    // The Xbox makes this same copy 128 times over.
    SlotValues& slot = slotValues[index];
    std::memcpy(slot.particles, particles, sizeof(particles));
    slot.oldestParticle = oldestParticle;
    slot.nextParticle = nextParticle;
    return isStopped;
}

// 0x823059F8. Alpha tested over 5/255 and blended through "modulatetexturediffuseandconstant".
void FlameParticlesEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 5.0f / 255.0f; // flt_8210A24C
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 6);
    D3DDevice_SetDestBlendAlpha(device, 1);
    SetSamplerClamp1(device, 0, kSampler0);
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    device->vertexDeclaration = g_positionTextureColourDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(device, g_textureDiffuseConstPixelShader);
    TextureResource_BindToSampler(flameTexture, 0, device);
    DrawContext_SetWorldViewProjection(context, nullptr);
}

// 0x82305B48. A camera-facing quad per particle for the slot, turned by its turn, growing as it ages, and fading
// from white to clear through its colour constant.
void FlameParticlesEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kQuadList = 13;
    constexpr int32_t kQuadVertices = 4;
    constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
    constexpr Vec4 kUp{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // v72
    if (!isActive || !flameTexture)
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    const SlotValues& values = slotValues[slot];
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    device->pixelConstant0[0] = 3.0f;
    device->pixelConstant0[1] = 2.0f;
    device->pixelConstant0[2] = 1.0f;
    device->pixelConstant0[3] = 0.18f; // flt_821080C8
    device->dirtyPixelConstants |= kPixelConstants0To3;
    const Vec4 side = Cross(context->viewDirection, kUp);
    const Vec4 right = Normalise3(side);
    const Vec4 up = Normalise3(Cross(context->viewDirection, side));
    int32_t count = values.nextParticle - values.oldestParticle;
    if (count < 0)
        count += kParticles;
    if (count != 0)
    {
        auto* vertex = static_cast<ColourVertex*>(
            D3DDevice_BeginVertices(device, kQuadList, count * kQuadVertices, sizeof(ColourVertex)));
        if (vertex)
        {
            int32_t i = values.oldestParticle;
            for (int32_t n = 0; n < count; ++n)
            {
                const Particle& particle = values.particles[i];
                const float left = particle.cutLife + particle.timeLeft;
                const float elapsed = (particleLife - left) / particleLife;
                const float size = (lastSize - firstSize) * elapsed * elapsed + firstSize;
                const uint32_t level = TruncateToWord(Clamp01(left * 3.0f - 0.4f) * 255.0f) & 0xFF;
                const uint32_t alpha = TruncateToWord(Clamp01(left * 2.0f) * 255.0f) & 0xFF;
                const uint32_t colour = alpha << 24 | level << 16 | level << 8 | level;
                const Vec4 across = Scale(right, size);
                const Vec4 upward = Scale(up, size);
                float s = 0.0f;
                float c = 0.0f;
                Math_SinCos(particle.angle, &s, &c);
                const Vec4& centre = particle.position;
                const Vec4 corner0 = Add(Scale(across, c), Scale(upward, s));
                const Vec4 corner1 = Add(Scale(across, -s), Scale(upward, c));
                const Vec4 corner2 = Add(Scale(across, -c), Scale(upward, -s));
                const Vec4 corner3 = Add(Scale(across, s), Scale(upward, -c));
                vertex = PutColourVertices(vertex, 1, Add(centre, corner0), 0.0f, 0.0f, colour);
                vertex = PutColourVertices(vertex, 1, Add(centre, corner1), 0.0f, 1.0f, colour);
                vertex = PutColourVertices(vertex, 1, Add(centre, corner2), 1.0f, 1.0f, colour);
                vertex = PutColourVertices(vertex, 1, Add(centre, corner3), 1.0f, 0.0f, colour);
                i = i + 1 < kParticles ? i + 1 : 0;
            }
            device->commandPosition = device->verticesEnd;
        }
    }
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
}

// 0x82306190. Once asked, measures how far particles go: from center along 30 of traceDirection to a hit, else 100.
void FlameParticlesEffect::QueryWorld()
{
    constexpr uint32_t kTraceMask = 12;
    constexpr uint32_t kTraceLayers = 2;
    if (!wantsTrace)
        return;
    WorldQuery* const entry = WorldQueries_ClaimQuery(world->queries);
    entry->collisionLayers = kTraceLayers;
    Vec4 to = Add(Scale(traceDirection, 30.0f), center); // flt_821024E0
    maxDistance = WorldQuery_CastRay(entry, &center, &to, kTraceMask, 0, 0) ? Length3(Sub(center, to)) : 100.0f;
    entry->ignored.end = entry->ignored.data;
    entry->ignored.count = 0;
    entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    wantsTrace = 0;
}

// 0x82305F48. Starts or tops up the emission, adding the light on the first call, and records the values while
// handles are kept.
void FlameParticlesEffect::SetEmission(const Vec4& point, const Vec4& velocity, const Vec4& drift, float startSize,
                                float endSize, float life, float time)
{
    constexpr double kSizeScale = 1.41; // dbl_8210A000
    particleLife = life + 0.3f;               // flt_821003F8
    emissionTimeLeft = emissionTimeLeft - time >= 0.0f ? emissionTimeLeft : time;
    firstSize = static_cast<float>(startSize * kSizeScale);
    lastSize = static_cast<float>(endSize * kSizeScale);
    emitPosition = point;
    emitVelocity = velocity;
    emitDrift = drift;
    emitSpeed = Length3(velocity);
    if (!isActive)
    {
        bankedTime = 0.0f;
        isActive = 1;
    }
    if (lightHandle == -1)
    {
        static const Vec4 kNoLightColour = {0.0f, 0.0f, 0.0f, 0.0f}; // 0x82E2B730, made once from v77
        lightHandle = FxGravityGun_AddEntry(world->environment, &point, &kNoLightColour, 0.1f, 0.1f, 0);
        lightPosition = point;
    }
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    const ScriptHandle* const handle = ScriptHandles_Find(&script->handles, this, 0);
    if (!handle)
        return;
    EmissionEvent event{};
    event.id = handle->id;
    FxRecordValues values{};
    values.vectorCount = 3;
    values.vectors[0] = &point;
    values.vectors[1] = &velocity;
    values.vectors[2] = &drift;
    values.floatCount = 4;
    values.floats[0] = startSize;
    values.floats[1] = endSize;
    values.floats[2] = life;
    values.floats[3] = time;
    LevelScript_PackEffectValues(script, event.values, values);
    script->recorder->RecordEvent(script, kEmissionEvent, &event);
}

namespace
{
constexpr int32_t kChargeUpType = 21;
constexpr int kChargeUpRings = 3;

// x less the whole number fctid gives after taking just under a half: its fraction, as the Xbox works it out.
float WrapUnit(float x)
{
    constexpr double kJustUnderHalf = 0.49999999; // dbl_82109918
    return x - static_cast<float>(std::nearbyint(static_cast<double>(x) - kJustUnderHalf));
}

// A camera-facing quad about centre: -across - up, -across + up, across + up, across - up.
ColourVertex* PutQuad(ColourVertex* vertex, const Vec4& centre, const Vec4& across, const Vec4& up, uint32_t colour)
{
    const Vec4 left = Sub(centre, across);
    const Vec4 right = Add(centre, across);
    vertex = PutColourVertices(vertex, 1, Sub(left, up), 0.0f, 0.0f, colour);
    vertex = PutColourVertices(vertex, 1, Add(left, up), 0.0f, 1.0f, colour);
    vertex = PutColourVertices(vertex, 1, Add(right, up), 1.0f, 1.0f, colour);
    return PutColourVertices(vertex, 1, Sub(right, up), 1.0f, 0.0f, colour);
}
} // namespace

// 0x82301548. The Xbox gets both textures whether or not their names are found.
ChargeUpEffect::ChargeUpEffect(GameWorld* world, Entity* target, float scale)
    : LinkedWorldObject(world, kChargeUpType), followedEntity(target), effectScale(scale), ringPhase(0.0f), fadeLevel(0.0f), sparkPhase(0.0f),
      isStopped(0)
{
    constexpr float kTwoPi = 6.2831855f; // flt_8210987C
    AssetId texture = 0;
    NamedAssets_Find("chargeupring", &texture);
    ringTexture = static_cast<TextureAsset*>(Asset_Get(&texture, 0));
    NamedAssets_Find("chargeupparticle", &texture);
    sparkTexture = static_cast<TextureAsset*>(Asset_Get(&texture, 0));
    for (Spark& spark : sparks)
    {
        spark.angle = RandomUnit() * kTwoPi;
        spark.lift = RandomUnit() - 0.5f;
        spark.phase = RandomUnit();
    }
    center = target->position;
    radius = scale;
    drawDistance = 150.0f; // flt_82107E08
    FxRecordValues values{};
    values.objectCount = 1;
    values.objects[0] = target;
    values.floatCount = 1;
    values.floats[0] = scale;
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x82301790
ChargeUpEffect::~ChargeUpEffect()
{
    WorldObjectHolder* const objects = world->objectHolder;
    if (ringTexture)
        WorldObjectHolder_HoldAsset(objects, ringTexture);
    if (sparkTexture)
        WorldObjectHolder_HoldAsset(objects, sparkTexture);
}

// 0x82301808. Follows the entity and turns both phases; done once faded out after the entity goes.
int32_t ChargeUpEffect::Update(float frameTime, int32_t index)
{
    if (followedEntity)
        center = followedEntity->position;
    ringPhase = ringPhase - frameTime * 0.9f; // flt_820FF150
    if (ringPhase < 0.0f)
        ringPhase = 1.0f;
    sparkPhase = sparkPhase - frameTime * 1.7f; // flt_820FEFE4
    if (sparkPhase < 0.0f)
        sparkPhase = 1.0f;
    int32_t done = 0;
    if (isStopped)
    {
        fadeLevel = fadeLevel - frameTime * 1.1f; // flt_820FEC78
        done = !(fadeLevel > 0.0f);
    }
    else
    {
        const float fade = frameTime * 1.1f + fadeLevel;
        fadeLevel = fade - 1.0f >= 0.0f ? 1.0f : fade;
    }
    slotValues[index] = Values{ringPhase, fadeLevel, sparkPhase};
    return done;
}

// 0x823018E8. Alpha tested over 1/255 and blended through "modulatetexturediffuse" with the vertex colour.
void ChargeUpEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    D3DDevice* const device = message->drawContext->device;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 1.0f / 255.0f; // flt_82109874
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 7);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetSamplerClamp1(device, 0, kSampler0);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    uint32_t& fetch3 = device->fetchConstants[0][3];
    fetch3 = (fetch3 & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    device->vertexDeclaration = g_positionTextureColourDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);
}

// 0x82301A78. Three rings spreading out from the entity a third of a phase apart, fading as they grow, then the sparks
// round it, each on its own phase, coming in and rising.
void ChargeUpEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kQuadList = 13;
    constexpr int32_t kQuadVertices = 4;
    constexpr uint32_t kRingBlend = 0x50000000;
    constexpr uint32_t kSparkBlend = 0xFF000000;
    constexpr float kRingSpacing = 0x1.55553ep-2f; // flt_8210A2E8, just under a third
    constexpr Vec4 kUp{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // v72
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    DrawContext_SetWorldViewProjection(context, nullptr);
    const Values& values = slotValues[slot];
    const Vec4 right = Normalise3(Cross(kUp, context->viewDirection));
    const Vec4 forward = Cross(right, context->viewDirection);
    const float ringAlpha = static_cast<float>(TruncateToWord(values.fadeLevel * 90.0f) & 0xFF); // flt_821080C0
    D3DDevice_SetBlendFactor(device, kRingBlend);
    TextureResource_BindToSampler(ringTexture, 0, device);
    if (auto* vertex = static_cast<ColourVertex*>(
            D3DDevice_BeginVertices(device, kQuadList, kChargeUpRings * kQuadVertices, sizeof(ColourVertex))))
    {
        for (int i = 0; i < kChargeUpRings; ++i)
        {
            const float phase = WrapUnit(static_cast<float>(i) * kRingSpacing + values.ringPhase);
            const float fade = Math_Remap(phase, 0.8f, 1.0f, 1.0f, 0.0f);
            const float size = phase * effectScale;
            const uint32_t alpha = TruncateToWord(ringAlpha * fade) & 0xFF;
            vertex = PutQuad(vertex, center, Scale(right, size), Scale(forward, size), alpha << 24 | 0x009090FF);
        }
        device->commandPosition = device->verticesEnd;
    }
    D3DDevice_SetBlendFactor(device, kSparkBlend);
    TextureResource_BindToSampler(sparkTexture, 0, device);
    auto* vertex = static_cast<ColourVertex*>(
        D3DDevice_BeginVertices(device, kQuadList, kSparks * kQuadVertices, sizeof(ColourVertex)));
    if (!vertex)
        return;
    const float sparkSize = effectScale * 0.02f; // flt_82100640
    const Vec4 across = Scale(right, sparkSize);
    const Vec4 up = Scale(forward, sparkSize);
    for (const Spark& spark : sparks)
    {
        Vec4 position = center;
        float s = 0.0f;
        float c = 0.0f;
        Math_SinCos(spark.angle, &s, &c);
        const float phase = WrapUnit(spark.phase + values.sparkPhase);
        const float fade = Math_Remap(phase, 0.8f, 1.0f, 1.0f, 0.0f) * values.fadeLevel;
        const float reach = phase * effectScale;
        const uint32_t alpha = TruncateToWord(fade * 220.0f) & 0xFF; // flt_8210A2C8
        position.x = reach * s + position.x;
        position.z = reach * c + position.z;
        position.y = Math_PolynomialSin(spark.lift) * effectScale * 0.3f + position.y;
        vertex = PutQuad(vertex, position, across, up, alpha << 24 | 0x00FFFF60);
    }
    device->commandPosition = device->verticesEnd;
}

// 0x82301FA0. Fades out once its entity is removed, which it then lets go.
void ChargeUpEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type == kObjMsgSceneAvatarRemoved && static_cast<const WorldMessageObject*>(base)->object == followedEntity)
    {
        followedEntity = nullptr;
        isStopped = 1;
    }
}

namespace
{
constexpr int32_t kWindSuckType = 16;

// The colour write mask, with each render target's taken only while the device's renderTarget is set.
void SetColourWriteMask(D3DDevice* device, uint32_t mask)
{
    constexpr uint64_t kColourWriteDirty = 1ull << 37;
    device->colourWriteMask = mask;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? mask : 0u);
    device->dirtyStates |= kColourWriteDirty;
}
} // namespace

// 0x82314F50. The streaks start at random angles and phases; the outer funnels are wider, longer and slower.
WindFunnelEffect::WindFunnelEffect(GameWorld* world, const Vec4* centre, const Vec4* direction, float length,
                             float startRadius, float endRadius)
    : LinkedWorldObject(world, kWindSuckType), axis(*direction), funnelLength(length), nearRadius(startRadius), stopMode(0), blowsOut(0),
      fade(0.0f), fadeOutTime(0.0f)
{
    constexpr float kTwoPi = 6.2831855f; // flt_8210987C
    AssetId texture = 0;
    NamedAssets_Find("windsucktexture", &texture);
    streakTexture = static_cast<TextureAsset*>(Asset_Get(&texture, 0));
    center = *centre;
    radius = length + endRadius;
    const float reach = 1.0f / (length + 30.0f); // flt_821024E0
    for (int i = 0; i < kFunnels; ++i)
    {
        Funnel& funnel = funnels[i];
        for (Streak& streak : funnel.streaks)
        {
            const float angle = RandomUnit() * kTwoPi;
            Math_SinCos(angle - 0.5f, &streak.firstSine, &streak.firstCosine);
            Math_SinCos(angle + 0.5f, &streak.secondSine, &streak.secondCosine);
            streak.wideningShare = RandomUnit() * 0.5f + 0.5f;
            streak.phase = RandomUnit();
            const uint32_t grey = static_cast<uint32_t>(static_cast<int32_t>(RandomUnit() * 125.0f + 130.0f)) & 0xFF;
            streak.colour = grey << 16 | grey << 8 | grey;
        }
        const float at = static_cast<float>(i);
        funnel.streakLength = Math_Remap(at, 0.0f, 3.0f, 0.2f, 0.3f);
        funnel.phaseSpeed = Math_Remap(at, 0.0f, 3.0f, reach * 125.0f, reach * 23.0f); // flt_82DA288C, flt_82DA2888
        funnel.radiusScale = Math_Remap(at, 0.0f, 3.0f, 0.5f, 1.0f);
    }
    widening = std::sqrt(endRadius / startRadius - 1.0f);
    GameWorld* const owner = world ? world : (g_currentWorldSlot ? g_currentWorldSlot->world : nullptr);
    FxRecordValues values{};
    values.vectorCount = 2;
    values.vectors[0] = centre;
    values.vectors[1] = direction;
    values.floatCount = 3;
    values.floats[0] = length;
    values.floats[1] = startRadius;
    values.floats[2] = endRadius;
    LevelScript_AddWorldEffect(owner ? &owner->level->script : nullptr, this, values);
}

// 0x823152F8
WindFunnelEffect::~WindFunnelEffect()
{
    if (streakTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, streakTexture);
}

// 0x82315350. Keeps the streaks' phases for the slot, then runs them on and the fade; done once ended or faded out.
int32_t WindFunnelEffect::Update(float frameTime, int32_t index)
{
    Values& values = slotValues[index];
    for (int i = 0; i < kFunnels; ++i)
    {
        Funnel& funnel = funnels[i];
        const float step = funnel.phaseSpeed * frameTime;
        for (int k = 0; k < kStreaks; ++k)
        {
            float& phase = funnel.streaks[k].phase;
            values.streakPhases[i][k] = phase;
            if (blowsOut)
            {
                phase += step;
                if (phase > 1.0f)
                    phase -= 1.0f;
            }
            else
            {
                phase -= step;
                if (!(phase >= 0.0f))
                    phase += 1.0f;
            }
        }
    }
    if (stopMode == 2)
    {
        fade = 0.0f;
        values.fade = 0.0f;
        return 1;
    }
    if (stopMode == 1)
    {
        fade -= frameTime;
        values.fade = fade;
        return fade <= 0.0f ? 1 : 0;
    }
    if (fadeOutTime > 0.0f)
    {
        fade = fade - 1.0f / fadeOutTime * frameTime;
        fade = fade >= 0.0f ? fade : 0.0f;
    }
    else
    {
        fade = frameTime + fade;
        fade = fade - 1.0f >= 0.0f ? 1.0f : fade;
    }
    values.fade = fade;
    return 0;
}

// 0x82315488. Alpha tested over 1/255 and blended through "modulatedxt1asalpha" with the vertex colour.
void WindFunnelEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    D3DDevice* const device = message->drawContext->device;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 1.0f / 255.0f; // flt_82109874
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetSamplerClamp1(device, 0, kSampler0);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    uint32_t& fetch3 = device->fetchConstants[0][3];
    fetch3 = (fetch3 & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    device->vertexDeclaration = g_positionTextureColourDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(device, g_dxt1AsAlphaPixelShader);
}

// 0x82315610. Without alpha writes, each funnel scaled by its start radius and the length, turned to the axis and
// moved to center; each streak a quad from its phase to 0.2 on, widening and fading along.
void WindFunnelEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kQuadList = 13;
    constexpr int32_t kQuadVertices = 4;
    constexpr float kStreakLength = 0.2f; // flt_82100488
    constexpr float kAlpha = 70.0f;       // flt_821089D4
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetColourWriteMask(device, 7);
    TextureResource_BindToSampler(streakTexture, 0, device);
    float angles[3] = {0.0f, 0.0f, 0.0f};
    Vector3_ToPitchYaw(&angles[0], &angles[1], axis);
    const Matrix44 rotation = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles)));
    const Values& values = slotValues[slot];
    for (int i = 0; i < kFunnels; ++i)
    {
        const Funnel& funnel = funnels[i];
        const float radius = funnel.radiusScale * nearRadius;
        Matrix44 transform = Matrix44_Multiply(Matrix44_Scaling(radius, radius, funnelLength), rotation);
        transform.r[3] = Vec4{center.x, center.y, center.z, 1.0f};
        DrawContext_SetWorldViewProjection(context, &transform);
        auto* vertex = static_cast<ColourVertex*>(
            D3DDevice_BeginVertices(device, kQuadList, kStreaks * kQuadVertices, sizeof(ColourVertex)));
        if (!vertex)
            continue;
        for (int k = 0; k < kStreaks; ++k)
        {
            const Streak& streak = funnel.streaks[k];
            const float phase = values.streakPhases[i][k];
            const float nearReach = widening * phase;
            const float farReach = (funnel.streakLength + phase) * widening;
            const float nearScale = streak.wideningShare * nearReach * nearReach + 1.0f;
            const float farScale = streak.wideningShare * farReach * farReach + 1.0f;
            const uint32_t alpha = TruncateToWord((1.0f - phase) * values.fade * kAlpha) & 0xFF;
            const uint32_t colour = alpha << 24 | streak.colour;
            const float farPhase = phase + kStreakLength;
            vertex = PutColourVertices(vertex, 1, Vec4{streak.firstSine * nearScale, streak.firstCosine * nearScale, phase, 0.0f},
                                       0.0f, 0.0f, colour);
            vertex = PutColourVertices(vertex, 1, Vec4{streak.secondSine * nearScale, streak.secondCosine * nearScale, phase, 0.0f},
                                       1.0f, 0.0f, colour);
            vertex = PutColourVertices(vertex, 1, Vec4{streak.secondSine * farScale, streak.secondCosine * farScale, farPhase, 0.0f},
                                       1.0f, 1.0f, colour);
            vertex = PutColourVertices(vertex, 1, Vec4{streak.firstSine * farScale, streak.firstCosine * farScale, farPhase, 0.0f},
                                       0.0f, 1.0f, colour);
        }
        device->commandPosition = device->verticesEnd;
    }
    device->rasterMode = (device->rasterMode & ~7u) | 2u;
    device->dirtyStates |= 0x40;
    SetColourWriteMask(device, 15);
}

namespace
{
constexpr int32_t kZapperType = 19;

// p through all four of m's rows, as the Xbox's three multiply-adds give it.
Vec4 TransformPoint(const Matrix44& m, const Vec4& p)
{
    return Vec4{m.r[0].x * p.x + (m.r[1].x * p.y + (m.r[2].x * p.z + m.r[3].x)),
                m.r[0].y * p.x + (m.r[1].y * p.y + (m.r[2].y * p.z + m.r[3].y)),
                m.r[0].z * p.x + (m.r[1].z * p.y + (m.r[2].z * p.z + m.r[3].z)),
                m.r[0].w * p.x + (m.r[1].w * p.y + (m.r[2].w * p.z + m.r[3].w))};
}
} // namespace

// 0x82316C18
ZapperEffect::ZapperEffect(GameWorld* world, Entity* from, Entity* to)
    : LinkedWorldObject(world, kZapperType), fromEntity(from), toEntity(to), boltCount(0), fade(1.0f), isStopped(0)
{
    AssetId texture = 0;
    boltTexture = NamedAssets_Find("electricbolt", &texture) ? static_cast<TextureAsset*>(Asset_Get(&texture, 0))
                                                        : nullptr;
    const auto* const model = reinterpret_cast<const ModelInstance*>(from->model);
    const ModelEffectDesc* point = nullptr;
    for (int i = 0; i < kBolts; ++i)
    {
        point = ModelInstance_FindNamedPoint(model, world, "zapper", &from->transform, &bolts[i].points[0], nullptr, point);
        if (!point)
            break;
        ++boltCount;
    }
    center = TransformPoint(from->transform, from->sphereCentre);
    radius = from->modelScale * from->sphereRadius * from->scaleZ;
    drawDistance = 300.0f; // flt_820FF2DC
    Update(0.0f, world->bufferIndex);
    FxRecordValues values{};
    values.objectCount = 2;
    values.objects[0] = from;
    values.objects[1] = to;
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x82316E40
ZapperEffect::~ZapperEffect()
{
    if (boltTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, boltTexture);
}

// 0x82316E98. Aims at the middle of the target's box and, on a moving frame, steps each bolt to it with jitter that
// peaks mid-way, and rolls the texture scroll; done once its source goes or it has faded.
int32_t ZapperEffect::Update(float frameTime, int32_t index)
{
    constexpr float kStep = 1.0f / 11.0f;   // flt_82109F3C
    constexpr float kJitter = 1.0f / 12.0f; // flt_82109F40
    if (!fromEntity)
        return 1;
    if (toEntity)
    {
        const Vec4 centre = Add(Scale(Sub(toEntity->localBoxMax, toEntity->localBoxMin), 0.5f), toEntity->localBoxMin);
        targetCentre = TransformPoint(toEntity->transform, centre);
    }
    Values& values = slotValues[index];
    if (frameTime > 0.0f)
    {
        for (int32_t i = 0; i < boltCount; ++i)
        {
            Vec4* const points = bolts[i].points;
            const Vec4 step = Scale(Sub(targetCentre, points[0]), kStep);
            for (int k = 1; k < kBoltPoints; ++k)
            {
                Vec4& p = points[k];
                p = Add(Scale(step, static_cast<float>(k)), points[0]);
                const int fromEnd = kBoltPoints - k;
                const float reach = static_cast<float>(k < fromEnd ? k : fromEnd) * kJitter;
                p.x = (reach + reach) * RandomUnit() + p.x - reach;
                p.y = (reach + reach) * RandomUnit() + p.y - reach;
                p.z = (reach + reach) * RandomUnit() + p.z - reach;
            }
        }
        values.textureScroll = RandomUnit();
    }
    else
    {
        values.textureScroll = 0.0f;
    }
    if (isStopped)
    {
        fade = fade - frameTime * 2.0f; // flt_820FF0B0
        if (!(fade > 0.0f))
            return 1;
    }
    std::memcpy(values.bolts, bolts, sizeof(bolts));
    values.fade = fade;
    return 0;
}

// 0x82317178. Alpha tested over 5/255 and blended through "modulatetexturediffuse" with the vertex colour.
void ZapperEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 5.0f / 255.0f; // flt_8210A24C
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 7);
    uint32_t& fetch = device->fetchConstants[0][0];
    fetch &= ~0x1C00u;
    device->dirtyFetchConstants |= kSampler0;
    fetch &= ~0xE000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    device->vertexDeclaration = g_positionTextureColourDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);
    TextureResource_BindToSampler(boltTexture, 0, device);
    DrawContext_SetWorldViewProjection(context, nullptr);
}

// 0x823172C0. A strip per bolt, each point pushed both ways across the view by 0.15 of the fade, with the texture
// scrolled back by the slot's textureScroll.
void ZapperEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kTriangleStrip = 6;
    constexpr uint32_t kBlendFactor = 0xD2000000;
    constexpr uint32_t kColour = 0xB4B0B0FF;
    constexpr float kWidth = 0.15f;              // flt_821003D8
    constexpr float kTextureStep = 0.6666667f;   // flt_821098A4
    if (!boltTexture || !fromEntity)
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendFactor(device, kBlendFactor);
    const Vec4 view = context->viewDirection;
    const Values& values = slotValues[slot];
    for (int32_t i = 0; i < boltCount; ++i)
    {
        auto* vertex = static_cast<ColourVertex*>(
            D3DDevice_BeginVertices(device, kTriangleStrip, kBoltPoints * 2, sizeof(ColourVertex)));
        if (!vertex)
            continue;
        const Vec4* const points = values.bolts[i].points;
        for (int k = 0; k < kBoltPoints; ++k)
        {
            const int from = k == kBoltPoints - 1 ? kBoltPoints - 2 : k;
            const Vec4 side = Normalise3(Cross(view, Sub(points[from + 1], points[from])));
            const Vec4 across = Scale(side, values.fade * kWidth);
            const float u = static_cast<float>(k) * kTextureStep - values.textureScroll;
            vertex = PutColourVertices(vertex, 1, Sub(points[k], across), u, 0.0f, kColour);
            vertex = PutColourVertices(vertex, 1, Add(points[k], across), u, 1.0f, kColour);
        }
        device->commandPosition = device->verticesEnd;
    }
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
}

// 0x82317530. Lets go of either entity once it's removed, and fades once its source is told to stop.
void ZapperEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type == kObjMsgSceneAvatarRemoved)
    {
        const auto* const object = static_cast<const WorldMessageObject*>(base)->object;
        if (object == fromEntity)
            fromEntity = nullptr;
        if (object == toEntity)
            toEntity = nullptr;
    }
    else if (base->type == kObjMsgEffectStopZapper && static_cast<const WorldMessageObject*>(base)->object == fromEntity)
    {
        isStopped = 1;
    }
}

namespace
{
constexpr int32_t kPollenType = 12;
} // namespace

// 0x8230E488. The particles start anywhere in the box, each heading off at up to 0.4 of the speed on each axis.
PollenEffect::PollenEffect(GameWorld* world, const AssetId* texture, int32_t count, float size, float unk,
                             float alpha, float speed, int32_t mode)
    : LinkedWorldObject(world, kPollenType), particleCount(count), boxSize(size * 2.0f), pointSize(unk), opacity(alpha), driftSpeed(speed),
      blendMode(mode), unk6C(0)
{
    constexpr float kSpread = 0.8f; // flt_82108A34
    constexpr float kHalfSpread = 0.4f; // flt_82100528
    pollenTexture = static_cast<TextureAsset*>(Asset_Get(texture, 0));
    particles = static_cast<Particle*>(Mem_Alloc(static_cast<uint32_t>(particleCount) * sizeof(Particle)));
    for (int32_t i = 0; i < particleCount; ++i)
    {
        Particle& particle = particles[i];
        const float z = RandomUnit();
        const float y = RandomUnit();
        const float x = RandomUnit();
        particle.position = Vec4{x, y, z, 0.0f};
        const float vz = RandomUnit() * kSpread - kHalfSpread;
        const float vy = RandomUnit() * kSpread - kHalfSpread;
        const float vx = RandomUnit() * kSpread - kHalfSpread;
        particle.velocity = Scale(Vec4{vx, vy, vz, 0.0f}, driftSpeed / boxSize);
    }
    flags |= 3;
}

// 0x8230E748
PollenEffect::~PollenEffect()
{
    if (pollenTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, pollenTexture);
    if (particles)
        Mem_Free(particles);
}

// 0x8230E7B0. Keeps the slot's frame time and whether to hold off drawing; never done.
int32_t PollenEffect::Update(float frameTime, int32_t index)
{
    slotValues[index].isHidden = world->objectHolder->hidesAmbientEffects;
    slotValues[index].frameTime = frameTime;
    return 0;
}

// 0x8230E7E0. Moves each particle on by the slot's frame time, then gives every one the same random kick and caps its
// speed at 1.5 times driftSpeed.
void PollenEffect::PrepareDraw(const RenderFrameMessage*, int32_t slot)
{
    constexpr float kMaxSpeed = 1.5f; // flt_821080B4
    const float x = RandomUnit() * 2.0f - 1.0f;
    const float y = RandomUnit() * 2.0f - 1.0f;
    const float z = RandomUnit() * 2.0f - 1.0f;
    const float speed = driftSpeed / boxSize;
    const float maxSpeed = speed * kMaxSpeed;
    const Vec4 kick = Scale(Vec4{x, y, z, 0.0f}, speed);
    const float frameTime = slotValues[slot].frameTime;
    for (int32_t i = 0; i < particleCount; ++i)
    {
        Particle& particle = particles[i];
        particle.position = Add(Scale(particle.velocity, frameTime), particle.position);
        particle.velocity = Add(Scale(kick, frameTime), particle.velocity);
        const float length = Length3(particle.velocity);
        if (length > maxSpeed)
            particle.velocity = Scale(particle.velocity, maxSpeed / length);
    }
}

// 0x8230E9C8. Alpha tested over 1/255 through "pointspritepollen", with PostProcess_GetViewportDepth's texture on sampler 1.
void PollenEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint64_t kSampler1 = 1ull << 30;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 1.0f / 255.0f; // flt_82109874
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    SetSamplerClamp1(device, 0, kSampler0);
    uint32_t& fetch1 = device->fetchConstants[1][0];
    fetch1 = (fetch1 & ~0x1C00u) | (1u << 11);
    device->dirtyFetchConstants |= kSampler1;
    fetch1 = (fetch1 & ~0xE000u) | (1u << 14);
    device->dirtyFetchConstants |= kSampler1;
    fetch1 = (fetch1 & ~0x70000u) | (1u << 17);
    device->dirtyFetchConstants |= kSampler1;
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    uint32_t& fetch3 = device->fetchConstants[0][3];
    fetch3 = (fetch3 & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetVertexShader(device, g_pollenVertexShader);
    device->vertexDeclaration = g_positionDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(device, g_pollenPixelShader);
    D3DDevice_SetTexture(device, 1, PostProcess_GetViewportDepth(), kSampler1);
    DrawContext_SetWorldViewProjection(context, nullptr);
}

// 0x8230EBA8. Unless held off, the view's z column and the box round the camera go in constants; then for each screen
// tile the particles are drawn as points with the tile's offset.
void PollenEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kPointList = 1;
    constexpr uint64_t kVertexConstants4To7 = 1ull << 62;
    constexpr uint64_t kVertexConstants8To11 = 1ull << 61;
    constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
    constexpr float kHalf = 0.5f;           // flt_82000B88
    constexpr float kThreeQuarters = 0.75f; // flt_8210045C
    constexpr float kPointSizeScale = 100.0f;     // flt_82000AD8
    if (slotValues[slot].isHidden != 0)
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    const Matrix44 view = context->view;
    device->vertexConstant4[0] = view.r[0].z;
    device->vertexConstant4[1] = view.r[1].z;
    device->vertexConstant4[2] = view.r[2].z;
    device->vertexConstant4[3] = view.r[3].z;
    device->dirtyVertexConstants |= kVertexConstants4To7;

    // The box's middle is half its side along the view from the eye.
    const float half = boxSize * kHalf;
    const Vec4 sides{boxSize, boxSize, boxSize, 0.0f};
    const Vec4 centre = Add(Scale(context->viewDirection, half), context->eye);
    const Vec4 corner = Add(Scale(sides, -0.5f), centre); // flt_82107D4C
    device->vertexConstant5[0] = corner.x;
    device->vertexConstant5[1] = corner.y;
    device->vertexConstant5[2] = corner.z;
    device->vertexConstant5[3] = corner.w;
    device->dirtyVertexConstants |= kVertexConstants4To7;
    const Vec4 scaled = Scale(centre, 1.0f / boxSize);
    device->vertexConstant6[0] = scaled.x;
    device->vertexConstant6[1] = scaled.y;
    device->vertexConstant6[2] = scaled.z;
    device->vertexConstant6[3] = pointSize * kPointSizeScale * Layout_PixelsPerUnit();
    device->dirtyVertexConstants |= kVertexConstants4To7;
    device->vertexConstant7[0] = sides.x;
    device->vertexConstant7[1] = sides.y;
    device->vertexConstant7[2] = sides.z;
    device->vertexConstant7[3] = sides.w;
    device->dirtyVertexConstants |= kVertexConstants4To7;
    const float threeQuarters = boxSize * kThreeQuarters;
    const float range = threeQuarters - boxSize * kHalf;
    device->vertexConstant8[0] = 1.0f / range;
    device->vertexConstant8[1] = threeQuarters / range;
    device->vertexConstant8[2] = 0.0f;
    device->vertexConstant8[3] = 0.0f;
    device->dirtyVertexConstants |= kVertexConstants8To11;
    device->pixelConstant0[0] = 1.0f;
    device->pixelConstant0[1] = 1.0f;
    device->pixelConstant0[2] = 1.0f;
    device->pixelConstant0[3] = opacity;
    device->dirtyPixelConstants |= kPixelConstants0To3;
    const Matrix44 projection = context->projection;
    device->pixelConstant1[0] = projection.r[2].z;
    device->pixelConstant1[1] = -projection.r[3].z;
    device->pixelConstant1[2] = -projection.r[2].w;
    device->pixelConstant1[3] = projection.r[3].w;
    device->dirtyPixelConstants |= kPixelConstants0To3;

    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    if (blendMode == 0)
    {
        D3DDevice_SetBlendOpAlpha(device, 4);
        D3DDevice_SetSrcBlendAlpha(device, 1);
    }
    else if (blendMode == 1)
    {
        D3DDevice_SetBlendOpAlpha(device, 0);
        D3DDevice_SetSrcBlendAlpha(device, 6);
    }
    else
    {
        D3DDevice_SetBlendOpAlpha(device, 0);
        D3DDevice_SetSrcBlendAlpha(device, 1);
    }
    D3DDevice_SetDestBlendAlpha(device, 1);
    TextureResource_BindToSampler(pollenTexture, 0, device);
    D3DViewport viewport;
    D3DDevice_GetViewport(device, &viewport);
    for (uint32_t tile = 0; tile < Display_GetTileCount(); ++tile)
    {
        // The Xbox adds the tile's top; here pixel positions are the whole screen's already.
        const float left = static_cast<float>(-static_cast<int32_t>(viewport.x));
        const float top = static_cast<float>(-static_cast<int32_t>(viewport.y));
        D3DDevice_SetCommandBufferPredication(device, 3u << (tile * 2), 0);
        device->pixelConstant2[0] = left;
        device->pixelConstant2[1] = top;
        device->pixelConstant2[2] = 0.0f;
        device->pixelConstant2[3] = 0.0f;
        device->dirtyPixelConstants |= kPixelConstants0To3;
        auto* vertex = static_cast<float*>(
            D3DDevice_BeginVertices(device, kPointList, static_cast<uint32_t>(particleCount), sizeof(float) * 3));
        if (!vertex)
            continue;
        for (int32_t i = 0; i < particleCount; ++i)
        {
            const Vec4& place = particles[i].position;
            vertex[0] = place.x;
            vertex[1] = place.y;
            vertex[2] = place.z;
            vertex += 3;
        }
        device->commandPosition = device->verticesEnd;
    }
    D3DDevice_SetCommandBufferPredication(device, 0, 0);
    D3DDevice_SetStreamSource(device, 0, nullptr, 0, 0, 1);
}

namespace
{
constexpr int32_t kButterflyBucket = 6;
constexpr float kButterflyLeaveTime = 15.0f; // flt_82103878

enum : int32_t
{
    kButterfliesWaiting = 0,
    kButterfliesComing = 1,
    kButterfliesFlying = 2,
    kButterfliesGone = 3,
};

// Every butterfly turns to climb, and they leave.
void SendButterfliesAway(ButterfliesEffect* effect)
{
    for (int32_t i = 0; i < effect->butterflyCount; ++i)
        effect->butterflies[i].targetPitch = -1.0f; // flt_820FF2E8
    effect->destinationTimeLeft = kButterflyLeaveTime;
    effect->state = kButterfliesGone;
}
} // namespace

// 0x82499948. The first butterfly is put at the origin; the wait is anywhere from the least to the most.
ButterfliesEffect::ButterfliesEffect(GameWorld* world, const AssetId* texture, int32_t count, float size,
                             float minWait, float maxWait)
    : LinkedWorldObject(world, kButterflyBucket), butterflyCount(count), butterflyScale(size * 0.1f), state(kButterfliesWaiting),
      waitMin(minWait), waitMax(maxWait)
{
    wingTexture = static_cast<TextureAsset*>(Asset_Get(texture, 0));
    butterflies = static_cast<Particle*>(Mem_Alloc(static_cast<uint32_t>(count) * 3 * sizeof(Particle)));
    slotButterflies[0] = butterflies + count;
    slotButterflies[1] = butterflies + count * 2;
    waitTimeLeft = (maxWait - minWait) * RandomUnit() + minWait;
    butterflies[0].position = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    drawDistance = size * 50.0f; // flt_8210387C
}

// 0x82499A68 is the deleting form: the destructor and Mem_Free.
// 0x82499AC0
ButterfliesEffect::~ButterfliesEffect()
{
    if (wingTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, wingTexture);
    if (butterflies)
        Mem_Free(butterflies);
}

// 0x822049A0. Beats the wings, flies a second's three units along its heading, and turns toward the heading it wants.
void ButterfliesEffect_StepButterfly(ButterfliesEffect::Particle* particle, float frameTime)
{
    constexpr float kBeatRate = 6.0f; // flt_82108A18
    constexpr float kSpeed = 3.0f;    // flt_8210219C
    particle->wingPhase = frameTime * kBeatRate + particle->wingPhase;
    if (particle->wingPhase > 1.0f)
        particle->wingPhase -= 1.0f;
    const Vec4 heading =
        Vector3_MoveAlongAngles(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, particle->pitch, particle->yaw, 1.0f);
    particle->position = Add(Scale(heading, frameTime * kSpeed), particle->position);
    particle->pitch = Angle_EaseToward(particle->pitch, particle->targetPitch, 0.0f, 5.0f, 4.0f, frameTime);
    particle->yaw = Angle_EaseToward(particle->yaw, particle->targetYaw, 0.0f, 5.0f, 2.0f, frameTime);
}

// 0x8249A428. Puts every butterfly within two units of start, half that up and down, heading for destination.
void ButterfliesEffect_PlaceButterflies(ButterfliesEffect* effect, const Vec4& start)
{
    float pitch;
    float yaw;
    Vector3_ToPitchYaw(&pitch, &yaw, Sub(effect->destination, start));
    for (int32_t i = 0; i < effect->butterflyCount; ++i)
    {
        ButterfliesEffect::Particle& particle = effect->butterflies[i];
        particle.position = start;
        particle.position.x = RandomUnit() * 4.0f + particle.position.x - 2.0f;
        particle.position.y = RandomUnit() * 2.0f + particle.position.y - 1.0f;
        particle.position.z = RandomUnit() * 4.0f + particle.position.z - 2.0f;
        particle.pitch = pitch;
        particle.yaw = yaw;
        particle.roll = 0.0f;
        particle.targetPitch = particle.pitch;
        particle.targetYaw = particle.yaw;
        particle.targetRoll = particle.roll;
        particle.headingTimeLeft = RandomUnit() * 3.0f + 1.0f;
        particle.wingPhase = RandomUnit();
    }
}

// 0x8249A648. Fifteen units ahead of the camera, moved up to five either way across.
void ButterfliesEffect_PickPointAhead(Vec4* point)
{
    constexpr float kAhead = 15.0f;  // flt_82103878
    constexpr float kSpread = 10.0f; // flt_821089C0
    const Vec4 eye = g_currentCamera ? g_currentCamera->position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    *point = Add(Scale(g_cameraForward, kAhead), eye);
    point->x = RandomUnit() * kSpread + point->x - 5.0f;
    point->z = RandomUnit() * kSpread + point->z - 5.0f;
}

// 0x8225A048. Drops the point from ten above it to the box's floor onto what it hits; without the box it's zeroed.
bool WorldBounds_DropPointToGround(const WorldBounds* box, Vec4* point)
{
    constexpr uint32_t kTraceMask = 12;
    constexpr uint32_t kTraceLayers = 2;
    if (!box->isSet)
    {
        *point = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        return false;
    }
    const Vec4 from{point->x, point->y + 10.0f, point->z, 0.0f};
    Vec4 to{point->x, box->lowCorner.y, point->z, 0.0f};
    WorldQuery* const entry = WorldQueries_ClaimQuery(box->world->queries);
    entry->collisionLayers = kTraceLayers;
    bool hit = false;
    if (WorldQuery_CastRay(entry, &from, &to, kTraceMask, 0, 0))
    {
        hit = true;
        *point = to;
    }
    entry->ignored.end = entry->ignored.data;
    entry->ignored.count = 0;
    entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    return hit;
}

// 0x82236A90. Waits, then brings them in from behind the camera; they fly to a few points ahead of it and then climb
// away. Their bounds come from the first one before the step and all of them after.
int32_t ButterfliesEffect::Update(float frameTime, int32_t index)
{
    constexpr float kHidden = -1000000.0f; // flt_82109984
    constexpr float kBehind = -20.0f;      // g_particleFastFallSpeed
    Vec4 low = butterflies[0].position;
    Vec4 high = low;
    const auto widen = [&](const Vec4& v) {
        low = Vec4{std::fmin(low.x, v.x), std::fmin(low.y, v.y), std::fmin(low.z, v.z), std::fmin(low.w, v.w)};
        high = Vec4{std::fmax(high.x, v.x), std::fmax(high.y, v.y), std::fmax(high.z, v.z), std::fmax(high.w, v.w)};
    };
    switch (state)
    {
    case kButterfliesWaiting:
        waitTimeLeft -= frameTime;
        if (!(waitTimeLeft >= 0.0f))
        {
            ButterfliesEffect_PickPointAhead(&destination);
            state = kButterfliesComing;
        }
        butterflies[0].position.y = kHidden;
        break;
    case kButterfliesComing:
    {
        const Vec4 eye = g_currentCamera ? g_currentCamera->position : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        destination.y += 2.0f;
        Vec4 start = Add(Scale(g_cameraForward, kBehind), eye);
        const float first = RandomUnit();
        const float second = RandomUnit();
        start.z = second * 10.0f + start.z - 5.0f;
        start.y = start.y + 5.0f;
        start.x = first * 10.0f + start.x - 5.0f;
        ButterfliesEffect_PlaceButterflies(this, start);
        destinationTimeLeft = kButterflyLeaveTime;
        state = kButterfliesFlying;
        destinationsLeft = static_cast<int32_t>(RandomUnit() * 3.0f + 4.0f);
        break;
    }
    case kButterfliesFlying:
        for (int32_t i = 0; i < butterflyCount; ++i)
        {
            Particle& particle = butterflies[i];
            ButterfliesEffect_StepButterfly(&particle, frameTime);
            particle.headingTimeLeft -= frameTime;
            if (!(particle.headingTimeLeft > 0.0f))
            {
                float pitch;
                float yaw;
                Vector3_ToPitchYaw(&pitch, &yaw, Sub(destination, particle.position));
                const float first = RandomUnit();
                const float second = RandomUnit();
                particle.targetRoll = 0.0f;
                particle.targetYaw = first * 0.8f + yaw - 0.4f;      // flt_82108A34, flt_82100528
                particle.targetPitch = second * 0.4f + pitch - 0.2f; // flt_82100488
                particle.headingTimeLeft = RandomUnit() * 0.79999995f + 0.5f; // flt_82109B54
            }
            widen(particle.position);
        }
        destinationTimeLeft -= frameTime;
        if (!(destinationTimeLeft > 0.0f))
        {
            if (--destinationsLeft != 0)
            {
                ButterfliesEffect_PickPointAhead(&destination);
                destinationTimeLeft = RandomUnit() * 5.0f + 5.0f;
            }
            else
            {
                SendButterfliesAway(this);
            }
        }
        break;
    case kButterfliesGone:
        for (int32_t i = 0; i < butterflyCount; ++i)
        {
            ButterfliesEffect_StepButterfly(&butterflies[i], frameTime);
            widen(butterflies[i].position);
        }
        // The Xbox only starts waiting again when isShown's address is null, so it never does.
        destinationTimeLeft -= frameTime;
        break;
    default:
        break;
    }
    center = Scale(Add(low, high), 0.5f);
    radius = Length3(Sub(low, high)) * 0.6f; // flt_82102F50
    isDrawn[index] = world->objectHolder->hidesAmbientEffects == 0 && state > kButterfliesComing ? 1 : 0;
    std::memcpy(slotButterflies[index], butterflies, static_cast<size_t>(butterflyCount) * sizeof(Particle));
    return 0;
}

// 0x82499B28. Alpha tested over 128/255 through the "butterfly" vertex shader and "texture".
void ButterfliesEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    D3DDevice* const device = message->drawContext->device;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 0.50196081f; // flt_820FE47C
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 1);
    D3DDevice_SetDestBlendAlpha(device, 1);
    D3DDevice_SetBlendOpAlpha(device, 4);
    SetSamplerClamp1(device, 0, kSampler0);
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    uint32_t& fetch3 = device->fetchConstants[0][3];
    fetch3 = (fetch3 & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetVertexShader(device, g_butterflyVertexShader);
    device->vertexDeclaration = g_positionTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(device, g_texturePixelShader);
    TextureResource_BindToSampler(wingTexture, 0, device);
}

// 0x82499C58. Each butterfly is a two-winged strip scaled by butterflyScale, turned by its angles and bobbing with its
// wing beat; vertex constant 4 holds the beat's sine and cosine for the shader to fold the wings.
void ButterfliesEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kTriangleStrip = 6;
    constexpr uint64_t kVertexConstants4To7 = 1ull << 62;
    constexpr float kBob = 0.2f;         // flt_82100488
    constexpr float kFold = 2.8274333f;  // flt_8210A31C
    // unk_821020C0: position, then texture coordinates.
    static constexpr float kWings[6][5] = {
        {-1.0f, 1.0f, 0.5f, 0.0f, 0.0f}, {-1.0f, 1.0f, -0.5f, 0.0f, 1.0f}, {0.0f, 0.0f, 0.5f, 0.5f, 0.0f},
        {0.0f, 0.0f, -0.5f, 0.5f, 1.0f}, {1.0f, 1.0f, 0.5f, 1.0f, 0.0f},   {1.0f, 1.0f, -0.5f, 1.0f, 1.0f},
    };
    if (!isDrawn[slot])
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    D3DDevice_SetSrcBlend(device, 1);
    D3DDevice_SetDestBlend(device, 0);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    const Particle* const particles = slotButterflies[slot];
    for (int32_t i = 0; i < butterflyCount; ++i)
    {
        const Particle& particle = particles[i];
        const float angles[3] = {particle.pitch, particle.yaw, particle.roll};
        Matrix44 m = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles)));
        for (int row = 0; row < 3; ++row)
            m.r[row] = Scale(m.r[row], butterflyScale);
        m.r[3] = Vec4{particle.position.x, particle.position.y, particle.position.z, 1.0f};
        float beat = particle.wingPhase;
        if (beat > 0.5f)
            beat = 1.0f - beat;
        m.r[3].y = (0.5f - beat) * kBob + m.r[3].y;
        float fold[4] = {0.0f, 0.0f, 1.0f, 1.0f}; // unk_82168960
        Math_SinCos(beat * kFold, &fold[0], &fold[1]);
        DrawContext_SetWorldViewProjection(context, &m);
        device->vertexConstant4[0] = fold[0];
        device->vertexConstant4[1] = fold[1];
        device->vertexConstant4[2] = fold[2];
        device->vertexConstant4[3] = fold[3];
        device->dirtyVertexConstants |= kVertexConstants4To7;
        D3DDevice_DrawVerticesUP(device, kTriangleStrip, 6, kWings, sizeof(kWings[0]));
    }
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    device->rasterMode = (device->rasterMode & ~7u) | 2u;
    device->dirtyStates |= 0x40;
}

// 0x8225A160. Settles the point they're coming to onto the ground; while flying about, onto the ground or the water
// above it and two up, and with no ground under it they leave.
void ButterfliesEffect::QueryWorld()
{
    constexpr float kRewait = 10.0f; // flt_821089C0
    if (state == kButterfliesComing)
    {
        if (!WorldBounds_DropPointToGround(&world->bounds, &destination))
        {
            state = kButterfliesWaiting;
            waitTimeLeft = kRewait;
        }
    }
    else if (state == kButterfliesFlying)
    {
        if (WorldBounds_DropPointToGround(&world->bounds, &destination))
        {
            float height;
            if (world->water && LevelWater_GetHeight(world->water, &destination.x, &height, nullptr, 0))
                destination.y = destination.y - height >= 0.0f ? destination.y : height;
            destination.y += 2.0f;
        }
        else
        {
            SendButterfliesAway(this);
        }
    }
}

namespace
{
constexpr int32_t kTubeBucket = 1;
constexpr int kTubeCorners = 8;
constexpr int kTubeJoints = 4;

// Vertex declaration 25's layout.
struct TubeVertex
{
    float position[3];
    float normal[3];
    float uv[2];
};

void PutTubeVertex(TubeVertex* vertex, const Vec4& position, const Vec4& normal, float u, float v)
{
    vertex->position[0] = position.x;
    vertex->position[1] = position.y;
    vertex->position[2] = position.z;
    vertex->normal[0] = normal.x;
    vertex->normal[1] = normal.y;
    vertex->normal[2] = normal.z;
    vertex->uv[0] = u;
    vertex->uv[1] = v;
}
} // namespace

// 0x82315F50. The ring sits a radius below the centre line; the corners' normals keep the w Mem_Alloc gave them.
TightropeEffect::TightropeEffect(GameWorld* world, const AssetId* texture, const Vec4& from, const Vec4& to)
    : LinkedWorldObject(world, kTubeBucket), ropeStart(from), ropeEnd(to), wantsKick(0), isSwayRising(0), swayLevel(0.0f), sway(0.0f),
      bendError(0.0f), isStopped(0)
{
    constexpr Vec4 kUp{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w}; // v72
    constexpr float kRadius = 0.1f;               // flt_820FF3BC
    constexpr float kTwoPi = 6.2831855f;          // flt_8210987C
    constexpr float kTextureRepeat = 1.5915494f;  // flt_8210A224
    constexpr float kThird = 0.33333334f;         // flt_821098C4
    ropeTexture = static_cast<TextureAsset*>(Asset_Get(texture, 0));
    const Vec4 direction = Vec3_Normalize(Sub(to, from));
    const Vec4 side = Vec3_Normalize(Cross(kUp, direction));
    const Vec4 sideStep = Scale(side, kRadius);
    const Vec4 upStep = Scale(Cross(direction, side), kRadius);
    for (int i = 0; i < kTubeCorners; ++i)
    {
        float s = 0.0f;
        float c = 0.0f;
        Math_SinCos(static_cast<float>(i) * kTwoPi * 0.125f, &s, &c);
        const Vec4 corner = Add(Scale(sideStep, -s), Scale(upStep, c));
        const Vec4 normal = Vec3_Normalize(corner);
        ringCorners[i].offset = Sub(corner, upStep);
        ringCorners[i].normal.x = normal.x;
        ringCorners[i].normal.y = normal.y;
        ringCorners[i].normal.z = normal.z;
    }
    for (int i = 0; i < kTubeJoints; ++i)
        joints[i] = Joint{static_cast<float>(i) * kThird, 0.0f};
    std::memset(jointVelocities, 0, sizeof(jointVelocities));
    const Vec4 span = Sub(from, to);
    const float length = std::sqrt(span.x * span.x + span.y * span.y + span.z * span.z);
    ropeLength = length;
    textureRepeat = length * 2.0f * kTextureRepeat;
    radius = length * 0.5f;
    flags |= 2;
    center = Scale(Add(from, to), 0.5f);
}

// 0x823162E0
TightropeEffect::~TightropeEffect()
{
    if (ropeTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, ropeTexture);
}

// 0x821EF5A0. Eases swayLevel and the middle joints, then keeps the joints for the slot; done once isStopped is set.
int32_t TightropeEffect::Update(float frameTime, int32_t index)
{
    constexpr float kThird = 0.33333334f; // flt_821098C4
    if (!(frameTime <= 0.0f))
    {
        float level = 0.0f;
        if (!(bendError <= 0.2f))
            level = frameTime * 3.0f + swayLevel;
        else
            level = swayLevel + frameTime * (isSwayRising ? 0.9f : -0.1f);
        const float floor = level >= 0.0f ? level : 0.0f;
        swayLevel = floor - 1.0f >= 0.0f ? 1.0f : floor;
        sway = Math_PolynomialSin(world->clock.time * 5.0f) * swayLevel;
        if (wantsKick)
        {
            for (int k = 1; k < kTubeJoints - 1; ++k)
                jointVelocities[k] = ropeLength * -0.05f;
            wantsKick = 0;
        }
        else
        {
            for (int k = 1; k < kTubeJoints - 1; ++k)
            {
                Joint& joint = joints[k];
                jointVelocities[k] = jointVelocities[k] - joint.height * frameTime * 15.0f;
                joint.height = jointVelocities[k] * frameTime + joint.height;
                jointVelocities[k] *= Frame_KeepOver(0.97f, frameTime);
                const float target = static_cast<float>(k) * kThird;
                const float step = (target - joint.along) * frameTime * 0.4f;
                float move = target - joint.along;
                if (move - -step < 0.0f)
                    move = -step;
                if (move - step >= 0.0f)
                    move = step;
                joint.along = move + joint.along;
            }
        }
    }
    std::memcpy(slotJoints[index], joints, sizeof(joints));
    return isStopped;
}

// 0x82316338. Lit through "positiontexturelit" and "modulatetexturediffuse", with the view's light in vertex
// constants 4 to 6.
void TightropeEffect::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint64_t kVertexConstants4To7 = 1ull << 62;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 0);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    uint32_t& fetch = device->fetchConstants[0][0];
    fetch &= ~0x1C00u;
    device->dirtyFetchConstants |= kSampler0;
    fetch &= ~0xE000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    uint32_t& fetch3 = device->fetchConstants[0][3];
    fetch3 = (fetch3 & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetVertexShader(device, g_positionTextureLitVertexShader);
    device->vertexDeclaration = g_positionNormalTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);
    const Vec4& light = context->lightDirection;
    device->vertexConstant4[0] = -light.x;
    device->vertexConstant4[1] = -light.y;
    device->vertexConstant4[2] = -light.z;
    device->vertexConstant4[3] = -light.w;
    device->dirtyVertexConstants |= kVertexConstants4To7;
    const Vec4& colour = context->lightColour;
    device->vertexConstant5[0] = colour.x;
    device->vertexConstant5[1] = colour.y;
    device->vertexConstant5[2] = colour.z;
    device->vertexConstant5[3] = colour.w;
    device->dirtyVertexConstants |= kVertexConstants4To7;
    const Vec4& ambient = context->ambientColour;
    device->vertexConstant6[0] = ambient.x;
    device->vertexConstant6[1] = ambient.y;
    device->vertexConstant6[2] = ambient.z;
    device->vertexConstant6[3] = ambient.w;
    device->dirtyVertexConstants |= kVertexConstants4To7;
}

// 0x82316528. Three strips between the slot's joints, each round the ring and back to its first corner.
void TightropeEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kTriangleStrip = 6;
    constexpr uint32_t kStripVertices = (kTubeCorners + 1) * 2;
    constexpr float kCornerU = 0.25f; // flt_82108AAC
    constexpr float kClosingU = 2.0f; // flt_820FF0B0
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    DrawContext_SetWorldViewProjection(context, nullptr);
    TextureResource_BindToSampler(ropeTexture, 0, device);
    const Vec4 span = Sub(ropeEnd, ropeStart);
    const Joint* const joints = slotJoints[slot];
    auto* vertex = static_cast<TubeVertex*>(
        D3DDevice_BeginVertices(device, kTriangleStrip, kStripVertices * (kTubeJoints - 1), sizeof(TubeVertex)));
    if (!vertex)
        return;
    for (int k = 0; k < kTubeJoints - 1; ++k)
    {
        const Joint& joint = joints[k];
        const Joint& next = joints[k + 1];
        Vec4 start = Add(Scale(span, joint.along), ropeStart);
        Vec4 end = Add(Scale(span, next.along), ropeStart);
        const float startV = textureRepeat * joint.along;
        const float endV = next.along * textureRepeat;
        start.y = joint.height + start.y;
        end.y = next.height + end.y;
        for (int i = 0; i < kTubeCorners; ++i)
        {
            const float u = static_cast<float>(i) * kCornerU;
            PutTubeVertex(vertex++, Add(start, ringCorners[i].offset), ringCorners[i].normal, u, startV);
            PutTubeVertex(vertex++, Add(end, ringCorners[i].offset), ringCorners[i].normal, u, endV);
        }
        PutTubeVertex(vertex++, Add(start, ringCorners[0].offset), ringCorners[0].normal, kClosingU, startV);
        PutTubeVertex(vertex++, Add(end, ringCorners[0].offset), ringCorners[0].normal, kClosingU, endV);
    }
    device->commandPosition = device->verticesEnd;
}

namespace
{
constexpr int32_t kRegionType = 10;
constexpr uint32_t kRegionStrip = 6;   // D3DPT_TRIANGLESTRIP
constexpr int kRegionSegments = 32;    // round a cylinder
constexpr float kRegionTwoPi = 6.28318548f; // flt_8210987C
constexpr float kRegionSegmentTurn = 0.03125f; // flt_8210980C
constexpr float kRegionWallTexture = 0.2f;     // flt_82100488, wall texture repeats per unit of height
constexpr float kRegionRimStep = 0.25f;        // flt_82108AAC

// The walls' vertices, with two texture coordinates; the rim's, with one.
struct RegionWallVertex
{
    float x, y, z;
    float u0, v0;
    float u1, v1;
};
struct RegionRimVertex
{
    float x, y, z;
    float u, v;
};

float RegionAngle(int32_t i)
{
    return static_cast<float>(i) * kRegionTwoPi * kRegionSegmentTurn;
}
} // namespace

// 0x8230AF18. The Xbox stores a constant register to center; it's taken to be zero, like the base's.
RegionWalls::RegionWalls(GameWorld* world, const AssetId* texture, float depth, int32_t kind,
                             const Vec4& colour, const Vec4& rimColour)
    : LinkedWorldObject(world, kRegionType)
{
    depthBelowBase = depth;
    shapeKind = kind;
    cylinderRadius = 0.0f;
    cornerCount = 0;
    wallHeight = 0.0f;
    alpha = 0.0f;
    isStopped = 0;
    flickeredAlpha = 0.0f;
    for (float& scroll : textureScrolls)
        scroll = 0.0f;
    wallColour = colour;
    topRimColour = rimColour;
    wallTexture = static_cast<TextureAsset*>(Asset_Get(texture, 0));
    AssetId radial = 0;
    NamedAssets_Find("selectradial", &radial);
    rimTexture = static_cast<TextureAsset*>(Asset_Get(&radial, 0));
    center = {};
    rotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    drawsInFirstSlot = 0;
    drawsInSecondSlot = 0;
    radius = 0.0f;
    flags |= 2;
    FxRecordValues values{};
    values.vectorCount = 2;
    values.vectors[0] = &colour;
    values.vectors[1] = &rimColour;
    values.assetCount = 1;
    values.assets[0] = texture;
    values.floatCount = 1;
    values.floats[0] = depth;
    values.wordCount = 1;
    values.words[0] = static_cast<uint32_t>(kind);
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x8230B0F0
RegionWalls::~RegionWalls()
{
    if (wallTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, wallTexture);
    if (rimTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, rimTexture);
}

// 0x821B6460. On a moving frame scrolls the textures and flickers the alpha; done once isStopped is set.
int32_t RegionWalls::Update(float frameTime, int32_t index)
{
    if (frameTime > 0.0f)
    {
        if (textureScrolls[0] > 1.0f)
            textureScrolls[0] -= 1.0f;
        if (textureScrolls[1] < 0.0f)
            textureScrolls[1] += 1.0f;
        if (textureScrolls[2] > 1.0f)
            textureScrolls[2] -= 1.0f;
        if (textureScrolls[3] > 0.0f)
            textureScrolls[3] -= 1.0f;
        textureScrolls[0] = frameTime * 0.2f + textureScrolls[0];   // flt_82100488
        textureScrolls[1] = textureScrolls[1] - frameTime * 0.181f; // flt_82109B5C
        textureScrolls[2] = frameTime * 0.15f + textureScrolls[2];  // flt_821003D8
        textureScrolls[3] = frameTime * 0.031f + textureScrolls[3]; // flt_82109B60
        flickeredAlpha = (RandomUnit() * 0.20000005f + 0.9f) * alpha; // flt_82109B64, flt_820FF150
    }
    Values& values = slotValues[index];
    values.position = center;
    values.rotation = rotation;
    values.drawsInSlot[0] = drawsInFirstSlot;
    values.drawsInSlot[1] = drawsInSecondSlot;
    values.cylinderRadius = cylinderRadius;
    values.wallHeight = wallHeight;
    values.flickeredAlpha = flickeredAlpha;
    for (int i = 0; i < 4; ++i)
        values.textureScrolls[i] = textureScrolls[i];
    values.boxYaw = boxYaw;
    values.boxSize = boxSize;
    return isStopped;
}

// 0x8230B160. Sets the shape's object matrix and the blend and sampler states, then draws twice, with the
// cull mode at 6 and then 2. drawsInSlot is read for the message's viewport.
void RegionWalls::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint64_t kSampler1 = 1ull << 30;
    const Values& values = slotValues[slot];
    if (!values.drawsInSlot[message->viewport])
        return;
    if (shapeKind == 0 && values.cylinderRadius <= 0.0f)
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    if (shapeKind == 0)
    {
        Matrix44 world = Matrix44_RotationQuaternion(values.rotation);
        world.r[3] = Vec4{values.position.x, values.position.y, values.position.z, 1.0f};
        DrawContext_SetWorldViewProjection(context, &world);
    }
    else if (shapeKind == 1)
    {
        // The rotation axis is a constant register, taken to be +y for the box's yaw.
        float s;
        float c;
        Math_SinCos(values.boxYaw * 0.5f, &s, &c);
        Matrix44 world = Matrix44_Multiply(Matrix44_Scaling(values.boxSize.x, values.boxSize.y, values.boxSize.z),
                                           Matrix44_RotationQuaternion(Vec4{0.0f, s, 0.0f, c}));
        world.r[3] = Vec4{values.position.x, values.position.y, values.position.z, 1.0f};
        DrawContext_SetWorldViewProjection(context, &world);
    }
    else if (shapeKind == 2)
    {
        DrawContext_SetWorldViewProjection(context, nullptr);
    }
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 7);
    device->alphaTest &= ~8u;
    device->dirtyStates |= 0x40200;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    uint32_t& fetch0 = device->fetchConstants[0][0];
    fetch0 &= ~0x1C00u;
    device->dirtyFetchConstants |= kSampler0;
    fetch0 &= ~0xE000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    uint32_t& fetch0Word3 = device->fetchConstants[0][3];
    fetch0Word3 = (fetch0Word3 & ~0x01800000u) | 0x00800000u;
    device->dirtyFetchConstants |= kSampler0;
    SetSamplerClamp1(device, 1, kSampler1);
    uint32_t& fetch1 = device->fetchConstants[1][0];
    fetch1 = (fetch1 & ~0x70000u) | (1u << 17);
    device->dirtyFetchConstants |= kSampler1;
    D3DDevice_SetTexture(device, 1, PostProcess_GetViewportDepth(), kSampler1);
    device->rasterMode = (device->rasterMode & ~7u) | 6;
    device->dirtyStates |= 0x40;
    RegionWalls_DrawWallsAndRim(this, context, slot);
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    RegionWalls_DrawWallsAndRim(this, context, slot);
}

// 0x8230B6F0. The walls in "lightringtexture" with the walls' colour, then the rim per screen tile in
// "regionborder" from below the base to 0.12 under the top, then the last 0.12 in "lightringtop".
void RegionWalls_DrawWallsAndRim(const RegionWalls* effect, DrawContext* context, int32_t slot)
{
    constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
    constexpr float kRimHeight = 0.12f;      // flt_82108AB8
    constexpr float kMinAcross = 0.1f;       // flt_820FF3BC
    constexpr float kLeanScale = -0.002f;    // flt_8210A2D8
    constexpr float kRimFade = 140.0f;       // flt_8210A2CC
    D3DDevice* const device = context->device;
    const RegionWalls::Values& values = effect->slotValues[slot];
    D3DDevice_SetBlendFactor(device, 0x0AFFFFFF);
    device->vertexDeclaration = g_positionTextureX2Decl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureX2VertexShader);
    D3DDevice_SetPixelShader(device, g_lightRingTexturePixelShader);
    TextureResource_BindToSampler(effect->wallTexture, 0, device);
    device->pixelConstant0[0] = effect->wallColour.x;
    device->pixelConstant0[1] = effect->wallColour.y;
    device->pixelConstant0[2] = effect->wallColour.z;
    device->pixelConstant0[3] = values.flickeredAlpha;
    device->dirtyPixelConstants |= kPixelConstants0To3;
    RegionWalls_DrawWalls(effect, device, slot);

    D3DDevice_SetBlendFactor(device, 0xFFFFFFFF);
    device->vertexDeclaration = g_positionTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureAndDepthVertexShader);
    D3DDevice_SetPixelShader(device, g_regionBorderPixelShader);
    TextureResource_BindToSampler(effect->rimTexture, 0, device);
    const Matrix44 projection = context->projection;
    device->pixelConstant1[0] = projection.r[2].z;
    device->pixelConstant1[1] = -projection.r[3].z;
    device->pixelConstant1[2] = -projection.r[2].w;
    device->pixelConstant1[3] = projection.r[3].w;
    device->dirtyPixelConstants |= kPixelConstants0To3;
    const Vec4 view = context->viewDirection;
    const float across = 1.0f - view.y * view.y;
    const float denominator = kMinAcross - across >= 0.0f ? kMinAcross : across;
    device->pixelConstant2[0] = view.y / denominator * kLeanScale;
    device->pixelConstant2[1] = kRimFade;
    device->pixelConstant2[2] = 0.0f;
    device->pixelConstant2[3] = 1.0f;
    device->dirtyPixelConstants |= kPixelConstants0To3;
    device->pixelConstant0[0] = effect->topRimColour.x;
    device->pixelConstant0[1] = effect->topRimColour.y;
    device->pixelConstant0[2] = effect->topRimColour.z;
    device->pixelConstant0[3] = effect->topRimColour.w;
    device->dirtyPixelConstants |= kPixelConstants0To3;
    const float rimBottom = values.wallHeight - kRimHeight;
    D3DViewport viewport;
    D3DDevice_GetViewport(device, &viewport);
    const float left = static_cast<float>(-static_cast<int32_t>(viewport.x));
    for (int32_t i = 0; i < static_cast<int32_t>(Display_GetTileCount()); ++i)
    {
        // The Xbox adds the tile's top; here pixel positions are the whole screen's already.
        const float top = static_cast<float>(-static_cast<int32_t>(viewport.y));
        D3DDevice_SetCommandBufferPredication(device, 3u << (2 * i), 0);
        device->pixelConstant3[0] = left;
        device->pixelConstant3[1] = top;
        device->pixelConstant3[2] = 0.0f;
        device->pixelConstant3[3] = 0.0f;
        device->dirtyPixelConstants |= kPixelConstants0To3;
        RegionWalls_DrawRimBand(effect, device, slot, -effect->depthBelowBase, rimBottom);
    }
    D3DDevice_SetCommandBufferPredication(device, 0, 0);
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_lightRingTopPixelShader);
    RegionWalls_DrawRimBand(effect, device, slot, rimBottom, values.wallHeight);
}

// 0x8230BA60. The walls as one strip: the first texture scrolls by textureScrolls[0] and the second by [1], their v
// reaching a fifth of the walls' height. A box's are in unit space for its matrix.
void RegionWalls_DrawWalls(const RegionWalls* effect, D3DDevice* device, int32_t slot)
{
    const RegionWalls::Values& values = effect->slotValues[slot];
    RegionWallVertex* vertex = nullptr;
    if (effect->shapeKind == 0)
    {
        vertex = static_cast<RegionWallVertex*>(
            D3DDevice_BeginVertices(device, kRegionStrip, (kRegionSegments + 1) * 2, sizeof(RegionWallVertex)));
        if (!vertex)
            return;
        const float radius = values.cylinderRadius;
        const float reach = (values.wallHeight + effect->depthBelowBase) * kRegionWallTexture;
        for (int32_t i = 0; i <= kRegionSegments; ++i)
        {
            float s;
            float c;
            Math_SinCos(RegionAngle(i), &s, &c);
            const float u = static_cast<float>(i * 2);
            *vertex++ = {c * radius, -effect->depthBelowBase, s * radius, u, values.textureScrolls[0], u, values.textureScrolls[1]};
            *vertex++ = {c * radius, values.wallHeight, s * radius, u, reach + values.textureScrolls[0], u, reach + values.textureScrolls[1]};
        }
    }
    else if (effect->shapeKind == 1)
    {
        constexpr int kBoxVertices = 10;
        vertex = static_cast<RegionWallVertex*>(
            D3DDevice_BeginVertices(device, kRegionStrip, kBoxVertices, sizeof(RegionWallVertex)));
        if (!vertex)
            return;
        const float reach = (values.boxSize.y + effect->depthBelowBase) * kRegionWallTexture;
        for (int32_t i = 0; i < kBoxVertices; ++i)
        {
            const bool bottom = (i & 1) != 0;
            const float u = static_cast<float>(i * 4);
            const float v = bottom ? 0.0f : reach;
            *vertex++ = {(i & 4) ? -1.0f : 1.0f, bottom ? 0.0f : 1.0f, (i >= 2 && i <= 5) ? -1.0f : 1.0f,
                         u, v + values.textureScrolls[0], u, v + values.textureScrolls[1]};
        }
    }
    else if (effect->shapeKind == 2)
    {
        if (effect->cornerCount <= 0)
            return;
        vertex = static_cast<RegionWallVertex*>(D3DDevice_BeginVertices(
            device, kRegionStrip, static_cast<uint32_t>((effect->cornerCount + 1) * 2), sizeof(RegionWallVertex)));
        if (!vertex)
            return;
        const float reach = (values.wallHeight + effect->depthBelowBase) * kRegionWallTexture;
        for (int32_t i = 0; i < effect->cornerCount + 1; ++i)
        {
            const Vec4& corner = effect->polygonCorners[i == effect->cornerCount ? 0 : i];
            const float u = static_cast<float>(i * 2);
            *vertex++ = {corner.x, values.wallHeight + corner.y, corner.z, u, reach + values.textureScrolls[0], u,
                         reach + values.textureScrolls[1]};
            *vertex++ = {corner.x, corner.y - effect->depthBelowBase, corner.z, u, values.textureScrolls[0], u, values.textureScrolls[1]};
        }
    }
    else
    {
        return;
    }
    device->commandPosition = device->verticesEnd;
}

// 0x8230BE50. A band of the rim from bottom to top as one strip, scrolled by textureScrolls[2] and [3]. A box's band
// heights are divided by its height, for its matrix.
void RegionWalls_DrawRimBand(const RegionWalls* effect, D3DDevice* device, int32_t slot, float bottom,
                                       float top)
{
    const RegionWalls::Values& values = effect->slotValues[slot];
    RegionRimVertex* vertex = nullptr;
    if (effect->shapeKind == 0)
    {
        vertex = static_cast<RegionRimVertex*>(
            D3DDevice_BeginVertices(device, kRegionStrip, (kRegionSegments + 1) * 2, sizeof(RegionRimVertex)));
        if (!vertex)
            return;
        const float radius = values.cylinderRadius;
        for (int32_t i = 0; i <= kRegionSegments; ++i)
        {
            float s;
            float c;
            Math_SinCos(RegionAngle(i), &s, &c);
            const float u = values.textureScrolls[2] + static_cast<float>(i) * kRegionRimStep;
            *vertex++ = {c * radius, bottom, s * radius, u, values.textureScrolls[3]};
            *vertex++ = {c * radius, top, s * radius, u, values.textureScrolls[3]};
        }
    }
    else if (effect->shapeKind == 1)
    {
        // The Xbox also takes each step's sine and cosine here, unused.
        constexpr int kBoxVertices = 10;
        vertex = static_cast<RegionRimVertex*>(
            D3DDevice_BeginVertices(device, kRegionStrip, kBoxVertices, sizeof(RegionRimVertex)));
        if (!vertex)
            return;
        const float scale = 1.0f / values.boxSize.y;
        const float low = scale * bottom;
        const float high = scale * top;
        for (int32_t i = 0; i < kBoxVertices; ++i)
        {
            *vertex++ = {(i & 4) ? -1.0f : 1.0f, (i & 1) ? low : high, (i >= 2 && i <= 5) ? -1.0f : 1.0f,
                         static_cast<float>(i * 2) * kRegionRimStep + values.textureScrolls[2], values.textureScrolls[3]};
        }
    }
    else if (effect->shapeKind == 2)
    {
        if (effect->cornerCount <= 0)
            return;
        vertex = static_cast<RegionRimVertex*>(D3DDevice_BeginVertices(
            device, kRegionStrip, static_cast<uint32_t>((effect->cornerCount + 1) * 2), sizeof(RegionRimVertex)));
        if (!vertex)
            return;
        for (int32_t i = 0; i < effect->cornerCount + 1; ++i)
        {
            const Vec4& corner = effect->polygonCorners[i == effect->cornerCount ? 0 : i];
            const float u = values.textureScrolls[2] + static_cast<float>(i) * kRegionRimStep;
            *vertex++ = {corner.x, corner.y + top, corner.z, u, values.textureScrolls[3]};
            *vertex++ = {corner.x, corner.y + bottom, corner.z, u, values.textureScrolls[3]};
        }
    }
    else
    {
        return;
    }
    device->commandPosition = device->verticesEnd;
}

namespace
{
constexpr float kRegionAlpha = 0.65f;
constexpr int kMaxRegionCorners = 64;

// Kinds 0 to 2 are the shape's: cylinder, box and polygon.
RegionWalls* CreateRegionTexture(GameWorld* world, const AssetId* asset, int32_t kind, const Vec4& wallColour,
                                   const Vec4& rimColour)
{
    return new RegionWalls(world, asset, 0.0f, kind, wallColour, rimColour);
}

void ShowRegionTexture(RegionWalls* effect)
{
    effect->alpha = kRegionAlpha;
    effect->drawsInFirstSlot = 1;
    effect->drawsInSecondSlot = 1;
}
} // namespace

// 0x8230C1D8
void RegionWalls_SetBox(RegionWalls* effect, const Vec4& centre, const Vec4& halfSize, float yaw)
{
    const float height = halfSize.y * 2.0f;
    effect->wallHeight = height;
    effect->boxYaw = yaw;
    effect->boxSize = Vec4{halfSize.x, height, halfSize.z, 0.0f};
    effect->center = Vec4{centre.x, centre.y - halfSize.y, centre.z, 0.0f};
    const Vec4& size = effect->boxSize;
    effect->radius = std::sqrt(size.x * size.x + size.y * size.y + size.z * size.z);
}

// 0x823AC840. A cylinder's height is its 0x34, else its 0x30, else its radius.
RegionWalls* RegionWalls_CreateCylinder(GameWorld* world, const LevelShape* region, const AssetId* asset,
                                            const Vec4& wallColour, const Vec4& rimColour)
{
    RegionWalls* const effect = CreateRegionTexture(world, asset, 0, wallColour, rimColour);
    if (!effect)
        return nullptr;
    const float radius = region->extents[2];
    float height = region->extents[1];
    if (height == 0.0f)
    {
        height = region->extents[0];
        if (height == 0.0f)
            height = radius;
    }
    effect->wallHeight = height;
    effect->radius = height + radius;
    effect->cylinderRadius = radius;
    effect->center = region->center;
    ShowRegionTexture(effect);
    return effect;
}

// 0x823AC938
RegionWalls* RegionWalls_CreateBox(GameWorld* world, const LevelShape* region,
                                                     const AssetId* asset, const Vec4& wallColour, const Vec4& rimColour)
{
    RegionWalls* const effect = CreateRegionTexture(world, asset, 1, wallColour, rimColour);
    if (!effect)
        return nullptr;
    const Vec4 halfSize{region->extents[0], region->extents[1], region->extents[2], 0.0f};
    RegionWalls_SetBox(effect, region->center, halfSize, region->extents[3]);
    ShowRegionTexture(effect);
    return effect;
}

// 0x823ACA20. Takes up to 64 corners, then hands the effect to the running script's handle for it.
RegionWalls* RegionWalls_CreatePolygon(GameWorld* world, const LevelShape* region,
                                                     const AssetId* asset, const Vec4& wallColour, const Vec4& rimColour)
{
    RegionWalls* const effect = CreateRegionTexture(world, asset, 2, wallColour, rimColour);
    if (!effect)
        return nullptr;
    Vec4 corners[kMaxRegionCorners];
    int32_t count = 0;
    for (const LevelShapeVertex* corner = InlineArray_Begin<LevelShapeVertex>(region->polygon);
         corner < InlineArray_End<LevelShapeVertex>(region->polygon) && count < kMaxRegionCorners; ++corner)
        corners[count++] = Vec4{corner->x, region->lowestY, corner->z, 0.0f};
    const float radius = region->boundingRadius;
    const float height = region->highestY - region->lowestY;
    std::memcpy(effect->polygonCorners, corners, count * sizeof(Vec4));
    effect->radius = radius + height;
    effect->cylinderRadius = radius;
    effect->wallHeight = height;
    effect->cornerCount = count;
    effect->center = region->center;
    ShowRegionTexture(effect);
    LevelScript* const script = Level_CurrentScript();
    if (script && script->isRecording && !script->isReplay)
    {
        if (ScriptHandle* const handle = ScriptHandles_Find(&script->handles, effect, 0))
            LevelScript_RecordRegionWalls(script, handle);
    }
    return effect;
}

// 0x82543450. Light blue at 0.3 with full white for the second colour.
RegionWalls* RegionWalls_CreateForShape(GameWorld* world, LevelShape* region)
{
    AssetId asset = 0;
    NamedAssets_Find("regiontexture", &asset);
    if (!asset)
        return nullptr;
    const Vec4 colour{0.3f, 0.3f, 1.0f, 1.0f};
    const Vec4 colour2{1.0f, 1.0f, 1.0f, 1.0f};
    if (region->type == kLevelShapeCylinder)
        return RegionWalls_CreateCylinder(world, region, &asset, colour, colour2);
    if (region->type == kLevelShapeBox)
        return RegionWalls_CreateBox(world, region, &asset, colour, colour2);
    return RegionWalls_CreatePolygon(world, region, &asset, colour, colour2);
}

ParticleVertex g_unitQuadVertices[4] = { // 0x82D9AF00
    {-0.5f, -0.5f, 0.0f, 0.0f, 1.0f, 0xFFFFFFFFu, 0xFFFFFFFFu},
    {0.5f, -0.5f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu, 0xFFFFFFFFu},
    {0.5f, 0.5f, 0.0f, 1.0f, 0.0f, 0xFFFFFFFFu, 0xFFFFFFFFu},
    {-0.5f, 0.5f, 0.0f, 0.0f, 0.0f, 0xFFFFFFFFu, 0xFFFFFFFFu},
};

namespace
{
constexpr uint32_t kQuadList = 13;
constexpr uint64_t kVertexConstants0To3 = 1ull << 63;
constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
constexpr uint64_t kPixelConstants4To7 = 1ull << 62;
constexpr float kMinSideLength = 0.001f; // flt_820FEFEC

void SetPixelConstant5(D3DDevice* device, float x, float y, float z, float w)
{
    device->pixelConstant5[0] = x;
    device->pixelConstant5[1] = y;
    device->pixelConstant5[2] = z;
    device->pixelConstant5[3] = w;
    device->dirtyPixelConstants |= kPixelConstants4To7;
}

// The tiles' predication: the device's own goes straight to D3D.
void PredicateTiles(D3DDevice* device, uint32_t mask)
{
    if (device == g_device)
        D3DDevice_SetPredication(device, mask);
    else
        D3DDevice_SetCommandBufferPredication(device, mask, 0);
}

float DisplayHeight()
{
    return static_cast<float>(static_cast<int32_t>(g_displaySettings.height));
}

void PutVertex(ParticleVertex*& vertex, const Vec4& position, float u, float v, uint32_t color, uint32_t color2)
{
    *vertex++ = ParticleVertex{position.x, position.y, position.z, u, v, color, color2};
}
} // namespace

// 0x8232BBD8
uint32_t Color_PackFloat4ToU32(const float* color)
{
    return (TruncateToWord(color[0]) & 0xFF) << 24 | (TruncateToWord(color[1]) & 0xFF) << 16 |
           (TruncateToWord(color[2]) & 0xFF) << 8 | (TruncateToWord(color[3]) & 0xFF);
}

// 0x822DFE68. The world matrix (if any) through the slot's view and projection, transposed into vertex constants 0-3.
void ViewportView_SetTransformConstants(D3DDevice* device, const Matrix44* world, uint32_t slot)
{
    const ViewportView& viewport = g_viewportViews[slot];
    const Matrix44& view = viewport.isActive ? viewport.view : g_viewMatrix;
    const Matrix44& projection = viewport.isActive ? viewport.projection : g_projectionMatrix;
    const Matrix44 product = world ? Matrix44_Multiply(Matrix44_Multiply(*world, view), projection)
                                   : Matrix44_Multiply(view, projection);
    const Matrix44 constants = Matrix44_Transpose(product);
    D3DDevice_SetVertexShaderConstantF(device, 0, &constants.r[0].x, 4, kVertexConstants0To3);
}

// 0x8230E070. Without alpha writes; tiled, pixel constant 5 gives each tile's top over the height and the step.
void CalloutSpriteEffect_DrawQuadUP(D3DDevice* device, const ParticleVertex* vertices)
{
    SetColourWriteMask(device, 7);
    const uint32_t tiles = Display_GetTileCount();
    if (tiles == 1)
    {
        SetPixelConstant5(device, 0.0f, 1.0f, 0.0f, 0.0f);
        D3DDevice_DrawVerticesUP(device, kQuadList, 4, vertices, sizeof(ParticleVertex));
    }
    else
    {
        const float step = 1.0f / static_cast<float>(static_cast<int32_t>(tiles)) - 1.0f / DisplayHeight();
        for (uint32_t tile = 0; tile < Display_GetTileCount(); ++tile)
        {
            SetPixelConstant5(device, static_cast<float>(g_screenTiles[tile].y1) / DisplayHeight(), step, 0.0f, 0.0f);
            D3DDevice_SetCommandBufferPredication(device, 3u << (tile * 2), 0);
            D3DDevice_DrawVerticesUP(device, kQuadList, 4, vertices, sizeof(ParticleVertex));
        }
        D3DDevice_SetCommandBufferPredication(device, 0, 0);
    }
    SetColourWriteMask(device, 15);
}

// 0x8230D380. Sets the tile's pixel constant 5 and predication, then begins its quads; false (predication off) when
// that fails.
bool ParticleEmitter_BeginTileQuads(D3DDevice* device, uint32_t vertexCount, uint32_t tile,
                                       ParticleVertex** cursor)
{
    // The Xbox gives the tile's first and last row, which end the displacement there; the port has the whole picture.
    SetPixelConstant5(device, 0.0f, 0.0f, 1.0f, 0.0f);
    if (Display_GetTileCount() != 1)
        PredicateTiles(device, 3u << (tile * 2));
    *cursor = static_cast<ParticleVertex*>(
        D3DDevice_BeginVertices(device, kQuadList, vertexCount, sizeof(ParticleVertex)));
    if (*cursor)
        return true;
    PredicateTiles(device, 0);
    return false;
}

// 0x8230D530. A streak along the velocity, size by aspect long, turned across the line to the eye and size wide.
void ParticleVertex_PutStreakQuad(ParticleVertex** cursor, uint32_t color, uint32_t color2, float size, float aspect,
                                 const Vec4& position, const Vec4& velocity, const Vec4& eye)
{
    const float half = size * aspect;
    const Vec4 direction = Vec3_Normalize(velocity);
    const Vec4 front = Add(Scale(direction, half), position);
    const Vec4 back = Add(Scale(direction, -half), position);
    Vec4 side = Cross(Sub(back, front), Sub(back, eye));
    const float length = Length3(side);
    side = length >= kMinSideLength ? Scale(side, size / length) : Vec4{};
    ParticleVertex* vertex = *cursor;
    PutVertex(vertex, Add(side, front), 0.0f, 1.0f, color, color2);
    PutVertex(vertex, Sub(front, side), 1.0f, 1.0f, color, color2);
    PutVertex(vertex, Sub(back, side), 1.0f, 0.0f, color, color2);
    PutVertex(vertex, Add(back, side), 0.0f, 0.0f, color, color2);
    *cursor = vertex;
}

// 0x8230D770. A quad facing the eye, upright about y: size wide and size by aspect tall.
void ParticleVertex_PutFacingQuad(ParticleVertex** cursor, uint32_t color, uint32_t color2, float size, float aspect,
                                 const Vec4& position, const Vec4& eye)
{
    constexpr Vec4 kUp{0.0f, 1.0f, 0.0f, 0.0f};
    const Vec4 toEye = Sub(position, eye);
    const Vec4 right = Cross(kUp, toEye);
    const Vec4 up = Cross(right, toEye);
    const float rightLength = Length3(right);
    const Vec4 r = Scale(right, size / (rightLength - kMinSideLength >= 0.0f ? rightLength : kMinSideLength));
    const float upLength = Length3(up);
    const Vec4 u = Scale(up, size / (upLength - kMinSideLength >= 0.0f ? upLength : kMinSideLength) * aspect);
    ParticleVertex* vertex = *cursor;
    PutVertex(vertex, Sub(Sub(position, u), r), 1.0f, 0.0f, color, color2);
    PutVertex(vertex, Add(Sub(position, u), r), 0.0f, 0.0f, color, color2);
    PutVertex(vertex, Add(Add(r, position), u), 0.0f, 1.0f, color, color2);
    PutVertex(vertex, Sub(Add(position, u), r), 1.0f, 1.0f, color, color2);
    *cursor = vertex;
}

// 0x8230DA20. The unit quad scaled by size, turned by the angles and placed at the position, in the slot's view.
void ParticleEmitter_DrawTurnedQuad(D3DDevice* device, const Vec4& position, const float* angles, uint32_t color,
                                       uint32_t color2, uint32_t slot, float size)
{
    const Matrix44 rotation = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromEuler(angles)));
    Matrix44 world = Matrix44_Multiply(Matrix44_Scaling(size, size, size), rotation);
    world.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    ViewportView_SetTransformConstants(device, &world, slot);
    for (ParticleVertex& vertex : g_unitQuadVertices)
    {
        vertex.color = color;
        vertex.color2 = color2;
    }
    CalloutSpriteEffect_DrawQuadUP(device, g_unitQuadVertices);
}

// 0x82328768. "perturb" with texture on sampler 0 and secondTexture on 2, rebinding only what changed. Flags 0x1000
// (eye-facing) and 0x2000 (streaks) batch the particles per tile; otherwise each is its own turned quad.
void ParticleEmitter_DrawPerturb(ParticleEmitter* emitter, D3DDevice* device, uint32_t slot)
{
    constexpr uint32_t kFacesEye = 0x1000;
    constexpr uint32_t kStreaks = 0x2000;
    const auto* const texture = static_cast<const TextureAsset*>(emitter->texture);
    const auto* const texture2 = static_cast<const TextureAsset*>(emitter->secondTexture);
    if (g_boundPerturbTexture != texture)
    {
        TextureResource_BindToSampler(texture, 0, device);
        g_boundPerturbTexture = texture;
    }
    if (texture2 && g_boundPerturbSecondTexture != texture2)
    {
        TextureResource_BindToSampler(texture2, 2, device);
        g_boundPerturbSecondTexture = texture2;
    }
    if (g_perturbShadersBound != 1)
    {
        D3DDevice_SetVertexShader(device, g_perturbVertexShader);
        D3DDevice_SetPixelShader(device, g_perturbPixelShader);
        g_perturbShadersBound = 1;
    }
    SetColourWriteMask(device, 7);
    device->pixelConstant0[0] = emitter->displacementReach;
    device->pixelConstant0[1] = 0.0f;
    device->pixelConstant0[2] = 0.0f;
    device->pixelConstant0[3] = 0.0f;
    device->dirtyPixelConstants |= kPixelConstants0To3;

    Particle* const particles = emitter->Particles();
    const uint32_t color2 = texture2 ? std::rotr(emitter->secondColor, 8) : 0u;
    if (!(emitter->flags & kFacesEye) && !(emitter->flags & kStreaks))
    {
        for (int32_t i = 0; i < emitter->capacity; ++i)
        {
            Particle& particle = particles[i];
            if (particle.nextFree != kParticleInUse)
                continue;
            ParticleEmitter_DrawTurnedQuad(device, particle.position, particle.angles,
                                              std::rotr(Color_PackFloat4ToU32(particle.colorFade.currentValues), 8), color2, slot,
                                              particle.radius * emitter->scale);
        }
    }
    else
    {
        const ViewportView& viewport = g_viewportViews[slot];
        const Matrix44& view = viewport.isActive ? viewport.view : g_viewMatrix;
        const Matrix44& projection = viewport.isActive ? viewport.projection : g_projectionMatrix;
        const Matrix44 constants = Matrix44_Transpose(Matrix44_Multiply(view, projection));
        D3DDevice_SetVertexShaderConstantF(device, 0, &constants.r[0].x, 4, kVertexConstants0To3);
        uint32_t used = 0;
        for (int32_t i = 0; i < emitter->capacity; ++i)
        {
            if (particles[i].nextFree == kParticleInUse)
                ++used;
        }
        if (used)
        {
            const Vec4 eye = viewport.isActive ? viewport.eye : g_currentCamera ? g_currentCamera->position : Vec4{};
            for (uint32_t tile = 0; tile < Display_GetTileCount(); ++tile)
            {
                ParticleVertex* cursor = nullptr;
                if (!ParticleEmitter_BeginTileQuads(device, used * 4, tile, &cursor))
                    continue;
                for (int32_t i = 0; i < emitter->capacity; ++i)
                {
                    const Particle& particle = particles[i];
                    if (particle.nextFree != kParticleInUse)
                        continue;
                    const uint32_t color = std::rotr(Color_PackFloat4ToU32(particle.colorFade.currentValues), 8);
                    const float size = particle.radius * emitter->scale;
                    if (emitter->flags & kFacesEye)
                        ParticleVertex_PutFacingQuad(&cursor, color, color2, size, emitter->aspectRatio, particle.position,
                                                    eye);
                    else
                        ParticleVertex_PutStreakQuad(&cursor, color, color2, size, emitter->aspectRatio, particle.position,
                                                    particle.velocity, eye);
                }
                device->commandPosition = device->verticesEnd;
                PredicateTiles(device, 0);
            }
        }
    }
    SetColourWriteMask(device, 15);
}

ParticleVertex g_groundQuadVertices[4] = { // 0x82D9AF70
    {-0.5f, 0.0f, -0.5f, 0.0f, 1.0f, 0xFFFFFFFFu, 0xFFFFFFFFu},
    {0.5f, 0.0f, -0.5f, 1.0f, 1.0f, 0xFFFFFFFFu, 0xFFFFFFFFu},
    {0.5f, 0.0f, 0.5f, 1.0f, 0.0f, 0xFFFFFFFFu, 0xFFFFFFFFu},
    {-0.5f, 0.0f, 0.5f, 0.0f, 0.0f, 0xFFFFFFFFu, 0xFFFFFFFFu},
};

// 0x8230E270
void CalloutSpriteEffect_SetTexturesAndShaders(D3DDevice* device, const TextureAsset* texture, const TextureAsset* texture2,
                                         bool screen)
{
    if (g_boundPerturbTexture != texture)
    {
        TextureResource_BindToSampler(texture, 0, device);
        g_boundPerturbTexture = texture;
    }
    if (texture2 && g_boundPerturbSecondTexture != texture2)
    {
        TextureResource_BindToSampler(texture2, 2, device);
        g_boundPerturbSecondTexture = texture2;
    }
    const int32_t shaders = screen ? 2 : 1;
    if (g_perturbShadersBound == shaders)
        return;
    D3DDevice_SetVertexShader(device, screen ? g_perturbScreenVertexShader : g_perturbVertexShader);
    D3DDevice_SetPixelShader(device, screen ? g_perturbScreenPixelShader : g_perturbPixelShader);
    g_perturbShadersBound = shaders;
}

// 0x8230D728. One streak quad along the velocity, drawn straight from a local buffer.
void CalloutSpriteEffect_DrawStreakQuad(D3DDevice* device, uint32_t color, uint32_t color2, float size, float aspect,
                              const Vec4& position, const Vec4& velocity, const Vec4& eye)
{
    ParticleVertex vertices[4];
    ParticleVertex* cursor = vertices;
    ParticleVertex_PutStreakQuad(&cursor, color, color2, size, aspect, position, velocity, eye);
    CalloutSpriteEffect_DrawQuadUP(device, vertices);
}

// 0x8230D9D8. Likewise one quad facing the eye.
void CalloutSpriteEffect_DrawFacingQuad(D3DDevice* device, uint32_t color, uint32_t color2, float size, float aspect,
                                       const Vec4& position, const Vec4& eye)
{
    ParticleVertex vertices[4];
    ParticleVertex* cursor = vertices;
    ParticleVertex_PutFacingQuad(&cursor, color, color2, size, aspect, position, eye);
    CalloutSpriteEffect_DrawQuadUP(device, vertices);
}

// 0x8230C2C0
CalloutSpriteEffect::CalloutSpriteEffect(GameWorld* world, uint32_t flags, const Vec4* position,
                             const TextureAsset* texture, const TextureAsset* texture2, float pixelConstant,
                             float size, float growth, float life, float fadeStart, float gravity, float aspect,
                             uint32_t colour, uint32_t colour2)
    : LinkedWorldObject(world, (flags & 1) ? 27 : 13)
{
    spriteFlags = flags;
    pixelConstantX = pixelConstant;
    followedEntity = nullptr;
    currentSize = size;
    currentColour = std::rotr(colour, 8);
    startSize = size;
    secondColour = std::rotr(colour2, 8);
    growthRate = growth;
    startAlpha = static_cast<int32_t>(colour & 0xFF);
    lifetime = life;
    splitScreenPlayer = nullptr;
    fadeStartTime = life * fadeStart;
    spriteTexture = texture;
    elapsedTime = 0.0f;
    secondTexture = texture2;
    verticalAcceleration = gravity;
    aspectRatio = aspect;
    drawDelay = 0.0f;
    center = *position;
    velocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    if (flags & 2)
        this->flags |= 7;
}

// 0x8230C398 is the deleting form: the destructor and Mem_Free.
// 0x8230C3F0
CalloutSpriteEffect::~CalloutSpriteEffect()
{
    WorldObjectHolder* const objects = world->objectHolder;
    if (spriteTexture)
        WorldObjectHolder_HoldAsset(objects, const_cast<TextureAsset*>(spriteTexture));
    if (secondTexture)
        WorldObjectHolder_HoldAsset(objects, const_cast<TextureAsset*>(secondTexture));
}

// 0x8230C468 (CalloutSpriteEffect_Update). Ages, grows and moves it, then fades the alpha over the end of its life;
// done once its life runs out or its size reaches 0.
int32_t CalloutSpriteEffect::Update(float frameTime, int32_t index)
{
    elapsedTime += frameTime;
    if (elapsedTime >= lifetime)
        return 1;
    currentSize = startSize * growthRate * frameTime + currentSize;
    if (currentSize <= 0.0f)
        return 1;
    if (followedEntity)
    {
        center.x = followedEntity->position.x;
        center.z = followedEntity->position.z;
    }
    else
    {
        velocity.y = verticalAcceleration * frameTime + velocity.y;
        center = Vec4{velocity.x * frameTime + center.x, velocity.y * frameTime + center.y, velocity.z * frameTime + center.z,
                     velocity.w * frameTime + center.w};
    }
    if (!(spriteFlags & 2))
    {
        radius = currentSize * 0.75f;         // flt_8210045C
        drawDistance = currentSize * 1200.0f; // flt_821097FC
    }
    const float faded = std::max(elapsedTime - fadeStartTime, 0.0f) / (lifetime - fadeStartTime);
    const float alpha = (1.0f - faded) * static_cast<float>(startAlpha);
    currentColour = (currentColour & 0xFFFFFFu) | static_cast<uint32_t>(static_cast<uint8_t>(static_cast<int64_t>(alpha))) << 24;
    Values& values = slotValues[index];
    values.position = center;
    values.velocity = velocity;
    values.size = currentSize;
    values.elapsedTime = elapsedTime;
    values.colour = currentColour;
    return 0;
}

// 0x8230C918
void CalloutSpriteEffect::BeginDraw(const RenderFrameMessage* message)
{
    CalloutSpriteEffect_ResolveAndSetRenderState(message->drawContext->device, bucket == 27, nullptr);
}

// 0x8230C938 (CalloutSpriteEffect_Draw). On the screen a quad, fitted to the player's split screen part when it has
// one; else a streak, a sprite facing the eye or a quad flat on the ground.
void CalloutSpriteEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr double kSplitAspect = 0.8888888888888889; // dbl_8210A2D0
    const Values& values = slotValues[slot];
    if (values.elapsedTime < drawDelay)
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->pixelConstant0[0] = pixelConstantX;
    device->pixelConstant0[1] = 0.0f;
    device->pixelConstant0[2] = 0.0f;
    device->pixelConstant0[3] = 0.0f;
    device->dirtyPixelConstants |= kPixelConstants0To3;
    const bool screen = (spriteFlags & 2) != 0;
    CalloutSpriteEffect_SetTexturesAndShaders(device, spriteTexture, secondTexture, screen);
    const uint32_t color2 = secondTexture ? secondColour : 0u;
    if (screen)
    {
        for (ParticleVertex& vertex : g_unitQuadVertices)
        {
            vertex.color = values.colour;
            vertex.color2 = color2;
        }
        const float size = values.size * 0.1f; // flt_820FF3BC
        Vec4 at = values.position;
        bool fitted = false;
        float scaleX = size;
        float scaleY = 0.0f;
        float left = 0.0f;
        float right = 0.0f;
        float top = 0.0f;
        float bottom = 0.0f;
        if (splitScreenPlayer && Viewport_GetSplitScreenRect(Player_SlotFromController(splitScreenPlayer), &left, &right, &top, &bottom))
        {
            const float l = (left + 1.0f) * 0.5f;
            const float r = (right + 1.0f) * 0.5f;
            const float t = (top - 1.0f) * -0.5f;
            const float b = (bottom - 1.0f) * -0.5f;
            const float width = static_cast<float>(static_cast<int32_t>(g_displaySettings.width));
            const float height = static_cast<float>(static_cast<int32_t>(g_displaySettings.height));
            const D3DRect rect{static_cast<int32_t>(width * l), static_cast<int32_t>(height * t),
                               static_cast<int32_t>(width * r), static_cast<int32_t>(height * b)};
            D3DDevice_SetScissorRect(device, &rect);
            device->scissorTest = 1;
            D3DDevice_SetScissorRect(device, &device->scissorRect);
            if (l > 0.0f || r < 1.0f || t > 0.0f || b < 1.0f)
            {
                fitted = true;
                scaleX = size * 0.5f;
                scaleY = static_cast<float>(size * kSplitAspect);
                if (r - l < 1.0f)
                    at.x = l > 0.0f ? at.x * 0.5f + 0.5f : at.x * 0.5f - 0.5f;
                if (b - t < 1.0f)
                    at.y = t > 0.0f ? at.y * 0.5f - 0.5f : at.y * 0.5f + 0.5f;
                // The Xbox takes z from the stack word after x and y, the rect's x2.
                at.z = std::bit_cast<float>(rect.x2);
            }
        }
        if (!fitted)
            scaleY = size * Viewport_GetCameraAspect();
        Matrix44 transform = Matrix44_Scaling(scaleX, scaleY, 1.0f);
        transform.r[3] = Vec4{at.x, at.y, at.z, 1.0f};
        const Matrix44 constants = Matrix44_Transpose(transform);
        D3DDevice_SetVertexShaderConstantF(device, 0, &constants.r[0].x, 4, kVertexConstants0To3);
        D3DDevice_DrawVerticesUP(device, kQuadList, 4, g_unitQuadVertices, sizeof(ParticleVertex));
        if (splitScreenPlayer)
        {
            device->scissorTest = 0;
            D3DDevice_SetScissorRect(device, &device->scissorRect);
        }
        return;
    }
    if (spriteFlags & 8)
    {
        DrawContext_SetWorldViewProjection(context, nullptr);
        CalloutSpriteEffect_DrawStreakQuad(device, values.colour, color2, values.size, aspectRatio, values.position, values.velocity,
                                 context->eye);
        return;
    }
    if (spriteFlags & 4)
    {
        DrawContext_SetWorldViewProjection(context, nullptr);
        CalloutSpriteEffect_DrawFacingQuad(device, values.colour, color2, values.size, aspectRatio, values.position,
                                          context->eye);
        return;
    }
    Matrix44 world = Matrix44_Scaling(values.size, 1.0f, values.size);
    world.r[3] = Vec4{values.position.x, values.position.y, values.position.z, 1.0f};
    DrawContext_SetWorldViewProjection(context, &world);
    for (ParticleVertex& vertex : g_groundQuadVertices)
    {
        vertex.color = values.colour;
        vertex.color2 = color2;
    }
    CalloutSpriteEffect_DrawQuadUP(device, g_groundQuadVertices);
}

// 0x8230C5E0
void CalloutSpriteEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type == kObjMsgSceneAvatarRemoved && static_cast<const WorldMessageObject*>(base)->object == followedEntity)
        followedEntity = nullptr;
}

namespace
{
constexpr int32_t kHologramType = 24;
constexpr uint32_t kHologramSize = 128;
constexpr uint32_t kHologramColourFormat = 0x18280186;
constexpr uint32_t kHologramDepthFormat = 0x1A220197;
constexpr int16_t kHologramBone = 4;

// The ray's vertices, g_positionTextureDecl's layout.
struct HologramRayVertex
{
    float position[3];
    float uv[2];
};

// The picture's vertices, g_positionTextureX2Decl's layout: the picture's texture coordinates, then the lines'.
struct HologramVertex
{
    float position[3];
    float uv[2];
    float lines[2];
};

Matrix44 HologramProjection(float cotangent, float q, float qNear)
{
    return Matrix44{{{cotangent, 0.0f, 0.0f, 0.0f},
                     {0.0f, cotangent, 0.0f, 0.0f},
                     {0.0f, 0.0f, q, -1.0f},
                     {0.0f, 0.0f, qNear, 0.0f}}};
}

Vec4 HologramBonePosition(Entity* entity, int32_t bone)
{
    const SkeletonBone* const node = ModelInstance_GetSkeletonBone(entity->model, static_cast<uint16_t>(bone));
    return Vec4{node->position[0], node->position[1], node->position[2], 0.0f};
}

Vec4 HologramPosition(Entity* entity)
{
    WorldMessagePosition message;
    WorldMessage_Init(&message, kObjMsgObjectGetPosition);
    message.wantsMiddle = 1;
    reinterpret_cast<WorldEntityObject*>(entity)->HandleMessage(&message);
    return message.position;
}

void PutPixelConstant(float* constant, const Vec4& value)
{
    constant[0] = value.x;
    constant[1] = value.y;
    constant[2] = value.z;
    constant[3] = value.w;
}

void PutHologramVertex(HologramVertex& vertex, const Vec4& position, float u, float v, float linesV)
{
    vertex.position[0] = position.x;
    vertex.position[1] = position.y;
    vertex.position[2] = position.z;
    vertex.uv[0] = u;
    vertex.uv[1] = v;
    vertex.lines[0] = 0.0f;
    vertex.lines[1] = linesV;
}
} // namespace

// 0x823091C0. Without a texture, the entity's dialog actor frames its model, else it's seen from nine times its size
// in front; with one, the view and projection are left as Mem_Alloc gave them (zeroed here).
HologramEffect::HologramEffect(GameWorld* world, Entity* object, const AssetId* texture, ModelInstance* first,
                             ModelInstance* second, ModelInstance* third, float range, float nearDistance, float farDistance,
                             float nearSize, float farSize, const Vec4& position, int32_t endsWithEntity, int32_t isLightened, int32_t number)
    : LinkedWorldObject(world, kHologramType), colourTarget(nullptr), unk54{}, depthTarget(nullptr), unk5C{}, shownEntity(object),
      shownTexture(nullptr), firstModel(first), secondModel(second), thirdModel(third), modelProjection{}, modelView{}, nearDistance(nearDistance), farDistance(farDistance),
      nearSize(nearSize), farSize(farSize), firstFlicker(0.0f), secondFlicker(0.0f), risingScroll(0.0f), fallingScroll(0.0f), fadeOutRange(range), isStopped(0),
      endsWithEntity(endsWithEntity), wantsShown(1), isLightened(isLightened), unk134{}, startBonePosition{}, hasBonePosition(0), unk154{}, slotValues{}
{
    constexpr int32_t kRaisedEyeType = 170; // its actor's eye sits a quarter higher
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    center = object ? HologramPosition(object) : position;

    AssetId id = 0;
    NamedAssets_Find("hologramLines", &id);
    linesTexture = static_cast<TextureAsset*>(Asset_Get(&id, 0));
    NamedAssets_Find("hologramRays", &id);
    raysTexture = static_cast<TextureAsset*>(Asset_Get(&id, 0));
    NamedAssets_Find("hologramMask", &id);
    maskTexture = static_cast<TextureAsset*>(Asset_Get(&id, 0));

    if (texture)
    {
        shownTexture = static_cast<TextureAsset*>(Asset_Get(texture, 0));
    }
    else
    {
        LoadedDialogActor* actor = nullptr;
        if (shownEntity)
        {
            const LevelScript* const script = Level_CurrentScript();
            int32_t type = shownEntity->tag;
            if (script && script->isReplay)
            {
                LevelScript* const current = Level_CurrentScript();
                const ReplayObject* const handle = current ? ReplayObjects_FindByKey(current, shownEntity) : nullptr;
                type = handle ? handle->objectType : 3;
            }
            actor = LoadedDialogActor_CreateForObjectType(type);
        }

        float sine = 0.0f;
        float cosine = 0.0f;
        if (actor)
        {
            const auto* const asset = static_cast<const DialogActorAsset*>(actor->asset);
            Vec4 eye{asset->faceCameraPosition[0], asset->faceCameraPosition[1], asset->faceCameraPosition[2], 0.0f};
            if (shownEntity->tag == kRaisedEyeType)
                eye.y += 0.25f;
            eye.z *= -1.2f;
            modelView = Matrix44_LookTo(eye, Sub(eye, Vec4{0.0f, eye.y, 0.0f, 0.0f}), up);
            Math_SinCosWrapped(&sine, &cosine, asset->verticalFov * 0.5f);
            const float q = asset->farPlane / (asset->nearPlane - asset->farPlane);
            modelProjection = HologramProjection(cosine / sine, q, q * asset->nearPlane);
            if (--actor->referenceCount == 0)
            {
                Asset_Release(actor->asset);
                Mem_Free(actor);
            }
        }
        else
        {
            Vec4 eye{0.0f, 0.0f, -3.0f, 0.0f};
            Vec4 centre{0.0f, 0.0f, 0.0f, 0.0f};
            if (shownEntity)
            {
                centre = Scale(shownEntity->sphereCentre, shownEntity->modelScale * shownEntity->scaleZ);
                eye.z = shownEntity->modelScale * shownEntity->sphereRadius * shownEntity->scaleZ * -9.0f;
            }
            modelView = Matrix44_LookTo(eye, Sub(eye, centre), up);
            Math_SinCosWrapped(&sine, &cosine, 0.2f);
            modelProjection = HologramProjection(cosine / sine, -1.001001f, -0.1001001f);
        }

        if (shownEntity && shownEntity->world && shownEntity->model &&
            reinterpret_cast<const ModelInstance*>(shownEntity->model)->boneSlots[shownEntity->world->frameIndex])
        {
            const int32_t bone = Entity_GetSkeletonBoneIndex(shownEntity, kHologramBone);
            if (bone != -1)
            {
                startBonePosition = HologramBonePosition(shownEntity, bone);
                hasBonePosition = 1;
            }
        }
    }

    D3DSurfaceParameters parameters{0x600, 0xDF0, 0};
    depthTarget = D3DDevice_CreateSurface(kHologramSize, kHologramSize, kHologramDepthFormat, 0, &parameters);
    parameters.base = 0x610;
    colourTarget = D3DDevice_CreateSurface(kHologramSize, kHologramSize, kHologramColourFormat, 0, &parameters);
    flags |= 2;
    radius = 10.0f;

    FxRecordValues values{};
    values.objectCount = 1;
    values.objects[0] = object;
    values.vectorCount = 1;
    values.vectors[0] = &position;
    values.assetCount = 1;
    values.assets[0] = texture;
    values.floatCount = 5;
    values.floats[0] = range;
    values.floats[1] = nearDistance;
    values.floats[2] = farDistance;
    values.floats[3] = nearSize;
    values.floats[4] = farSize;
    values.wordCount = 2;
    values.words[0] = static_cast<uint32_t>(endsWithEntity);
    values.words[1] = static_cast<uint32_t>(number);
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x823098A0
HologramEffect::~HologramEffect()
{
    if (colourTarget)
    {
        D3DResource_Release(colourTarget);
        colourTarget = nullptr;
    }
    if (depthTarget)
    {
        D3DResource_Release(depthTarget);
        depthTarget = nullptr;
    }
    if (pictureTexture)
        Resource_UnbindAndRelease(&pictureTexture);
    WorldObjectHolder* const objects = world->objectHolder;
    if (shownTexture)
        WorldObjectHolder_HoldAsset(objects, shownTexture);
    if (linesTexture)
        WorldObjectHolder_HoldAsset(objects, linesTexture);
    if (raysTexture)
        WorldObjectHolder_HoldAsset(objects, raysTexture);
    if (maskTexture)
        WorldObjectHolder_HoldAsset(objects, maskTexture);
}

// 0x82223248. On a moving frame it flickers and follows the entity; the slot keeps the entity's model at the
// identity, and the view moved by how far bone 4 has gone since it was made.
int32_t HologramEffect::Update(float frameTime, int32_t index)
{
    Values& values = slotValues[index];
    if (isStopped || (!shownEntity && !shownTexture))
    {
        values.modelCount = 0;
    }
    else
    {
        if (frameTime > 0.0f)
        {
            const float flicker = RandomUnit() * 0.25f + 0.15f;
            firstFlicker = flicker;
            const float random = RandomUnit();
            fallingScroll = fallingScroll - frameTime * 0.17f;
            risingScroll = frameTime * 0.3f + risingScroll;
            secondFlicker = ((1.1f - flicker) - 0.6f) * random + 0.6f;
            if (shownEntity)
                center = HologramPosition(shownEntity);
        }
        if (shownTexture)
        {
            values.modelCount = 0;
        }
        else
        {
            values.modelCount = shownEntity->world ? ModelDrawEntry_FillFromEntity(&values.modelEntry, shownEntity, 0.0f) : 0;
            values.modelEntry.transform = g_identityMatrix;
            shownEntity->drawFlags |= 0x40000;
        }
    }
    values.flicker = Vec4{firstFlicker, secondFlicker, risingScroll, fallingScroll};
    values.position = center;
    values.isShown = wantsShown && !world->cutscenePlayer->current ? 1 : 0;
    values.modelView = modelView;
    if (shownEntity && hasBonePosition)
    {
        // The Xbox doesn't check the bone for -1 here.
        const Vec4 moved = Sub(startBonePosition, HologramBonePosition(shownEntity, Entity_GetSkeletonBoneIndex(shownEntity, kHologramBone)));
        values.modelView.r[3].x += moved.x;
        values.modelView.r[3].y += moved.y;
        values.modelView.r[3].z += moved.z;
    }
    return isStopped;
}

// 0x82244D38
bool ModelDrawEntry_FillFromEntity(ModelDrawEntry* entry, Entity* entity, float value)
{
    if (!entity->model)
        return false;
    entry->model = reinterpret_cast<ModelInstance*>(entity->model);
    entry->bone = -1;
    entry->tintPulse = value;
    entry->valueIndex = -1;
    entry->transform = entity->transform;
    entry->indexValue = -1;
    return true;
}

// 0x8230AC10. Lets the entity go once it's removed, finishing when endsWithEntity says to.
void HologramEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type == kObjMsgSceneAvatarRemoved && shownEntity &&
        static_cast<const WorldMessageObject*>(base)->object == shownEntity)
    {
        shownEntity = nullptr;
        isStopped |= endsWithEntity;
    }
}

// 0x8230AC58
void HologramEffect_DrawModelWithShadow(ModelInstance* model, const RenderFrameMessage* message, float x, float y, float scale)
{
    constexpr float kShadowOffset = 0.02f; // flt_82100640
    constexpr float kShadowDepth = -0.001f; // flt_820F837C
    constexpr int32_t kDrawFlags = 3;
    RenderFrameMessage draw{};
    draw.drawContext = message->drawContext;
    draw.drawMode = message->drawMode;
    draw.boneSlot = message->boneSlot;
    draw.viewport = message->viewport;
    draw.skipsAttachments = 0;
    draw.tintPulse = 0.0f;
    draw.drawFlags = kDrawFlags;
    DrawContext_SetFixedLights(message->drawContext, nullptr);

    Matrix44 world = Matrix44_Scaling(scale, scale, scale);
    world.r[3] = Vec4{scale * kShadowOffset + x, y - scale * kShadowOffset, scale * kShadowDepth, 1.0f};
    draw.color = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    ModelInstance_Draw(model, &draw, &world, 1, 0, -1);
    world.r[3] = Vec4{x, y, 0.0f, 1.0f};
    draw.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
    ModelInstance_Draw(model, &draw, &world, 1, 0, -1);
    message->drawContext->usesOwnLights = 0;
}

namespace
{
bool IsReplaying()
{
    const LevelScript* const script = Level_CurrentScript();
    return script && script->isReplay;
}

float HologramFade(const HologramEffect& hologram, float distance)
{
    const float fade = Math_Remap(distance, hologram.nearDistance, hologram.nearDistance * 1.5f, 0.0f, 1.0f);
    const float range = hologram.fadeOutRange;
    return range > 0.0f ? fade * Math_Remap(distance, range * 0.8f, range, 1.0f, 0.0f) : fade;
}
} // namespace

// The first part of 0x82309968: the slot's model, or its texture and digits, drawn into a texture. The Xbox did it with
// the rest, all holograms sharing one texture, but here it would then be done again for each picture between updates.
void HologramEffect::PrepareDraw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint64_t kColourWriteDirty = 1ull << 37;
    constexpr float kTint = 0.3f; // flt_821003F8
    Values& values = slotValues[slot];
    isPictureDrawn[slot] = false;
    if (!values.isShown || (!shownTexture && !firstModel && !secondModel && !thirdModel && values.modelCount <= 0))
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    if (!IsReplaying() && HologramFade(*this, Length3(Sub(values.position, context->eye))) <= 0.0f)
        return;

    const bool isTextures = shownTexture && values.modelCount <= 0;
    const auto* const record = reinterpret_cast<const TextureRecord*>(shownTexture);
    const uint32_t width = isTextures ? TextureRecord_GetWidth(record) : kHologramSize;
    const uint32_t height = isTextures ? TextureRecord_GetHeight(record) : kHologramSize;
    if (!pictureTexture)
        pictureTexture = D3DDevice_CreateTexture(width, height, 1, 1, 0, kHologramColourFormat, 0, 3);
    if (!pictureTexture)
        return;

    if (values.modelCount > 0)
    {
        const Matrix44 savedView = context->view;
        DrawContext_SetView(context, &values.modelView);
        const Matrix44 savedProjection = context->projection;
        DrawContext_SetProjection(context, &modelProjection);
        const D3DViewport saved{TruncateToWord(device->viewport[0]), TruncateToWord(device->viewport[1]),
                                TruncateToWord(device->viewport[2]), TruncateToWord(device->viewport[3]),
                                device->viewport[4], device->viewport[5]};
        D3DSurface* const target = device->renderTarget;
        if (target)
            D3DResource_AddRef(target);
        D3DDevice_SetRenderTarget(device, 0, colourTarget);
        auto* const depth = static_cast<D3DSurface*>(device->depthStencilSurface);
        if (depth)
            D3DResource_AddRef(depth);
        D3DDevice_SetDepthStencilSurface(device, depthTarget);
        const D3DViewport viewport{0, 0, kHologramSize, kHologramSize, 1.0f, 0.0f};
        D3DDevice_SetViewport(device, &viewport);
        D3DDevice_Clear(device, 0, nullptr, 0x3F, 0x808080, 0.0f, 0, false);
        device->depthEnabled = 1;
        device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
        device->dirtyStates |= 0x20800;
        device->depthStencil |= 4;
        device->dirtyStates |= 0x800;
        device->depthStencil = (device->depthStencil & ~0x70u) | 0x40u;
        device->dirtyStates |= 0x20800;
        device->colourWriteMask = 15;
        device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 15u : 0u);
        device->dirtyStates |= kColourWriteDirty;
        ModelDrawEntries_Draw(&values.modelEntry, values.modelCount, message, values.modelView, 0, nullptr, 0, 1);
        D3DDevice_Resolve(device, 0, nullptr, pictureTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
        D3DDevice_SetRenderTarget(device, 0, target);
        D3DResource_Release(target);
        D3DDevice_SetDepthStencilSurface(device, depth);
        D3DResource_Release(depth);
        DrawContext_SetView(context, &savedView);
        DrawContext_SetProjection(context, &savedProjection);
        D3DDevice_SetViewport(device, &saved);
    }
    else
    {
        D3DViewport saved;
        D3DDevice_GetViewport(device, &saved);
        D3DSurface* const target = device->renderTarget;
        if (target)
            D3DResource_AddRef(target);
        D3DDevice_SetRenderTarget(device, 0, colourTarget);
        auto* const depth = static_cast<D3DSurface*>(device->depthStencilSurface);
        if (depth)
            D3DResource_AddRef(depth);
        D3DDevice_SetDepthStencilSurface(device, depthTarget);
        const D3DViewport viewport{0, 0, width, height, 1.0f, 0.0f};
        D3DDevice_SetViewport(device, &viewport);
        if (shownTexture)
        {
            const float uvMin[2] = {0.0f, 0.0f};
            const float uvMax[2] = {1.0f, 1.0f};
            D3DDevice_SetVertexShader(device, g_textureVertexShader);
            D3DDevice_SetPixelShader(device, g_texturePixelShader);
            TextureResource_BindToSampler(shownTexture, 0, device);
            D3DDevice_Clear(device, 0, nullptr, 0x10, 0, 0.0f, 0, false);
            D3DDevice_SetAlphaBlendEnable(device, 0);
            device->alphaTest &= ~8u;
            device->dirtyStates |= 0x40200;
            device->depthEnabled = 1;
            device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
            device->dirtyStates |= 0x20800;
            Render_DrawFullscreenTriangle(width, height, uvMin, uvMax, device);
        }
        else
        {
            D3DDevice_Clear(device, 0, nullptr, 0x1F, 0, 0.0f, 0, false);
        }

        if (firstModel || secondModel || thirdModel)
        {
            // The digits, seen straight on through a 1.2-wide orthographic projection.
            constexpr float kDigitStep = 0.35f; // flt_820FF1F0
            const Matrix44 savedView = context->view;
            const Matrix44 savedProjection = context->projection;
            const Vec4 eye{0.0f, 0.0f, 5.0f, 0.0f};
            const Matrix44 view = Matrix44_LookTo(eye, eye, Vec4{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, 0.0f});
            const Matrix44 projection{{{1.6666666f, 0.0f, 0.0f, 0.0f},
                                       {0.0f, 1.6666666f, 0.0f, 0.0f},
                                       {0.0f, 0.0f, -0.010010032f, 0.0f},
                                       {0.0f, 0.0f, -0.001001001f, 1.0f}}};
            DrawContext_SetView(context, &view);
            DrawContext_SetProjection(context, &projection);
            DrawContext_PrepareForMode(&viewport, context, 4);
            if (shownTexture)
            {
                if (secondModel)
                    HologramEffect_DrawModelWithShadow(secondModel, message, -0.3f, kTint, 1.0f);
                if (thirdModel)
                    HologramEffect_DrawModelWithShadow(thirdModel, message, -0.05f, kTint, 1.0f);
            }
            else
            {
                const int count = (firstModel ? 1 : 0) + (secondModel ? 1 : 0) + (thirdModel ? 1 : 0);
                float x = count == 1 ? 0.0f : count == 2 ? -0.175f : -0.35f;
                for (ModelInstance* const digit : {firstModel, secondModel, thirdModel})
                {
                    if (!digit)
                        continue;
                    HologramEffect_DrawModelWithShadow(digit, message, x, 0.0f, 1.5f);
                    x += kDigitStep;
                }
            }
            DrawContext_SetView(context, &savedView);
            DrawContext_SetProjection(context, &savedProjection);
        }
        D3DDevice_Resolve(device, 0, nullptr, pictureTexture, nullptr, 0, 0, nullptr, 1.0f, 0, nullptr);
        D3DDevice_SetRenderTarget(device, 0, target);
        D3DResource_Release(target);
        D3DDevice_SetDepthStencilSurface(device, depth);
        D3DResource_Release(depth);
        D3DDevice_SetViewport(device, &saved);
    }
    isPictureDrawn[slot] = true;
}

// The rest of 0x82309968: the ray and the picture rise over its point, sized by distance and faded in and out with
// distance and toward the screen's centre.
void HologramEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kTriangleList = 4;
    constexpr uint32_t kQuadList = 13;
    constexpr uint64_t kSampler0 = 1ull << 31;
    constexpr uint64_t kSampler1 = 1ull << 30;
    constexpr uint64_t kSampler2 = 1ull << 29;
    constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
    constexpr uint64_t kPixelConstants4To7 = 1ull << 62;
    constexpr float kTint = 0.3f;              // flt_821003F8
    constexpr float kAlphaRef = 1.0f / 255.0f; // flt_82109874
    const Values& values = slotValues[slot];
    if (!isPictureDrawn[slot])
        return;

    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    const float distance = Length3(Sub(values.position, context->eye));
    const Vec4 toTarget = Sub(context->fadePoint, context->eye);
    const float targetDistance = Length3(toTarget);
    const Vec4 toPoint = Normalise3(Sub(values.position, context->eye));
    const Vec4 toTargetUnit = Normalise3(toTarget);
    const float facing = toPoint.x * toTargetUnit.x + toPoint.y * toTargetUnit.y + toPoint.z * toTargetUnit.z;
    const float behind = Math_Remap(distance, targetDistance, targetDistance + 3.0f, 1.0f, 0.0f);
    const float inLine = Math_Remap(facing, 0.953f, 0.984f, 0.0f, 1.0f);
    const float nearTarget = Math_Remap(Length3(Sub(values.position, context->fadePoint)), 5.0f, 10.0f, 0.0f, 1.0f);
    const float alpha =
        IsReplaying() ? 1.0f : (1.0f - behind * inLine) * (nearTarget * HologramFade(*this, distance));
    if (alpha <= 0.0f)
        return;

    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = kAlphaRef;
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 7);
    D3DDevice_SetBlendFactor(device, 0x38FFFFFF);
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    device->fetchConstants[1][0] &= ~0x1C00u;
    device->dirtyFetchConstants |= kSampler1;
    device->fetchConstants[1][0] &= ~0xE000u;
    device->dirtyFetchConstants |= kSampler1;
    SetSamplerClamp1(device, 2, kSampler2);

    // The picture faces the camera, upright, its half size by distance; the constants carry the flicker and fade.
    const float size = Math_Remap(distance, nearDistance, farDistance, nearSize, farSize);
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    const Vec4 across = Normalise3(Cross(context->viewDirection, up));
    const Vec4 right = Scale(across, size);
    const Vec4 upward = Scale(Cross(context->viewDirection, across), size);
    DrawContext_SetWorldViewProjection(context, nullptr);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    const Vec4& flicker = values.flicker;
    if (isLightened)
    {
        PutPixelConstant(device->pixelConstant0, Vec4{flicker.x + kTint, flicker.x + kTint, kTint, 0.0f});
        PutPixelConstant(device->pixelConstant1, Vec4{flicker.y + kTint, flicker.y + kTint, kTint, 0.0f});
    }
    else
    {
        PutPixelConstant(device->pixelConstant0, Vec4{flicker.x, flicker.x, 1.0f, 0.0f});
        PutPixelConstant(device->pixelConstant1, Vec4{flicker.y, flicker.y, 0.0f, 0.0f});
    }
    device->dirtyPixelConstants |= kPixelConstants0To3;
    PutPixelConstant(device->pixelConstant2, Vec4{flicker.z, flicker.w, 0.0f, 0.0f});
    device->dirtyPixelConstants |= kPixelConstants0To3;
    PutPixelConstant(device->pixelConstant3, Vec4{4.0f, 0.0f, -3.0f, 3.0f});
    device->dirtyPixelConstants |= kPixelConstants0To3;
    PutPixelConstant(device->pixelConstant4, Vec4{alpha * 0.85f, alpha * 0.32f, 0.0f, 0.0f});
    device->dirtyPixelConstants |= kPixelConstants4To7;

    // The ray: from the point up to the picture's middle, a half size either side.
    device->vertexDeclaration = g_positionTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureVertexShader);
    D3DDevice_SetPixelShader(device, g_hologramRaysPixelShader);
    TextureResource_BindToSampler(raysTexture, 0, device);
    device->fetchConstants[0][0] &= ~0x1C00u;
    device->dirtyFetchConstants |= kSampler0;
    device->fetchConstants[0][0] &= ~0xE000u;
    device->dirtyFetchConstants |= kSampler0;
    const Vec4& base = values.position;
    Vec4 top = base;
    top.y = size * 1.2f + top.y;
    if (auto* const ray = static_cast<HologramRayVertex*>(
            D3DDevice_BeginVertices(device, kTriangleList, 3, sizeof(HologramRayVertex))))
    {
        const Vec4 a = Add(Scale(right, 0.5f), top);
        const Vec4 b = Add(Scale(right, -0.5f), top);
        ray[0] = {{base.x, base.y, base.z}, {0.0f, 0.0f}};
        ray[1] = {{a.x, a.y, a.z}, {-0.5f, 1.0f}};
        ray[2] = {{b.x, b.y, b.z}, {0.5f, 1.0f}};
        device->commandPosition = device->verticesEnd;
    }

    // The picture, with the lines scrolling up it and the mask over it.
    device->vertexDeclaration = g_positionTextureX2Decl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureX2VertexShader);
    D3DDevice_SetPixelShader(device, g_hologramPixelShader);
    SetSamplerClamp1(device, 0, kSampler0);
    Vec4 centre = base;
    centre.y = size * 1.6f + centre.y;
    D3DDevice_SetTexture(device, 0, pictureTexture, kSampler0);
    TextureResource_BindToSampler(linesTexture, 1, device);
    TextureResource_BindToSampler(maskTexture, 2, device);
    if (auto* const quad =
            static_cast<HologramVertex*>(D3DDevice_BeginVertices(device, kQuadList, 4, sizeof(HologramVertex))))
    {
        constexpr float kLinesRepeat = 80.0f; // flt_82100028
        const Vec4 bottom = Sub(centre, upward);
        const Vec4 high = Add(centre, upward);
        PutHologramVertex(quad[0], Sub(bottom, right), 0.0f, 0.0f, 0.0f);
        PutHologramVertex(quad[1], Sub(high, right), 0.0f, 1.0f, kLinesRepeat);
        PutHologramVertex(quad[2], Add(high, right), 1.0f, 1.0f, kLinesRepeat);
        PutHologramVertex(quad[3], Add(bottom, right), 1.0f, 0.0f, 0.0f);
        device->commandPosition = device->verticesEnd;
    }
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    D3DDevice_SetTexture(device, 0, nullptr, kSampler0);
}

namespace
{
constexpr int32_t kFrozenType = 11;
constexpr int32_t kFrozenCrystals = 25;
constexpr float kFrozenRadius = 5.0f;
constexpr float kFrozenTwoPi = 6.2831855f;      // flt_8210987C
constexpr float kFrozenDelayScale = 0.04f;      // flt_821004F4, per unit of distance and of duration

// XMMatrixRotationRollPitchYaw's rows from the crystal's angles: x pitch, y yaw, z roll.
Matrix44 FrozenCrystalRotation(const float* angles)
{
    float sx = 0.0f, cx = 0.0f, sy = 0.0f, cy = 0.0f, sz = 0.0f, cz = 0.0f;
    Math_SinCos(angles[0], &sx, &cx);
    Math_SinCos(angles[1], &sy, &cy);
    Math_SinCos(angles[2], &sz, &cz);
    return Matrix44{{{sy * sx * sz + cz * cy, sz * cx, sz * cy * sx - cz * sy, 0.0f},
                     {sy * sx * cz - sz * cy, cz * cx, cz * cy * sx + sz * sy, 0.0f},
                     {sy * cx, -sx, cy * cx, 0.0f},
                     {0.0f, 0.0f, 0.0f, 1.0f}}};
}
} // namespace

// 0x8249A728. With no shape the reach is 1 and the particles' height is left unset on the Xbox (0 here).
FxEffectFrozen::FxEffectFrozen(GameWorld* world, Entity* vehicle, float duration, const Vec4& at)
    : LinkedWorldObject(world, kFrozenType), crystals{}, shatterEffects{}, unk50C{}, followedTransform{}, particleShape{}, frozenVehicle(vehicle),
      frozenEntity(nullptr), timeLeft(duration), elapsedTime(0.0f), crystalModel(nullptr), crystalCount(0), endsWithTime(0), unk579{}, particleEffects{},
      slotCrystals{}, unk714{}, crystalTransforms{}
{
    center = vehicle->position;
    Vec4 min{};
    Vec4 max{};
    const float reach =
        Vehicle_GetBodyBox(vehicle, &min, &max, false) ? std::sqrt(max.z * max.z + max.x * max.x) : 1.0f;
    particleShape = Vec4{reach * 0.5f, max.y, reach * 0.5f, 0.0f};
    FxEffectFrozen_SpawnParticles(this);
    radius = kFrozenRadius;
    flags |= 2;
    AssetId id = 0;
    NamedAssets_Find("fxEffectFrozenCrystalModel", &id);
    crystalModel = ModelInstance_Create(&id, 0, nullptr, nullptr);
    FxEffectFrozen_PlaceCrystals(this, at, duration);

    FxRecordValues values{};
    values.objectCount = 1;
    values.objects[0] = vehicle;
    values.vectorCount = 1;
    values.vectors[0] = &at;
    values.floatCount = 1;
    values.floats[0] = duration;
    values.wordCount = 1;
    values.words[0] = 1;
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x8249A940. particleShape is left as Mem_Alloc gave it (zeroed here), though the particles are handed it.
FxEffectFrozen::FxEffectFrozen(GameWorld* world, Entity* entity, float duration)
    : LinkedWorldObject(world, kFrozenType), crystals{}, shatterEffects{}, unk50C{}, followedTransform{}, particleShape{}, frozenVehicle(nullptr),
      frozenEntity(entity), timeLeft(duration), elapsedTime(0.0f), crystalModel(nullptr), crystalCount(0), endsWithTime(0), unk579{}, particleEffects{},
      slotCrystals{}, unk714{}, crystalTransforms{}
{
    center = entity->position;
    FxEffectFrozen_SpawnParticles(this);
    radius = kFrozenRadius;
    flags |= 2;
    AssetId id = 0;
    NamedAssets_Find("fxEffectFrozenCrystalModel", &id);
    crystalModel = ModelInstance_Create(&id, 0, nullptr, nullptr);
    FxEffectFrozen_PlaceCrystals(this, center, duration);

    FxRecordValues values{};
    values.objectCount = 1;
    values.objects[0] = entity;
    values.floatCount = 1;
    values.floats[0] = duration;
    values.wordCount = 1;
    values.words[0] = 0;
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x8249AA70
// 0x8249A8E8 is its deleting form.
FxEffectFrozen::~FxEffectFrozen()
{
    DelayedRelease_Schedule(crystalModel);
    for (Effect*& effect : particleEffects)
    {
        if (effect)
        {
            EffectManager_RemoveEffect(world->effectManager, effect);
            effect = nullptr;
        }
    }
}

// 0x8249BB80. Each is handed particleShape as its parameter 15.
void FxEffectFrozen_SpawnParticles(FxEffectFrozen* effect)
{
    constexpr int32_t kShapeParam = 15;
    AssetId ids[2] = {};
    NamedAssets_Find("fxEffectFrozenParticles", &ids[0]);
    NamedAssets_Find("fxEffectFrozenParticles2", &ids[1]);
    for (int i = 0; i < 2; ++i)
    {
        Effect* const particles =
            World_SpawnEffect(effect->world, &ids[i], &effect->center, -1.0f, nullptr, nullptr, nullptr, nullptr);
        effect->particleEffects[i] = particles;
        if (particles)
            particles->instance->SetParameter(kShapeParam, reinterpret_cast<uintptr_t>(&effect->particleShape));
    }
}

// 0x8249B410. A vehicle with 25 blocks' worth or fewer tries every block, else each at 25 in that many. The entity's
// path also keeps its radius in a static the Xbox never reads.
void FxEffectFrozen_PlaceCrystals(FxEffectFrozen* effect, const Vec4& at, float duration)
{
    constexpr float kJitter = 0.6f;     // flt_8210050C
    constexpr float kHalfJitter = 0.3f; // flt_821003F8
    constexpr float kMinSize = 0.8f;    // flt_82100458
    constexpr float kStepFraction = 0.2f;         // flt_82100488
    constexpr float kNegativeStepFraction = -0.2f; // flt_82106EAC
    constexpr int32_t kEntityCrystals = 5;
    if (Entity* const vehicle = effect->frozenVehicle)
    {
        VehicleBlockGrid* const grid = &vehicle->blockGrid;
        if (grid->sizesAreStale)
            VehicleBlockGrid_UpdateBounds(grid);
        const int32_t blocks = grid->filledCellCount;
        const bool every = blocks <= kFrozenCrystals;
        const float chance = static_cast<float>(kFrozenCrystals) / static_cast<float>(blocks);
        const int32_t sizeX = VehicleBlockGrid_GetSize(grid, 0);
        const int32_t sizeY = VehicleBlockGrid_GetSize(grid, 1);
        const int32_t sizeZ = VehicleBlockGrid_GetSize(grid, 2);
        const Vec4 origin = TransformPoint(vehicle->inverseTransform, at);
        for (int32_t x = 0; x < sizeX; ++x)
        {
            for (int32_t y = 0; y < sizeY; ++y)
            {
                for (int32_t z = 0; z < sizeZ; ++z)
                {
                    const uint32_t packed = PackedGridPos_Make(x, y, z);
                    VehicleBlock* const block = VehicleBlockGrid_GetCell(grid, &packed);
                    if (effect->crystalCount >= kFrozenCrystals || !block)
                        continue;
                    if (!every && RandomUnit() > chance)
                        continue;
                    WorldMessageFreezeProperties message{};
                    WorldMessage_Init(&message, kObjMsgBanjoVehicleBlockGetFreezeProperties);
                    reinterpret_cast<WorldEntityObject*>(block)->HandleMessage(&message);
                    if (message.hidesCrystal)
                        continue;
                    Vec4 local{};
                    VehicleBlockGrid_GridPosToCentroidSpace(grid, &packed, &local);
                    const float jitterZ = RandomUnit();
                    const float jitterY = RandomUnit();
                    const float jitterX = RandomUnit();
                    FxEffectFrozen::Crystal& crystal = effect->crystals[effect->crystalCount];
                    crystal.position = Vec4{jitterX * kJitter + local.x - kHalfJitter,
                                         jitterY * kJitter + local.y - kHalfJitter,
                                         jitterZ * kJitter + local.z - kHalfJitter, 0.0f};
                    const float pitch = RandomUnit();
                    const float yaw = RandomUnit();
                    crystal.angles[0] = yaw * kFrozenTwoPi;
                    crystal.angles[1] = pitch * kFrozenTwoPi;
                    crystal.angles[2] = 0.0f;
                    const Vec4 offset = Sub(crystal.position, origin);
                    const float distance = std::sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
                    crystal.fullSize = RandomUnit() * kHalfJitter + kMinSize;
                    crystal.growDelay = distance * duration * kFrozenDelayScale;
                    crystal.isWhole = 1;
                    ++effect->crystalCount;
                }
            }
        }
    }
    else
    {
        Entity* const entity = effect->frozenEntity;
        const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
        const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
        const auto* const bounds = static_cast<const float*>(chunks->chunks[kModelBoundsSlot]);
        const float height = bounds[8];
        const float radius = bounds[9];
        Vec4 up{};
        Entity_GetUpAxis(entity, &up);
        const Vec4 dir = Vec3_Normalize(up);
        // v45 | v77 is taken as zero.
        Vec4 base{0.0f, 0.0f, 0.0f, 0.0f};
        if (entity->body->physicsKind == 1)
            base = Scale(dir, -radius);
        for (int32_t i = 0; i < kEntityCrystals && effect->crystalCount < kFrozenCrystals; ++i)
        {
            FxEffectFrozen::Crystal& crystal = effect->crystals[effect->crystalCount];
            crystal.position = Add(Scale(dir, height * kStepFraction * static_cast<float>(i)), base);
            const float spread = radius * kStepFraction - radius * kNegativeStepFraction;
            crystal.position.x = spread * RandomUnit() + crystal.position.x + radius * kNegativeStepFraction;
            crystal.position.y = spread * RandomUnit() + crystal.position.y + radius * kNegativeStepFraction;
            crystal.position.z = spread * RandomUnit() + crystal.position.z + radius * kNegativeStepFraction;
            const float pitch = RandomUnit();
            const float yaw = RandomUnit();
            crystal.angles[0] = yaw * kFrozenTwoPi;
            crystal.angles[1] = pitch * kFrozenTwoPi;
            crystal.angles[2] = 0.0f;
            crystal.fullSize = radius;
            crystal.growDelay = duration * kFrozenDelayScale;
            crystal.isWhole = 1;
            ++effect->crystalCount;
        }
    }
    NamedAssets_Find("fxEffectFrozenShatter", &effect->shatterEffects[0]);
    NamedAssets_Find("fxEffectFrozenShatter2", &effect->shatterEffects[1]);
    NamedAssets_Find("fxEffectFrozenShatter3", &effect->shatterEffects[2]);
}

// 0x8249AAD8. Follows its entity; crystals grow in over doubled time after their delays, then once the time left is
// below the time so far a vehicle's shatter as they shrink, and an entity's at its state 3.
int32_t FxEffectFrozen::Update(float frameTime, int32_t index)
{
    constexpr float kParticlesEnd = 2.0f; // the particles stop with this much time left
    Entity* const followed = frozenVehicle ? frozenVehicle : frozenEntity;
    if (!followed)
        return 1;
    center = followed->position;
    followedTransform = followed->transform;
    timeLeft -= frameTime;
    elapsedTime += frameTime;
    if (endsWithTime && timeLeft <= 0.0f)
        return 1;
    if (timeLeft < kParticlesEnd)
    {
        for (Effect*& particles : particleEffects)
        {
            if (particles)
            {
                EffectManager_RemoveEffect(world->effectManager, particles);
                particles = nullptr;
            }
        }
    }
    else if (!particleEffects[0])
    {
        FxEffectFrozen_SpawnParticles(this);
    }
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    for (Effect* const particles : particleEffects)
    {
        if (!particles)
            continue;
        Effect* const target = particles->instance->ownerEffect;
        target->position = center;
        target->placedPosition = center;
        target->axis = up;
        target->placedAxis = up;
    }

    const float time = std::min(timeLeft, elapsedTime) * 2.0f;
    const bool shrinking = timeLeft < elapsedTime;
    for (int32_t k = 0; k < crystalCount; ++k)
    {
        Crystal& crystal = crystals[k];
        if (crystal.isWhole)
        {
            const float grown = std::min(time - crystal.growDelay, 1.0f);
            const bool shatter = frozenVehicle ? shrinking && grown < 1.0f : frozenEntity->body->freezePhase == 3;
            if (shatter)
            {
                const Vec4 position = TransformPoint(followedTransform, crystal.position);
                for (const AssetId& id : shatterEffects)
                {
                    if (id)
                        World_SpawnEffect(world, &id, &position, 1.0f, nullptr, nullptr, nullptr, nullptr);
                }
                crystal.isWhole = 0;
            }
            else if (grown <= 0.0f || (shrinking && grown != 1.0f))
            {
                crystal.currentSize = 0.0f;
            }
            else
            {
                crystal.currentSize = (0.5f - Math_PolynomialCos(grown * kPi) * 0.5f) * crystal.fullSize;
            }
        }
        slotCrystals[index][k] = Shown{crystal.isWhole, crystal.currentSize};
    }
    return 0;
}

// 0x8249ADE8. Linear filtering and the fetch constants' bits 23 and 24 set to 1 on samplers 0 to 5.
void FxEffectFrozen::BeginDraw(const RenderFrameMessage* message)
{
    D3DDevice* const device = message->drawContext->device;
    device->rasterMode = (device->rasterMode & ~7u) | 2;
    device->dirtyStates |= 0x40;
    for (uint32_t sampler = 0; sampler < 6; ++sampler)
    {
        D3DDevice_SetSamplerMinFilter(device, sampler, 1);
        D3DDevice_SetSamplerMagFilter(device, sampler, 1);
        uint32_t& fetch3 = device->fetchConstants[sampler][3];
        fetch3 = (fetch3 & ~0x01800000u) | 0x00800000u;
        device->dirtyFetchConstants |= 1ull << (31 - sampler);
    }
}

// 0x8249AE78. Draws each shown crystal turned, scaled and placed in the entity's space, in mode 4 and then mode 8,
// with only the colour channels written. The Xbox's row 3 select mask is v35 | v67, taken as w alone.
void FxEffectFrozen::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint64_t kColourWriteDirty = 1ull << 37;
    if (!frozenVehicle && !frozenEntity)
        return;
    D3DDevice* const device = message->drawContext->device;
    RenderFrameMessage first{};
    first.drawContext = message->drawContext;
    first.drawMode = 4;
    first.boneSlot = message->boneSlot;
    first.viewport = message->viewport;
    first.color = Vec4{kVecOne.x, kVecOne.y, kVecOne.z, kVecOne.w};
    first.skipsAttachments = 0;
    first.tintPulse = 0.0f;
    first.drawFlags = 0;
    RenderFrameMessage second = first;
    second.drawMode = 8;

    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->colourWriteMask = 7;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 7u : 0u);
    device->dirtyStates |= kColourWriteDirty;
    for (int32_t k = 0; k < crystalCount; ++k)
    {
        const Shown& shown = slotCrystals[slot][k];
        if (!shown.isWhole || !(shown.size > 0.0f))
            continue;
        const Crystal& crystal = crystals[k];
        Matrix44 local = Matrix44_Multiply(FrozenCrystalRotation(crystal.angles),
                                           Matrix44_Scaling(shown.size, shown.size, shown.size));
        local.r[3] = Vec4{crystal.position.x, crystal.position.y, crystal.position.z, 1.0f};
        crystalTransforms[k] = Matrix44_Multiply(local, followedTransform);
        ModelInstance_Draw(crystalModel, &first, &crystalTransforms[k], 1, 0, -1);
    }
    for (int32_t k = 0; k < crystalCount; ++k)
    {
        const Shown& shown = slotCrystals[slot][k];
        if (shown.isWhole && shown.size > 0.0f)
            ModelInstance_Draw(crystalModel, &second, &crystalTransforms[k], 1, 0, -1);
    }
    device->colourWriteMask = 15;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 15u : 0u);
    device->dirtyStates |= kColourWriteDirty;
}

// 0x8249B3D0. Lets go of its vehicle or entity once it's removed.
void FxEffectFrozen::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type != kObjMsgSceneAvatarRemoved)
        return;
    const void* const object = static_cast<const WorldMessageObject*>(base)->object;
    if (object == frozenVehicle)
        frozenVehicle = nullptr;
    if (object == frozenEntity)
        frozenEntity = nullptr;
}

namespace
{
constexpr int32_t kWrenchType = 18;
constexpr int kStrandPoints = 32;
constexpr int kSidePoints = 11;
constexpr float kStrandStep = 0.032258064f; // a 31st

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Min4(const Vec4& a, const Vec4& b)
{
    return Vec4{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w)};
}

Vec4 Max4(const Vec4& a, const Vec4& b)
{
    return Vec4{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)};
}

// The middle of the entity's local box, through its transform.
Vec4 BoxMiddle(const Entity* entity)
{
    return TransformPoint(entity->transform, Add(Scale(Sub(entity->localBoxMax, entity->localBoxMin), 0.5f), entity->localBoxMin));
}
} // namespace

// 0x82307258
GravityGunBeam::GravityGunBeam(GameWorld* world, Entity* from, Entity* to, int32_t colour, int32_t bolts,
                             int32_t follow, bool light, const Vec4* target, bool offset)
    : LinkedWorldObject(world, kWrenchType), fromEntity(from), toEntity(to), scroll(0.0f), hasFixedEnd(0), colourKind(colour),
      followMode(follow), hasNoEntities(!from && !to), mayStep(0), isStopped(0), lightFade(0.0f)
{
    if (target)
    {
        fixedEnd = *target;
        hasFixedEnd = 1;
    }
    defaultLeaveDirection = offset ? Sub(to->position, from->position) : Vec4{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    AssetId texture = 0;
    beamTexture = NamedAssets_Find("gravityGunTexture", &texture) ? static_cast<TextureAsset*>(Asset_Get(&texture, 0))
                                                             : nullptr;
    boltTexture = NamedAssets_Find("electricbolt", &texture) ? static_cast<TextureAsset*>(Asset_Get(&texture, 0))
                                                        : nullptr;
    if (bolts > 0)
    {
        boltCount = bolts;
    }
    else
    {
        const float size = to->modelScale * to->sphereRadius * to->scaleZ;
        boltCount = size > 12.0f ? 3 : size > 6.0f ? 2 : 1;
    }
    std::memset(beams, 0, sizeof(beams));
    if (!hasNoEntities)
    {
        GravityGunBeam_UpdateLocators(this, false);
        GravityGunBeam_SnapBoltsToTargets(this);
    }
    static const Vec4 kZero = {0.0f, 0.0f, 0.0f, 0.0f}; // v77
    lightHandle = light ? FxGravityGun_AddEntry(world->environment, &kZero, &kZero, 0.1f, 0.1f, 0) : -1;
    if (fromEntity && fromEntity->model)
        ModelEffects_StartByName(this->world, reinterpret_cast<ModelInstance*>(fromEntity->model), "wrenchidle1", 0.0f);
    drawDistance = 100.0f;
    FxRecordValues values{};
    values.objectCount = 2;
    values.objects[0] = from;
    values.objects[1] = to;
    values.vectorCount = 1;
    values.vectors[0] = target;
    values.wordCount = 4;
    values.words[0] = static_cast<uint32_t>(colour);
    values.words[1] = static_cast<uint32_t>(bolts);
    values.words[2] = static_cast<uint32_t>(follow);
    values.words[3] = offset;
    LevelScript_AddWorldEffect(nullptr, this, values);
    if (to)
        LevelScript_RecordTransform(to, false);
}

// 0x82307600
GravityGunBeam::~GravityGunBeam()
{
    if (beamTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, beamTexture);
    if (boltTexture)
        WorldObjectHolder_HoldAsset(world->objectHolder, boltTexture);
    if (lightHandle != -1)
    {
        FxGravityGun_RemoveEntry(world->environment, lightHandle);
        lightHandle = -1;
    }
}

// 0x82307698. Steps the bolts and beams and flickers the light round the bounds' middle; done once stopped and the
// light has faded.
int32_t GravityGunBeam::Update(float frameTime, int32_t index)
{
    constexpr float kJitter = 0.23999999f;
    constexpr float kFlicker = 0.079999983f;
    constexpr float kFlickerBase = 0.95999998f;
    Values& values = slotValues[index];
    values.wasStepped = 0;
    if (!hasNoEntities)
    {
        if (!fromEntity)
            return 1;
        if (!toEntity && !hasFixedEnd)
            return isStopped;
        GravityGunBeam_UpdateLocators(this, false);
    }
    if (hasNoEntities && !mayStep)
        return isStopped;
    values.wasStepped = 1;
    const float wobble = std::min(Length3(Sub(start, end)) * 0.3f, 0.2f);
    for (int32_t k = 0; k < boltCount; ++k)
    {
        GravityGunBeam_SetStrandTargets(this, k, nullptr);
        GravityGunBeam_StepStrand(this, &boltStrands[k], &values.bolts[k], frameTime, wobble);
    }
    const Values& other = slotValues[1 - index];
    GravityGunBeam_StepBeam(this, &beams[0], &values.firstBeam, &other.firstBeam, frameTime);
    GravityGunBeam_StepBeam(this, &beams[1], &values.secondBeam, &other.secondBeam, frameTime);
    values.drawsFirstBeam = beams[0].isShown && beams[0].isLaid;
    values.drawsSecondBeam = beams[1].isShown && beams[1].isLaid;
    if (frameTime > 0.0f)
    {
        scroll += frameTime * 3.0f;
        if (scroll > 1.0f)
            scroll -= 1.0f;
        values.sideStart = RandomUnit();
        beams[0].isShown = 0;
        beams[1].isShown = 0;
        hasFixedEnd = 0;
        if (lightHandle != -1)
        {
            WorldEnvironment* const environment = world->environment;
            if (isStopped)
            {
                lightFade = std::max(lightFade - frameTime * 2.0f, 0.0f);
                isShown = 0;
                isShownSecond = 0;
                flags |= 4;
            }
            else
            {
                lightFade = std::min(lightFade + frameTime * 2.0f, 1.0f);
            }
            Vec4 position = center;
            position.x = RandomUnit() * kJitter + position.x - 0.12f;
            position.y = RandomUnit() * kJitter + position.y - 0.12f;
            position.z = RandomUnit() * kJitter + position.z - 0.12f;
            WorldEnvironmentLight& light = environment->lights[environment->lightOfHandle[lightHandle]];
            light.position = position;
            light.hasChanged = 1;
            Vec4 colour = colourKind == 1   ? Vec4{0.4f, 0.4f, 0.9f, 0.0f}
                          : colourKind == 2 ? Vec4{0.9f, 0.2f, 0.2f, 0.0f}
                                       : Vec4{0.8f, 0.8f, 0.2f, 0.0f};
            const float strength = lightFade * 0.5f;
            colour.x = (RandomUnit() * kFlicker + kFlickerBase) * colour.x * strength;
            colour.y = (RandomUnit() * kFlicker + kFlickerBase) * colour.y * strength;
            colour.z = (RandomUnit() * kFlicker + kFlickerBase) * colour.z * strength;
            light.color = colour;
            light.hasChanged = 1;
            const float radius = std::clamp(this->radius, 1.0f, 5.0f) * 4.0f;
            light.radius = radius;
            light.hasChanged = 1;
            light.innerRadius = radius * 0.3f;
            light.hasChanged = 1;
        }
    }
    else
    {
        values.sideStart = 0.0f;
    }
    values.scroll = scroll;
    values.boltCount = boltCount;
    return isStopped && (lightHandle == -1 || lightFade <= 0.0f);
}

// 0x82307D48. Alpha tested over 5/255 through the vertex colour; Draw binds the textures and pixel shaders.
void GravityGunBeam::BeginDraw(const RenderFrameMessage* message)
{
    constexpr uint64_t kSampler0 = 1ull << 31;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->depthStencil &= ~4u;
    device->dirtyStates |= 0x800;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaReference = 5.0f / 255.0f; // flt_8210A24C
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetBlendOpAlpha(device, 0);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 7);
    uint32_t& fetch = device->fetchConstants[0][0];
    fetch &= ~0x1C00u;
    device->dirtyFetchConstants |= kSampler0;
    fetch &= ~0xE000u;
    device->dirtyFetchConstants |= kSampler0;
    D3DDevice_SetVertexShader(device, g_vertexShaders[0]);
    device->vertexDeclaration = g_positionTextureColourDecl;
    device->dirtyStates |= 0x80000;
    DrawContext_SetWorldViewProjection(context, nullptr);
}

// 0x82307E88. The bolts' and shown beams' ribbons through "modulatedxt1asalpha", then their side strands through
// "modulatetexturediffuse" with the colour write mask and blend changed.
void GravityGunBeam::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint32_t kTriangleStrip = 6;
    constexpr uint32_t kRibbonVertices = 128;
    constexpr uint8_t kBoltAlpha = 0xA0;
    constexpr uint8_t kBeamAlpha = 0xBE;
    constexpr uint8_t kStrandAlpha = 0xB4;
    const Values& values = slotValues[slot];
    if (!values.wasStepped)
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    TextureResource_BindToSampler(beamTexture, 0, device);
    D3DDevice_SetPixelShader(device, g_dxt1AsAlphaPixelShader);
    D3DDevice_SetBlendFactor(device, 0x64000000);
    const Vec4 eye = context->viewDirection;
    const auto ribbon = [&](const Vec4* points, int32_t colour, uint8_t alpha, float width) {
        void* vertices = D3DDevice_BeginVertices(device, kTriangleStrip, kRibbonVertices, sizeof(ColourVertex));
        if (!vertices)
            return;
        GravityGunBeam_PutRibbonHalf(this, &vertices, points, false, slot, colour, alpha, width, eye);
        GravityGunBeam_PutRibbonHalf(this, &vertices, points, true, slot, colour, alpha, width, eye);
        device->commandPosition = device->verticesEnd;
    };
    const float boltWidth = followMode ? 0.3f : 0.15f;
    for (int32_t k = 0; k < values.boltCount; ++k)
        ribbon(values.bolts[k].points, colourKind, kBoltAlpha, boltWidth);
    if (values.drawsFirstBeam)
        ribbon(values.firstBeam.points, 1, kBeamAlpha, 0.2f);
    if (values.drawsSecondBeam)
        ribbon(values.secondBeam.points, 2, kBeamAlpha, 0.2f);

    device->stencilEnabled = 1;
    device->depthStencil = (device->depthStencil & ~1u) | (device->depthStencilSurface ? 1u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil = (device->depthStencil & ~0x1C000u) | 0x8000u;
    device->dirtyStates |= 0x800;
    device->depthStencil |= 0x700;
    device->dirtyStates |= 0x800;
    device->stencilMasks = (device->stencilMasks & 0xFF000000u) | 0x808080u;
    device->dirtyStates |= 0x10000000;
    TextureResource_BindToSampler(boltTexture, 0, device);
    D3DDevice_SetPixelShader(device, g_textureDiffusePixelShader);
    D3DDevice_SetBlendFactor(device, 0xB4000000);
    const float strandWidth = followMode ? 0.1f : 0.05f;
    for (int32_t k = 0; k < values.boltCount; ++k)
        GravityGunBeam_DrawSideStrands(this, device, values.bolts[k].sidePoints, slot, colourKind, kStrandAlpha,
                                          strandWidth, eye);
    if (values.drawsFirstBeam)
        GravityGunBeam_DrawSideStrands(this, device, values.firstBeam.sidePoints, slot, 1, kBeamAlpha, 0.07f, eye);
    if (values.drawsSecondBeam)
        GravityGunBeam_DrawSideStrands(this, device, values.secondBeam.sidePoints, slot, 2, kBeamAlpha, 0.07f, eye);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 0);
    device->stencilEnabled = 0;
    device->depthStencil &= ~1u;
    device->dirtyStates |= 0x20800;
}

// 0x823082C0. Lets go of either entity once it's removed, and its light when the scene ends.
void GravityGunBeam::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type == kObjMsgSceneAvatarRemoved)
    {
        const void* const object = static_cast<const WorldMessageObject*>(base)->object;
        if (object == fromEntity)
            fromEntity = nullptr;
        if (object == toEntity)
            toEntity = nullptr;
    }
    else if (base->type == kObjMsgSceneEnd && lightHandle != -1)
    {
        FxGravityGun_RemoveEntry(world->environment, lightHandle);
        lightHandle = -1;
    }
}

// 0x823083A8
void GravityGunBeam_UpdateLocators(GravityGunBeam* effect, bool fixedEnds)
{
    if (fixedEnds)
    {
        effect->leaveDirection = Sub(effect->end, effect->start);
    }
    else
    {
        const Entity* const from = effect->fromEntity;
        const auto* const fromModel = reinterpret_cast<const ModelInstance*>(from->model);
        if (!fromModel || !ModelInstance_FindNamedPoint(fromModel, effect->world, "swordtrail", &from->transform,
                                                        &effect->start, &effect->leaveDirection, nullptr))
        {
            effect->start = BoxMiddle(from);
            effect->leaveDirection = effect->defaultLeaveDirection;
        }
        if (effect->hasFixedEnd)
        {
            effect->end = effect->fixedEnd;
        }
        else if (const Entity* const to = effect->toEntity)
        {
            const auto* const toModel = reinterpret_cast<const ModelInstance*>(to->model);
            if (!toModel || !ModelInstance_FindNamedPoint(toModel, effect->world, "wrenchtarget", &to->transform,
                                                          &effect->end, nullptr, nullptr))
                effect->end = BoxMiddle(to);
        }
        else
        {
            effect->end = effect->start;
        }
    }
    Vec4 low = Min4(effect->start, effect->end);
    Vec4 high = Max4(effect->start, effect->end);
    for (const GravityGunBeam::Beam& beam : effect->beams)
    {
        if (!beam.isShown)
            continue;
        low = Min4(low, beam.start);
        high = Max4(high, beam.start);
        if (beam.hasEnd)
        {
            low = Min4(low, beam.end);
            high = Max4(high, beam.end);
        }
    }
    effect->center = Scale(Add(low, high), 0.5f);
    effect->radius = Length3(Sub(low, high)) * 0.5f;
}

// 0x82308640. Each target is a point of a quadratic curve: the line from the start bent towards the control
// direction, which the strand leaves the start along.
void GravityGunBeam_SetStrandTargets(GravityGunBeam* effect, int32_t bolt, GravityGunBeam::Beam* beam)
{
    constexpr float kBend = 0.3f; // unk_821003C8
    Vec4 origin;
    Vec4 end;
    Vec4 control;
    GravityGunBeam::Point* points;
    if (beam)
    {
        origin = beam->hasEnd ? beam->end : effect->end;
        end = beam->start;
        const Vec4 out = Normalise3(Sub(beam->start, effect->end));
        const Vec4 leave = Normalise3(Sub(beam->leaveTo, beam->leaveFrom));
        control = Normalise3(Add(Scale(Sub(leave, out), kBend), out));
        points = beam->strand.points;
    }
    else
    {
        origin = effect->start;
        end = effect->end;
        control = effect->leaveDirection;
        if (effect->boltCount > 1 && bolt < 2)
        {
            const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
            Vec4 side = Cross(Sub(effect->end, effect->start), up);
            if (bolt == 0)
                side = Vec4{-side.x, -side.y, -side.z, -side.w};
            control = Normalise3(Add(control, side));
        }
        points = effect->boltStrands[bolt].points;
    }
    const Vec4 line = Sub(end, origin);
    const Vec4 reach = Scale(control, Length3(line));
    for (int i = 0; i < kStrandPoints; ++i)
    {
        const float t = static_cast<float>(i) * kStrandStep;
        const Vec4 bent = Add(Scale(reach, t), origin);
        const Vec4 straight = Add(Scale(line, t), origin);
        points[i].target = Add(Scale(Sub(straight, bent), t), bent);
    }
}

// 0x82308D78
void GravityGunBeam_SnapBoltsToTargets(GravityGunBeam* effect)
{
    for (int32_t k = 0; k < effect->boltCount; ++k)
    {
        GravityGunBeam_SetStrandTargets(effect, k, nullptr);
        GravityGunBeam::Strand& strand = effect->boltStrands[k];
        for (GravityGunBeam::Point& point : strand.points)
        {
            point.velocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
            point.position = point.target;
        }
        for (Vec4& wobble : strand.sideDrifts)
            wobble = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    }
}

// 0x82308E10. The inner points spring to their targets, capped at 200 a second on each axis; the first five ease
// from their targets. Every third drawn point carries both side strands, which drift to a random offset across it.
void GravityGunBeam_StepStrand(GravityGunBeam* effect, GravityGunBeam::Strand* strand, GravityGunBeam::Drawn* drawn,
                          float frameTime, float wobble)
{
    constexpr float kEase = 0.6f;       // unk_82102F40
    constexpr float kSpring = 40.0f;    // flt_820FF518
    constexpr float kMaxSpeed = 200.0f; // unk_820FF448's bounds
    constexpr float kEaseStep = 1.0f / 6.0f; // flt_821098A0
    constexpr float kDrift = 0.7f;      // unk_82100478
    constexpr int kEased = 6;
    constexpr int kSpacing = 3;
    const bool step = frameTime > 0.0f;
    const float eased = Frame_ShareOver(kEase, frameTime);
    const float drifted = Frame_KeepOver(kDrift, frameTime);
    if (step) // the drift stays as wide when it's picked more often
        wobble *= std::sqrt((1.0f - kDrift) / (1.0f + kDrift) * (1.0f + drifted) / (1.0f - drifted));
    GravityGunBeam::Point* const points = strand->points;
    drawn->points[0] = points[0].target;
    drawn->points[kStrandPoints - 1] = points[kStrandPoints - 1].target;
    for (int i = 1; i < kStrandPoints - 1; ++i)
    {
        GravityGunBeam::Point& point = points[i];
        if (step)
        {
            if (effect->followMode == 1)
                point.position = Add(Scale(Sub(point.target, point.position), eased), point.position);
            else if (effect->followMode == 2)
                point.position = point.target;
            const Vec4 pull = Sub(point.target, point.position);
            if (Dot3(pull, point.velocity) < 0.0f)
                point.velocity = Scale(point.velocity, Frame_KeepOver(0.5f, frameTime));
            Vec4 velocity = Add(Scale(pull, Length3(pull) * frameTime * kSpring), point.velocity);
            velocity.x = std::max(std::min(velocity.x, kMaxSpeed), -kMaxSpeed);
            velocity.y = std::max(std::min(velocity.y, kMaxSpeed), -kMaxSpeed);
            velocity.z = std::max(std::min(velocity.z, kMaxSpeed), -kMaxSpeed);
            velocity.w = 0.0f;
            point.velocity = velocity;
            point.position = Add(Scale(velocity, frameTime), point.position);
        }
        drawn->points[i] = i < kEased
                              ? Add(Scale(Sub(point.position, point.target), static_cast<float>(i) * kEaseStep), point.target)
                              : point.position;
    }
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    for (int side = 0; side < 2; ++side)
    {
        Vec4* const drift = strand->sideDrifts + side * kSidePoints;
        Vec4* const out = drawn->sidePoints + side * kSidePoints;
        out[0] = points[0].target;
        out[kSidePoints - 1] = points[kStrandPoints - 1].target;
        for (int j = 1; j < kSidePoints - 1; ++j)
        {
            const Vec4& at = drawn->points[j * kSpacing];
            if (step)
            {
                const Vec4 along = Sub(drawn->points[j * kSpacing + 1], at);
                const Vec4 across = Normalise3(Cross(along, up));
                const Vec4 over = Normalise3(Cross(along, across));
                const float a = (wobble + wobble) * RandomUnit() - wobble;
                const float b = (wobble + wobble) * RandomUnit() - wobble;
                const Vec4 offset = Add(Scale(over, a), Scale(across, b));
                drift[j] = Add(Scale(Sub(drift[j], offset), drifted), offset);
            }
            out[j] = Add(at, drift[j]);
        }
    }
}

// 0x82307C78. A shown beam starts laid from its start, then leaves along the other slot's last drawn segment.
void GravityGunBeam_StepBeam(GravityGunBeam* effect, GravityGunBeam::Beam* beam, GravityGunBeam::Drawn* drawn,
                              const GravityGunBeam::Drawn* other, float frameTime)
{
    if (!beam->isShown)
    {
        beam->isLaid = 0;
        return;
    }
    if (!beam->isLaid)
    {
        beam->leaveFrom = beam->start;
        beam->leaveTo = beam->start;
    }
    else
    {
        beam->leaveFrom = other->points[kStrandPoints - 2];
        beam->leaveTo = other->points[kStrandPoints - 1];
    }
    GravityGunBeam_SetStrandTargets(effect, 0, beam);
    if (!beam->isLaid)
    {
        for (GravityGunBeam::Point& point : beam->strand.points)
        {
            point.position = point.target;
            point.velocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        }
        beam->isLaid = 1;
    }
    GravityGunBeam_StepStrand(effect, &beam->strand, drawn, frameTime, 0.3f);
}

// 0x82308878. Pairs of an edge vertex pushed across the view and a middle vertex on the strand, fading in over the
// first points; side 1 runs back down the other edge.
void GravityGunBeam_PutRibbonHalf(GravityGunBeam* effect, void** vertices, const Vec4* points, bool side, int32_t slot,
                              int32_t colour, uint8_t alpha, float width, const Vec4& eye)
{
    constexpr float kColourStep = 0.03125f;
    constexpr float kTextureStep = 0.0625f;
    uint32_t edge;
    uint32_t outer;
    uint32_t inner;
    if (colour == 1)
    {
        edge = 0x000000FF;
        outer = 0x5050FF00;
        inner = 0xC8C8FF00;
    }
    else if (colour == 2)
    {
        edge = 0x00FF8000;
        outer = 0xFF0A0F00;
        inner = 0xFF323C00;
    }
    else
    {
        edge = 0x00FF0000;
        outer = 0xFF822800;
        inner = 0xFFFF1400;
    }
    const float halfWidth = side ? -width : width;
    const float edgeU = side ? 0.0f : 1.0f;
    const int first = side ? kStrandPoints - 1 : 0;
    const int stop = side ? -1 : kStrandPoints;
    const int direction = side ? -1 : 1;
    const float scroll = effect->slotValues[slot].scroll;
    auto* vertex = static_cast<ColourVertex*>(*vertices);
    for (int i = first; i != stop; i += direction)
    {
        const int from = i == kStrandPoints - 1 ? kStrandPoints - 2 : i;
        const Vec4 across = Scale(Normalise3(Cross(eye, Sub(points[from + 1], points[from]))), halfWidth);
        uint32_t fade = 0;
        if (i != kStrandPoints - 1)
        {
            const float ramp = 1.0f - static_cast<float>(i) * 0.5f >= 0.0f ? static_cast<float>(i) * 0.5f : 1.0f;
            fade = static_cast<uint8_t>(static_cast<int32_t>(static_cast<float>(alpha) * ramp));
        }
        const uint32_t middle =
            std::rotr(ScreenEffects_LerpColor(outer | fade, inner | fade, static_cast<float>(i) * kColourStep), 8);
        const float v = static_cast<float>(i) * kTextureStep - scroll;
        vertex = PutColourVertices(vertex, 1, Sub(points[i], across), edgeU, v, edge);
        vertex = PutColourVertices(vertex, 1, points[i], 0.5f, v, middle);
    }
    *vertices = vertex;
}

// 0x82308B38. A strip per side strand, pushed both ways across the view, clear at its start.
void GravityGunBeam_DrawSideStrands(GravityGunBeam* effect, D3DDevice* device, const Vec4* points, int32_t slot,
                                       int32_t colour, uint8_t alpha, float width, const Vec4& eye)
{
    constexpr uint32_t kTriangleStrip = 6;
    constexpr float kTextureStep = 0.3125f;
    const uint32_t tint = colour == 1 ? 0xB0B0FFu : colour == 2 ? 0xFFA0A0u : 0xA0A070u;
    const float scroll = effect->slotValues[slot].sideStart;
    for (int base = 0; base < 2 * kSidePoints; base += kSidePoints)
    {
        auto* vertex = static_cast<ColourVertex*>(
            D3DDevice_BeginVertices(device, kTriangleStrip, kSidePoints * 2, sizeof(ColourVertex)));
        if (!vertex)
            continue;
        const Vec4* const strand = points + base;
        for (int i = 0; i < kSidePoints; ++i)
        {
            const int from = i == kSidePoints - 1 ? kSidePoints - 2 : i;
            const Vec4 across = Scale(Normalise3(Cross(eye, Sub(strand[from + 1], strand[from]))), width);
            const uint32_t shade = static_cast<uint32_t>(i ? alpha : 0) << 24 | tint;
            const float u = static_cast<float>(i) * kTextureStep - scroll;
            vertex = PutColourVertices(vertex, 1, Sub(strand[i], across), u, 0.0f, shade);
            vertex = PutColourVertices(vertex, 1, Add(strand[i], across), u, 1.0f, shade);
        }
        device->commandPosition = device->verticesEnd;
    }
}

namespace
{
constexpr int32_t kGenerateType = 4;
constexpr uint32_t kGenerateFormat = 0x18280186;
constexpr int kGridSide = 28;
constexpr int kSquares = kGridSide * kGridSide;
constexpr float kGridStep = 0.035714287f; // a 28th
constexpr int32_t kQuadsPerBatch = 255;

// A square's corner: its position packed 10:10:10 into the bounds, then its texture coordinates as halves.
struct GenerateVertex
{
    uint32_t packedPosition; // 0x00
    uint32_t packedUv;       // 0x04, u then v
};
static_assert(sizeof(GenerateVertex) == 8);

// IEEE half precision rounded to nearest even, as vpkd3d128's float16 pack gives it.
uint16_t FloatToHalf(float value)
{
    const uint32_t bits = std::bit_cast<uint32_t>(value);
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const uint32_t biased = (bits >> 23) & 0xFFu;
    uint32_t mantissa = bits & 0x7FFFFFu;
    if (biased == 0xFFu)
        return static_cast<uint16_t>(sign | 0x7C00u | (mantissa ? 0x200u : 0u));
    const int32_t exponent = static_cast<int32_t>(biased) - 127 + 15;
    if (exponent >= 31)
        return static_cast<uint16_t>(sign | 0x7C00u);
    uint32_t shift = 13;
    uint32_t half = static_cast<uint32_t>(exponent) << 10;
    if (exponent <= 0)
    {
        if (exponent < -10)
            return static_cast<uint16_t>(sign);
        mantissa |= 0x800000u;
        shift = static_cast<uint32_t>(14 - exponent);
        half = 0;
    }
    half |= mantissa >> shift;
    const uint32_t rest = mantissa & ((1u << shift) - 1u);
    const uint32_t halfway = 1u << (shift - 1u);
    if (rest > halfway || (rest == halfway && (half & 1u)))
        ++half;
    return static_cast<uint16_t>(sign | half);
}

// p's offset into the bounds as 10:10:10, y and z negated, the way "texturewithoffset" unpacks it.
uint32_t PackGeneratePosition(const Vec4& p, const Vec4& low, float inverseSize)
{
    const auto x = static_cast<uint32_t>(static_cast<int32_t>((p.x - low.x) * inverseSize * 1023.0f));
    const auto y = static_cast<uint32_t>(static_cast<int32_t>((p.y - low.y) * inverseSize * -1023.0f));
    const auto z = static_cast<uint32_t>(static_cast<int32_t>((p.z - low.z) * inverseSize * -1023.0f));
    return x - (((z << 10) + y) << 10);
}

GenerateVertex* PutGenerateVertex(GenerateVertex* vertex, const Vec4& p, const Vec4& low, float inverseSize, float u,
                                  float v)
{
    vertex->packedPosition = PackGeneratePosition(p, low, inverseSize);
    vertex->packedUv = VertexHalves(FloatToHalf(u), FloatToHalf(v));
    return vertex + 1;
}

// The entity's first bone's matrix, or null without an anim player or that bone.
const Matrix44* FirstBoneMatrix(const Entity* entity)
{
    if (!entity->animPlayer)
        return nullptr;
    const int32_t bone = Entity_GetSkeletonBoneIndex(entity, 0);
    return bone == -1 ? nullptr : &entity->animPlayer->boneMatrices[bone];
}

// The longest of the matrix's x, y and z columns; the Xbox's lengths are refined reciprocal square root estimates.
float LargestColumnScale(const Matrix44& m)
{
    const float x = std::sqrt(m.r[0].x * m.r[0].x + m.r[1].x * m.r[1].x + m.r[2].x * m.r[2].x);
    const float y = std::sqrt(m.r[0].y * m.r[0].y + m.r[1].y * m.r[1].y + m.r[2].y * m.r[2].y);
    const float z = std::sqrt(m.r[0].z * m.r[0].z + m.r[1].z * m.r[1].z + m.r[2].z * m.r[2].z);
    return std::max(x, std::max(y, z));
}
} // namespace

// 0x823062A0
EntityGenerateEffect::EntityGenerateEffect(GameWorld* world, Entity* target, Entity* vehicle, float spread, float window,
                             float wait, int32_t size, float rise, int32_t centred)
    : LinkedWorldObject(world, kGenerateType), elapsedTime(0.0f), isTextureDrawn(0), isDone(0), madeEntity(target), madeVehicle(vehicle),
      waitTimeLeft(wait), areTimesMade(0), rowSpread(spread), isEntityInScene(0), centresOnBone(centred)
{
    if (target)
        target->stateFlags |= 1;
    if (vehicle)
        vehicle->stateFlags |= 1;
    entityTexture = D3DDevice_CreateTexture(static_cast<uint32_t>(size), static_cast<uint32_t>(size), 1, 1, 0,
                                     kGenerateFormat, 0, 3);
    squareDuration = window;
    duration = spread + window + 0.5f;
    Entity* const entity = target ? target : vehicle;
    EntityGenerateEffect_InitParticleDelays(this, entity, spread);
    center = entity->position;
    riseHeight = rise;
    isEntityInScene = entity->world != nullptr;
    flags |= 2;
    FxRecordValues values{};
    values.objectCount = 1;
    values.objects[0] = entity;
    values.floatCount = 2;
    values.floats[0] = spread;
    values.floats[1] = window;
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x823064C8. Tells the entity it's done when it was in the scene.
EntityGenerateEffect::~EntityGenerateEffect()
{
    if (entityTexture)
        Resource_UnbindAndRelease(&entityTexture);
    if ((madeEntity || madeVehicle) && isEntityInScene)
    {
        Entity* const entity = madeEntity ? madeEntity : madeVehicle;
        WorldMessageObject message;
        WorldMessage_Init(&message, kObjMsgEffectGenerateDone);
        message.object = entity;
        reinterpret_cast<WorldEntityObject*>(entity)->HandleMessage(&message);
    }
}

// 0x82306588. After the wait, counts the squares going and shows the entities again once all have gone; done the
// frame after, or once both entities are gone.
int32_t EntityGenerateEffect::Update(float frameTime, int32_t index)
{
    Values& values = slotValues[index];
    values.drawnModelCount = 0;
    if ((!madeEntity && !madeVehicle) || isDone)
        return 1;
    if (waitTimeLeft > 0.0f)
    {
        waitTimeLeft -= frameTime;
        return 0;
    }
    values.areTimesMade = areTimesMade;
    if (!areTimesMade)
        return 0;
    elapsedTime += frameTime;
    const float time = elapsedTime;
    goingCount = 0;
    bool gone = true;
    for (const float delay : squareTimes)
    {
        const float left = delay - time;
        if (left > 0.0f)
            gone = false;
        if (left < squareDuration)
            ++goingCount;
    }
    const float part = (duration - time) / duration;
    partLeft = -part >= 0.0f ? 0.0f : part;
    if (gone)
    {
        const LevelScript* const script = Level_CurrentScript();
        if (!(script && script->isReplay))
        {
            if (madeEntity && madeEntity->world)
                avatar_Show(madeEntity, world);
            if (madeVehicle && madeVehicle->world)
                avatar_Show(madeVehicle, world);
        }
        isDone = 1;
    }
    std::memcpy(values.squareTimes, squareTimes, sizeof(squareTimes));
    values.partLeft = partLeft;
    values.elapsedTime = elapsedTime;
    values.goingCount = goingCount;
    if (madeEntity)
    {
        values.drawnModelCount = madeEntity->world ? ModelDrawEntry_FillFromEntity(values.drawnModels, madeEntity, 0.0f) : 0;
        if (centresOnBone)
            Entity_GetBoneCentredSphere(madeEntity, &values.entityCentre, &values.entityRadius);
        else
            Entity_GetDrawSphere(madeEntity, &values.entityCentre, &values.entityRadius);
    }
    else if (madeVehicle)
    {
        values.drawnModelCount = ModelDrawEntries_FillFromVehicle(values.drawnModels, madeVehicle, 150, 0.0f, nullptr);
        Entity_GetDrawSphere(madeVehicle, &values.entityCentre, &values.entityRadius);
    }
    else
    {
        values.drawnModelCount = 0;
    }
    center = values.entityCentre;
    return 0;
}

// 0x823067C0. Draws the entity's models into the texture through a frame that bounds it on screen.
void EntityGenerateEffect::PrepareDraw(const RenderFrameMessage* message, int32_t slot)
{
    Values& values = slotValues[slot];
    if (values.drawnModelCount > 0)
        DrawContext_GetSphereFrame(values.entityRadius, 0.0f, message->drawContext, &values.frameCentre, values.entityCentre);
    isTextureDrawn = ModelDrawEntries_DrawToTexture(values.drawnModels, values.drawnModelCount, &values.frameCentre, message, entityTexture, 0, 0, nullptr, 0);
}

// 0x82306848. "texturewithoffset" and "modulatetextureconstantdiffuse", alpha blended with depth writes.
void EntityGenerateEffect::BeginDraw(const RenderFrameMessage* message)
{
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->vertexDeclaration = g_packedPositionTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureOffsetVertexShader);
    D3DDevice_SetPixelShader(device, g_textureConstantPixelShader);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 0);
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetBlendOpAlpha(device, 0);
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaTest = (device->alphaTest & ~7u) | 4u;
    device->dirtyStates |= 0x200;
    device->alphaReference = 0.0f;
    device->dirtyStates |= 0x8000000;
    D3DDevice_SetSamplerMinFilter(device, 0, 1);
    D3DDevice_SetSamplerMagFilter(device, 0, 1);
    DrawContext_SetWorldViewProjection(context, nullptr);
}

// 0x823069A8. The going squares as quads of the texture, each risen by its time gone; brighter and more solid early.
void EntityGenerateEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint64_t kPixelConstants0To3 = 1ull << 63;
    constexpr uint64_t kVertexConstants4To7 = 1ull << 62;
    constexpr float kHalfGridStep = 0.071428575f; // a 14th
    const Values& values = slotValues[slot];
    if (!values.areTimesMade || !isTextureDrawn || values.goingCount <= 0)
        return;
    D3DDevice* const device = message->drawContext->device;
    D3DDevice_SetTexture(device, 0, entityTexture, 1ull << 31);
    D3DDevice_SetBlendFactor(device, (TruncateToWord(values.partLeft * 50.0f) & 0xFFu) << 24 | 0xFFFFFFu);
    const Vec4 dim{1.0f, 1.0f, 1.0f, 1.0f};    // unk_82000FC0
    const Vec4 bright{4.0f, 4.0f, 4.0f, 1.0f}; // unk_82168940
    PutPixelConstant(device->pixelConstant0, Add(Scale(Sub(bright, dim), values.partLeft), dim));
    device->dirtyPixelConstants |= kPixelConstants0To3;

    const float r = radius;
    const Vec4 low{values.entityCentre.x - r, values.entityCentre.y - r, values.entityCentre.z - r, r * 2.0f + 3.0f};
    PutPixelConstant(device->vertexConstant4, low);
    device->dirtyVertexConstants |= kVertexConstants4To7;
    const float inverseSize = 1.0f / low.w;
    const Vec4& across = values.frameAcross;
    const Vec4& up = values.frameUp;
    const Vec4 squareAcross = Scale(across, kHalfGridStep);
    const Vec4 squareDown = Scale(up, kHalfGridStep);
    const Vec4 corner = Add(values.frameCentre, Sub(up, across));
    const float climb = riseHeight / squareDuration;

    int32_t row = 0;
    int32_t column = 0;
    float u = 0.0f;
    float v = 0.0f;
    const float* delay = values.squareTimes;
    for (int32_t left = values.goingCount; left > 0;)
    {
        int32_t batch = std::min(left, kQuadsPerBatch);
        left -= batch;
        auto* vertex = static_cast<GenerateVertex*>(D3DDevice_BeginVertices(device, kQuadList, 4 * batch, 8));
        if (!vertex)
            continue;
        // The place carries over between batches; u only steps past drawn squares, as on the Xbox.
        while (row < kGridSide && batch > 0)
        {
            for (; column < kGridSide && batch > 0; ++column, ++delay)
            {
                const float remaining = std::max(*delay - values.elapsedTime, 0.0f);
                if (!(remaining < squareDuration))
                    continue;
                Vec4 p = Add(Scale(Sub(Scale(across, u), Scale(up, v)), 2.0f), corner);
                p.y += climb * remaining;
                vertex = PutGenerateVertex(vertex, p, low, inverseSize, u, v);
                vertex = PutGenerateVertex(vertex, Sub(p, squareDown), low, inverseSize, u, v + kGridStep);
                vertex = PutGenerateVertex(vertex, Sub(Add(p, squareAcross), squareDown), low, inverseSize,
                                           u + kGridStep, v + kGridStep);
                vertex = PutGenerateVertex(vertex, Add(p, squareAcross), low, inverseSize, u + kGridStep, v);
                u += kGridStep;
                --batch;
            }
            if (column < kGridSide)
                break;
            v += kGridStep;
            u = 0.0f;
            column = 0;
            ++row;
        }
        device->commandPosition = device->verticesEnd;
    }
}

// 0x82307000. Hides an entity once it's in the scene, making its squares' times then if not made yet; lets go of
// either once it's removed.
void EntityGenerateEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    const void* const object = static_cast<const WorldMessageObject*>(base)->object;
    if (base->type == kObjMsgSceneAvatarInserted)
    {
        for (Entity* const entity : {madeEntity, madeVehicle})
        {
            if (!entity || entity != object)
                continue;
            if (!areTimesMade)
                EntityGenerateEffect_InitParticleDelays(this, entity, rowSpread);
            const LevelScript* const script = Level_CurrentScript();
            if (!(script && script->isReplay))
                avatar_Hide(entity, 1);
            isEntityInScene = 1;
        }
    }
    else if (base->type == kObjMsgSceneAvatarRemoved)
    {
        if (object == madeEntity)
            madeEntity = nullptr;
        if (object == madeVehicle)
            madeVehicle = nullptr;
    }
}

// 0x82307138
void EntityGenerateEffect_InitParticleDelays(EntityGenerateEffect* effect, Entity* entity, float spread)
{
    if (!entity->world)
        return;
    Vec4 middle;
    if (effect->centresOnBone)
        Entity_GetBoneCentredSphere(entity, &middle, &effect->radius);
    else
        Entity_GetDrawSphere(entity, &middle, &effect->radius);
    effect->radius *= 3.0f;
    float* delay = effect->squareTimes;
    for (int32_t row = kGridSide - 1; row > -1; --row)
    {
        const float start = static_cast<float>(row) * spread * kGridStep;
        for (int column = 0; column < kGridSide; ++column)
        {
            const float earliest = effect->squareDuration + start;
            const float latest = effect->squareDuration + start + 1.0f;
            *delay++ = (latest - earliest) * RandomUnit() + earliest;
        }
    }
    effect->areTimesMade = 1;
}

// 0x82219D80
void Entity_GetDrawSphere(Entity* entity, Vec4* middle, float* radius)
{
    if (entity->drawFlags & 0x200000)
    {
        Entity_GetBoneTurnedSphere(entity, middle, radius);
    }
    else if (const Matrix44* const bone = FirstBoneMatrix(entity))
    {
        const float scale = LargestColumnScale(*bone);
        *middle = TransformPoint(entity->transform, Scale(entity->sphereCentre, scale));
        *radius = entity->modelScale * entity->scaleZ * entity->sphereRadius * scale;
    }
    else
    {
        *middle = TransformPoint(entity->transform, entity->sphereCentre);
        *radius = entity->sphereRadius * entity->modelScale * entity->scaleZ;
    }
    *radius = entity->radiusScale * *radius;
}

// 0x8229E238
void Entity_GetBoneCentredSphere(Entity* entity, Vec4* middle, float* radius)
{
    if (const Matrix44* const bone = FirstBoneMatrix(entity))
    {
        *middle = TransformPoint(entity->transform, bone->r[3]);
        *radius = entity->modelScale * entity->scaleZ * entity->sphereRadius;
    }
    else
    {
        *middle = TransformPoint(entity->transform, entity->sphereCentre);
        *radius = entity->sphereRadius * entity->modelScale * entity->scaleZ;
    }
    *radius = entity->radiusScale * *radius;
}

// 0x8229E380
void Entity_GetBoneTurnedSphere(Entity* entity, Vec4* middle, float* radius)
{
    const Matrix44* const bone = FirstBoneMatrix(entity);
    if (!bone)
    {
        *middle = TransformPoint(entity->transform, entity->sphereCentre);
        *radius = entity->modelScale * entity->scaleZ * entity->sphereRadius;
        return;
    }
    const Vec4 origin = bone->r[3];
    const Vec4 offset = Sub(entity->sphereCentre, origin);
    // The Xbox adds x, y and z from registers it never set to the turned offset; they're taken as zero here.
    const Vec4 unset{0.0f, 0.0f, 0.0f, 1.0f};
    const Vec4 turned = Add(Add(Add(Scale(bone->r[0], offset.x), Scale(bone->r[1], offset.y)),
                                Scale(bone->r[2], offset.z)),
                            unset);
    *middle = TransformPoint(entity->transform, Add(turned, origin));
    *radius = LargestColumnScale(*bone) * entity->modelScale * entity->scaleZ * entity->sphereRadius;
}

// 0x824A0A38
int32_t ModelDrawEntries_FillFromVehicle(ModelDrawEntry* entries, Entity* vehicle, int32_t max, float value,
                             const Matrix44* transform)
{
    int32_t count = 0;
    if (!vehicle->world)
        return 0;
    for (VehicleBlockEntry* it = vehicle->blocks; it != vehicle->blocksEnd && count < max; ++it)
    {
        const VehicleBlock* const block = it->block;
        ModelInstance* const model = block->model;
        if (!model)
            continue;
        ModelDrawEntry& entry = entries[count++];
        entry.tintPulse = value;
        entry.model = model;
        entry.bone = -1;
        entry.valueIndex = -1;
        entry.indexValue = -1;
        entry.transform = transform ? Matrix44_Multiply(block->localTransform, *transform) : block->transform;
    }
    return count;
}

// 0x824A1230. The sphere's edges on screen in view space, kept inside the view, give the frame at its nearest depth.
void DrawContext_GetSphereFrame(float radius, float minRadius, DrawContext* context, Vec4* frame, const Vec4& middle)
{
    constexpr float kHalfDegree = 0.0087266462f; // pi over 360
    const Vec4 p = TransformPoint(context->view, middle);
    const float r = radius - minRadius >= 0.0f ? radius : minRadius;
    const float nearest = r * -1.02f;
    const float depth = p.z - nearest >= 0.0f ? nearest : p.z;
    const float angleX = Math_AtanFast(1.0f / depth * p.x);
    const float angleY = Math_AtanFast(1.0f / depth * p.y);
    const float spanX = Math_Asin(r / std::sqrt(p.x * p.x + depth * depth));
    const float spanY = Math_Asin(r / std::sqrt(p.y * p.y + depth * depth));
    const float xMax = Math_Tan(spanX + angleX) * depth;
    const float yMax = Math_Tan(spanY + angleY) * depth;
    const float xMin = Math_Tan(angleX - spanX) * depth;
    const float yMin = Math_Tan(angleY - spanY) * depth;
    const float halfHeight = Math_Tan(context->fieldOfView * kHalfDegree) * depth;
    const float halfWidth = halfHeight * context->aspect;
    // The depth is negative, so halfHeight and halfWidth are too.
    const float top = yMax - halfHeight >= 0.0f ? yMax : halfHeight;
    const float right = xMax - halfWidth >= 0.0f ? xMax : halfWidth;
    const float bottom = yMin + halfHeight >= 0.0f ? -halfHeight : yMin;
    const float left = xMin + halfWidth >= 0.0f ? -halfWidth : xMin;
    const Vec4 centre{(right + left) * 0.5f, (top + bottom) * 0.5f, depth, 0.0f};
    const Matrix44 toWorld = Matrix44_Transpose(context->inverseViewTransposed);
    frame[0] = TransformPoint(toWorld, centre);
    frame[1] = Scale(toWorld.r[0], (left - right) * 0.5f);
    frame[2] = Scale(toWorld.r[1], (bottom - top) * 0.5f);
}

// 0x824A0228. Flags: 1 draws only depth with no colour target, 4 or 1 resolve depth; keepTargets leaves the targets.
int32_t ModelDrawEntries_DrawToTexture(ModelDrawEntry* entries, int32_t count, const Vec4* frame,
                           const RenderFrameMessage* message, D3DTexture* texture, uint32_t flags,
                           int32_t keepTargets, D3DVertexBuffer* buffer, uint32_t size)
{
    constexpr uint64_t kColourWriteDirty = 1ull << 37;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    const Matrix44 savedView = context->view;
    const Matrix44 savedProjection = context->projection;
    const Vec4& middle = frame[0];
    const Vec4& across = frame[1];
    const Vec4& up = frame[2];
    const Vec4 low = TransformPoint(savedView, Sub(Sub(middle, up), across));
    const Vec4 high = TransformPoint(savedView, Add(Add(middle, up), across));
    const float n = context->nearPlane;
    const float f = context->farPlane;
    const Vec4 lowNear = Scale(low, n / low.z);
    const Vec4 highNear = Scale(high, n / high.z);
    const float lowX = -lowNear.x;
    const float highX = -highNear.x;
    const float lowY = -lowNear.y;
    const float highY = -highNear.y;
    const float inverseWidth = 1.0f / (highX - lowX);
    const float inverseHeight = 1.0f / (highY - lowY);
    const float depthScale = f / (n - f);
    Matrix44 projection;
    projection.r[0] = Vec4{inverseWidth * (n * 2.0f), 0.0f, 0.0f, 0.0f};
    projection.r[1] = Vec4{0.0f, inverseHeight * (n * 2.0f), 0.0f, 0.0f};
    projection.r[2] = Vec4{(lowX + highX) * inverseWidth, (highY + lowY) * inverseHeight, depthScale, -1.0f};
    projection.r[3] = Vec4{0.0f, 0.0f, depthScale * n, 0.0f};
    DrawContext_SetProjection(context, &projection);
    const D3DViewport saved{TruncateToWord(device->viewport[0]), TruncateToWord(device->viewport[1]),
                            TruncateToWord(device->viewport[2]), TruncateToWord(device->viewport[3]),
                            device->viewport[4], device->viewport[5]};
    D3DSurface* target = nullptr;
    D3DSurface* depth = nullptr;
    if (!keepTargets)
    {
        target = device->renderTarget;
        if (target)
            D3DResource_AddRef(target);
        depth = static_cast<D3DSurface*>(device->depthStencilSurface);
        if (depth)
            D3DResource_AddRef(depth);
        D3DDevice_SetRenderTarget(device, 0, (flags & 1) ? nullptr : g_postColourTarget);
        D3DDevice_SetDepthStencilSurface(device, g_postDepthTarget);
    }
    D3DSurface* const surface = D3DTexture_GetSurfaceLevel(texture, 0);
    D3DSurfaceDesc desc;
    D3DSurface_GetDesc(surface, &desc);
    D3DResource_Release(surface);
    const D3DViewport viewport{0, 0, desc.width, desc.height, 1.0f, 0.0f};
    D3DDevice_SetViewport(device, &viewport);
    // The Xbox passes the stencil in a register it never set; 0 here.
    if (flags & 1)
        D3DDevice_Clear(device, 0, nullptr, 0x30, 0, 0.0f, 0, false);
    else
        D3DDevice_Clear(device, 0, nullptr, 0x3F, 0x808080, 0.0f, 0, false);
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    device->depthStencil = (device->depthStencil & ~0x70u) | 0x40u;
    device->dirtyStates |= 0x20800;
    device->colourWriteMask = 15;
    device->colourWriteMasks = (device->colourWriteMasks & ~0xFu) | (device->renderTarget ? 15u : 0u);
    device->dirtyStates |= kColourWriteDirty;
    ModelDrawEntries_Draw(entries, count, message, savedView, flags, buffer, size, 1);
    DrawContext_SetProjection(context, &savedProjection);
    D3DDevice_SetViewport(device, &saved);
    const D3DRect rect{0, 0, static_cast<int32_t>(desc.width), static_cast<int32_t>(desc.height)};
    D3DDevice_Resolve(device, ((flags & 4) || (flags & 1)) ? 4u : 0x300u, &rect, texture, nullptr, 0, 0, nullptr, 0.0f,
                      0, nullptr);
    if (!keepTargets)
    {
        D3DDevice_SetRenderTarget(device, 0, target);
        D3DResource_Release(target);
        D3DDevice_SetDepthStencilSurface(device, depth);
        D3DResource_Release(depth);
    }
    return 1;
}

namespace
{
constexpr int32_t kBreakType = 3;
constexpr int kBreakSide = 40;
constexpr float kBreakStep = 0.025f; // a 40th
} // namespace

// 0x82301FD0
EntityBreakUpEffect::EntityBreakUpEffect(GameWorld* world, Entity* entity, int32_t remove, int32_t leavesEntityShown, Entity* vehicle,
                             const Vec4* target, void (*callback)(void*), void* callbackArg)
    : LinkedWorldObject(world, kBreakType), elapsedTime(0.0f), brokenEntity(entity), brokenVehicle(vehicle), removesEntity(remove),
      isTextureDrawn(0), areSquaresMade(0), hidesEntity(leavesEntityShown == 0), aliveCount(0), doneCallback(callback), doneCallbackArg(callbackArg)
{
    entityTexture = D3DDevice_CreateTexture(128, 128, 1, 1, 0, kGenerateFormat, 0, 3);
    Entity_GetDrawSphere(entity ? entity : vehicle, &entityCentre, &radius);
    radius *= 3.0f;
    if (entity)
    {
        drawnModelCount = entity->world ? ModelDrawEntry_FillFromEntity(drawnModels, entity, 0.0f) : 0;
        Entity_GetDrawSphere(entity, &entityCentre, &entityRadius);
        center = entity->position;
    }
    else if (vehicle)
    {
        drawnModelCount = ModelDrawEntries_FillFromVehicle(drawnModels, vehicle, 64, 0.0f, nullptr);
        Entity_GetDrawSphere(vehicle, &entityCentre, &entityRadius);
        center = vehicle->position;
        WorldMessageFuelVisible message;
        WorldMessage_Init(&message, kObjMsgBanjoVehicleSetFuelVisible);
        message.isVisible = 0;
        reinterpret_cast<WorldEntityObject*>(vehicle)->HandleMessage(&message);
    }
    else
    {
        drawnModelCount = 0;
    }
    if (target)
    {
        isPulled = 1;
        const Vec4 toTarget = Sub(*target, center);
        float angles[3];
        Vector3_ToPitchYaw(&angles[0], &angles[1], toTarget);
        angles[2] = 0.0f;
        targetRotation = Quat_Normalize(Quat_FromEuler(angles));
        moveVelocity = Scale(toTarget, 0.5f);
        deathHeight = 0.0f;
    }
    else
    {
        deathHeight = radius * 1.5f + center.y;
        isPulled = 0;
        moveVelocity.x = 0.0f;
        moveVelocity.y = radius * 0.7f;
        moveVelocity.z = 0.0f;
    }
    flags |= 6;
    isShown = 1;
    isShownSecond = 1;
    FxRecordValues values{};
    values.objectCount = 1;
    values.objects[0] = entity;
    LevelScript_AddWorldEffect(nullptr, this, values);
}

// 0x823027F8
EntityBreakUpEffect::~EntityBreakUpEffect()
{
    if (entityTexture)
        Resource_UnbindAndRelease(&entityTexture);
    if (brokenEntity && removesEntity)
    {
        Entity_RemoveWithChildren(brokenEntity, 0);
        brokenEntity = nullptr;
    }
}

// 0x82302888. Once drawn, makes the squares and spins them out round the moving middle, fading from the entity's
// shape; done once they've all gone, or with no entities left before it's drawn.
int32_t EntityBreakUpEffect::Update(float frameTime, int32_t index)
{
    bool done = !isTextureDrawn && !brokenEntity && !brokenVehicle;
    if (isTextureDrawn)
    {
        if (areSquaresMade && !aliveCount)
            done = true;
        else if (!areSquaresMade)
            EntityBreakUpEffect_InitParticles(this);
    }
    if (done)
    {
        if (doneCallback)
            doneCallback(doneCallbackArg);
        return 1;
    }
    if ((brokenEntity || brokenVehicle) && isTextureDrawn)
    {
        if (removesEntity)
        {
            if (brokenVehicle)
                Vehicle_StandUpRiders(brokenVehicle);
            Entity_RemoveWithChildren(brokenEntity ? brokenEntity : brokenVehicle, 0);
        }
        else if (hidesEntity)
        {
            Entity* const entity = brokenEntity ? brokenEntity : brokenVehicle;
            ++entity->hiddenCount;
            LevelScript_RecordVisibility(entity);
            hidesEntity = 0;
        }
    }
    if (frameTime > 0.0f && isTextureDrawn)
    {
        const Vec4 zero{0.0f, 0.0f, 0.0f, 0.0f}; // v77
        const Vec4 middle = center;
        elapsedTime += frameTime;
        const float time = elapsedTime;
        if (time > 0.5f || isPulled)
            center = Add(Scale(moveVelocity, frameTime), middle);
        const float spin = frameTime * 2.0f;
        const float settle = std::min(std::max(time - 0.5f, 0.01f), 1.0f);
        const float fade = isPulled ? Math_Remap(time, 0.5f, 2.0f, 1.0f, 0.0f) : 1.0f;
        if (isPulled && !(fade > 0.0f))
        {
            aliveCount = 0;
        }
        else
        {
            for (Particle& particle : particles)
            {
                if (!particle.isAlive)
                    continue;
                particle.pitch += spin;
                particle.yaw += spin;
                const Vec4 offset = Sub(particle.position, middle);
                Vec4 to;
                if (isPulled)
                    to = Quat_Rotate(targetRotation, Vector3_MoveAlongAngles(zero, particle.pitch, particle.yaw,
                                                                           fade * particle.circleRadius));
                else
                    to = Vector3_MoveAlongAngles(zero, particle.pitch, particle.yaw, particle.circleRadius);
                particle.position = Add(Add(Scale(Sub(to, offset), settle), offset), center);
                if (!isPulled && particle.position.y > deathHeight)
                {
                    particle.isAlive = 0;
                    --aliveCount;
                }
            }
        }
    }
    Values& values = slotValues[index];
    std::memcpy(values.particles, particles, sizeof(particles));
    values.aliveCount = aliveCount;
    values.position = center;
    return 0;
}

// 0x82302D28. Draws the entity's models into the texture once, the first frame it's drawn.
void EntityBreakUpEffect::PrepareDraw(const RenderFrameMessage* message, int32_t)
{
    if (isTextureDrawn)
        return;
    if (drawnModelCount > 0)
    {
        DrawContext_GetSphereFrame(entityRadius, 0.0f, message->drawContext, drawnFrame, entityCentre);
        ModelDrawEntries_DrawToTexture(drawnModels, drawnModelCount, drawnFrame, message, entityTexture, 0, 0, nullptr, 0);
    }
    isTextureDrawn = 1;
    flags &= ~4u;
}

// 0x82302DE8. "texturewithoffset" and "texture", alpha blended with depth writes, its alpha written as 0x40.
void EntityBreakUpEffect::BeginDraw(const RenderFrameMessage* message)
{
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    device->vertexDeclaration = g_packedPositionTextureDecl;
    device->dirtyStates |= 0x80000;
    D3DDevice_SetVertexShader(device, g_textureOffsetVertexShader);
    D3DDevice_SetPixelShader(device, g_texturePixelShader);
    device->rasterMode &= ~7u;
    device->dirtyStates |= 0x40;
    D3DDevice_SetAlphaBlendEnable(device, 1);
    D3DDevice_SetSeparateAlphaBlendEnable(device, 1);
    D3DDevice_SetBlendFactor(device, 0x40FFFFFF);
    D3DDevice_SetSrcBlend(device, 6);
    D3DDevice_SetDestBlend(device, 7);
    D3DDevice_SetSrcBlendAlpha(device, 12);
    D3DDevice_SetDestBlendAlpha(device, 0);
    D3DDevice_SetBlendOp(device, 0);
    D3DDevice_SetBlendOpAlpha(device, 0);
    device->alphaTest |= 8;
    device->dirtyStates |= 0x40200;
    device->alphaTest = (device->alphaTest & ~7u) | 4u;
    device->dirtyStates |= 0x200;
    device->alphaReference = 0.0f;
    device->dirtyStates |= 0x8000000;
    device->depthEnabled = 1;
    device->depthStencil = (device->depthStencil & ~2u) | (device->depthStencilSurface ? 2u : 0u);
    device->dirtyStates |= 0x20800;
    device->depthStencil |= 4;
    device->dirtyStates |= 0x800;
    DrawContext_SetWorldViewProjection(context, nullptr);
}

// 0x82302F40. The live squares as quads of the texture facing the camera.
void EntityBreakUpEffect::Draw(const RenderFrameMessage* message, int32_t slot)
{
    constexpr uint64_t kVertexConstants4To7 = 1ull << 62;
    const Values& values = slotValues[slot];
    if (!values.aliveCount)
        return;
    DrawContext* const context = message->drawContext;
    D3DDevice* const device = context->device;
    D3DDevice_SetTexture(device, 0, entityTexture, 1ull << 31);
    const float r = radius;
    const Vec4 low{values.position.x - r, values.position.y - r, values.position.z - r, r * 2.0f};
    const float size = entityRadius * 0.05f;
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    const Vec4 side = Normalise3(Cross(context->viewDirection, up));
    const Vec4 squareAcross = Scale(side, size);
    const Vec4 squareDown = Scale(Cross(side, context->viewDirection), size);
    PutPixelConstant(device->vertexConstant4, low);
    device->dirtyVertexConstants |= kVertexConstants4To7;
    const float inverseSize = 1.0f / low.w;

    int32_t row = 0;
    int32_t column = 0;
    float u = 0.0f;
    float v = 0.0f;
    const Particle* particle = values.particles;
    for (int32_t left = values.aliveCount; left > 0;)
    {
        int32_t batch = std::min(left, kQuadsPerBatch);
        left -= batch;
        auto* vertex = static_cast<GenerateVertex*>(D3DDevice_BeginVertices(device, kQuadList, 4 * batch, 8));
        if (!vertex)
            continue;
        // The place carries over between batches; u only steps past drawn squares, as on the Xbox.
        while (row < kBreakSide && batch > 0)
        {
            for (; column < kBreakSide && batch > 0; ++column, ++particle)
            {
                if (!particle->isAlive)
                    continue;
                const Vec4& p = particle->position;
                vertex = PutGenerateVertex(vertex, p, low, inverseSize, u, v);
                vertex = PutGenerateVertex(vertex, Sub(p, squareDown), low, inverseSize, u, v + kBreakStep);
                vertex = PutGenerateVertex(vertex, Sub(Add(p, squareAcross), squareDown), low, inverseSize,
                                           u + kBreakStep, v + kBreakStep);
                vertex = PutGenerateVertex(vertex, Add(p, squareAcross), low, inverseSize, u + kBreakStep, v);
                u += kBreakStep;
                --batch;
            }
            if (column < kBreakSide)
                break;
            v += kBreakStep;
            u = 0.0f;
            column = 0;
            ++row;
        }
        device->commandPosition = device->verticesEnd;
    }
}

// 0x82303730. Lets go of the entities and the callback's argument once they're removed.
void EntityBreakUpEffect::HandleMessage(void* message)
{
    const auto* const base = static_cast<const WorldMessage*>(message);
    if (base->type != kObjMsgSceneAvatarRemoved)
        return;
    const void* const object = static_cast<const WorldMessageObject*>(base)->object;
    if (object == brokenEntity)
        brokenEntity = nullptr;
    if (object == brokenVehicle)
        brokenVehicle = nullptr;
    if (object == doneCallbackArg)
        doneCallbackArg = nullptr;
}

// 0x82303548
void EntityBreakUpEffect_InitParticles(EntityBreakUpEffect* effect)
{
    constexpr float kTwoPi = 6.2831855f;
    constexpr float kPi = 3.1415927f;
    const Vec4& across = effect->drawnFrame[1];
    const Vec4& up = effect->drawnFrame[2];
    const Vec4 corner = Sub(Add(effect->drawnFrame[0], up), across);
    const float farthest = effect->entityRadius * 1.5f - effect->entityRadius * 0.05f;
    EntityBreakUpEffect::Particle* particle = effect->particles;
    for (int32_t row = 0; row < kBreakSide; ++row)
    {
        const Vec4 down = Scale(up, static_cast<float>(row) * 2.0f * kBreakStep);
        for (int32_t column = 0; column < kBreakSide; ++column, ++particle)
        {
            particle->position = Sub(Add(Scale(across, static_cast<float>(column) * 2.0f * kBreakStep), corner), down);
            particle->yaw = RandomUnit() * kTwoPi - kPi;
            particle->pitch = RandomUnit() * kTwoPi;
            const float nearest = effect->entityRadius;
            particle->isAlive = 1;
            particle->circleRadius = (farthest - nearest) * RandomUnit() + nearest;
        }
    }
    effect->aliveCount = kBreakSide * kBreakSide;
    effect->areSquaresMade = 1;
}
