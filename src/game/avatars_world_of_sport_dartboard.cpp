#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"
#include "core/system_clock.h"
#include "game/asset_handlers.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_world_of_sport.h"
#include "game/entity_math.h"
#include "game/entity_phantom.h"
#include "game/entity_strategy.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/world_effects.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kStateRest = 1;
constexpr int32_t kStatePlatform = 2;
constexpr int32_t kStateGroup3 = 3;
constexpr int32_t kStateAll = 4;

constexpr int32_t kMotionKeyframed = 6;
constexpr int32_t kMotionFixed = 7;

Entity_AC0WorldOfSportDartboardPlatform& Dartboard(Entity* entity)
{
    return entity->worldOfSportDartboardPlatform;
}

WorldOfSportDartboardPart* FirstPart(const Entity_AC0WorldOfSportDartboardPlatform& own)
{
    return InlineArray_Begin<WorldOfSportDartboardPart>(own.parts);
}

WorldOfSportDartboardPart* EndPart(const Entity_AC0WorldOfSportDartboardPlatform& own)
{
    return InlineArray_End<WorldOfSportDartboardPart>(own.parts);
}

// The rotation the platform is given while it sways by itself, set against how it started.
Vec4 SwayRotation(const Vec4& start)
{
    constexpr float kSway = 0.15f;
    const float seconds = static_cast<float>(SystemClock_GetInstance()->GetMilliseconds()) * 0.001f;
    const float angles[3] = {Math_Cos_8221C298(seconds * 0.4f) * kSway, 0.0f,
                             Math_Sin_8221C130(seconds * 0.5f) * kSway};
    return Quat_Multiply(Quat_Normalize(Quat_FromEuler(angles)), start);
}
} // namespace

// 0x824312E0
void EntityAvatarWorldOfSportDartboardPlatform_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarWorldOfSportDartboardPlatformParams);
}

// 0x824312F8
const ObjectClass* EntityAvatarWorldOfSportDartboardPlatform_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarWorldOfSportDartboardPlatform_GetSize;
        table.init = EntityAvatarWorldOfSportDartboardPlatform_Init;
        table.destroy = EntityAvatarWorldOfSportDartboardPlatform_Destroy;
        table.handleMessage = EntityAvatarWorldOfSportDartboardPlatform_HandleMessage;
        table.step = EntityAvatarWorldOfSportDartboardPlatform_Slot5;
        table.stepAfterPhysics = EntityAvatarWorldOfSportDartboardPlatform_Slot6;
        return table;
    }();
    return &objectClass;
}

// 0x82431388
int32_t EntityAvatarWorldOfSportDartboardPlatform_Init(Object* object, const ObjCreateParams* createParams)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0WorldOfSportDartboardPlatform& own = Dartboard(entity);
    const auto* const params = static_cast<const EntityAvatarWorldOfSportDartboardPlatformParams*>(createParams);
    float angles[3];
    Common_util_82217FD0(entity, angles);
    own.upAxis = Vector3_RotateByEuler(angles, kUnitY);
    own.moveTime = params->moveTime;
    own.fullMoveTime = params->moveTime;
    own.platformRise = Vec4_Scaled(own.upAxis, params->platformRise);
    own.bottomRise = Vec4_Scaled(own.upAxis, params->platformRise * 0.333f);
    own.middleRise = Vec4_Scaled(own.upAxis, params->platformRise * 0.666f);
    own.wreathRise = Vec4_Scaled(own.upAxis, params->wreathRise);
    own.fullRise = Vec4_Scaled(own.upAxis, params->fullRise);
    own.state = kStateRest;
    own.wantedState = kStateRest;
    own.moveTimeLeft = 0.0f;
    own.nextState = kStateRest;
    own.unk64 = nullptr;
    own.platformPart = nullptr;
    own.platformChallengeGroups = params->platformChallengeGroups;
    own.wreathChallengeGroups = params->wreathChallengeGroups;
    own.fullChallengeGroups = params->fullChallengeGroups;
    own.hasParts = 0;
    own.maxTip = params->maxTip;
    own.staysStill = 0;
    own.sways = params->maxTip == 0.0f;
    NamedAssets_Find("regiontexture", &own.regionTexture);
    own.standInAsset = params->standInAsset;
    own.raisedAsset = params->raisedAsset;
    InlineArray_Init(&own.parts, sizeof(WorldOfSportDartboardPart), 23, 0);
    ++entity->noCarryCount;
    return 1;
}

// 0x82431518
void EntityAvatarWorldOfSportDartboardPlatform_Destroy(Object* object)
{
    Entity_AC0WorldOfSportDartboardPlatform& own = Dartboard(AsEntity(object));
    InlineArray_Free(&own.parts);
    if (own.regionWalls)
    {
        own.regionWalls->isStopped = 1;
        own.regionWalls = nullptr;
    }
    if (own.unk64)
    {
        HavokReferencedObject_RemoveReference(own.unk64);
        own.unk64 = nullptr;
    }
}

// 0x824315B0
void EntityAvatarWorldOfSportDartboardPlatform_Slot5(Entity* entity, GameWorld* world)
{
    float& left = Dartboard(entity).moveTimeLeft;
    if (left != 0.0f)
        left = std::fmax(left - entity->frameTime, 0.0f);
    avatar_Slot5(entity, world);
}

// 0x824315E0
void EntityAvatarWorldOfSportDartboardPlatform_Slot6(Entity* entity, GameWorld* world)
{
    Entity_AC0WorldOfSportDartboardPlatform& own = Dartboard(entity);
    if (!own.hasParts)
    {
        EntityAvatarWorldOfSportDartboardPlatform_AddPhysicsPartGroups(entity);
        Common_util_823A73C0(&own.standersPhantom, entity, 30.0f, 50.0f, nullptr, nullptr, 0, 0);
        Common_util_823A7500(&own.standersPhantom);
    }
    EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_82432EA0(entity);
    if (!own.hasParts)
    {
        world->drawsShadowTiles = 1;
        own.hasParts = 1;
    }
    EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper(entity);

    if (own.raisedAvatar)
    {
        Vec4 position = entity->position;
        if (own.nextState == kStateAll)
        {
            if (!own.isAvatarRaised)
            {
                position.y += own.fullRise.y;
                Common_util_8296B078(own.raisedAvatar->rigidBody, &position);
                own.isAvatarRaised = 1;
            }
        }
        else if (own.isAvatarRaised)
        {
            Common_util_8296B078(own.raisedAvatar->rigidBody, &position);
            own.isAvatarRaised = 0;
        }
    }

    if (own.state == kStatePlatform)
        EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_824323D0(entity);
    if (own.state == own.nextState)
    {
        if (own.wantedState != own.nextState)
        {
            own.nextState = own.state == kStateRest ? own.wantedState : kStateRest;
            own.moveTimeLeft = own.moveTime;
        }
    }
    else if (own.moveTimeLeft <= 0.0f)
    {
        own.state = own.nextState;
    }
    avatar_Slot6(entity, world);
}

// 0x82431778
void EntityAvatarWorldOfSportDartboardPlatform_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    Entity_AC0WorldOfSportDartboardPlatform& own = Dartboard(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgGeneralActivate:
    case kMsgBanjoChallengeFullyInitialised:
    {
        const uint32_t groups = static_cast<uint32_t>(entity->world->level->gameRef);
        if (own.platformChallengeGroups & groups)
        {
            own.wantedState = kStatePlatform;
            own.nextState = kStatePlatform;
            own.state = kStatePlatform;
        }
        else if (own.wreathChallengeGroups & groups)
        {
            own.wantedState = kStateGroup3;
        }
        else if (own.fullChallengeGroups & groups)
        {
            own.wantedState = kStateAll;
        }
        break;
    }
    case kObjMsgAvatarSceneInsertHavok:
        hkpRigidBody_SetMotionType(static_cast<Entity_758_D4*>(entity->rigidBody), kMotionKeyframed, 1, 0);
        break;
    case kObjMsgSceneAvatarInserted:
    {
        avatar_HandleMessage(object, message);
        const auto* const inserted = static_cast<const WorldMessageAvatarInserted*>(message);
        if (inserted->object != entity)
            return;
        const Vec4 position = entity->position;
        float angles[3];
        Common_util_82217FD0(entity, angles);
        if (own.standInAsset)
            Common_util_82384028(inserted->world, &own.standInAsset, &position, angles, 1.0f, 0, 0, 0);
        if (own.raisedAsset)
        {
            own.raisedAvatar =
                AsEntity(Common_util_82384028(inserted->world, &own.raisedAsset, &position, angles, 1.0f, 0, 0, 0));
        }
        return;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        Common_util_823A7620(&own.standersPhantom, removed);
        if (removed == entity)
            Common_util_823A75A0(&own.standersPhantom);
        else if (removed == own.raisedAvatar)
            own.raisedAvatar = nullptr;
        break;
    }
    case kObjMsgBanjoAvatarInPhantomRegion:
        if (own.state == kStatePlatform)
        {
            auto* const region = static_cast<WorldMessageInRegion*>(message);
            region->wasAnswered = 1;
            if (!region->object)
                break;
            Entity** const end = InlineArray_End<Entity*>(own.standersPhantom.entities);
            if (std::find(InlineArray_Begin<Entity*>(own.standersPhantom.entities), end, region->object) != end)
                region->isInRegion = 1;
        }
        break;
    case kMsgBanjoChallengeStart:
        own.staysStill = 0;
        break;
    case kObjMsgBanjoChallengeObjectsInitialised:
        own.staysStill = 1;
        break;
    case kMsgBanjoChallengeNotifyFinish:
        own.wantedState = kStateRest;
        own.moveTime = own.state == kStatePlatform ? 0.0f : own.fullMoveTime;
        own.staysStill = 0;
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82431A28
WorldOfSportDartboardPart* EntityAvatarWorldOfSportDartboardPlatform_AddPhysicsPart(
    Entity* entity, Entity_758* part, int32_t isPlatform, int32_t followsPlatform, int32_t usesBodyTransform, const Vec4& up2, const Vec4& up3,
    const Vec4& up4)
{
    constexpr uint32_t kFilterStatic = 1;
    constexpr uint32_t kFilterReplaced = 17;
    if (!part)
        return nullptr;
    Entity_AC0WorldOfSportDartboardPlatform& own = Dartboard(entity);
    Entity_758_D4* const body = part->body;
    const Vec4 position = HavokEntity_Position(body);
    auto* const entry = static_cast<WorldOfSportDartboardPart*>(InlineArray_Push(&own.parts));
    entry->part = part;
    entry->startRotation = HavokRigidBody_Rotation(body);
    entry->startTransform = Matrix44_RotationQuaternion(entry->startRotation);
    entry->startTransform.r[3] = Vec4{position.x, position.y, position.z, 1.0f};
    entry->inverseStartTransform = Matrix_Inverse(entry->startTransform);
    entry->isPlatform = isPlatform;
    entry->followsPlatform = followsPlatform;
    entry->usesBodyTransform = usesBodyTransform;
    HavokEntity_SetFilterInfo(body, own.standInAsset ? kFilterReplaced : kFilterStatic);
    hkpRigidBody_SetMotionType(body, own.standInAsset ? kMotionFixed : kMotionKeyframed, 1, 0);
    if (isPlatform)
        own.platformRotation = entry->startRotation;
    entry->statePositions[0] = position;
    entry->statePositions[1] = Vec4_Add(position, up2);
    entry->statePositions[2] = Vec4_Add(position, up3);
    entry->statePositions[3] = Vec4_Add(position, up4);
    return entry;
}

// 0x82431CD8
WorldOfSportDartboardPart* EntityAvatarWorldOfSportDartboardPlatform_AddPhysicsPartsByName(
    Entity* entity, const char* name, InlineArray* parts, int32_t isPlatform, int32_t followsPlatform, int32_t usesBodyTransform,
    const Vec4& up2, const Vec4& up3, const Vec4& up4)
{
    parts->count = 0;
    parts->end = parts->data;
    avatar_FindPhysicsPartsByName(entity, name, parts);
    WorldOfSportDartboardPart* added = nullptr;
    Entity_758** const end = InlineArray_End<Entity_758*>(*parts);
    for (Entity_758** part = InlineArray_Begin<Entity_758*>(*parts); part < end; ++part)
    {
        added = EntityAvatarWorldOfSportDartboardPlatform_AddPhysicsPart(entity, *part, isPlatform, followsPlatform, usesBodyTransform, up2, up3,
                                                                         up4);
    }
    return added;
}

// 0x82431D90
void EntityAvatarWorldOfSportDartboardPlatform_AddPhysicsPartGroups(Entity* entity)
{
    constexpr Vec4 kStay = {0.0f, 0.0f, 0.0f, 0.0f};
    Entity_AC0WorldOfSportDartboardPlatform& own = Dartboard(entity);
    InlineArray parts;
    InlineArray_Init(&parts, sizeof(Entity_758*), 0, 0);
    const auto add = [&](const char* name, int32_t isPlatform, int32_t followsPlatform, int32_t usesBodyTransform, const Vec4& up2,
                         const Vec4& up3) {
        return EntityAvatarWorldOfSportDartboardPlatform_AddPhysicsPartsByName(entity, name, &parts, isPlatform, followsPlatform,
                                                                               usesBodyTransform, up2, up3, own.fullRise);
    };
    own.platformPart = add("group1", 1, 0, 0, own.platformRise, kStay);
    add("group2", 0, 0, 1, kStay, kStay);
    add("group9", 0, 0, 0, kStay, kStay);
    add("Top", 0, 0, 0, own.platformRise, kStay);
    add("Middle", 0, 0, 0, own.middleRise, kStay);
    add("Bottom", 0, 0, 0, own.bottomRise, kStay);
    add("group3", 0, 1, 1, kStay, own.wreathRise);
    add("wreathblock", 0, 0, 1, kStay, own.wreathRise);
    InlineArray_Free(&parts);
}

// 0x82431F40
void EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper(Entity* entity)
{
    constexpr Vec4 kUnitZ = {0.0f, 0.0f, 1.0f, 0.0f};
    Entity_AC0WorldOfSportDartboardPlatform& own = Dartboard(entity);
    float time = std::fmax(entity->frameTime, own.moveTimeLeft);
    WorldOfSportDartboardPart* const end = EndPart(own);
    for (WorldOfSportDartboardPart* entry = FirstPart(own); entry < end; ++entry)
    {
        void* const body = entry->part->body;
        Vec4 rotation = entry->startRotation;
        if (entry->isPlatform)
        {
            if (own.state == kStatePlatform && !own.staysStill)
                rotation = own.platformRotation;
            Matrix44 now;
            EntityAvatarWorldOfSportDartboardPlatform_shared(&now, entry->part);
            own.platformTurn = Matrix44_Multiply(now, Matrix_Inverse(entry->startTransform));
            if (own.state == kStatePlatform && own.nextState == kStatePlatform)
            {
                const Vec4 turned = HavokRigidBody_Rotation(body);
                const float angle = std::acos(std::clamp(Vec4_Dot3(turned, Quat_Rotate(turned, kUnitZ)), -1.0f, 1.0f));
                time = Math_Remap(std::fabs(angle), 0.0f, 6.0f, 1.0f, entity->frameTime);
            }
        }
        if (own.standInAsset)
            continue;

        Vec4 position = entry->statePositions[own.nextState - 1];
        if ((own.moveTime == 0.0f && own.state != own.wantedState) || (entry->isPlatform && own.staysStill))
        {
            Common_util_8296B108(body, &position, &rotation);
            continue;
        }
        if (entry->isPlatform || entry->followsPlatform)
            position = Vec4_Add(position, Vec4_Sub(own.platformRise, Quat_Rotate(rotation, own.platformRise)));
        Common_util_829DBDC0(&position, &rotation, 1.0f / time, body);
    }
}

// 0x824323D0. The Xbox also takes the yaw the platform tips toward, which it never uses.
void EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_824323D0(Entity* entity)
{
    constexpr float kLeastWeight = 0.001f;
    constexpr float kMostWeight = 100.0f;
    constexpr float kReach = 5.0f;
    Entity_AC0WorldOfSportDartboardPlatform& own = Dartboard(entity);
    if (EndPart(own) == FirstPart(own))
        return;
    const WorldOfSportDartboardPart& platform = *FirstPart(own);
    const void* const body = platform.part->body;
    const Vec4 rotation = HavokRigidBody_Rotation(body);
    const Vec4 position = HavokEntity_CenterOfMass(body);
    float angles[3];
    QuaternionToAngles(rotation, angles);
    Common_util_821F4F80(&own.standersPhantom, &position, angles);
    if (own.regionWalls)
    {
        own.regionWalls->center = position;
        own.regionWalls->rotation = rotation;
    }

    Vec4 centre{};
    float weight = 0.0f;
    Entity** const end = InlineArray_End<Entity*>(own.standersPhantom.entities);
    for (Entity** it = InlineArray_Begin<Entity*>(own.standersPhantom.entities); it < end; ++it)
    {
        const Entity* const other = *it;
        Vec4 local;
        EntityAvatarWorldOfSportDartboardPlatform_util(&own.standersPhantom, other, &local);
        if (!(local.x - other->modelScale * other->sphereRadius * other->scaleZ < kReach))
            continue;
        const float before = std::fmax(weight, kLeastWeight);
        const float mass = other->mass;
        centre = Vec4_AddScaled(centre, Vec4_Sub(local, centre), mass / (mass + before));
        weight = Vec4_Dot3(Vec3_Normalize(centre), Vec3_Normalize(local)) * mass + before;
    }

    if (own.staysStill)
    {
        own.platformRotation = platform.startRotation;
        return;
    }
    const float tip = Math_Remap(weight, 0.0f, kMostWeight, 0.0f, 1.0f);
    if (own.sways)
    {
        own.platformRotation = SwayRotation(platform.startRotation);
        if (own.state == kStatePlatform && own.nextState != kStatePlatform)
        {
            own.platformRotation = Quat_Slerp(own.platformRotation, platform.startRotation,
                                   Math_Remap(own.moveTimeLeft / own.moveTime, 0.5f, 1.0f, 1.0f, 0.0f));
        }
        return;
    }
    const Vec4 axis = Vec3_Normalize(Vec3_Cross(kUnitY, centre));
    float sine;
    float cosine;
    Math_SinCos(own.maxTip * tip * 0.5f, &sine, &cosine);
    own.platformRotation = Quat_Multiply(Vec4{axis.x * sine, axis.y * sine, axis.z * sine, cosine}, platform.startRotation);
}

// 0x82432EA0
void EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_82432EA0(Entity* entity)
{
    Entity_AC0WorldOfSportDartboardPlatform& own = Dartboard(entity);
    GameWorld* const world = entity->world;
    const Matrix44& frame = entity->transform;
    const Matrix44 along =
        Matrix44_Multiply(entity->inverseTransform, Matrix44_Multiply(own.platformTurn, Matrix44_Multiply(frame, frame)));
    Vec4 min;
    Vec4 max;
    avatar_GetWorldAabb(entity, &min, &max);
    max.y += own.platformRise.y * 2.0f;
    const bool raised = own.state == kStatePlatform || own.nextState == kStatePlatform;

    WorldOfSportDartboardPart* const end = EndPart(own);
    for (WorldOfSportDartboardPart* entry = FirstPart(own); entry < end; ++entry)
    {
        Entity_758* const part = entry->part;
        Matrix44 matrix;
        if (entry->isPlatform && raised)
        {
            matrix = Matrix44_Multiply(own.platformTurn, entry->startTransform);
        }
        else if (entry->followsPlatform && raised)
        {
            matrix = Matrix44_Multiply(entry->startTransform, along);
            EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_82349940(part, world, &matrix);
            Common_util_82217040(part->attachment, world->bufferIndex, min, max);
            part->keepsBoxOnce = 1;
            continue;
        }
        else
        {
            Matrix44 now;
            EntityAvatarWorldOfSportDartboardPlatform_shared(&now, part);
            matrix = entry->usesBodyTransform ? Matrix44_Multiply(now, frame)
                                  : Matrix44_Multiply(now, Matrix44_Multiply(entry->inverseStartTransform, frame));
        }
        EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_82349940(part, world, &matrix);
    }
}

// 0x82349940
void EntityAvatarWorldOfSportDartboardPlatform_GetClass_callback_helper_82349940(Entity_758* part,
                                                                                 GameWorld* world,
                                                                                 const Matrix44* m)
{
    Common_util_82217308(static_cast<EntityBones*>(part->boneSets[world->frameIndex]), static_cast<int32_t>(part->bone),
                         Matrix44_Multiply(*m, part->offsetMatrix));
    part->worldState = 2;
}

// 0x82349BE0
Matrix44* EntityAvatarWorldOfSportDartboardPlatform_shared(Matrix44* out, const Entity_758* part)
{
    void* body = part->body;
    if (!HavokEntity_World(body))
        body = part->spareBody;
    Matrix44 transform = *Matrix4_GetIdentity();
    if (body)
        Common_util_82967110(HavokEntity_Motion(body), Common_util_8295F158(HavokEntity_World(body)), &transform);
    Transform_CopyOutSetHomogeneousW(&transform, out);
    return out;
}
