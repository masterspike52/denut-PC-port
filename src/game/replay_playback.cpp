#include "game/replay_playback.h"

#include <algorithm>
#include <cmath>

#include "core/array.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/math.h"
#include "core/vector_constants.h"
#include "game/asset_handlers.h"
#include "game/audio_main.h"
#include "game/chal_score_time.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_sight.h"
#include "game/fixed_pool.h"
#include "game/ingame_view.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/replay_controls.h"
#include "game/replay_events.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/havok.h"
#include "libraries/xui.h"

Vec4 g_replaySpinRotation = {0.0f, 0.0f, 0.0f, 1.0f}; // 0x82D9F0C0

namespace
{
float g_replaySpinAngle = 0.0f; // 0x82E19ECC, the spin's angle

float ScriptTimeStep(const LevelScript* script)
{
    const GameWorld* const world = script->world;
    return world->clock.stopTime > 0.0f ? 0.0f : world->clock.timeScale * g_frameTime;
}

ptrdiff_t KindWord(const uint32_t* kind)
{
    return kind - kScriptHandleKindIds;
}

Vec4 Negated(const Vec4& v)
{
    return Vec4{-v.x, -v.y, -v.z, -v.w};
}

Vec4 Conjugate(const Vec4& q)
{
    return Vec4{-q.x, -q.y, -q.z, q.w};
}

Matrix44 TranslationMatrix(float x, float y, float z)
{
    return Matrix44{{{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {x, y, z, 1.0f}}};
}

// The inlined XMMatrixAffineTransformation with a scale of one and no origin: the rotation, then the translation.
Matrix44 RotationTranslation(const Vec4& rotation, const Vec4& position)
{
    Matrix44 m = Matrix44_RotationQuaternion(rotation);
    m.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    return m;
}

// Whether every lane is within the bound of zero, as vcmpbfp tests them.
bool WithinBound(const Vec4& v, float bound)
{
    return std::fabs(v.x) <= bound && std::fabs(v.y) <= bound && std::fabs(v.z) <= bound && std::fabs(v.w) <= bound;
}

Vec4 Lerp(const Vec4& a, const Vec4& b, float t)
{
    return Vec4{(b.x - a.x) * t + a.x, (b.y - a.y) * t + a.y, (b.z - a.z) * t + a.z, (b.w - a.w) * t + a.w};
}

// The key time's place between t0 and t1, clamped to [low, 0.9999].
float KeyFraction(float time, float t0, float t1, float low)
{
    const float s = (time - t0) / (t1 - t0);
    return std::min(std::max(s, low), 0.9999f);
}

// One lane of ReplayKey_InterpolatePosition: a curve from p1 to p2 over h, the slopes t1 and t2 at its ends.
float KeySplineLane(float p1, float p2, float t1, float t2, float u, float h)
{
    const float inverseH = 1.0f / h;
    const float k = (p2 - p1) * (1.0f / (t1 + t2)) * 2.0f;
    const float mid = (p2 - p1) * (inverseH * 2.0f) - (t1 + t2) * 0.5f;
    float curve;
    if (h * 0.5f >= u)
    {
        curve = (mid - t1) * (u * inverseH * u) + t1 * u;
    }
    else
    {
        const float v = u - h * 0.5f;
        curve = (t1 + mid) * (h * 0.25f) + (mid * v + (t2 - mid) * (v * v * inverseH));
    }
    if (mid * t1 >= 0.0f && mid * t2 >= 0.0f)
        return p1 + curve;
    // Otherwise it rises at t1 for k, then eases into t2.
    float other;
    if (k > u)
        other = t1 * u - t1 / k * (u * u * 0.5f);
    else if (h - k > u)
        other = t1 * k * 0.5f;
    else
    {
        const float w = u - (h - k);
        other = t2 * (w * (w / k)) * 0.5f + t1 * k * 0.5f;
    }
    return p1 + other;
}
Matrix44 AboutBone(const SkeletonBone* bone, const Matrix44& m)
{
    return Matrix44_Multiply(TranslationMatrix(-bone->position[0], -bone->position[1], -bone->position[2]), m);
}
} // namespace

float ReplayCurve_Sample(const ReplayCurve& curve, float time)
{
    const float span = curve.endTime - curve.startTime;
    if (std::fabs(span) < 0.01)
        return curve.startValue;
    return (time - curve.startTime) / span * (curve.endValue - curve.startValue) + curve.startValue;
}

// 0x82526BD8. The position at the time between keys[1] and keys[2], with keys[0] and keys[3] setting the slopes; a
// lane that doesn't run one way through three keys has no slope there.
Vec4 ReplayKey_InterpolatePosition(const ReplayKey* keys, float time)
{
    constexpr float kMonotone = 1e-6f; // flt_821099B8
    const Vec4& p0 = keys[0].position;
    const Vec4& p1 = keys[1].position;
    const Vec4& p2 = keys[2].position;
    const Vec4& p3 = keys[3].position;
    const float inverse20 = 1.0f / (keys[2].time - keys[0].time);
    const float inverse31 = 1.0f / (keys[3].time - keys[1].time);
    const float u = time - keys[1].time;
    const float h = keys[2].time - keys[1].time;
    float out[4];
    for (int i = 0; i < 4; ++i)
    {
        const float a = (&p0.x)[i];
        const float b = (&p1.x)[i];
        const float c = (&p2.x)[i];
        const float d = (&p3.x)[i];
        const float t1 = (c - b) * (b - a) > kMonotone ? (c - a) * inverse20 : 0.0f;
        const float t2 = (d - c) * (c - b) > kMonotone ? (d - b) * inverse31 : 0.0f;
        out[i] = KeySplineLane(b, c, t1, t2, u, h);
    }
    return Vec4{out[0], out[1], out[2], out[3]};
}

// 0x82526550. The position and rotation at the time: the end keys' outside them, the rotations slerped between, the
// positions on ReplayKey_InterpolatePosition's curve where both neighbours span time, else blended straight.
bool ReplayObject_SampleKeys(const ReplayObject* object, float time, Vec4* position, Vec4* rotation)
{
    constexpr float kEdgeLow = 1e-6f;
    constexpr float kLow = 1e-5f; // flt_82109B08
    const int32_t count = object->keyCount;
    if (!count)
        return false;
    const ReplayKey* const keys = object->keys;
    if (time <= keys[0].time)
    {
        *position = keys[0].position;
        *rotation = keys[0].rotation;
        return true;
    }
    if (time >= keys[count - 1].time)
    {
        *position = keys[count - 1].position;
        *rotation = keys[count - 1].rotation;
        return true;
    }

    int32_t index = 0;
    for (int32_t i = 0; i < count; ++i)
    {
        if (keys[i].time >= time)
        {
            index = std::max(i - 1, 0);
            break;
        }
    }
    const ReplayKey& from = keys[index];
    if (index + 2 >= count || index < 1)
    {
        if (index + 1 >= count)
        {
            *position = from.position;
            *rotation = from.rotation;
            return true;
        }
        const ReplayKey& to = keys[index + 1];
        const float s =
            to.time - from.time == 0.0f ? 0.5f : KeyFraction(time, from.time, to.time, kEdgeLow);
        *position = Lerp(from.position, to.position, s);
        *rotation = Quat_Slerp(from.rotation, to.rotation, s);
        return true;
    }

    const ReplayKey& to = keys[index + 1];
    if (to.time - from.time == 0.0f)
    {
        *position = Lerp(from.position, to.position, 0.5f);
        *rotation = Quat_Slerp(from.rotation, to.rotation, 0.5f);
        return true;
    }
    const float s = KeyFraction(time, from.time, to.time, kLow);
    if (from.time - keys[index - 1].time != 0.0f && keys[index + 2].time - to.time != 0.0f)
        *position = ReplayKey_InterpolatePosition(&keys[index - 1], time);
    else
        *position = Lerp(from.position, to.position, s);
    *rotation = Quat_Slerp(from.rotation, to.rotation, s);
    return true;
}

// 0x82519898
ReplayObject* ReplayObjects_First(LevelScript* script, ReplayObjectCursor* cursor)
{
    cursor->iterator = script->objectsById.begin();
    return cursor->iterator == script->objectsById.end() ? nullptr : cursor->iterator->second;
}

// 0x82519928
ReplayObject* ReplayObjects_Next(LevelScript* script, ReplayObjectCursor* cursor)
{
    ++cursor->iterator;
    return cursor->iterator == script->objectsById.end() ? nullptr : cursor->iterator->second;
}

// 0x82519760
ReplayObject* ReplayObjects_FirstOfType(LevelScript* script, ReplayObjectKindCursor* cursor, int32_t kind)
{
    cursor->kind = kind;
    cursor->iterator = script->objectsByKind[kind].begin();
    return cursor->iterator == script->objectsByKind[kind].end() ? nullptr : *cursor->iterator;
}

// 0x825197F0
ReplayObject* ReplayObjects_NextOfType(LevelScript* script, ReplayObjectKindCursor* cursor)
{
    ++cursor->iterator;
    return cursor->iterator == script->objectsByKind[cursor->kind].end() ? nullptr : *cursor->iterator;
}

// Words 0, 4 and 13 do nothing (0x824E3AD0); 21 eases its target's floats; the entity words also apply isShown.
void ScriptHandleKind_UpdateReplayObject(const uint32_t* kind, LevelScript* script, ReplayObject* object)
{
    switch (KindWord(kind))
    {
    case 0:
    case 4:
    case 13:
        return;
    case 21:
        ReplayObject_UpdateScreenBlur(script, object);
        return;
    case 2:
    case 3:
    case 7:
    case 10:
    case 14:
    case 17:
    case 18:
    case 22:
        ReplayObject_UpdateEntity(kind, script, object);
        return;
    default:
        ReplayObject_UpdateUnlessBody(kind, script, object);
        return;
    }
}

// 0x8251B5E8, every kind's but words 0, 4, 13 and 21 (0x824E3AD0): runs ReplayObject_ApplyKeys when a test of the
// kind's passes, and only words 5 and 23 have that return 1 (0x826B9BD0; the rest 0x826B9BC8).
void ScriptHandleKind_UpdateReplayBody(const uint32_t* kind, LevelScript* script, ReplayObject* object)
{
    switch (KindWord(kind))
    {
    case 5:
    case 23:
        ReplayObject_ApplyKeys(kind, script, object);
        return;
    default:
        return;
    }
}

// Words 1 and 6 return 0 (0x826B9BC8) and word 7 1 (0x826B9BD0).
bool ScriptHandleKind_ApplyTransform(const uint32_t* kind, LevelScript* script, ReplayObject* object, const Vec4* position,
                           const Vec4* rotation, Vec4* unk, Vec4* unk2, int32_t unk3)
{
    switch (KindWord(kind))
    {
    case 2:
    case 10:
    case 14:
    case 17:
    case 18:
    case 22:
        return ReplayObject_PlaceEntity(kind, script, object, position, rotation, unk, unk2, unk3);
    case 3:
        return ReplayObject_PlaceVehicle(kind, script, object, position, rotation, unk, unk2, unk3);
    case 5:
        return ReplayObject_PlaceMovingPart(kind, script, object, position, rotation, unk, unk2, unk3);
    case 7:
        return true;
    case 8:
        return ReplayObject_PoseBlockBone(kind, script, object, position, rotation, unk, unk2, unk3);
    case 9:
        return ReplayObject_PlaceEffect(kind, script, object, position, rotation, unk, unk2, unk3);
    case 11:
        return ReplayObject_PoseEntityBone(kind, script, object, position, rotation, unk, unk2, unk3);
    case 12:
        return ReplayObject_PlaceCue(kind, script, object, position, rotation, unk, unk2, unk3);
    case 15:
        return ReplayObject_PlaceSpawnedObject(kind, script, object, position, rotation, unk, unk2, unk3);
    case 16:
        return ReplayObject_PoseMovingPartBone(kind, script, object, position, rotation, unk, unk2, unk3);
    case 19:
        return ReplayObject_PlaceWindFunnel(kind, script, object, position, rotation, unk, unk2, unk3);
    case 20:
        return ReplayObject_PlaceCamera(kind, script, object, position, rotation, unk, unk2, unk3);
    case 23:
        return ReplayObject_PlaceRagdollBody(kind, script, object, position, rotation, unk, unk2, unk3);
    default:
        return false;
    }
}

// 0x8251B640. The same test is 0 for all but words 5 and 23 (0x826B9BD0), which skip ReplayObject_ApplyKeys.
void ReplayObject_UpdateUnlessBody(const uint32_t* kind, LevelScript* script, ReplayObject* object)
{
    const ptrdiff_t word = KindWord(kind);
    if (word == 5 || word == 23)
        return;
    ReplayObject_ApplyKeys(kind, script, object);
}

// 0x8251A790. Then shows or hides the entity once isShown changes; shown, it gives back the holds hiddenCount counts.
void ReplayObject_UpdateEntity(const uint32_t* kind, LevelScript* script, ReplayObject* object)
{
    ReplayObject_UpdateUnlessBody(kind, script, object);
    if (!object->shownChanged)
        return;
    auto* const entity = static_cast<Entity*>(object->key);
    if (object->isShown)
    {
        avatar_Show(entity, script->world);
        while (entity->hiddenCount)
        {
            --entity->hiddenCount;
            LevelScript_RecordVisibility(entity);
        }
    }
    else
    {
        avatar_Hide(entity, 1);
    }
    object->shownChanged = 0;
}

// 0x8251B320. Word 21's: eases its target's three floats by the replay's time.
void ReplayObject_UpdateScreenBlur(LevelScript* script, ReplayObject* object)
{
    if (!object)
        return;
    auto* const target = static_cast<ScreenBlurEffect*>(object->key);
    const float time = script->replayTime;
    const float third = ReplayCurve_Sample(object->screenBlur.curves[2], time);
    const float second = ReplayCurve_Sample(object->screenBlur.curves[1], time);
    const float first = ReplayCurve_Sample(object->screenBlur.curves[0], time);
    target->fade = first;
    target->scale = second;
    target->secondFade = third;
    target->holdsValues = 1;
}

// 0x8251B708. Samples the keys at the replay's time and hands a moved or turned result to the kind's ApplyTransform;
// words 4, 7, 8, 9 and 16 get it every time. What that takes is kept in lastPosition and lastRotation.
bool ReplayObject_ApplyKeys(const uint32_t* kind, LevelScript* script, ReplayObject* object)
{
    Vec4 unk = {};
    Vec4 unk2 = {};
    Vec4 position;
    Vec4 rotation;
    if (!ReplayObject_SampleKeys(object, script->replayTime, &position, &rotation))
        return false;

    const bool moved =
        position.x != object->lastPosition.x || position.y != object->lastPosition.y || position.z != object->lastPosition.z;
    bool send = moved;
    if (!moved)
    {
        // A turn within kVecEpsilon of the last, or of its negation, is the same.
        const Vec4& last = object->lastRotation;
        auto within = [](const Vec4& a, const Vec4& b) {
            return std::fabs(a.x - b.x) <= kVecEpsilon.x && std::fabs(a.y - b.y) <= kVecEpsilon.y &&
                   std::fabs(a.z - b.z) <= kVecEpsilon.z && std::fabs(a.w - b.w) <= kVecEpsilon.w;
        };
        const Vec4 negated = {-last.x, -last.y, -last.z, -last.w};
        const bool same = within(rotation, last) || within(rotation, negated);
        const int32_t type = object->kind;
        send = !same || type == 8 || type == 4 || type == 7 || type == 16 || type == 9;
    }
    if (!send)
        return false;
    if (!ScriptHandleKind_ApplyTransform(kind, script, object, &position, &rotation, &unk, &unk2, 0))
        return false;
    object->lastPosition = position;
    object->lastRotation = rotation;
    return true;
}

// 0x8251A730. The entity words': places the entity unless it hangs from a bone (parent kind 2).
bool ReplayObject_PlaceEntity(const uint32_t*, LevelScript*, ReplayObject* object, const Vec4* position, const Vec4* rotation,
                      Vec4*, Vec4*, int32_t)
{
    auto* const entity = static_cast<Entity*>(object->key);
    if (!entity || Entity_GetParentKind(entity) == 2)
        return false;
    Entity_SetPositionAndRotation(entity, *position, *rotation);
    entity->bodyFlags |= 4;
    return true;
}

// 0x8251A228. Word 3's: places the body like ReplayObject_PlaceEntity and gives it the velocity and turn rate that carry it
// there over its frame step.
bool ReplayObject_PlaceVehicle(const uint32_t*, LevelScript*, ReplayObject* object, const Vec4* position,
                        const Vec4* rotation, Vec4*, Vec4*, int32_t)
{
    constexpr float kSame = 1e-5f;      // 0x82109B08
    constexpr float kMinAxis = 1e-5f;
    constexpr float kMinStep = 1e-6f;   // flt_821099B8
    constexpr float kPi = 3.1415927f;   // flt_82109804
    constexpr float kTwoPi = 6.2831855f; // flt_8210987C

    auto* const entity = static_cast<Entity*>(object->key);
    if (!entity || Entity_GetParentKind(entity) == 2)
        return false;

    const Vec4 next = *rotation;
    const Vec4 last = entity->rotation;
    const float dot = next.x * last.x + next.y * last.y + next.z * last.z + next.w * last.w;
    const Vec4 from = dot >= 0.0f ? last : Negated(last);
    const float step = 1.0f / entity->frameTime;
    const Vec4 velocity{(position->x - entity->position.x) * step, (position->y - entity->position.y) * step,
                        (position->z - entity->position.z) * step, (position->w - entity->position.w) * step};

    Vec4 turn = Quat_Normalize(Quat_Multiply(next, Conjugate(from)));
    if (turn.w < 0.0f)
        turn = Negated(turn);
    const Vec4 apart{next.x - from.x, next.y - from.y, next.z - from.z, next.w - from.w};
    const Vec4 opposite{next.x + from.x, next.y + from.y, next.z + from.z, next.w + from.w};
    if (WithinBound(apart, kSame) || WithinBound(opposite, kSame))
        turn = Vec4{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    turn = Quat_Normalize(turn);

    // With no turn the Xbox leaves the axis in v45, which isn't set; it's taken as zero.
    Vec4 axis{0.0f, 0.0f, 0.0f, 0.0f};
    float angle = 0.0f;
    const float length = std::sqrt(turn.x * turn.x + turn.y * turn.y + turn.z * turn.z);
    if (length > kMinAxis)
    {
        const float scale = 1.0f / length;
        axis = Vec4{turn.x * scale, turn.y * scale, turn.z * scale, turn.w * scale};
        if (turn.w < 0.0f)
            axis = Negated(axis);
        angle = Math_Acos(turn.w) * 2.0f;
    }
    if (angle > kPi)
        angle = kTwoPi - angle;
    const float rate = angle / entity->frameTime;

    Entity_SetPositionAndRotation(entity, *position, *rotation);
    if (entity->frameTime >= kMinStep)
    {
        entity->velocity = velocity;
        entity->angularVelocity = Vec4{axis.x * rate, axis.y * rate, axis.z * rate, axis.w * rate};
    }
    entity->bodyFlags |= 4;
    return true;
}

// 0x8251A820. Word 8's: poses a block's bone by the keys about the bone's position, the position taken as a scale
// when givesScale is set.
bool ReplayObject_PoseBlockBone(const uint32_t*, LevelScript*, ReplayObject* object, const Vec4* position,
                        const Vec4* rotation, Vec4*, Vec4*, int32_t)
{
    if (!object)
        return false;
    VehicleBlock* const block = object->blockBone.block;
    Entity* const vehicle = block->vehicle;
    if (!vehicle || !vehicle->world)
        return false;
    ModelInstance* const instance = block->model;
    auto* const bones = static_cast<EntityBones*>(instance->boneSlots[vehicle->world->frameIndex]);
    const SkeletonBone* const bone = ModelInstance_GetSkeletonBone(reinterpret_cast<void**>(instance), object->blockBone.bone);

    Matrix44 frame = g_identityMatrix;
    if (bone)
    {
        Matrix44 parent = g_identityMatrix;
        if (bone->parent != 0xFFFF)
            EntityBones_GetMatrix(&parent, bones, bone->parent);
        frame = Matrix44_Multiply(TranslationMatrix(bone->position[0], bone->position[1], bone->position[2]), parent);
    }
    Matrix44 m;
    if (object->blockBone.givesScale)
        m = Matrix44_Multiply(Matrix44_Multiply(Matrix44_Scaling(position->x, position->y, position->z),
                                                Matrix44_RotationQuaternion(*rotation)),
                              frame);
    else
        m = Matrix44_Multiply(RotationTranslation(*rotation, *position), frame);
    if (bone)
        m = AboutBone(bone, m);
    EntityBones_SetMatrix(bones, object->blockBone.bone, m);
    return true;
}

// 0x8251BEA0. Word 9's.
bool ReplayObject_PlaceEffect(const uint32_t*, LevelScript*, ReplayObject* object, const Vec4* position, const Vec4*,
                           Vec4*, Vec4*, int32_t)
{
    static_cast<Effect*>(object->key)->placedPosition = *position;
    return true;
}

// 0x8251AED0. Word 11's: poses an entity's bone by the keys about the bone's position, or scales it by scale when
// that is 0.001 or less.
bool ReplayObject_PoseEntityBone(const uint32_t*, LevelScript* script, ReplayObject* object, const Vec4* position,
                      const Vec4* rotation, Vec4*, Vec4*, int32_t)
{
    constexpr float kKeyed = 0.001f;
    if (!object)
        return false;
    Entity* const entity = object->entityBone.entity;
    if (!entity || !entity->world)
        return false;
    auto* const instance = reinterpret_cast<ModelInstance*>(entity->model);
    auto* const bones = static_cast<EntityBones*>(instance->boneSlots[script->world->frameIndex]);
    const SkeletonBone* const bone = ModelInstance_GetSkeletonBone(entity->model, object->entityBone.bone);

    const Matrix44 frame =
        bone ? TranslationMatrix(bone->position[0], bone->position[1], bone->position[2]) : g_identityMatrix;
    const float scale = object->entityBone.scale;
    Matrix44 m = scale > kKeyed ? Matrix44_Multiply(RotationTranslation(*rotation, *position), frame)
                                : Matrix44_Scaling(scale, scale, scale);
    if (bone)
        m = AboutBone(bone, m);
    EntityBones_SetMatrix(bones, object->entityBone.bone, m);
    return true;
}

// 0x8251B4E8. Word 12's: moves the sound.
bool ReplayObject_PlaceCue(const uint32_t*, LevelScript*, ReplayObject* object, const Vec4* position, const Vec4*,
                           Vec4*, Vec4*, int32_t)
{
    Audio_SetSoundPosition(object->key, &position->x);
    return true;
}

// 0x8251B518. Word 15's: places the entity, turned by g_replaySpinRotation as well when spins is set. It always returns
// 0, so the keys it took aren't kept.
bool ReplayObject_PlaceSpawnedObject(const uint32_t*, LevelScript*, ReplayObject* object, const Vec4* position, const Vec4* rotation,
                      Vec4*, Vec4*, int32_t)
{
    auto* const entity = static_cast<Entity*>(object->key);
    if (!entity || Entity_GetParentKind(entity) == 2)
        return false;
    const Vec4 turn = object->objectPart.spins ? Quat_Multiply(*rotation, g_replaySpinRotation) : *rotation;
    Entity_SetPositionAndRotation(entity, *position, turn);
    entity->bodyFlags |= 4;
    return false;
}

// 0x8251BB38. Word 16's: poses a bone by the keys, then grows the attachment's boxes by its model's bounds there.
bool ReplayObject_PoseMovingPartBone(const uint32_t*, LevelScript* script, ReplayObject* object, const Vec4* position,
                      const Vec4* rotation, Vec4*, Vec4*, int32_t)
{
    constexpr int kModelBoundsSlot = 5; // chunk 5: its box's low corner at 0x28, its high one at 0x34
    if (!object)
        return false;
    // With no slot the Xbox reads the null world's 0x50.
    GameWorld* const world = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    const Matrix44 m = RotationTranslation(*rotation, *position);
    EntityBones_SetMatrix(static_cast<EntityBones*>(object->movingPartBone.boneSlots[world->frameIndex]), object->movingPartBone.bone, m);

    ModelInstanceAttachment* const attachment = object->movingPartBone.attachment;
    if (!attachment)
        return true;
    const Matrix44 placed = Matrix44_Multiply(m, *attachment->firstFrame);
    const auto* const chunks =
        reinterpret_cast<const ModelChunks*>(Caff_Pointer(attachment->instance->asset->parts));
    const auto* const box = static_cast<const float*>(chunks->chunks[kModelBoundsSlot]);
    const Vec4 low{box[10], box[11], box[12], 0.0f};
    const Vec4 high{box[13], box[14], box[15], 0.0f};
    Vec4 min;
    Vec4 max;
    Matrix44_TransformAabb(placed, low, high, &min, &max);
    ModelAttachment_GrowBounds(attachment, script->world->bufferIndex, min, max);
    return true;
}

// 0x8251B408. Word 19's: places the point and the z axis turned by the rotation.
bool ReplayObject_PlaceWindFunnel(const uint32_t*, LevelScript*, ReplayObject* object, const Vec4* position, const Vec4* rotation,
                      Vec4*, Vec4*, int32_t)
{
    auto* const target = static_cast<WindFunnelEffect*>(object->key);
    target->center = *position;
    const Vec4 axis{kVecUnitZ.x, kVecUnitZ.y, kVecUnitZ.z, 0.0f};
    target->axis = Quat_Multiply(*rotation, Quat_Multiply(axis, Conjugate(*rotation)));
    return true;
}

// 0x8251A208. Word 20's: keeps the position and rotation on the script.
bool ReplayObject_PlaceCamera(const uint32_t*, LevelScript* script, ReplayObject*, const Vec4* position,
                        const Vec4* rotation, Vec4*, Vec4*, int32_t)
{
    script->cameraPosition = *position;
    script->cameraRotation = *rotation;
    return true;
}

// 0x8251B898. Word 5's: finds the entity's entry with the bone slots and bone, then puts its body there, keyframed.
// With offsetsByBody it moves the caller's own position, which ReplayObject_ApplyKeys then keeps in lastPosition.
bool ReplayObject_PlaceMovingPart(const uint32_t*, LevelScript*, ReplayObject* object, const Vec4* position,
                        const Vec4* rotation, Vec4*, Vec4*, int32_t)
{
    constexpr uint8_t kMotionKeyframed = 6;
    constexpr uint8_t kMotionFixed = 7;
    if (!object)
        return false;
    if (!object->movingPart.part)
    {
        // Like the Xbox, the last match wins.
        Entity* const entity = object->movingPart.entity;
        for (MovingPart* entry = entity->movingParts; entry < entity->movingPartsEnd; ++entry)
        {
            if (entry->boneSets != object->movingPart.boneSlots || entry->bone != object->movingPart.bone)
                continue;
            object->movingPart.part = entry;
            if (object->movingPart.skipsPlacement)
                entry->isReplayed = 1;
        }
    }
    const MovingPart* const entry = object->movingPart.part;
    if (!entry)
        return false;
    HavokRigidBody* const body = entry->body;
    if (!HavokEntity_World(body))
        return false;
    const uint8_t motion = HavokEntity_MotionType(body);
    if (motion != kMotionFixed && motion != kMotionKeyframed)
        hkpRigidBody_SetMotionType(body, kMotionKeyframed, 1, 0);

    Vec4 place = *position;
    if (object->movingPart.offsetsByBody)
    {
        const Vec4 offset = Quat_Rotate(*rotation, HavokRigidBody_CenterOfMassLocal(body));
        place = Vec4{place.x - offset.x, place.y - offset.y, place.z - offset.z, place.w - offset.w};
        *const_cast<Vec4*>(position) = place;
    }
    hkpRigidBody_setPositionAndRotation(body, &place, rotation);
    return true;
}

// 0x8251BA10. Word 23's: gives the entity's body the velocities that bring it there in a script step.
bool ReplayObject_PlaceRagdollBody(const uint32_t*, LevelScript* script, ReplayObject* object, const Vec4* position,
                      const Vec4* rotation, Vec4*, Vec4*, int32_t)
{
    constexpr uint8_t kMotionKeyframed = 6;
    constexpr uint8_t kMotionFixed = 7;
    constexpr float kShortestStep = 0.0001f; // a 30th on the Xbox, flt_82109E44, where no frame is shorter
    if (!object)
        return false;
    const EntityRagdoll* const list = object->ragdollBody.entity->ragdoll;
    if (object->ragdollBody.bodyIndex < 0 && list)
    {
        const uint32_t* const map = list->ragdoll->replayNumbers;
        const uint32_t value = object->ragdollBody.bodyBone;
        object->ragdollBody.bodyIndex = static_cast<int32_t>(map ? map[value] : value);
    }
    if (object->ragdollBody.bodyIndex < 0 || !list)
        return false;

    void* const body = list->bodies[object->ragdollBody.bodyIndex].rigidBody;
    const uint8_t motion = HavokEntity_MotionType(body);
    if (motion == kMotionFixed)
        return true;
    if (motion != kMotionKeyframed)
        hkpRigidBody_SetMotionType(static_cast<HavokRigidBody*>(body), kMotionKeyframed, 1, 0);
    hkpKeyFrameUtility_applyHardKeyFrame(position, rotation, 1.0f / std::max(kShortestStep, ScriptTimeStep(script)), body);
    return true;
}

// 0x82523330. Shows the replay's time and scores on the first player's score and time scene: one score from ownRow, or
// two rows from shownCurves's curves (showsSides set) or shownRows's scores, shown only while menuState is 1.
void Replay_UpdateScoreDisplay(LevelScript* script)
{
    constexpr uint32_t kRows = 2;
    if (!g_session.hasFirstPlayer)
        return;
    Profile* const player = g_session.players[0];
    if (!player || !script->scoreSceneIsMade || !script->scoresAreSetUp)
        return;
    const float time = ReplayCurve_Sample(script->timeCurve, script->replayTime);
    if (!script->showsTwoRows)
    {
        const LevelScriptScoreRow& row = script->scoreRows[script->ownRow];
        if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, player))
        {
            ChalScoreTime_c_SetScore(scene, row.score);
            ChalScoreTime_c_SetTime(scene, time);
            ChalScoreTime_c_LightMedal(scene, row.medal);
        }
        return;
    }
    for (uint32_t i = 0; i < kRows; ++i)
    {
        const int32_t index = script->showsSides ? script->shownCurves[i] : script->shownRows[i];
        if (index >= 0 && script->menuState == 1)
        {
            if (script->showsSides)
            {
                const LevelScriptScoreCurve& row = script->scoreCurves[index];
                const auto score = static_cast<int32_t>(ReplayCurve_Sample(row.scoreCurve, script->replayTime));
                ChalScoreTime_c_ShowRowForPlayer(player, i, score, row.place, 0xFF, row.fillColour, row.name);
            }
            else
            {
                const LevelScriptScoreRow& row = script->scoreRows[index];
                ChalScoreTime_c_ShowRowForPlayer(player, i, row.score, row.place, 0xFF, row.fillColour, row.name);
            }
            if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, player))
                ChalScoreTime_c_SetTime(scene, time);
        }
        else if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, player))
        {
            ChalScoreTime_c_HideRow(scene, i);
        }
    }
}

// 0x82267F80. While a replay plays: takes out the entities on vehiclesToRemove, steps every replay object, plays the
// sound objects' sliders and volume and destroys the stopped ones, then turns g_replaySpinRotation by 3 pi a second.
void Replay_UpdateObjects(LevelScript* script)
{
    constexpr float kSpinRate = 9.424778f; // flt_82109AD8, 3 pi
    constexpr float kTwoPi = 6.2831855f;   // flt_8210987C
    constexpr int kSoundKind = 12;
    constexpr int kSliders = 6;

    if (!script)
    {
        script = Level_CurrentScript();
        if (!script)
            return;
    }
    if (!script->isPlayingBack)
        return;

    Array* const queued = script->vehiclesToRemove;
    for (auto** it = reinterpret_cast<Entity**>(queued->begin); it < reinterpret_cast<Entity**>(queued->end); ++it)
        Entity_RemoveWithChildren(*it, 0);
    queued->end = queued->begin;

    ReplayObjectCursor all;
    for (ReplayObject* object = ReplayObjects_First(script, &all); object; object = ReplayObjects_Next(script, &all))
        ScriptHandleKind_UpdateReplayObject(object->kindId, script, object);

    Replay_UpdateScoreDisplay(script);

    // The ids of the sounds to destroy, kept until the walk is over.
    FixedPool stopped;
    FixedPool_Init(&stopped, 8, 100);
    ReplayObjectKindCursor sounds;
    for (ReplayObject* object = ReplayObjects_FirstOfType(script, &sounds, kSoundKind); object;
         object = ReplayObjects_NextOfType(script, &sounds))
    {
        auto& sound = object->sound;
        sound.lifeLeft -= ScriptTimeStep(script);
        if (!AudioEmitter_IsHandlePlaying(object->key) || sound.lifeLeft < 0.0f)
        {
            if (auto* const id = static_cast<uint32_t*>(FixedPool_Alloc(&stopped)))
                *id = object->id;
            continue;
        }
        for (int i = 0; i < kSliders; ++i)
        {
            if (!sound.sliderHasCurve[i] || !sound.sliderIsUsed[i])
                continue;
            const float value = ReplayCurve_Sample(sound.sliderCurves[i], script->replayTime);
            if (sound.lastSliderValues[i] != value)
            {
                AudioEmitter_SetSliderValue(object->key, sound.sliderNames[i], value);
                sound.lastSliderValues[i] = value;
            }
        }
        if (sound.volumeIsUsed)
        {
            const float volume = ReplayCurve_Sample(sound.volumeCurve, script->replayTime);
            if (volume != sound.lastVolume)
            {
                Audio_SetSoundVolume(object->key, volume);
                sound.lastVolume = volume;
            }
        }
    }

    ArenaCursor cursor = {&stopped.arena.first, nullptr};
    const uint32_t* id = nullptr;
    if (stopped.arena.first.start && stopped.arena.first.start < stopped.arena.first.cur)
    {
        cursor.element = stopped.arena.first.start - stopped.elementSize;
        id = reinterpret_cast<const uint32_t*>(FixedPool_NextUsedBlock(&stopped, &cursor));
    }
    for (; id; id = reinterpret_cast<const uint32_t*>(FixedPool_NextUsedBlock(&stopped, &cursor)))
        ReplayObjects_Destroy(script, *id);
    ChunkedArena_Free(&stopped.arena);

    float angle = g_replaySpinAngle + ScriptTimeStep(script) * kSpinRate;
    g_replaySpinAngle = angle;
    if (angle >= kTwoPi)
    {
        angle -= kTwoPi;
        g_replaySpinAngle = angle;
    }
    // The Xbox's axis is v40 | v72; v40 isn't set, so it's taken as v72, the y axis.
    float s;
    float c;
    Math_SinCos(angle * 0.5f, &s, &c);
    g_replaySpinRotation = Vec4{kVecUnitY.x * s, kVecUnitY.y * s, kVecUnitY.z * s, c};
}

// 0x82519CE0. Once the replay ran out: the repeat end (state 5) when it has one, else the end title (state 4) once
// its asset is in, else state 6.
void Replay_OpenEndMenu(LevelScript* script)
{
    if (!g_session.hasFirstPlayer)
        return;
    bool opened = false;
    if (script->hasResults && script->replayWasOnline)
    {
        if (Replay_ShowResults(script))
        {
            Replay_SetMenuState(script, 5);
            opened = true;
        }
    }
    else if (script->hasResults && script->results[0].hasResult && script->scoreRows[0].isUsed)
    {
        if (void* const asset = Asset_Get(&script->replayChallengeAsset, 0))
        {
            Asset_Release(asset);
            Replay_SetMenuState(script, 4);
            opened = true;
        }
    }
    if (!opened)
        Replay_SetMenuState(script, 6);
}

namespace
{
ReplayRecord* CurrentRecord(const ReplayRecordList* list)
{
    const auto count = static_cast<int32_t>(Array_Count(list->records));
    if (list->cursor >= count || list->cursor < 0)
        return nullptr;
    return *static_cast<ReplayRecord**>(Array_At(list->records, static_cast<uint32_t>(list->cursor)));
}

void StepRecord(ReplayRecordList* list, bool back)
{
    const auto count = static_cast<int32_t>(Array_Count(list->records));
    if (back)
        list->cursor = list->cursor > 0 ? list->cursor - 1 : -1;
    else
        list->cursor = list->cursor < count - 1 ? list->cursor + 1 : count;
}
} // namespace

// 0x821BE2B8. While a replay plays in menu state 1: plays its records up to the time the speed moves it to, pausing
// at a type 107 record going back and ending at either end; then shows the score rows' scenes while their entity
// can be seen.
void Replay_PlayRecords(LevelScript* script)
{
    constexpr int32_t kPauseRecord = 107;
    constexpr int32_t kStopRecord = 24;
    constexpr float kMaxStep = 0.06f; // flt_8210051C
    constexpr uint32_t kNoScene = 0xFFFFFFFFu;
    constexpr int kRows = 8;
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->isPlayingBack)
        return;
    GameWorld* const world = script->world;
    if (script->restoresBodies)
    {
        BreakOffPartsRegistry_ReleaseAllParts(world->physics.breakOffParts, world);
        script->restoresBodies = 0;
    }
    if (script->menuState != 1)
        return;
    LevelScript_UpdateReplayCamera(script);

    ReplayRecordList* const records = script->records;
    if (world->state == 1)
    {
        if (script->hasNextSpeed == 1)
        {
            script->speed = script->nextSpeed;
            script->hasNextSpeed = 0;
            StepRecord(records, script->nextSpeed < 0.0f);
        }
        else
        {
            const float scaled = world->clock.timeScale * g_frameTime;
            const float step = world->clock.stopTime > 0.0f ? 0.0f : std::min(scaled, kMaxStep);
            const float delta = script->speed * step;
            const bool back = delta < 0.0f;
            script->isAtEnd = 0;
            script->isAtStart = 0;
            float target = script->replayTime + delta;
            if (target < 0.0f)
                target = 0.0f;
            ReplayRecord* record = CurrentRecord(records);
            if (!record)
                script->isAtEnd = 1;
            while (record && (back ? record->time >= target : record->time <= target))
            {
                if (script->speed < 0.0f && record->type == kPauseRecord)
                {
                    script->isAtStart = 1;
                    script->replayTime = record->time;
                    break;
                }
                kReplayEventHandlers[record->type](script, record, record->payload, 1);
                script->replayTime = record->time;
                StepRecord(records, back);
                record = CurrentRecord(records);
                if (!record)
                    script->isAtEnd = 1;
                else if (record->type == kStopRecord)
                    break;
            }
            if (script->isAtEnd || script->isAtStart)
            {
                if (script->isAtStart)
                    Replay_Pause(script);
                if (script->isAtEnd && !script->wasAtEnd)
                    Replay_OpenEndMenu(script);
            }
            else
            {
                script->replayTime = target;
            }
            script->wasAtEnd = script->isAtEnd;
        }
    }

    if (!script->scoreSceneIsMade || !script->scoresAreSetUp || !script->showsTwoRows)
        return;
    for (int row = 0; row < kRows; ++row)
    {
        const LevelScriptScoreRow& entry = script->scoreRows[row];
        if (!entry.isUsed || entry.nameScene == kNoScene || !entry.entity)
            continue;
        Entity* focus = nullptr;
        const int32_t picked = script->pickedRow;
        if (picked == -1)
            focus = script->followedEntity;
        else if (picked >= 0 && picked < kRows && script->scoreRows[picked].isUsed && script->scoreRows[picked].entity)
            focus = script->scoreRows[picked].entity;
        const bool shown = entry.entityIsShown && LevelScript_CanCameraSeeEntity(script, focus, entry.entity);
        UIScene* const scene = App_FindSceneInstance(g_app->sceneTable, entry.nameScene);
        XuiElementSetShow(scene->object, shown);
    }
}
