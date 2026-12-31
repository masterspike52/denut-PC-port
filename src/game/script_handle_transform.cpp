#include <cstddef>
#include <cstdint>
#include <cstring>

#include "core/bit_stream.h"
#include "core/math.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/replay_recorder.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/havok.h"

namespace
{
const Vec4 kIdentityQuat{0.0f, 0.0f, 0.0f, 1.0f}; // 0x82105F10

// The Xbox's doubles: 2pi and pi as floats, and a value just under 1/pi.
constexpr double kTwoPiD = 0x1.921FB6p+2;
constexpr double kPiD = 0x1.921FB6p+1;
constexpr double kInvPiD = 0x1.45F306446F9B4p-2;

// The bone kinds' bone sets, one per world. Word 6's is 0x826B9BC8, null, which the Xbox then reads through.
void** BoneSets(const void* kind, const ScriptHandle* entry)
{
    switch (static_cast<const uint32_t*>(kind) - kScriptHandleKindIds)
    {
    case 11:
    {
        // 0x8252C5D0
        auto* const instance = reinterpret_cast<ModelInstance*>(entry->kindBone.entity->model);
        return instance ? instance->boneSlots : nullptr;
    }
    case 16:
        // 0x8252C908
        return static_cast<const MovingPart*>(entry->key)->boneSets;
    default:
        return nullptr;
    }
}

// The bone's matrix in the world's bone set, false without one; the Xbox doesn't check for null BoneSets.
bool WorldBoneMatrix(const void* kind, const ScriptHandle* entry, Matrix44* out)
{
    const GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    void** const sets = BoneSets(kind, entry);
    const auto* const bones = sets ? static_cast<const EntityBones*>(sets[world->frameIndex]) : nullptr;
    if (!bones)
        return false;
    EntityBones_GetMatrix(out, bones, static_cast<int32_t>(entry->kindBone.bone));
    return true;
}

// 0x8252C928. Words 6 and 16: the bone's matrix translation and its rotation.
// The Xbox moves the point in the uninitialised v76 by the matrix, taken here as zero.
bool ScriptHandleKind_GetBoneTransform(const void* kind, ScriptHandle* entry, Vec4* position, Vec4* rotation)
{
    Matrix44 m;
    if (!WorldBoneMatrix(kind, entry, &m))
        return false;
    *position = m.r[3];
    *rotation = Quat_Normalize(Quat_FromMatrix(m));
    return true;
}

// 0x8221BA50. Word 9's: the key's position while hasPosition is set, else zero; the rotation is always the identity.
// The Xbox stores the uninitialised v77 for zero.
bool ScriptHandleKind_GetEffectTransform(const ScriptHandle* entry, Vec4* position, Vec4* rotation)
{
    bool found = false;
    if (entry->effectPosition.hasPosition)
    {
        *position = static_cast<const Effect*>(entry->key)->placedPosition;
        found = true;
    }
    else
    {
        *position = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    }
    *rotation = kIdentityQuat;
    return found;
}

// 0x8252C5F0. Word 11's: the entity bone's point moved by the bone's matrix, less the point, and the matrix's
// rotation.
bool ScriptHandleKind_GetEntityBoneTransform(const void* kind, ScriptHandle* entry, Vec4* position, Vec4* rotation)
{
    Entity* const entity = entry->kindBone.entity;
    if (!entity || !entity->world)
        return false;
    Matrix44 m;
    if (!WorldBoneMatrix(kind, entry, &m) || !entity->model)
        return false;
    const SkeletonBone* const bone = ModelInstance_GetSkeletonBone(entity->model, entry->kindBone.bone);
    if (!bone)
        return false;
    const float x = bone->position[0];
    const float y = bone->position[1];
    const float z = bone->position[2];
    *position = Vec4{x * m.r[0].x + y * m.r[1].x + z * m.r[2].x + m.r[3].x - x,
                     x * m.r[0].y + y * m.r[1].y + z * m.r[2].y + m.r[3].y - y,
                     x * m.r[0].z + y * m.r[1].z + z * m.r[2].z + m.r[3].z - z,
                     x * m.r[0].w + y * m.r[1].w + z * m.r[2].w + m.r[3].w};
    *rotation = Quat_Normalize(Quat_FromMatrix(m));
    return true;
}

// 0x82213ED8. Word 8's: the block bone's own transform, its matrix taken back out of the pivot and parent, as
// translation and rotation; with givesScale set, the position is its scale. v76 is taken as zero as in 0x8252C928.
bool ScriptHandleKind_GetBlockBoneTransform(ScriptHandle* entry, Vec4* position, Vec4* rotation)
{
    VehicleBlock* const block = entry->blockBone.block;
    Entity* const vehicle = block->vehicle;
    if (!vehicle || !vehicle->world)
        return false;
    ModelInstance* const instance = block->model;
    // 0x8252C5B0, the kind's bone sets, inlined here; it gives null without an instance.
    const auto* const bones = static_cast<const EntityBones*>(instance->boneSlots[vehicle->world->frameIndex]);
    if (!bones)
        return false;
    Matrix44 m;
    EntityBones_GetMatrix(&m, bones, static_cast<int32_t>(entry->blockBone.bone));
    if (!instance)
        return false;
    const SkeletonBone* const bone = ModelInstance_GetSkeletonBone(reinterpret_cast<void**>(instance), entry->blockBone.bone);
    if (!bone)
        return false;
    Matrix44 parent = g_identityMatrix;
    if (bone->parent != 0xFFFF)
        EntityBones_GetMatrix(&parent, bones, bone->parent);
    const Matrix44 inverse = Matrix_Inverse(parent);

    const float x = bone->position[0];
    const float y = bone->position[1];
    const float z = bone->position[2];
    const Matrix44 toPivot{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f},
                            {-x, -y, -z, 1.0f}}};
    const Matrix44 fromPivot{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f},
                              {x, y, z, 1.0f}}};
    const Matrix44 local =
        Matrix44_Multiply(fromPivot, Matrix44_Multiply(m, Matrix44_Multiply(inverse, toPivot)));
    if (entry->blockBone.givesScale)
    {
        const auto length = [&](int column) {
            const float a = (&local.r[0].x)[column];
            const float b = (&local.r[1].x)[column];
            const float c = (&local.r[2].x)[column];
            return std::sqrt(a * a + b * b + c * c);
        };
        *position = Vec4{length(0), length(1), length(2), 0.0f};
    }
    else
    {
        *position = local.r[3];
    }
    *rotation = Quat_Normalize(Quat_FromMatrix(local));
    return true;
}

// The inlined XMVector3Orthogonal.
Vec4 Orthogonal(const Vec4& v)
{
    const float yzyy[4] = {v.y, v.z, v.y, v.y};
    const bool zNegative = v.z < 0.0f;
    const Vec4 r0{yzyy[0] + v.z, -v.x, -v.x, -v.x};
    const Vec4 r1{yzyy[0] - v.z, v.x, v.x, v.x};
    float out[4];
    const float a[4] = {r0.x, r0.y, r0.z, r0.w};
    const float b[4] = {r1.x, r1.y, r1.z, r1.w};
    for (int i = 0; i < 4; ++i)
        out[i] = (zNegative == (yzyy[i] < 0.0f)) ? a[i] : b[i];
    return Vec4{out[0], out[1], out[2], out[3]};
}

// 0x82529D38. Word 19's: the key's position, and the rotation turning the z axis onto its direction. The Xbox reads
// the axis from the uninitialised v39|v71, taken here as the z axis the replay side turns.
bool ScriptHandleKind_GetWindFunnelTransform(const ScriptHandle* entry, Vec4* position, Vec4* rotation)
{
    constexpr float kParallel = 0x1.FFFEBp-1f; // 0x82109CE0, 0.99999
    constexpr float kOpposite = -0.999f;       // 0x82109CE8
    const auto* const target = static_cast<const WindFunnelEffect*>(entry->key);
    const Vec4 axis{0.0f, 0.0f, 1.0f, 0.0f};
    const Vec4& to = target->axis;
    *position = target->center;
    const float dot = axis.x * to.x + axis.y * to.y + axis.z * to.z;
    if (dot > kParallel)
    {
        *rotation = kIdentityQuat;
        return true;
    }
    if (!(dot >= -kParallel))
    {
        const Vec4 n = Vec3_Normalize(Orthogonal(axis));
        *rotation = Vec4{n.x, n.y, n.z, 0.0f};
        return true;
    }
    const Vec4 cross{axis.y * to.z - axis.z * to.y, axis.z * to.x - axis.x * to.z, axis.x * to.y - axis.y * to.x,
                     0.0f};
    const float s = std::sqrt((dot + 1.0f) * 0.5f);
    float scale = 0.5f / s;
    if (dot < kOpposite)
    {
        const float length = std::sqrt(cross.x * cross.x + cross.y * cross.y + cross.z * cross.z);
        scale = std::sqrt(s * s - dot) * s * 2.0f / length * scale;
    }
    *rotation = Vec4{cross.x * scale, cross.y * scale, cross.z * scale, s};
    return true;
}

// 0x8221F550. Words 2, 3, 7, 10, 14, 17, 18 and 22: the entity's position and its angles as a quaternion.
bool ScriptHandleKind_GetEntityTransform(Entity* entity, Vec4* position, Vec4* rotation)
{
    if (!entity->world)
        return false;
    *position = entity->position;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    *rotation = Quat_Normalize(Quat_FromEuler(angles));
    return true;
}

// 0x8221D400. Word 5's.
bool ScriptHandleKind_GetMovingPartTransform(const ScriptHandle* entry, Vec4* position, Vec4* rotation)
{
    *position = entry->movingPart.position;
    *rotation = entry->movingPart.rotation;
    return true;
}

// 0x8223D1B0. Word 12's, the cues: the given position, else the parent's transform while the script tracks it.
bool ScriptHandleKind_GetCueTransform(LevelScript* script, const ScriptHandle* entry, Vec4* position, Vec4* rotation)
{
    if (!entry->hasPosition)
        return false;
    if (!entry->parent)
    {
        *position = entry->cuePosition;
        *rotation = kIdentityQuat;
        return true;
    }
    if (!ScriptHandles_Find(&script->handles, entry->parent, 0))
        return false;
    auto* const parent = static_cast<Entity*>(entry->parent);
    *position = parent->position;
    float angles[3];
    Entity_GetWorldAngles(parent, angles);
    *rotation = Quat_Normalize(Quat_FromEuler(angles));
    return true;
}

// 0x82529D10. Word 15's.
bool ScriptHandleKind_GetCollectablePartTransform(const ScriptHandle* entry, Vec4* position, Vec4* rotation)
{
    *position = entry->cuePosition;
    *rotation = entry->cueDirection;
    return true;
}

// 0x821BD4E8. Word 20's: the first player's camera, once the session has its first player.
bool ScriptHandleKind_GetCameraTransform(Vec4* position, Vec4* rotation)
{
    if (!g_session.hasFirstPlayer)
        return false;
    const Camera* const camera = g_viewportCameras[Player_SlotFromController(g_session.players[0])];
    if (!camera)
        return false;
    Camera_GetRotation(camera, rotation);
    *position = camera->position;
    return true;
}

// 0x8252A218. Word 23's.
bool ScriptHandleKind_GetRagdollBodyTransform(const ScriptHandle* entry, Vec4* position, Vec4* rotation)
{
    if (!entry->ragdollBody.hasTransform)
        return false;
    *position = entry->ragdollBody.position;
    *rotation = entry->ragdollBody.rotation;
    return true;
}
} // namespace

bool ScriptHandleKind_GetTransform(const void* kind, LevelScript* script, ScriptHandle* entry, Vec4* position,
                                   Vec4* rotation)
{
    switch (static_cast<const uint32_t*>(kind) - kScriptHandleKindIds)
    {
    case 1: // 0x826B9BC8
        return false;
    case 2:
    case 3:
    case 7:
    case 10:
    case 14:
    case 17:
    case 18:
    case 22:
        return ScriptHandleKind_GetEntityTransform(static_cast<Entity*>(entry->key), position, rotation);
    case 5:
        return ScriptHandleKind_GetMovingPartTransform(entry, position, rotation);
    case 6:
    case 16:
        return ScriptHandleKind_GetBoneTransform(kind, entry, position, rotation);
    case 8:
        return ScriptHandleKind_GetBlockBoneTransform(entry, position, rotation);
    case 9:
        return ScriptHandleKind_GetEffectTransform(entry, position, rotation);
    case 11:
        return ScriptHandleKind_GetEntityBoneTransform(kind, entry, position, rotation);
    case 12:
        return ScriptHandleKind_GetCueTransform(script, entry, position, rotation);
    case 15:
        return ScriptHandleKind_GetCollectablePartTransform(entry, position, rotation);
    case 19:
        return ScriptHandleKind_GetWindFunnelTransform(entry, position, rotation);
    case 20:
        return ScriptHandleKind_GetCameraTransform(position, rotation);
    case 23:
        return ScriptHandleKind_GetRagdollBodyTransform(entry, position, rotation);
    default: // words 0, 4, 13 and 21 have no transform
        return false;
    }
}

// 0x82258D48. The Xbox passes the kind, the script and an unset r6 it doesn't read.
void ScriptHandleKind_NoteSentTransform(ScriptHandle* entry, const Vec4* position, const Vec4* rotation, float time)
{
    entry->sentPosition = *position;
    entry->forcesSend = 0;
    entry->sentTime = time;
    entry->sentRotation = *rotation;
}

// 0x821DC7E8. Sends event 1 with the position and the rotation packed into 32 bits.
void ScriptHandleKind_SendTransform(LevelScript* script, const ScriptHandle* entry, const Vec4* position, const Vec4* rotation)
{
    LevelScriptEventSetTransform event{{position->x, position->y, position->z}, 0, entry->id};
    uint8_t bytes[4];
    BitStream stream{0, 0, bytes, 4, bytes, 4};
    float axis[3];
    double angle = Quaternion_ToAxisAngle(rotation, axis);
    if (angle < 0.0)
        angle += kTwoPiD;
    if (angle >= kPiD)
    {
        angle = kTwoPiD - angle;
        axis[0] = -axis[0];
        axis[1] = -axis[1];
        axis[2] = -axis[2];
    }
    uint64_t quantised = static_cast<uint64_t>(static_cast<int64_t>(angle * kInvPiD * 2048.0));
    if (quantised == 0x800)
        quantised = 0x7FF;
    BitStream_WriteBits(&stream, static_cast<uint32_t>(quantised), 11);
    BitStream_WriteCompressedAxis(axis, &stream);
    stream.bitOffset = 0;
    stream.byteOffset = 0;
    event.rotation = static_cast<uint32_t>(BitStream_ReadBitsChecked(&stream, 32));
    script->recorder->RecordEvent(script, kLevelScriptEventSetTransform, &event);
}

// 0x82271D10. Sends the handle's transform and notes it, or with sendsNow clear marks it unsent.
void ScriptHandleKind_SendCurrentTransform(const void* kind, LevelScript* script, ScriptHandle* entry, bool sendsNow)
{
    if (!sendsNow)
    {
        entry->forcesSend = 1;
        return;
    }
    const float time = script->world->clock.replayTime;
    Vec4 position;
    Vec4 rotation;
    if (ScriptHandleKind_GetTransform(kind, script, entry, &position, &rotation))
    {
        ScriptHandleKind_SendTransform(script, entry, &position, &rotation);
        ScriptHandleKind_NoteSentTransform(entry, &position, &rotation, time);
    }
}

namespace
{
// The words whose handles track an entity: 2, 3, 7, 10, 14, 17, 18 and 22.
bool IsEntityKind(const void* kind)
{
    switch (static_cast<const uint32_t*>(kind) - kScriptHandleKindIds)
    {
    case 2:
    case 3:
    case 7:
    case 10:
    case 14:
    case 17:
    case 18:
    case 22:
        return true;
    default:
        return false;
    }
}
} // namespace

// 0x8252C0A0. The entity kinds': sends a scale or colour change that waited out its two seconds.
void ScriptHandleKind_SendWaitingScaleAndColour(LevelScript* script, ScriptHandle* entry)
{
    if (entry->entity.scaleIsWaiting)
        LevelScript_SendScale(script, entry, false);
    if (entry->entity.colourIsWaiting)
        LevelScript_SendColour(script, entry, false);
}

// 0x8221EA48. The entity kinds': the handle of the entity's parent, or null.
ScriptHandle* ScriptHandleKind_GetEntityParent(LevelScript* script, const ScriptHandle* entry)
{
    Entity* const entity = static_cast<Entity*>(entry->key);
    if (!entity)
        return nullptr;
    Entity* const parent = Entity_GetParent(entity);
    return parent ? ScriptHandles_Find(&script->handles, parent, 0) : nullptr;
}

bool ScriptHandleKind_HasTransform(const void* kind)
{
    switch (static_cast<const uint32_t*>(kind) - kScriptHandleKindIds)
    {
    case 0:
    case 4:
    case 13:
    case 21:
        return false; // 0x826B9BC8
    default:
        return true; // 0x826B9BD0
    }
}

void ScriptHandleKind_Update(const void* kind, LevelScript* script, ScriptHandle* entry)
{
    if (IsEntityKind(kind))
        ScriptHandleKind_SendWaitingScaleAndColour(script, entry);
}

ScriptHandle* ScriptHandleKind_GetParent(const void* kind, LevelScript* script, const ScriptHandle* entry)
{
    return IsEntityKind(kind) ? ScriptHandleKind_GetEntityParent(script, entry) : nullptr;
}

bool ScriptHandleKind_AlwaysSend(const void* kind)
{
    const ptrdiff_t word = static_cast<const uint32_t*>(kind) - kScriptHandleKindIds;
    return word != 8 && word != 11;
}

bool ScriptHandleKind_StaysAfterRecording(const void* kind)
{
    switch (static_cast<const uint32_t*>(kind) - kScriptHandleKindIds)
    {
    case 2:
    case 3:
    case 4:
    case 7:
    case 9:
    case 10:
    case 12:
    case 13:
    case 14:
    case 17:
    case 18:
    case 21:
    case 22:
        return true; // 0x826B9BD0
    default:
        return false; // 0x826B9BC8
    }
}

void ScriptHandleKind_RecordKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry, int32_t force)
{
    switch (static_cast<const uint32_t*>(kind) - kScriptHandleKindIds)
    {
    case 2:
    case 7:
    case 14:
    case 17:
    case 18:
        ScriptHandleKind_RecordEntityKeyframe(kind, script, entry);
        return;
    case 3:
        ScriptHandleKind_RecordVehicleKeyframe(kind, script, entry, force);
        return;
    case 10:
        ScriptHandleKind_RecordAirGateKeyframe(kind, script, entry);
        return;
    case 22:
        ScriptHandleKind_RecordMrPatchKeyframe(kind, script, entry);
        return;
    default:
        return; // past the end of the other kinds' vtables
    }
}

// 0x825278F0. The key's pose as a position and a normalized rotation. The Xbox moves the unset v76 by the matrix
// for the position; the matrix's translation is taken here.
void RagdollBody_GetPlacement(const RagdollBody* key, Vec4* position, Vec4* rotation)
{
    const Matrix44 m = key->pose;
    *position = m.r[3];
    *rotation = Quat_Normalize(Quat_FromMatrix(m));
}

// 0x82528B90. While the script records outside a replay: takes the pool 7 handles' poses from their parts' Havok
// bodies and the pool 23 handles' from their keys.
void LevelScript_UpdateBodyHandlePoses(LevelScript* script)
{
    constexpr int32_t kPartPool = 7;
    constexpr int32_t kKeyPool = 23;
    const LevelScript* const state = script ? script : Level_CurrentScript();
    if (!state || !state->isRecording || state->isReplay)
        return;
    // The Xbox goes on to walk a null script's handles.
    if (!script)
        return;

    ScriptHandleCursor cursor;
    for (ScriptHandle* handle = ScriptHandles_IterFirstOfType(&script->handles, &cursor, kPartPool); handle;
         handle = ScriptHandles_IterNextOfType(&script->handles, &cursor))
    {
        const auto* const part = static_cast<const MovingPart*>(handle->key);
        HavokRigidBody* body = part->body;
        if (!HavokEntity_World(body))
            body = part->spareBody && HavokEntity_World(part->spareBody) ? part->spareBody : nullptr;
        if (body)
        {
            Matrix44 transform;
            hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
            handle->movingPart.position = transform.r[3];
            hkQuaternion_setFromRotation(&handle->movingPart.rotation, &transform);
        }
        if (!handle->movingPart.isAdded)
            continue;
        if (HavokEntity_World(part->body))
        {
            handle->movingPart.position = HavokEntity_CenterOfMass(part->body);
            continue;
        }
        HavokRigidBody* const other = part->spareBody;
        if (!other || !HavokEntity_World(other))
            continue;
        Matrix44 transform;
        hkpMotion_approxTransformAt(HavokEntity_Motion(other), hkpWorld_GetCurrentTime(HavokEntity_World(other)), &transform);
        Matrix44 m;
        Transform_CopyOutSetHomogeneousW(&transform, &m);
        const Vec4 p = HavokRigidBody_CenterOfMassLocal(part->body);
        handle->movingPart.position = Vec4{m.r[0].x * p.x + m.r[1].x * p.y + m.r[2].x * p.z + m.r[3].x,
                                   m.r[0].y * p.x + m.r[1].y * p.y + m.r[2].y * p.z + m.r[3].y,
                                   m.r[0].z * p.x + m.r[1].z * p.y + m.r[2].z * p.z + m.r[3].z,
                                   m.r[0].w * p.x + m.r[1].w * p.y + m.r[2].w * p.z + m.r[3].w};
    }

    for (ScriptHandle* handle = ScriptHandles_IterFirstOfType(&script->handles, &cursor, kKeyPool); handle;
         handle = ScriptHandles_IterNextOfType(&script->handles, &cursor))
    {
        RagdollBody_GetPlacement(static_cast<const RagdollBody*>(handle->key), &handle->ragdollBody.position,
                                   &handle->ragdollBody.rotation);
        handle->ragdollBody.hasTransform = 1;
    }
}

void ScriptHandleKind_RecordState(const void* kind, LevelScript* script, ScriptHandle* entry)
{
    switch (static_cast<const uint32_t*>(kind) - kScriptHandleKindIds)
    {
    case 2:
    case 14: // through the branch at 0x8252A328
        ScriptHandleKind_RecordEntityState(kind, script, entry);
        return;
    case 3:
        ScriptHandleKind_RecordVehicleState(kind, script, entry);
        return;
    case 7:
        ScriptHandleKind_RecordBackgroundState(kind, script, entry);
        return;
    case 10:
        ScriptHandleKind_RecordAirGateState(kind, script, entry);
        return;
    case 17:
        ScriptHandleKind_RecordActorState(kind, script, entry);
        return;
    case 18:
        ScriptHandleKind_RecordScoreboardState(kind, script, entry);
        return;
    case 22:
        ScriptHandleKind_RecordMrPatchState(kind, script, entry);
        return;
    default:
        return;
    }
}

namespace
{
// Whether the handle's pool counts as the pool given, by kScriptHandleKinds's flags.
bool CountsAs(const ScriptHandle* entry, int pool)
{
    return kScriptHandleKinds[entry->pool].countsAs[pool] != 0;
}
} // namespace

bool ScriptHandleKind_IsA(const void* kind, const ScriptHandle* entry)
{
    switch (static_cast<const uint32_t*>(kind) - kScriptHandleKindIds)
    {
    // 0x82526EA0, word 0's: any handle whose pool is 0 to 24.
    case 0:
        return entry && entry->pool <= 24u;
    case 1:
        return CountsAs(entry, 2); // 0x82526F00
    case 2:
        return CountsAs(entry, 3); // 0x82526FC0
    case 3:
        return CountsAs(entry, 4); // 0x82527020
    case 4:
        return CountsAs(entry, 1); // 0x82526EE0
    case 5:
        return CountsAs(entry, 7); // 0x82526F60
    case 6:
        return CountsAs(entry, 6); // 0x82526F40
    case 7:
        return CountsAs(entry, 5); // 0x82527040
    case 8:
        return CountsAs(entry, 8); // 0x82526FA0
    case 9:
        return CountsAs(entry, 10); // 0x82526F20
    case 10:
        return CountsAs(entry, 11); // 0x82527080
    case 11:
        return CountsAs(entry, 9); // 0x825270A0
    case 12:
        return CountsAs(entry, 12); // 0x825270C0
    case 13:
        return CountsAs(entry, 13); // 0x825270E0
    case 14:
        return CountsAs(entry, 14); // 0x82527060
    case 15:
        return CountsAs(entry, 15); // 0x82527160
    case 16:
        return CountsAs(entry, 16); // 0x82526F80
    case 17:
        return CountsAs(entry, 17); // 0x82526FE0
    case 18:
        return CountsAs(entry, 18); // 0x82527000
    case 19:
        return CountsAs(entry, 19); // 0x82527100
    case 20:
        return CountsAs(entry, 20); // 0x82527140
    case 21:
        return CountsAs(entry, 21); // 0x82527120
    case 22:
        return CountsAs(entry, 22); // 0x82527180
    default:
        return CountsAs(entry, 23); // 0x825271A0
    }
}

// 0x82526ED0. Every kind's: whether there's no handle.
bool ScriptHandleKind_IsNull(const void*, const ScriptHandle* entry)
{
    return entry == nullptr;
}

// 0x82208C40. Every kind's but words 0, 4 and 13: LevelScript_RecordTransforms sends the transform once more.
void ScriptHandle_SetSendsOnce(const void*, ScriptHandle* entry)
{
    entry->sendsOnce = 1;
}

// 0x8252C508. The entity kinds', words 2 and 17's: clears what was last sent, takes the entity's colour and
// keeps the first 0x1C0 bytes of its params. The position and scale are v45 | v77, taken as zero.
void ScriptHandleKind_InitEntity(ScriptHandle* entry, const Entity* entity, const void* params)
{
    constexpr float kNever = -9999.0f;
    entry->sentTime = 0.0f;
    entry->sentPosition = Vec4{};
    entry->entityRecord.scaleSentTime = kNever;
    entry->entityRecord.hasRecordedTint = 0;
    entry->entity.scaleIsWaiting = 0;
    entry->sentRotation = kIdentityQuat;
    entry->entity.sentScale = Vec4{};
    entry->entity.sentColour = Entity_GetColour(entity);
    entry->entity.colourSentTime = kNever;
    entry->entity.glowSentTime = kNever;
    entry->entity.colourIsWaiting = 0;
    std::memcpy(entry->entityRecord.spawnParams, params, sizeof(entry->entityRecord.spawnParams));
}

namespace
{
// 0x8252CD90. Word 3's: then the vehicle's damageStage as last seen.
void ScriptHandleKind_InitVehicle(ScriptHandle* entry, const Entity* entity, const void* params)
{
    ScriptHandleKind_InitEntity(entry, entity, params);
    entry->word3.gateParams = static_cast<const Entity*>(entry->key)->damageStage;
    entry->word3.quadPeriodStart = -9999.0f;
    entry->word3.quadsInPeriod = 0;
}

// Words 7, 18 and 22's: then the kind's own bytes of the params, from their start, at 0x280.
template <size_t Bytes>
void CopyKindParams(ScriptHandle* entry, const Entity* entity, const void* params)
{
    static_assert(Bytes <= sizeof(entry->spawnExtra));
    ScriptHandleKind_InitEntity(entry, entity, params);
    std::memcpy(entry->spawnExtra, params, Bytes);
}

// 0x82529F88. Word 10's: 0x1E8 bytes of the params, then clears the value event 90 records.
void ScriptHandleKind_InitAirGate(ScriptHandle* entry, const Entity* entity, const void* params)
{
    ScriptHandleKind_InitEntity(entry, entity, params);
    std::memcpy(entry->spawnExtra, params, 0x1E8);
    entry->word10.gateState = 0;
}
} // namespace

void ScriptHandleKind_Init(const void* kind, ScriptHandle* entry, const Entity* entity, const void* params)
{
    switch (static_cast<const uint32_t*>(kind) - kScriptHandleKindIds)
    {
    case 2:
    case 17:
        ScriptHandleKind_InitEntity(entry, entity, params);
        return;
    case 14:
        ScriptHandleKind_InitEntity(entry, entity, params); // 0x8252A320, a branch to 8252C508
        return;
    case 3:
        ScriptHandleKind_InitVehicle(entry, entity, params);
        return;
    case 7:
        CopyKindParams<0x1D8>(entry, entity, params); // 0x8252A258
        return;
    case 10:
        ScriptHandleKind_InitAirGate(entry, entity, params);
        return;
    case 18:
        CopyKindParams<0x1C4>(entry, entity, params); // 0x8252CDE8
        return;
    case 22:
        CopyKindParams<0x214>(entry, entity, params); // 0x8252A148
        return;
    default:
        return; // past the end of the other kinds' vtables
    }
}
