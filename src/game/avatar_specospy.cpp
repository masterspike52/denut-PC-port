#include "game/avatar_specospy.h"

#include "core/inline_array.h"
#include "core/math.h"
#include "game/actuator.h"
#include "game/avatars_misc_util.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/specospy_action.h"
#include "game/world_query.h"
#include "game/worlds.h"

using namespace avatars_misc;

namespace
{
constexpr const char* kCameraName = "SpecOSpy";
constexpr int32_t kUserPad = 3;
constexpr int32_t kStopped = 0;
constexpr int32_t kFlying = 1;

EntityAvatarSpecospyState& Fields(Entity* entity)
{
    return entity->specospy;
}

// The entity's entry of the world's enclosedAreaSegments, or null.
EnclosedAreaSegment* FindSegment(GameWorld* world, const Entity* entity)
{
    auto* const end = InlineArray_End<EnclosedAreaSegment>(world->enclosedAreaSegments);
    for (auto* entry = InlineArray_Begin<EnclosedAreaSegment>(world->enclosedAreaSegments); entry < end; ++entry)
    {
        if (entry->owner == entity)
            return entry;
    }
    return nullptr;
}

const EnclosedAreaSurface* FindGroupCallbacks(const GameWorld* world, uint32_t key)
{
    const auto* const end = InlineArray_End<EnclosedAreaSurface>(world->enclosedAreaSurfaces);
    for (const auto* entry = InlineArray_Begin<EnclosedAreaSurface>(world->enclosedAreaSurfaces); entry < end; ++entry)
    {
        if (entry->surfaceKind == key)
            return entry;
    }
    return nullptr;
}

void DropCamera(EntityAvatarSpecospyState& own)
{
    if (own.isCameraInUse)
    {
        CameraSystem_RemoveCamera(&own.camera);
        own.isCameraInUse = 0;
    }
}

// The place in its parent's frame when it has one.
void PlaceAt(Entity* entity, const Vec4& position, const Vec4& rotation)
{
    entity->translation = Entity_GetParentKind(entity) ? Vec4_Through(position, entity->attachment->inverseParentFrame) : position;
    entity->hasTransform = 0;
    entity->wantedPosition = entity->translation;
    Entity_UpdateTransform(entity);
    entity->hasTransform = 0;
    entity->rotation = Quat_Normalize(rotation);
    entity->wantedRotation = entity->rotation;
    Entity_UpdateTransform(entity);
}
} // namespace

// 0x824289F0
const ObjectClass* EntityAvatarSpecospy_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarSpecospy_GetSize;
        table.init = EntityAvatarSpecospy_Init;
        table.destroy = EntityAvatarSpecospy_Destroy;
        table.handleMessage = EntityAvatarSpecospy_HandleMessage;
        table.step = EntityAvatarSpecospy_Step;
        table.stepAfterPhysics = EntityAvatarSpecospy_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x824289D8. The Xbox's own entity is 3120 bytes.
void EntityAvatarSpecospy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarSpecospyParams);
}

// 0x82428A80
int32_t EntityAvatarSpecospy_Init(Object* object, const ObjCreateParams* params)
{
    constexpr float kRadiansPerDegree = 0.017453292f;
    constexpr float kSize = 50.0f;
    Entity* const entity = AsEntity(object);
    EntityAvatarSpecospyState& own = Fields(entity);
    const auto& ownParams = *static_cast<const EntityAvatarSpecospyParams*>(params);
    own.size = kSize;
    own.unkE4 = ownParams.unk1C4 * kRadiansPerDegree;
    own.unkE8 = ownParams.unk1C8;
    own.unkEC = ownParams.unk1CC;
    own.unkF0 = ownParams.unk1D0;
    own.unkF4 = ownParams.unk1D4;
    Camera_Init(&own.camera, kCameraName, 2);
    own.halfSize = Vec4{own.size * 0.5f, own.size * 0.5f, own.size * 0.5f, 0.0f};
    own.unk110 = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    own.unk120 = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    own.hasPendingLaunch = 0;
    EntityAvatarSpecospy_SetState(entity, kStopped);
    own.lastYaw = 0.0f;
    own.lastPitch = 0.0f;
    return 1;
}

// 0x82428BB0
void EntityAvatarSpecospy_Destroy(Object* object)
{
    EntityAvatarSpecospyState& own = Fields(AsEntity(object));
    DropCamera(own);
    own.pilotPad = nullptr;
}

// 0x82428C00. Moves its entry on, so the world can tell which enclosed area it goes through.
void EntityAvatarSpecospy_Step(Entity* entity, GameWorld* world)
{
    if (EnclosedAreaSegment* const segment = FindSegment(world, entity))
    {
        segment->start = segment->end;
        segment->end = entity->position;
    }
    if (Fields(entity).state == kFlying)
        EntityAvatarSpecospy_UpdateCameraWaterFlags(entity);
    avatar_Step(entity, world);
}

// 0x82428C98
void EntityAvatarSpecospy_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    if (Fields(entity).state == kFlying)
        EntityAvatarSpecospy_SteerAndPlaceCamera(entity);
    avatar_StepAfterPhysics(entity, world);
}

// 0x82428CE8
void EntityAvatarSpecospy_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarSpecospyState& own = Fields(entity);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin)
    {
        GameWorld* const world = entity->world;
        void* const body = entity->rigidBody;
        Entity_RemoveFromVisibleList(entity);
        Entity_RemoveFromPhysicalList(entity, true);
        own.flightAction = NewAction<SpecospyAction>(body, world);
        AddAction(&world->physics, own.flightAction);

        EnclosedAreaSegment segment{};
        segment.owner = entity;
        segment.end = entity->position;
        segment.start = entity->position;
        *static_cast<EnclosedAreaSegment*>(InlineArray_Push(&world->enclosedAreaSegments)) = segment;
    }
    else if (type == kObjMsgSceneAvatarRemoved)
    {
        const auto& removed = *static_cast<const WorldMessageAvatarInserted*>(message);
        if (removed.object == entity)
        {
            if (own.flightAction)
            {
                WorldPhysics_RemoveAction(&entity->world->physics, own.flightAction);
                HavokReferencedObject_RemoveReference(own.flightAction);
                own.flightAction = nullptr;
            }
            if (EnclosedAreaSegment* const segment = FindSegment(removed.world, entity))
                InlineArray_RemoveUnordered(&removed.world->enclosedAreaSegments, segment);
        }
    }
    avatar_HandleMessage(object, message);
}

// 0x82428E98
void EntityAvatarSpecospy_Launch(Entity* entity, Entity* vehicle, const Vec4* position, const Vec4* rotation,
                                 const VehicleDriverPad* steering)
{
    EntityAvatarSpecospyState& own = Fields(entity);
    auto* const pad = const_cast<WorldPad*>(reinterpret_cast<const WorldPad*>(steering));
    EntityAvatarSpecospy_SetState(entity, kFlying);
    own.launchVehicle = vehicle;
    own.pilotPad = pad;
    PlaceAt(entity, *position, *rotation);
    own.hasPendingLaunch = 1;
    own.startPosition = *position;
    own.startRotation = *rotation;
    Entity_ReturnToPhysicalList(entity, entity->savedQueryMask);
    own.isCameraInUse = 0;
    if (pad && pad->kind == kUserPad)
    {
        CameraSystem_AddCamera(Player_SlotFromController(pad->getProfile(pad)), &own.camera, 0);
        CameraList_SelectByName(0, kCameraName);
        own.isCameraInUse = 1;
    }
    own.camera.position = *position;
    Camera_SetRotation(&own.camera, rotation);
    Entity_PlayAnimEntry(entity, Entity_PickAnim(entity, "fly", nullptr));
    entity->onlyCamera = &own.camera;
}

// 0x82429070. Under water, or out of an enclosed area's box, its camera's view is flagged so.
void EntityAvatarSpecospy_UpdateCameraWaterFlags(Entity* entity)
{
    constexpr uint32_t kCameraFlagUnderwater = 0x20;
    constexpr uint32_t kCameraFlagOtherWaterColour = 0x100;
    GameWorld* const world = entity->world;
    Camera& camera = Fields(entity).camera;
    const Vec4 position = camera.position;
    float height = 0.0f;
    Vec4 plane{};
    Vec4 push{};
    LevelWaterHit hit{};
    const bool water = World_GetWaterAt(world, &position, &height, &plane, &push, &hit) != 0;
    if (water && position.y < height)
    {
        camera.flags |= kCameraFlagUnderwater;
        if (hit.waterKind == 1)
            camera.flags |= kCameraFlagOtherWaterColour;
        return;
    }

    const EnclosedAreaSegment* const segment = FindSegment(world, entity);
    if (segment && segment->area)
    {
        // The Xbox reads a missing group's entry unchecked.
        const EnclosedAreaSurface* const group = FindGroupCallbacks(world, segment->area->surfaceKind);
        if (!group || !group->hasWater)
            return;
        const EnclosedAreaBox* const box = segment->box;
        if (!box || Vec4_Dot3(box->facing, entity->position) > box->planeDistance)
        {
            camera.flags |= kCameraFlagUnderwater;
            return;
        }
    }
    camera.flags &= ~(kCameraFlagUnderwater | kCameraFlagOtherWaterColour);
}

// 0x82429260
void EntityAvatarSpecospy_SteerAndPlaceCamera(Entity* entity)
{
    constexpr uint32_t kFlagYAxisInverted = 0x3F; // in the profile's globalFlags
    constexpr Vec4 kHalfTurnY = {0.0f, 1.0f, 0.0f, 0.0f}; // unk_82105F70
    constexpr float kPi = 3.1415927f;
    EntityAvatarSpecospyState& own = Fields(entity);
    SpecospyAction* const action = own.flightAction;
    void* const body = entity->rigidBody;
    if (!action)
        return;
    hkpEntity_Activate(body);
    if (own.hasPendingLaunch)
    {
        action->teleports = 1;
        action->teleportPosition = own.startPosition;
        action->teleportRotation = own.startRotation;
    }

    action->hasInput = 1;
    action->stepsWithoutInput = 0;
    action->throttle = 0.0f;
    action->strafe = 0.0f;
    action->lift = 0.0f;
    action->yaw = 0.0f;
    action->pitch = 0.0f;
    if (WorldPad* const pad = own.pilotPad)
    {
        const PadSample& sample = pad->state.samples[pad->state.latestIndex];
        action->throttle = sample.leftY;
        action->strafe = -sample.leftX;
        action->yaw = -sample.rightX;
        float pitch = -1.0f;
        if (pad->kind == kUserPad)
        {
            const Profile* const user = pad->getProfile(pad);
            if (user->globalFlags->data[kFlagYAxisInverted >> 3] & (1u << (kFlagYAxisInverted & 7)))
                pitch = 1.0f;
        }
        action->pitch = sample.rightY * pitch;
    }
    own.lastYaw = action->lastYaw;
    own.lastPitch = action->lastPitch;

    // The camera looks out of its back.
    if (own.hasPendingLaunch)
    {
        own.camera.position = own.startPosition;
        const Vec4 rotation = Quat_Multiply(own.startRotation, kHalfTurnY);
        Camera_SetRotation(&own.camera, &rotation);
        own.hasPendingLaunch = 0;
        return;
    }
    Matrix44 transform{};
    HavokRigidBody_GetCurrentTransform(&transform, body);
    const Vec4 axis = Vec3_TransformNormal(g_axisY, transform);
    Vec4 turn;
    hkQuaternion_setAxisAngle(&turn, &axis, kPi);
    Vec4 rotation;
    hkQuaternion_setFromRotation(&rotation, &transform);
    rotation = Quat_Multiply(turn, rotation);
    own.camera.position = transform.r[3];
    Camera_SetRotation(&own.camera, &rotation);
}

// 0x82429540
void EntityAvatarSpecospy_SetState(Entity* entity, int32_t state)
{
    EntityAvatarSpecospyState& own = Fields(entity);
    if (own.state == state)
        return;
    if (state == kStopped)
    {
        Entity_RemoveFromVisibleList(entity);
        Entity_RemoveFromPhysicalList(entity, true);
        DropCamera(own);
    }
    else if (state == kFlying)
    {
        if (EnclosedAreaSegment* const segment = FindSegment(entity->world, entity))
        {
            segment->area = entity->area;
            segment->box = nullptr;
            segment->end = entity->position;
            segment->start = entity->position;
        }
    }
    own.state = state;
}
