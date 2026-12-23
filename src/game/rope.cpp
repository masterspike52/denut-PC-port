#include "game/rope.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "game/asset_handlers.h"
#include "game/collectable.h"
#include "game/collision_attach.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/havok_constraints.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/player_camera.h"
#include "game/r1_audio.h"
#include "game/rope_ends.h"
#include "game/rope_physics.h"
#include "game/script_conditions.h"
#include "game/world_query.h"

namespace
{
constexpr int32_t kMotionTypeKeyframed = 6;
constexpr int32_t kStart = 0;
constexpr int32_t kEnd = 1;

Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec4 Min(const Vec4& a, const Vec4& b)
{
    return Vec4{std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z), std::min(a.w, b.w)};
}

Vec4 Max(const Vec4& a, const Vec4& b)
{
    return Vec4{std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z), std::max(a.w, b.w)};
}

Vec4 TransformPoint(const Vec4& point, const Matrix44& m)
{
    return Add(Vec3_TransformNormal(point, m), m.r[3]);
}

void Send(Entity* entity, WorldMessage* message)
{
    Entity_Class(entity)->handleMessage(reinterpret_cast<Object*>(entity), message);
}

void SendRope(Entity* entity, int32_t type, Entity* rope)
{
    WorldMessageRope message{};
    WorldMessage_Init(&message, type);
    message.rope = rope;
    Send(entity, &message);
}

// The hkpWorld the rope's world steps.
void* PhysicsWorld(const Rope* rope)
{
    return rope->world->physics.havokWorld;
}

// Whether the rope's own first and last segments are in the world, and so what sits at its ends is too.
bool HasStart(const Rope* rope)
{
    return rope->firstActive == 0 && rope->endActive > 0;
}

bool HasEnd(const Rope* rope)
{
    return rope->endActive == rope->segmentCount && rope->firstActive < rope->endActive;
}

ModelInstance* EndModel(const Rope* rope, int32_t kind)
{
    return kind == 1 ? rope->magnetModel : kind == 2 ? rope->ballModel : rope->segmentModel;
}

bool Holds(RopeEnd* end, const Entity* entity)
{
    return end && end->holdsEntity(end, entity);
}

void LetGo(RopeEnd* end)
{
    if (end)
        end->letGo(end);
}

// Lets go of the entity at whichever end holds it, the start first.
void LetGoOf(Rope* rope, const Entity* entity)
{
    if (Holds(rope->startAttachment, entity))
        LetGo(rope->startAttachment);
    else if (Holds(rope->endAttachment, entity))
        LetGo(rope->endAttachment);
}

// The script while it records handles, else null.
LevelScript* RecordingScript()
{
    LevelScript* const script = Level_CurrentScript();
    return script && script->isRecording && !script->isReplay ? script : nullptr;
}

void* HandleKey(int32_t key)
{
    return reinterpret_cast<void*>(static_cast<intptr_t>(key));
}

// The index of the body among the rope's, or -1.
int32_t BodyIndex(const Rope* rope, const void* body)
{
    const PhysicsRope* const physics = rope->physicsRope;
    for (int32_t i = 0; i < physics->segmentCount; ++i)
    {
        if (physics->bodies[i] == body)
            return i;
    }
    return -1;
}

void KeyframeBody(HavokReferencedObject* body)
{
    hkpRigidBody_SetMotionType(reinterpret_cast<Entity_758_D4*>(body), kMotionTypeKeyframed, 1, 0);
}

void AddBodyProperty(void* body, uint32_t key)
{
    if (!HavokEntity_HasProperty(body, key))
        hkpWorldObject_AddProperty(body, key, 1);
}

// A time counted down to 0.
float CountDown(float time, float step)
{
    return std::max(time - step, 0.0f);
}

// The lengths and mass a segment takes from its end's own params or the rope's.
struct SegmentSize
{
    float length;
    float radius;
    float mass;
    float pivotLength;
};

// Makes what sits at an end by its kind; a kind 0 one copies its attach block. False for an unknown kind.
bool CreateEnd(const Rope* rope, const RopeParams* params, int32_t kind, uint32_t blockAddress, RopeEnd** end,
               RopeAttachBlock** block, SegmentSize* size)
{
    constexpr float kMagnetLength = 0.6f;
    constexpr float kMagnetRadius = 1.2f;
    switch (kind)
    {
    case 0:
        *block = nullptr;
        if (blockAddress)
        {
            *block = static_cast<RopeAttachBlock*>(Mem_Alloc(sizeof(RopeAttachBlock)));
            **block = *reinterpret_cast<const RopeAttachBlock*>(Caff_Pointer(blockAddress));
        }
        *end = Rope_CreateEndKind0();
        *size = SegmentSize{rope->segmentLength, rope->segmentRadius, rope->segmentMass, rope->segmentLength};
        return true;
    case 1:
        *end = Rope_util_82543A78(kMagnetLength, kMagnetRadius);
        *size = SegmentSize{params->magnetLength, params->magnetRadius, params->magnetMass, params->magnetPivotLength};
        return true;
    case 2:
        *end = Rope_GetClass_callback_helper_825445B0(&params->stickCue, &params->letGoCue, params->phantomHalfSize,
                                                      params->pull);
        *size = SegmentSize{params->ballLength, params->ballRadius, params->ballMass, params->ballPivotLength};
        return true;
    default:
        return false;
    }
}

ModelInstance* CreateEndModel(const AssetId& asset)
{
    constexpr AssetId kNone = 0; // dword_82108278
    return Movie_SameAsset(&asset, &kNone) ? nullptr : ModelInstance_Create(&asset, 0, nullptr, nullptr);
}

struct HandleIdEvent
{
    uint32_t id;
};

// What event 72 records: a bone's new handle, its entity's handle and the bone.
struct BoneHandleEvent
{
    uint32_t id;
    uint32_t parent; // 0x04
    int32_t bone;    // 0x08
};

struct BoneScaleEvent
{
    uint32_t id;
    float scale; // 0x04
};
} // namespace

// 0x824F67E0. The Xbox gives its own 3344 bytes.
void Rope_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Rope);
    sizes->paramsSize = sizeof(RopeParams);
}

// 0x824F67F8
const ObjectClass* Rope_GetClass()
{
    static const AvatarClass objectClass = []
    {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = Rope_GetSize;
        table.init = Rope_Init;
        table.destroy = Rope_Destroy;
        table.handleMessage = Rope_HandleMessage;
        table.step = Rope_Slot5;
        table.stepAfterPhysics = Rope_Slot6;
        table.addToDrawList = Rope_GetClass_callback_824F6898;
        return table;
    }();
    return &objectClass;
}

// 0x824F6898. Each segment is a model of its own, or they're all bones of the entity's.
WorldDrawEntry* Rope_GetClass_callback_824F6898(Entity* entity, void* const* unk,
                                                             WorldDrawList* list)
{
    constexpr uint32_t kTinted = 0x1000;
    auto* const rope = static_cast<Rope*>(entity);
    if (!rope->physicsRope)
        return nullptr;
    if (rope->usesOneModel)
    {
        if (!rope->model)
            return nullptr;
        WorldDrawEntry* const entry = Common_util_82219FD8(rope, unk, list);
        if (entry)
        {
            Color_UnpackArgb(rope->drawColor, entry->tint);
            entry->flags[0] |= kTinted;
            entry->flags[1] |= kTinted;
        }
        return entry;
    }

    ModelInstance* const startModel = EndModel(rope, rope->startKind);
    ModelInstance* const endModel = EndModel(rope, rope->endKind);
    for (int32_t i = rope->firstActive; i < rope->endActive; ++i)
    {
        ModelInstance* const model = i == 0 ? startModel : i == rope->segmentCount - 1 ? endModel : rope->segmentModel;
        WorldDrawEntry* const entry =
            Rope_GetClass_callback_helper(rope, model, list, rope->segmentPositions[i], rope->segmentRotations[i]);
        Rope_GetClass_callback_helper_8252E6D0(rope, i, entry, true);
    }
    if (rope->drawsExtraSegment)
        Rope_GetClass_callback_helper(rope, rope->segmentModel, list, rope->extraPosition, rope->extraRotation);
    for (int32_t i = 0; i < rope->firstActive; ++i)
        Rope_GetClass_callback_helper_8252E6D0(rope, i, nullptr, false);
    for (int32_t i = rope->endActive; i < rope->segmentCount; ++i)
        Rope_GetClass_callback_helper_8252E6D0(rope, i, nullptr, false);
    return nullptr;
}

// 0x824F6A78. As Common_util_82219FD8, but placed on its own and always tinted.
WorldDrawEntry* Rope_GetClass_callback_helper(Rope* rope, ModelInstance* model,
                                                           WorldDrawList* list, const Vec4& position,
                                                           const Vec4& rotation)
{
    WorldDrawEntry* const entry = Common_util_8221A110(list);
    entry->model = model;
    Matrix44 transform = Matrix44_RotationQuaternion(rotation);
    transform.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    *entry->frames = transform;
    entry->center = TransformPoint(rope->sphereCentre, rope->transform);
    entry->radius = rope->sphereRadius * rope->modelScale * rope->scaleZ;
    const Vec4 tint = Common_util_82219CA0(rope);
    entry->color[0] = tint.x;
    entry->color[1] = tint.y;
    entry->color[2] = tint.z;
    entry->color[3] = tint.w;

    const float opacity = rope->firstOpacity - rope->secondOpacity >= 0.0f ? rope->secondOpacity : rope->firstOpacity;
    const int32_t faded[2] = {rope->isFadedFirst, rope->isFadedSecond};
    for (int32_t viewport = 0; viewport < 2; ++viewport)
    {
        uint32_t flags = rope->drawFlags;
        if (rope->hiddenCount || !rope->isShownInSlot[viewport])
            flags |= 0x400;
        flags |= 0x1000;
        if (faded[viewport])
        {
            flags |= 0x820;
            entry->color[3] = opacity;
        }
        entry->flags[viewport] = flags;
    }
    Color_UnpackArgb(rope->drawColor, entry->tint);
    return entry;
}

// 0x824F6D08. Takes the segments' places from the bodies, then steps what sits at the ends.
void Rope_Slot6(Entity* entity, GameWorld* world)
{
    constexpr float kQuarterTurn = 1.5707964f; // flt_82109808
    auto* const rope = static_cast<Rope*>(entity);
    if (const PhysicsRope* const physics = rope->physicsRope)
    {
        rope->firstActive = physics->firstActive;
        rope->endActive = physics->endActive;
        Matrix44 transform;
        int32_t i = rope->firstActive;
        if (i == 0)
        {
            Rope_util_8234AB60(&transform, physics->bodies[0]);
            rope->segmentPositions[0] = transform.r[3];
            hkQuaternion_setFromRotation(&rope->segmentRotations[0], &transform);
            if (rope->startKind == 1)
            {
                float sine;
                float cosine;
                Math_SinCos(kQuarterTurn, &sine, &cosine);
                rope->segmentRotations[0] = Quat_Multiply(rope->segmentRotations[0], Vec4{0.0f, sine, 0.0f, cosine});
            }
            i = 1;
        }
        for (; i < rope->endActive; ++i)
        {
            HavokReferencedObject* const body = physics->bodies[i];
            Rope_util_8234AB60(&transform, body);
            rope->segmentPositions[i] = transform.r[3];
            hkQuaternion_setFromRotation(&rope->segmentRotations[i], &transform);
            rope->segmentAngularVelocities[i] = HavokRigidBody_AngularVelocity(body);
        }
        Rope_GetClass_callback_helper_824F7BB8(rope);
        if (rope->usesOneModel == 1)
            Rope_shared(rope);

        if (HasStart(rope))
        {
            if (rope->startAttachment->lateStep)
                rope->startAttachment->lateStep(rope->startAttachment, &rope->segmentPositions[0], &rope->segmentRotations[0]);
            if (rope->startHoldTimeLeft != 0.0f)
                rope->startHoldTimeLeft = CountDown(rope->startHoldTimeLeft, rope->frameTime);
            if (rope->dropsStartHold || rope->startHoldTimeLeft == 0.0f)
                Rope_RemoveEndConstraint(rope, kStart);
            rope->dropsStartHold = 0;
        }
        if (HasEnd(rope))
        {
            const int32_t last = rope->endActive - 1;
            if (rope->endAttachment->lateStep)
                rope->endAttachment->lateStep(rope->endAttachment, &rope->segmentPositions[last], &rope->segmentRotations[last]);
            if (rope->endHoldTimeLeft != 0.0f)
                rope->endHoldTimeLeft = CountDown(rope->endHoldTimeLeft, rope->frameTime);
            if (rope->dropsEndHold || rope->endHoldTimeLeft == 0.0f)
                Rope_RemoveEndConstraint(rope, kEnd);
            rope->dropsEndHold = 0;
        }
    }
    avatar_Slot6(rope, world);
}

// 0x824F7068. Makes its bodies, puts them into the world and attaches its ends.
void Rope_CreatePhysicsRope(Rope* rope)
{
    PhysicsRopeParams params{};
    params.startPosition = rope->position;
    params.endPosition = rope->endPosition;
    params.rotation = rope->rotation;
    if (rope->usesOneModel)
    {
        params.ropeLength = 0.0f;
        params.usesSegmentCount = 1;
        params.segmentCount = rope->segmentCount;
    }
    else
    {
        params.ropeLength = rope->ropeLength;
    }
    params.segmentRadius = rope->segmentRadius;
    params.segmentLength = rope->segmentLength;
    params.segmentMass = rope->segmentMass;
    params.firstRadius = rope->firstRadius;
    params.firstLength = rope->firstLength;
    params.firstMass = rope->firstMass;
    params.firstPivotLength = rope->firstPivotLength;
    params.lastRadius = rope->lastRadius;
    params.lastLength = rope->lastLength;
    params.lastMass = rope->lastMass;
    params.lastPivotLength = rope->lastPivotLength;
    params.angularDamping = rope->angularDamping;
    params.linearDamping = rope->linearDamping;
    params.inertiaScale = rope->inertiaScale;
    params.chainTau = rope->chainTau;
    params.chainDamping = rope->chainDamping;
    params.chainMaxError = rope->chainMaxError;
    params.limitsTurn = rope->limitsTurn != 0;
    params.alternatesPlanes = rope->alternatesPlanes != 0;
    params.coneLimit = rope->coneLimit;
    params.planeLimit = rope->planeLimit;
    params.twistLimit = rope->twistLimit;
    params.unk8C = rope->unkB50;
    params.activeCount = rope->activeCount;
    params.lastActive = rope->lastActive;
    params.limitsActiveCount = rope->limitsActiveCount != 0;
    params.limitsLastActive = rope->limitsLastActive != 0;
    params.chainType = RopeChainType::BallSocket;
    params.collisionGroup = HavokGroupFilter_NewSystemGroup(rope->world->physics.groupFilter);

    auto* const memory = static_cast<PhysicsRope*>(Mem_Alloc(sizeof(PhysicsRope)));
    PhysicsRope* const physics = memory ? Rope_Build(memory, rope, &params) : nullptr;
    rope->physicsRope = physics;
    if (physics && PhysicsWorld(rope))
    {
        Rope_AddToWorld(physics, PhysicsWorld(rope));
        const int32_t count = physics->segmentCount;
        rope->firstActive = 0;
        rope->segmentCount = count;
        rope->endActive = count;
        auto* const places = static_cast<Vec4*>(Mem_AllocZeroed(static_cast<uint32_t>(3 * sizeof(Vec4)) * count));
        rope->segmentPositions = places;
        rope->segmentRotations = places + count;
        rope->segmentAngularVelocities = places + 2 * count;
        std::fill_n(rope->segmentRotations, count, Vec4{0.0f, 0.0f, 0.0f, 1.0f});
        Rope_Slot6(rope, rope->world);
    }

    if (HasStart(rope))
    {
        if (rope->startAttachment)
            Rope_util_824F7808(rope, kStart);
        if (rope->startAttachBlock)
        {
            Rope_GetClass_callback_helper_824F7630(rope, kStart);
            Mem_Free(rope->startAttachBlock);
            rope->startAttachBlock = nullptr;
        }
        if (rope->keyframesFirst)
            KeyframeBody(rope->physicsRope->bodies[rope->physicsRope->firstActive]);
    }
    if (HasEnd(rope))
    {
        if (rope->endAttachment)
            Rope_util_824F7808(rope, kEnd);
        if (rope->endAttachBlock)
        {
            Rope_GetClass_callback_helper_824F7630(rope, kEnd);
            Mem_Free(rope->endAttachBlock);
            rope->endAttachBlock = nullptr;
        }
        if (rope->keyframesLast)
            KeyframeBody(rope->physicsRope->bodies[rope->physicsRope->endActive - 1]);
    }
}

// 0x824F73F8
void Rope_DestroyPhysicsRope(Rope* rope)
{
    if (!rope->physicsRope || !PhysicsWorld(rope))
        return;
    Rope_RemoveEndConstraint(rope, kStart);
    Rope_RemoveEndConstraint(rope, kEnd);
    Rope_RemoveFromWorld(rope->physicsRope, PhysicsWorld(rope), 1);
    Rope_DeleteBuiltRope(rope->physicsRope);
    rope->physicsRope = nullptr;
    Mem_Free(rope->segmentPositions);
    rope->segmentPositions = nullptr;
    rope->segmentRotations = nullptr;
}

// 0x824F7530
void Rope_DeleteBuiltRope(PhysicsRope* physics)
{
    if (physics->limits)
    {
        for (int32_t i = 0; i < physics->segmentCount - 1; ++i)
            HavokReferencedObject_RemoveReference(physics->limits[i]);
        Mem_Free(physics->limits);
    }
    delete physics->chain;
    for (int32_t i = 0; i < physics->segmentCount; ++i)
        hkReferencedObject_removeReference(physics->bodies[i]);
    Mem_Free(physics->bodies);
    Mem_Free(physics);
}

// 0x824F7630
void Rope_GetClass_callback_helper_824F7630(Rope* rope, int32_t end)
{
    const PhysicsRope* const physics = rope->physicsRope;
    RopeEnd* const attachment = end ? rope->endAttachment : rope->startAttachment;
    RopeAttachBlock* const block = end ? rope->endAttachBlock : rope->startAttachBlock;
    const float side = end ? 1.0f : -1.0f;
    if (attachment->isHolding(attachment))
        LetGo(attachment);
    block->rope = rope;
    block->ropeBody = physics->bodies[end ? physics->endActive - 1 : physics->firstActive];
    block->ropePivot = Vec4{side * (rope->segmentLength * 0.5f), 0.0f, 0.0f, 0.0f};
    block->ropeTwist = Vec4{side, 0.0f, 0.0f, 0.0f};
    block->ropePlane = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    if (attachment->attach)
        attachment->attach(attachment, block);
}

// 0x824F7808
void Rope_util_824F7808(Rope* rope, int32_t end)
{
    const PhysicsRope* const physics = rope->physicsRope;
    RopeEnd* const attachment = end ? rope->endAttachment : rope->startAttachment;
    const Vec4 pivot{end ? rope->lastLength * 0.5f : -(rope->firstLength * 0.5f), 0.0f, 0.0f, 0.0f};
    void* const body = physics->bodies[end ? rope->segmentCount - 1 : 0];
    ModelInstance* const model = EndModel(rope, end ? rope->endKind : rope->startKind);
    if (attachment->addToWorld)
        attachment->addToWorld(attachment, rope, rope->ropeOwner, 0, body, model, &pivot, end);
    if (attachment->setEnabled)
        attachment->setEnabled(attachment, 1, 0);
}

// 0x824F79B0. A body of an end that asks for it is marked 0x2025 and 0x201C, the others 0x2019.
void Rope_GetClass_callback_callback_824F79B0(Rope* rope, void* body, int32_t index)
{
    constexpr uint32_t kSegmentProperty = 0x2019;
    constexpr uint32_t kEndProperty201C = 0x201C;
    constexpr uint32_t kEndProperty2025 = 0x2025;
    const auto asks = [](RopeEnd* end) { return end->marksBody && end->marksBody(end); };

    Common_util_8238E8E8(&rope->world->physics, body, 1);
    if ((index == 0 && asks(rope->startAttachment)) || (index == rope->segmentCount - 1 && asks(rope->endAttachment)))
    {
        AddBodyProperty(body, kEndProperty2025);
        AddBodyProperty(body, kEndProperty201C);
    }
    else
    {
        AddBodyProperty(body, kSegmentProperty);
    }
    avatar_AddBodyContactListener(rope, body, rope->ropeOwner);
}

// 0x824F7B68
void Rope_GetClass_callback_callback_824F7B68(Rope* rope, void* body)
{
    GameWorld* const world = rope->world;
    avatar_RemoveBodyContactListener(rope, body);
    Common_util_8238E990(&world->physics, world, body, 1);
}

// 0x824F7BB8
void Rope_GetClass_callback_helper_824F7BB8(Rope* rope)
{
    const PhysicsRope* const physics = rope->physicsRope;
    if (!physics)
        return;
    const Vec4 margin{rope->segmentRadius, rope->segmentRadius, rope->segmentRadius, 0.0f};
    Vec4 min{FLT_MAX, FLT_MAX, FLT_MAX, 0.0f};
    Vec4 max{-FLT_MAX, -FLT_MAX, -FLT_MAX, 0.0f};
    for (int32_t i = physics->firstActive; i < physics->endActive; ++i)
    {
        HavokReferencedObject* const body = physics->bodies[i];
        if (!HavokEntity_Shape(body)) // the Xbox takes the box before it again
            continue;
        Vec4 bodyMin;
        Vec4 bodyMax;
        Common_util_82216F80(body, &bodyMin, &bodyMax);
        min = Min(min, Add(bodyMin, Scale(margin, -1.0f)));
        max = Max(max, Add(bodyMax, margin));
    }
    rope->boxMin = min;
    rope->boxMax = max;

    const Vec4 centre{(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f, (min.z + max.z) * 0.5f, 0.0f};
    rope->translation = Common_util_82217A50(rope) ? TransformPoint(centre, rope->attachment->inverseParentFrame) : centre;
    rope->hasTransform = 0;
    rope->wantedPosition = rope->translation;
    Common_util_82217AC8(rope);

    const Vec4 low = Add(min, Scale(centre, -1.0f));
    const Vec4 high = Add(max, Scale(centre, -1.0f));
    const float height = high.y - low.y;
    rope->capsuleBase.y = low.y;
    rope->capsuleHeight = height;
    const float x = std::max(low.x * low.x, high.x * high.x);
    const float z = std::max(low.z * low.z, high.z * high.z);
    const float radius = std::sqrt(x + z); // the largest of the box's four corners' on the Xbox
    rope->capsuleRadius = radius;
    rope->sphereRadius = std::sqrt(height * height + radius * radius);
}

// 0x824F7F00
void vehicleBlockStickyBall_shared(Rope* rope)
{
    void* const world = PhysicsWorld(rope);
    const bool heldStart = rope->startConstraint != nullptr;
    const bool heldEnd = rope->endConstraint != nullptr;
    Rope_RemoveEndConstraint(rope, kStart);
    Rope_RemoveEndConstraint(rope, kEnd);
    vehicleBlockStickyBall_shared_helper(rope->physicsRope, world);
    const int32_t first = rope->physicsRope->firstActive;
    const int32_t last = rope->physicsRope->endActive;
    if (!HasStart(rope) && first == 0 && last > 0)
        Rope_util_824F7808(rope, kStart);
    if (!HasEnd(rope) && last == rope->segmentCount && first < last)
        Rope_util_824F7808(rope, kEnd);
    rope->firstActive = first;
    rope->endActive = last;
    if (heldStart)
        Rope_CreateEndConstraint(rope, kStart, &rope->startHoldPoint, rope->startHoldStrength);
    if (heldEnd)
        Rope_CreateEndConstraint(rope, kEnd, &rope->endHoldPoint, rope->endHoldStrength);
}

// 0x824F8010
void Rope_RemoveStartSegments(Rope* rope, int32_t count)
{
    Rope_RemoveEndConstraint(rope, kStart);
    Rope_RemoveEndConstraint(rope, kEnd);
    const int32_t first = rope->firstActive + count;
    const int32_t last = rope->endActive;
    if (HasStart(rope) && first && rope->startAttachment->removeFromWorld)
        rope->startAttachment->removeFromWorld(rope->startAttachment);
    if (HasEnd(rope) && (last != rope->segmentCount || first >= last) && rope->endAttachment->removeFromWorld)
        rope->endAttachment->removeFromWorld(rope->endAttachment);
    Rope_RemoveSegmentsFromStart(rope->physicsRope, PhysicsWorld(rope), count);
    rope->firstActive = rope->physicsRope->firstActive;
    rope->endActive = rope->physicsRope->endActive;
}

// 0x824F80F0
void Rope_CreateEndConstraint(Rope* rope, int32_t end, const Vec4* point, float strength)
{
    constexpr float kHoldTime = 1.0f;
    void* const world = PhysicsWorld(rope);
    const PhysicsRope* const physics = rope->physicsRope;
    void* const body = physics->bodies[end ? rope->endActive - 1 : rope->firstActive];
    const Vec4 worldPoint = TransformPoint(*point, rope->ropeOwner->transform);
    const float half = rope->segmentLength * 0.5f;
    const Vec4 pivot{end ? half : -half, 0.0f, 0.0f, 0.0f};
    HavokReferencedObject* const constraint =
        Constraint_CreateMalleableBallAndSocket(body, HavokWorld_FixedBody(world), pivot, worldPoint);
    SetF32_1C(static_cast<HavokReferencedObject*>(HavokConstraint_Data(constraint)), strength);
    hkpWorld_AddConstraint(world, constraint);
    if (end)
    {
        rope->endConstraint = constraint;
        rope->endHoldStrength = strength;
        rope->dropsEndHold = 0;
        rope->endHoldTimeLeft = kHoldTime;
        rope->endHoldPoint = *point;
    }
    else
    {
        rope->startConstraint = constraint;
        rope->startHoldStrength = strength;
        rope->dropsStartHold = 0;
        rope->startHoldTimeLeft = kHoldTime;
        rope->startHoldPoint = *point;
    }
}

// 0x824F82A8
void Rope_RemoveEndConstraint(Rope* rope, int32_t end)
{
    HavokReferencedObject*& constraint = end ? rope->endConstraint : rope->startConstraint;
    if (!constraint)
        return;
    int32_t result;
    hkpWorld_RemoveConstraint(&result, PhysicsWorld(rope), constraint);
    HavokReferencedObject_RemoveReference(constraint);
    constraint = nullptr;
}

// 0x824F8398. The chain is out of the world while it changes.
void Rope_AttachBodyToEnd(Rope* rope, int32_t end, void* body, const Vec4* ropePivot, const Vec4* bodyPivot)
{
    PhysicsRope* const physics = rope->physicsRope;
    void* const world = PhysicsWorld(rope);
    const Vec4 inRope = *ropePivot;
    const Vec4 inBody = *bodyPivot;
    if (physics->endActive - physics->firstActive > 1)
    {
        int32_t result;
        hkpWorld_RemoveConstraint(&result, world, physics->chain->instance);
    }
    RopeChain_AddBody(physics->chain, body, end ? &inRope : &inBody, end ? &inBody : &inRope, end);
    if (physics->endActive - physics->firstActive > 1)
        hkpWorld_AddConstraint(world, physics->chain->instance);
    if (end)
    {
        physics->bodyAfter = body;
        physics->afterBodyPivot = inBody;
        physics->afterRopePivot = inRope;
    }
    else
    {
        physics->bodyBefore = body;
        physics->beforeBodyPivot = inBody;
        physics->beforeRopePivot = inRope;
    }
}

// 0x824F84A0
void Rope_DetachBodyFromEnd(Rope* rope, int32_t end)
{
    PhysicsRope* const physics = rope->physicsRope;
    if (!physics)
        return;
    void* const world = PhysicsWorld(rope);
    if (physics->endActive - physics->firstActive > 1)
    {
        int32_t result;
        hkpWorld_RemoveConstraint(&result, world, physics->chain->instance);
    }
    RopeChain_RemoveBody(physics->chain, end);
    if (physics->endActive - physics->firstActive > 1)
        hkpWorld_AddConstraint(world, physics->chain->instance);
    if (end)
        physics->bodyAfter = nullptr;
    else
        physics->bodyBefore = nullptr;
}

// 0x824F8540
int32_t Rope_GetClass_callback_helper_824F8540(const Rope* rope, Vec4* min, Vec4* max)
{
    if (rope->firstActive == rope->endActive)
        return 0;
    Vec4 low = rope->boxMin;
    Vec4 high = rope->boxMax;
    const auto join = [&](RopeEnd* end)
    {
        Vec4 endMin;
        Vec4 endMax;
        if (end->getHeldBox && end->getHeldBox(end, &endMin, &endMax))
        {
            low = Min(low, endMin);
            high = Max(high, endMax);
        }
    };
    if (HasStart(rope))
        join(rope->startAttachment);
    if (HasEnd(rope))
        join(rope->endAttachment);
    *min = low;
    *max = high;
    return 1;
}

// 0x824F8670
float vehicleBlockStickyBall_InitClass_callback_helper(const Rope* rope)
{
    float mass = 0.0f;
    if (HasStart(rope) && rope->startAttachment->getHeldMass)
        mass += rope->startAttachment->getHeldMass(rope->startAttachment);
    if (HasEnd(rope) && rope->endAttachment->getHeldMass)
        mass += rope->endAttachment->getHeldMass(rope->endAttachment);
    return mass;
}

// 0x824F8738
int32_t Rope_Init(Object* object, const ObjCreateParams* createParams)
{
    constexpr int32_t kBoneChunk = 6;        // ModelChunks 0x18
    constexpr int32_t kFirstSegmentBone = 31; // its entry for the first segment
    constexpr int32_t kNoBone = 0xFF;
    constexpr uint32_t kWhite = 0xFFFFFFFF;

    auto* const rope = static_cast<Rope*>(reinterpret_cast<Entity*>(object));
    const auto* const params = static_cast<const RopeParams*>(createParams);
    rope->unkAC4 = params->unk1C4;
    rope->usesOneModel = params->usesOneModel;
    if (params->usesOneModel)
    {
        rope->segmentCount = params->segmentCount;
        avatar_SetModel(rope, &params->wholeModelAsset, nullptr);
        for (int32_t i = 0; i < params->segmentCount; ++i)
        {
            const auto* const instance = reinterpret_cast<const ModelInstance*>(rope->model);
            const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(instance->asset->parts));
            const auto* const bones = static_cast<const uint8_t*>(chunks->chunks[kBoneChunk]);
            rope->segmentBones[i] = bones ? bones[static_cast<int16_t>(i + kFirstSegmentBone)] : kNoBone;
        }
    }
    else
    {
        rope->segmentModel = ModelInstance_Create(&params->segmentModelAsset, 0, nullptr, nullptr);
    }

    rope->ropeLength = params->ropeLength;
    rope->endPosition = Vec4{params->endPosition[0], params->endPosition[1], params->endPosition[2], 0.0f};
    rope->segmentMass = params->segmentMass;
    rope->segmentLength = params->segmentLength;
    rope->segmentRadius = params->segmentRadius;
    rope->angularDamping = params->angularDamping;
    rope->linearDamping = params->linearDamping;
    rope->inertiaScale = params->inertiaScale;
    rope->chainTau = params->chainTau;
    rope->chainDamping = params->chainDamping;
    rope->chainMaxError = params->chainMaxError;
    rope->unkB14 = params->unk1F0;
    rope->unkB18 = params->unk1F4;
    rope->unkB1C = params->unk1F8;
    rope->unkB20 = params->unk1FC;
    rope->rattleCue = params->rattleCue;
    rope->rattleEmitter = AudioEmitterHandle{nullptr, UINT32_MAX, -1};
    rope->limitsTurn = params->limitsTurn;
    rope->alternatesPlanes = params->alternatesPlanes;
    rope->coneLimit = params->coneLimit;
    rope->planeLimit = params->planeLimit;
    rope->twistLimit = params->twistLimit;
    rope->unkB50 = params->unk218;
    rope->startKind = params->startKind;
    rope->endKind = params->endKind;
    rope->ropeOwner = nullptr;
    rope->startConstraint = nullptr;
    rope->endConstraint = nullptr;
    rope->limitsActiveCount = params->limitsActiveCount;
    rope->limitsLastActive = params->limitsLastActive;
    rope->activeCount = params->activeCount;
    rope->lastActive = params->lastActive;
    rope->drawColor = kWhite;

    if (!params->usesOneModel)
    {
        if (rope->startKind == 1 || rope->endKind == 1)
            rope->magnetModel = CreateEndModel(params->magnetModelAsset);
        if (rope->startKind == 2 || rope->endKind == 2)
            rope->ballModel = CreateEndModel(params->ballModelAsset);
    }

    SegmentSize size;
    if (CreateEnd(rope, params, rope->startKind, params->startAttachBlock, &rope->startAttachment, &rope->startAttachBlock, &size))
    {
        rope->firstLength = size.length;
        rope->firstRadius = size.radius;
        rope->firstMass = size.mass;
        rope->firstPivotLength = size.pivotLength;
    }
    if (CreateEnd(rope, params, rope->endKind, params->endAttachBlock, &rope->endAttachment, &rope->endAttachBlock, &size))
    {
        rope->lastLength = size.length;
        rope->lastRadius = size.radius;
        rope->lastMass = size.mass;
        rope->lastPivotLength = size.pivotLength;
    }
    if (rope->usesOneModel == 1)
    {
        Rope_shared(rope);
        rope->unk1B6[0] = 1;
    }
    return 1;
}

// 0x824F8CA0
void Rope_Destroy(Object* object)
{
    auto* const rope = static_cast<Rope*>(reinterpret_cast<Entity*>(object));
    if (LevelScript* const script = RecordingScript())
        Collectable_util(script, rope);
    if (rope->magnetModel)
        DelayedRelease_Free(rope->magnetModel);
    if (rope->ballModel)
        DelayedRelease_Free(rope->ballModel);
    if (!rope->usesOneModel)
        DelayedRelease_Free(rope->segmentModel);
}

// 0x824F8D28
void Rope_Slot5(Entity* entity, GameWorld* world)
{
    auto* const rope = static_cast<Rope*>(entity);
    const float deltaTime = rope->frameTime;
    if (HasStart(rope) && rope->startAttachment->step)
        rope->startAttachment->step(rope->startAttachment, deltaTime);
    if (HasEnd(rope) && rope->endAttachment->step)
        rope->endAttachment->step(rope->endAttachment, deltaTime);
    Rope_UpdateChainRattleAudio(rope);
    Rope_GetClass_callback_helper_824F93E0(rope);

    const auto* const first = InlineArray_Begin<CollisionContact>(rope->collisionInfo.contacts);
    const auto* const last = InlineArray_End<CollisionContact>(rope->collisionInfo.contacts);
    rope->isMiddleTouching = std::any_of(first, last,
                               [rope](const CollisionContact& contact)
                               {
                                   HavokReferencedObject* const* const bodies = rope->physicsRope->bodies;
                                   return contact.body != bodies[0] && contact.body != bodies[rope->segmentCount - 1];
                               });
    if (rope->ignoreTouchTime != 0.0f)
        rope->ignoreTouchTime = CountDown(rope->ignoreTouchTime, rope->frameTime);
    avatar_Slot5(rope, world);
}

// 0x824F8E78. The bones of the segments that aren't in the world are shrunk to nothing.
void Rope_shared(Rope* rope)
{
    constexpr float kHiddenScale = 0.0001f; // flt_82100058
    constexpr int32_t kBoneBuffers = 4;
    auto* const instance = reinterpret_cast<ModelInstance*>(rope->model);
    const int32_t buffer = rope->world ? (rope->world->frameIndex + 1) % kBoneBuffers : 0;
    auto* const bones = static_cast<EntityBones*>(instance->boneSlots[buffer]);
    for (int32_t i = 0; i < rope->segmentCount; ++i)
    {
        const int32_t bone = rope->segmentBones[i];
        if (i >= rope->firstActive && i < rope->endActive && rope->physicsRope)
        {
            const Vec4 position = TransformPoint(rope->segmentPositions[i], rope->inverseTransform);
            Matrix44 transform = Matrix44_RotationQuaternion(rope->segmentRotations[i]);
            transform.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
            Common_util_82217308(bones, bone, transform);
            Rope_util_8252E7A8(rope, bone, 1.0f);
        }
        else
        {
            Rope_util_8252E7A8(rope, bone, kHiddenScale);
            Common_util_82217308(bones, bone, Matrix44_Scaling(kHiddenScale, kHiddenScale, kHiddenScale));
        }
    }
}

// 0x824F91D8. The rattle follows the length of the segments' mean speed on each axis.
void Rope_UpdateChainRattleAudio(Rope* rope)
{
    constexpr int32_t kSoundIndex = 4;
    constexpr float kQuietSpeed = 0.3f;
    constexpr float kLoudSpeed = 2.0f;
    constexpr float kLoudest = 100.0f;
    static constexpr char kRattle[] = "chain_rattle";
    static constexpr char kDuck[] = "editing_duck";
    if (!rope->rattleCue)
        return;

    Vec4 speed{};
    const int32_t count = rope->endActive - rope->firstActive;
    if (count > 0)
    {
        for (int32_t i = rope->firstActive; i < rope->endActive; ++i)
        {
            const Vec4& velocity = rope->segmentAngularVelocities[i];
            speed.x += std::fabs(velocity.x);
            speed.y += std::fabs(velocity.y);
            speed.z += std::fabs(velocity.z);
        }
        speed = Scale(speed, 1.0f / static_cast<float>(count));
    }
    rope->rattleAmount = Math_Remap(std::sqrt(Dot3(speed, speed)), kQuietSpeed, kLoudSpeed, 0.0f, kLoudest);
    if (rope->rattleAmount == 0.0f)
    {
        rope->isRattling = 0;
        Common_util_8239F790(&rope->rattleEmitter, true, 0);
        return;
    }

    if (!rope->isRattling)
    {
        Common_util_82261608(&rope->world->audioWorkspace, &rope->rattleEmitter, &rope->rattleCue, rope, kSoundIndex, nullptr, nullptr,
                             1.0f);
        rope->isRattling = 1;
    }
    AudioEmitter_SetSliderValue(rope->rattleEmitter.emitter, kRattle, rope->rattleAmount);
    VehicleEngine_util(rope->rattleEmitter.emitter, kRattle);
    if (!rope->ropeOwner)
        return;
    WorldMessageSfxFadeValue message{};
    WorldMessage_Init(&message, kObjMsgBanjoAvatarGetSfxFadeValue);
    Send(rope->ropeOwner, &message);
    AudioEmitter_SetSliderValue(rope->rattleEmitter.emitter, kDuck, message.editingDuck);
    VehicleEngine_util(rope->rattleEmitter.emitter, kDuck);
}

// 0x824F93E0. It's straight while no segment but the last turns far from the mean of those before it.
void Rope_GetClass_callback_helper_824F93E0(Rope* rope)
{
    constexpr float kStraightDot = 0.9f;
    constexpr Vec4 kForward{1.0f, 0.0f, 0.0f, 0.0f};
    if (rope->endActive - rope->firstActive <= 0)
    {
        rope->isStraight = 0;
        rope->meanDirection = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        return;
    }
    rope->isStraight = 1;
    Vec4 sum = Quat_Rotate(rope->segmentRotations[rope->firstActive], kForward);
    Vec4 mean = sum;
    const int32_t last = std::min(rope->endActive, rope->segmentCount - 1);
    for (int32_t i = rope->firstActive + 1, count = 2; i < last; ++i, ++count)
    {
        const Vec4 direction = Quat_Rotate(rope->segmentRotations[i], kForward);
        sum = Add(direction, sum);
        mean = Scale(sum, 1.0f / static_cast<float>(count));
        if (Dot3(mean, direction) < kStraightDot)
            rope->isStraight = 0;
    }
    rope->meanDirection = mean;
}

// 0x824F9630
void Rope_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kAvatarCarryActionAdded = 7; // objMsgId_Avatar_CarryActionAdded
    auto* const rope = static_cast<Rope*>(reinterpret_cast<Entity*>(object));
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kAvatarCarryActionAdded:
        if (static_cast<const WorldMessageRope*>(message)->rope == rope && rope->ropeOwner)
            SendRope(rope->ropeOwner, kObjMsgBanjoAvatarGrabRopeGrabbed, rope);
        break;
    case kObjMsgAvatarDeleteShapeReferences:
    {
        const auto* const range = static_cast<const WorldMessageRange*>(message);
        const auto* const first = static_cast<const BrokenOffPart*>(range->begin);
        const auto* const last = static_cast<const BrokenOffPart*>(range->end);
        for (RopeEnd* const end : {rope->startAttachment, rope->endAttachment})
        {
            if (end && end->onPartsBrokeOff)
                end->onPartsBrokeOff(end, first, last);
        }
        break;
    }
    case kObjMsgAvatarSceneInsert:
        avatar_Show(rope, static_cast<const WorldMessageWorld*>(message)->world);
        avatar_HandleMessage(object, message);
        Rope_CreatePhysicsRope(rope);
        return;
    case kObjMsgSceneAvatarRemoved:
    {
        const auto* const removed =
            static_cast<const Entity*>(static_cast<WorldMessageAvatarInserted*>(message)->object);
        if (removed != rope)
        {
            LetGoOf(rope, removed);
            break;
        }
        Common_util_8239F790(&rope->rattleEmitter, true, 0);
        rope->isRattling = 0;
        LevelScript* const script = RecordingScript();
        if (script && script->keepsHandles)
            Collectable_util(script, rope);
        break;
    }
    case kObjMsgSceneMoveToPositionHavok:
        LetGoOf(rope, static_cast<const WorldMessageRope*>(message)->rope);
        break;
    case kObjMsgSceneEnd:
        Rope_RemoveEndConstraint(rope, kStart);
        Rope_RemoveEndConstraint(rope, kEnd);
        if (rope->startAttachment)
        {
            rope->startAttachment->destroy(rope->startAttachment);
            rope->startAttachment = nullptr;
        }
        if (rope->startAttachBlock)
        {
            Mem_Free(rope->startAttachBlock);
            rope->startAttachBlock = nullptr;
        }
        if (rope->endAttachment)
        {
            rope->endAttachment->destroy(rope->endAttachment);
            rope->endAttachment = nullptr;
        }
        if (rope->endAttachBlock)
        {
            Mem_Free(rope->endAttachBlock);
            rope->endAttachBlock = nullptr; // the Xbox clears startAttachBlock again and leaves this one
        }
        Rope_DestroyPhysicsRope(rope);
        break;
    case kObjMsgSceneRigidBodyRemoved:
    {
        void* const body = static_cast<const WorldMessageRigidBody*>(message)->body;
        if (!body)
        {
            for (RopeEnd* const end : {rope->startAttachment, rope->endAttachment})
            {
                if (end && end->isHolding(end))
                    LetGo(end);
            }
            break;
        }
        const auto* const owner = static_cast<const Entity*>(HavokEntity_UserData(body));
        if (!owner)
            break;
        RopeEnd* const holder = Holds(rope->startAttachment, owner)   ? rope->startAttachment
                                : Holds(rope->endAttachment, owner) ? rope->endAttachment
                                                             : nullptr;
        if (!holder)
            break;
        if (holder->onBodyRemoved)
            holder->onBodyRemoved(holder, owner);
        LetGo(holder);
        break;
    }
    case kObjMsgBanjoAvatarFindMagnet:
    {
        auto* const find = static_cast<WorldMessageFindMagnet*>(message);
        const auto owns = [find](RopeEnd* end) { return end && end->ownsPhantom && end->ownsPhantom(end, find->phantom); };
        if (owns(rope->startAttachment))
            find->ropeEnd = rope->startAttachment;
        if (!find->ropeEnd && owns(rope->endAttachment))
            find->ropeEnd = rope->endAttachment;
        break;
    }
    case kObjMsgBanjoAvatarGetExtendedAabb:
    {
        auto* const box = static_cast<WorldMessageExtendedAabb*>(message);
        box->hasBox = Rope_GetClass_callback_helper_824F8540(rope, &box->boxMin, &box->boxMax);
        break;
    }
    case kObjMsgBanjoAvatarMagnetCheckAttach:
    {
        auto* const check = static_cast<WorldMessageMagnetCheckAttach*>(message);
        const auto* const other = static_cast<const RopeEndKind1*>(check->otherEnd);
        if (other->owner == rope->ropeOwner || (other->otherOwner && other->otherOwner == rope->ropeOwner) ||
            check->ownEnd == rope->startAttachment || check->ownEnd == rope->endAttachment)
            check->mayAttach = 0;
        break;
    }
    case kObjMsgBanjoAvatarMagnetAttach:
    case kObjMsgBanjoAvatarMagnetDetach:
        if (rope->ropeOwner)
            Send(rope->ropeOwner, static_cast<WorldMessage*>(message));
        break;
    case kObjMsgBanjoAvatarStickyBallCheckAttach:
        static_cast<WorldMessageStickyBallCheckAttach*>(message)->mayStick = 0;
        break;
    case kObjMsgBanjoAvatarStickyBallContact:
        if (rope->ignoreTouchTime == 0.0f)
        {
            rope->dropsStartHold = 1;
            rope->dropsEndHold = 1;
        }
        break;
    case kObjMsgBanjoAvatarGrabFindJointToCarry:
    {
        auto* const find = static_cast<WorldMessageFindJoint*>(message);
        const int32_t index = BodyIndex(rope, find->body);
        find->bone = index == -1 ? -1 : rope->segmentBones[index];
        break;
    }
    case kObjMsgBanjoAvatarGrabFindModelToCarry:
    {
        auto* const find = static_cast<WorldMessageFindModel*>(message);
        const int32_t index = BodyIndex(rope, find->body);
        if (index == 0)
            find->model = EndModel(rope, rope->startKind);
        else
            find->model = index == rope->segmentCount - 1 ? EndModel(rope, rope->endKind) : rope->segmentModel;
        break;
    }
    case kObjMsgBanjoSceneDetachAvatar:
    {
        const Entity* const entity = static_cast<const WorldMessageRope*>(message)->rope;
        if ((Holds(rope->startAttachment, entity) || Holds(rope->endAttachment, entity)) && rope->ropeOwner)
            SendRope(rope->ropeOwner, kObjMsgBanjoAvatarDetachRopeAvatar, rope);
        break;
    }
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x8252E6D0
void Rope_GetClass_callback_helper_8252E6D0(Entity* entity, int32_t index, WorldDrawEntry* entry,
                                            bool shown)
{
    constexpr int32_t kUnrecordedType = 77;
    constexpr int32_t kSegmentsPerEntity = 400;
    constexpr int32_t kSegmentHandle = 3;
    constexpr int32_t kEventSegmentHidden = 106;
    LevelScript* const script = RecordingScript();
    if (!script || entity->type == kUnrecordedType)
        return;
    if (shown)
    {
        Collectable_util_82530410(script, entity, index, entry);
        return;
    }
    const ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0);
    if (!handle)
        return;
    const int32_t key = kSegmentsPerEntity * static_cast<int32_t>(handle->id) + index;
    ScriptHandle* const segment = ScriptHandles_Find(&script->handles, HandleKey(key), kSegmentHandle);
    if (!segment)
        return;
    HandleIdEvent event{static_cast<uint32_t>(segment->id)};
    script->recorder->vf4(script, kEventSegmentHidden, &event);
    ScriptHandles_Remove(&script->handles, segment);
}

// 0x8252E7A8
void Rope_util_8252E7A8(Entity* entity, int32_t bone, float scale)
{
    constexpr int32_t kBoneHandle = 1;
    constexpr int32_t kBonePool = 9;
    constexpr int32_t kEventBoneAdded = 72;
    constexpr int32_t kEventBoneScale = 74;
    LevelScript* const script = RecordingScript();
    if (!script)
        return;
    const ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0);
    if (!handle || !entity->model || bone >= Common_util_82210708(entity->model))
        return;

    const int32_t key = (static_cast<int32_t>(handle->id) << 8) + bone;
    ScriptHandle* entry = ScriptHandles_Find(&script->handles, HandleKey(key), kBoneHandle);
    if (!entry)
    {
        entry = ScriptHandles_Add(&script->handles, HandleKey(key), kBoneHandle, kBonePool);
        entry->kindBone.bone = static_cast<uint32_t>(bone);
        entry->kindBone.entity = entity;
        entry->kindBone.sentScale = -1.0f;
        BoneHandleEvent event{static_cast<uint32_t>(entry->id), static_cast<uint32_t>(handle->id), bone};
        script->recorder->vf4(script, kEventBoneAdded, &event);
        Object_SetByte65(entry->kindId, entry);
    }
    Object_SetByte65(entry->kindId, entry);
    if (scale == entry->kindBone.sentScale)
        return;
    BoneScaleEvent event{static_cast<uint32_t>(entry->id), scale};
    script->recorder->vf4(script, kEventBoneScale, &event);
    entry->kindBone.sentScale = scale;
    DataRef_82004B5C(entry->kindId, script, entry, true);
}
