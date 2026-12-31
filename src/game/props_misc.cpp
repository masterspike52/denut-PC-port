#include "game/props_misc.h"

#include <algorithm>
#include <cmath>

#include "core/caff.h"
#include "game/actor_body_rigid.h"
#include "game/animation.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/avatars_banjoland.h"
#include "game/avatars_misc_util.h"
#include "game/avatars_nutty_acres_mr_patch.h"
#include "game/avatars_showdown_town.h"
#include "game/body_actions.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/floaty_action.h"
#include "game/game_callback3.h"
#include "game/hud_indicators.h"
#include "game/level_shapes.h"
#include "game/script_conditions.h"
#include "game/vehicle_block_messages.h"
#include "game/world_effects.h"
#include "game/world_query.h"

using namespace avatars_misc;

namespace
{
constexpr int32_t kMsgPropDestroyed = 139;       // objMsgId_Scene_PropDestroyed
constexpr int32_t kMsgIndicatorOverride = 157;   // objMsgId_Object_GetIndicatorOverrideData
constexpr int32_t kMsgGetContainerVehicle = 199; // objMsgId_Banjo_Avatar_GetContainerVehicle
constexpr int32_t kMsgJiggyDisintegrate = 268;   // objMsgId_Banjo_Jiggy_Disintegrate

constexpr int32_t kCalloutAppear = 9;
constexpr int32_t kCalloutJiggyGone = 76;
constexpr int32_t kCalloutFalling = 77;
constexpr int32_t kCalloutTarget = 196;
constexpr int32_t kCalloutPutBack = 198;
constexpr int32_t kCalloutHovering = 248;

constexpr int32_t kHoverSound = 4; // of the entity's soundSlots
constexpr float kHoverNear = 0.5f;
constexpr float kPutBackTime = 5.0f;
constexpr float kFloatyPeriod = 2.0f; // flt_82D8F780
constexpr int32_t kJiggyIndicator = 125;
constexpr float kJiggyTime = 2.5f;
constexpr float kGermTurn = 100.0f;  // flt_82D8F74C
constexpr float kGermGrowth = 2.2f;  // flt_82D8F750

struct MessageIndicatorOverride : WorldMessage // 20 bytes on the Xbox
{
    int32_t showsHologram; // 0x04, whether the hologram may show
    Entity* shownObject;   // 0x08, the object it shows
    AssetId shownAsset;    // 0x0C, its model
    float arrowRange;      // 0x10, how near it shows
};
struct MessageContainerVehicle : WorldMessage // 12 bytes on the Xbox
{
    uint8_t unk04[4];
    Entity* vehicle; // 0x08, the vehicle whose container it's in
};

// Takes the action out of the world and lets go of it.
template <class T>
void DropAction(Entity* entity, T*& action)
{
    if (!action)
        return;
    WorldPhysics_RemoveAction(&entity->world->physics, action);
    HavokReferencedObject_RemoveReference(action);
    action = nullptr;
}

void WakeBody(void* body)
{
    hkpRigidBody_SetDeactivatorType(body, 1);
    hkpEntity_Activate(body);
}

bool Within(const Vec4& a, const Vec4& b, float reach)
{
    return std::fabs(a.x - b.x) <= reach && std::fabs(a.y - b.y) <= reach && std::fabs(a.z - b.z) <= reach;
}

// Whether it's still about where it hovers, turned the same way.
bool InPlace(const Entity* entity, const EntityAvatarPropsHoverState& own)
{
    const Vec4& turned = entity->rotation;
    const Vec4& wanted = own.hoverRotation;
    const Vec4 opposite = Vec4_Scaled(wanted, -1.0f);
    return Within(entity->position, own.hoverPosition, kHoverNear) &&
           ((Within(turned, wanted, kHoverNear) && std::fabs(turned.w - wanted.w) <= kHoverNear) ||
            (Within(turned, opposite, kHoverNear) && std::fabs(turned.w + wanted.w) <= kHoverNear));
}

// Puts it back where it hovers, once nothing's there.
void PutBack(Entity* entity, EntityAvatarPropsHoverState& own, GameWorld* world)
{
    constexpr uint32_t kQueryFilter = 12;
    constexpr uint32_t kAllTypes = 0xFFFFFFFF;
    WorldQuery* const query = WorldQueries_ClaimQuery(world->queries);
    query->collisionLayers = kQueryFilter;
    if (!WorldQuery_SphereOverlap(query, &own.hoverPosition, Size(entity), kAllTypes, 0, 1))
    {
        new EntityBreakUpEffect(world, entity, 0, 1, nullptr, nullptr, nullptr, nullptr);
        own.putBackDelay = kPutBackTime;
        Entity_RunCallouts(entity, kCalloutPutBack, nullptr);
        float angles[3];
        QuaternionToAngles(own.hoverRotation, angles);
        Entity_MoveToPosition(entity, &own.hoverPosition, angles, 0, 0);
        Entity_RemoveFromVisibleList(entity);
        new EntityGenerateEffect(world, entity, nullptr, 0.5f, 1.0f, 1.5f, 128, 2.1f, 0);
        Entity_RunCallouts(entity, kCalloutAppear, nullptr);
    }
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
}

Entity* MakeAnother(Entity* entity, GameWorld* world)
{
    const EntityAvatarPropsRespawnerState& own = entity->propsRespawner;
    return AsEntity(World_CreateObjectAt(world, &reinterpret_cast<const Object*>(entity)->assetId, &own.spawnPosition,
                                         own.spawnAngles, 1.0f, entity->gameRef, 0, 0));
}
} // namespace

// 0x82253320
const ObjectClass* EntityPropsCollectable_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        props_InitClass(&table);
        table.getSize = EntityPropsCollectable_GetSize;
        table.init = EntityPropsCollectable_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsCollectable_HandleMessage;
        table.step = EntityPropsCollectable_Step;
        table.stepAfterPhysics = propsSubclass_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82440060. The Xbox's own entity is 3024 bytes.
void EntityPropsCollectable_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityPropsCollectableParams);
}

// 0x82440078
int32_t EntityPropsCollectable_Init(Object* object, const ObjCreateParams* params)
{
    const auto& collectable = *static_cast<const EntityPropsCollectableParams*>(params);
    EntityAvatarPropsCollectableState& own = AsEntity(object)->propsCollectable;
    own.isCollected = 0;
    own.collectDistance = collectable.collectDistance;
    own.collectorType = ObjType_FindByName(collectable.collectorTypeName);
    return 1;
}

// 0x824400C0. The message doesn't say who took it, though it goes to them too.
void EntityPropsCollectable_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarPropsCollectableState& own = entity->propsCollectable;
    if (!own.isCollected)
    {
        const Vec4 position = entity->position;
        if (Entity* const who = World_FindNearestObject(world, entity, &position, own.collectorType, own.collectDistance))
        {
            own.isCollected = 1;
            WorldMessageCollectedObject message{};
            WorldMessage_Init(&message, kObjMsgBanjoChallengeCollectedObject);
            message.object = reinterpret_cast<WorldEntityObject*>(entity);
            WorldMessages_Post(world, &message);
            SendTo(who, &message);
        }
    }
    props_Step(entity, world);
}

// 0x82440170
void EntityPropsCollectable_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgBanjoChallengeObjectsInitialised)
        AsEntity(object)->propsCollectable.isCollected = 0;
    props_HandleMessage(object, message);
}

// 0x82441558
const ObjectClass* EntityPropsHover_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        props_InitClass(&table);
        table.getSize = EntityPropsHover_GetSize;
        table.init = EntityPropsHover_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsHover_HandleMessage;
        table.step = EntityPropsHover_Step;
        table.stepAfterPhysics = EntityPropsHover_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82441540. The Xbox's own entity is 3200 bytes.
void EntityPropsHover_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityPropsHoverParams);
}

// 0x824415E8
int32_t EntityPropsHover_Init(Object* object, const ObjCreateParams* params)
{
    if (!props_Init(object, params))
        return 0;
    const auto& hover = *static_cast<const EntityPropsHoverParams*>(params);
    Entity* const entity = AsEntity(object);
    EntityAvatarPropsHoverState& own = entity->propsHover;
    own.hoverPosition = entity->position;
    own.hoverRotation = entity->rotation;
    own.isHovering = 1;
    own.fallImpulse = hover.fallImpulse;
    own.rockForce = hover.rockForce;
    own.rockOffset = hover.rockOffset;
    own.putBackDelay = kPutBackTime;
    own.hovers = hover.hovers;
    ++entity->noCarryCount;
    return 1;
}

// 0x82441690
void EntityPropsHover_Step(Entity* entity, GameWorld* world)
{
    if (entity->hiddenCount)
        StopSound(entity, kHoverSound);
    else if (!AudioEmitter_IsPlaying(&entity->soundSlots[kHoverSound].handle))
        Entity_RunCallouts(entity, kCalloutHovering, nullptr);
    props_Step(entity, world);
}

// 0x82441710
void EntityPropsHover_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarPropsHoverState& own = entity->propsHover;
    if (own.hovers)
    {
        if (own.fallImpulse != 0.0f && own.isHovering && entity->collisionInfo.contacts.count)
        {
            auto* const end = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
            if (std::any_of(InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records), end,
                            [&own](const CollisionContactRecord& record) { return record.approachSpeed > own.fallImpulse; }))
            {
                own.isHovering = 0;
                StopSound(entity, kHoverSound);
                StartEffects(entity, kCalloutFalling, &own.fallEffects);
            }
        }
        if (!own.isHovering)
        {
            const Vec4 position = entity->position;
            float angles[3];
            Entity_GetWorldAngles(entity, angles);
            CalloutEffects_PlaceByAngles(entity, &own.fallEffects, &position, angles);
        }
    }
    else if (InPlace(entity, own))
    {
        own.putBackDelay = kPutBackTime;
    }
    else
    {
        own.putBackDelay = std::max(own.putBackDelay - entity->frameTime, 0.0f);
        if (own.putBackDelay == 0.0f)
            PutBack(entity, own, world);
    }

    if (own.hovers && !own.isKeptFromHovering)
    {
        if (own.isHovering)
        {
            PullTo(entity, own.hoverPosition, own.hoverRotation);
        }
        else if (own.rockAction)
        {
            DropAction(entity, own.rockAction);
            Avatar_SetAnimLayerSpeed(entity, 0, 0.0f);
            --entity->noCarryCount;
            StopPulling(entity);
        }
    }
    avatar_StepAfterPhysics(entity, world);
    props_ApplyDrag(entity);
    props_UpdateBody(entity);
}

// 0x82441C48
void EntityPropsHover_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarPropsHoverState& own = entity->propsHover;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity)
            DropAction(entity, own.rockAction);
        break;
    case kObjMsgSceneBegin:
    {
        GameWorld* const world = entity->world;
        int32_t index;
        uint8_t kind = 0;
        WorldChallenges_FindActOfLevel(&world->assetId, &index, &kind);
        if (kind && ((1u << kind) & own.noHoverChallengeKinds))
            own.isKeptFromHovering = 1;
        if (own.rockAction || own.isKeptFromHovering || !own.hovers)
            break;
        void* const body = entity->rigidBody;
        own.rockAction = NewAction<HavokActionFloaty>(own.rockOffset, own.rockForce, kFloatyPeriod);
        hkpArrayAction_AddEntity(own.rockAction, body);
        AddAction(&world->physics, own.rockAction);
        Entity_RunCallouts(entity, kCalloutHovering, nullptr);
        WakeBody(body);
        break;
    }
    case kObjMsgSceneEnd:
        CalloutEffects_Stop(entity, &own.fallEffects);
        break;
    default:
        break;
    }
    props_HandleMessage(object, message);
}

// 0x82441E28
const ObjectClass* EntityPropsJiggy_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        props_InitClass(&table);
        table.getSize = EntityPropsJiggy_GetSize;
        table.init = EntityPropsJiggy_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsJiggy_HandleMessage;
        table.step = EntityPropsJiggy_Step;
        return table;
    }();
    return &objectClass;
}

// 0x82441E10. The Xbox's own entity is 3024 bytes.
void EntityPropsJiggy_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityPropsJiggyParams);
}

// 0x82441EB0
int32_t EntityPropsJiggy_Init(Object* object, const ObjCreateParams* params)
{
    if (!props_Init(object, params))
        return 0;
    const auto& jiggy = *static_cast<const EntityPropsJiggyParams*>(params);
    Entity* const entity = AsEntity(object);
    EntityAvatarPropsJiggyState& own = entity->propsJiggy;
    if (jiggy.maker)
    {
        auto* const maker = reinterpret_cast<Entity*>(Caff_Pointer(jiggy.maker));
        Vec4 position = maker->position;
        position.y += maker->modelScale * maker->capsuleHeight * maker->scaleZ;
        position.y += entity->modelScale * entity->capsuleHeight * entity->scaleZ * 0.5f;
        projectile::SetPosition(entity, position);
        float angles[3];
        Entity_GetWorldAngles(maker, angles);
        angles[0] = 0.0f;
        angles[2] = 0.0f;
        Entity_SetAngles(entity, angles, 0);
    }
    own.timeLeft = kJiggyTime;
    own.timesOut = jiggy.timesOut;
    entity->radiusScale *= 2.5f;
    return 1;
}

// 0x82442020
void EntityPropsJiggy_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarPropsJiggyState& own = entity->propsJiggy;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == own.containerVehicle)
            own.containerVehicle = nullptr;
        break;
    case kBlockMsgInContainer:
    {
        const auto* const contained = static_cast<const BlockMessageInContainer*>(message);
        own.containerVehicle = contained->isInside ? contained->container->vehicle : nullptr;
        break;
    }
    case kMsgGetContainerVehicle:
        static_cast<MessageContainerVehicle*>(message)->vehicle = own.containerVehicle;
        break;
    case kMsgJiggyDisintegrate:
        EntityPropsJiggy_Disintegrate(entity);
        break;
    default:
        break;
    }
    props_HandleMessage(object, message);
}

// 0x824420D0
void EntityPropsJiggy_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarPropsJiggyState& own = entity->propsJiggy;
    props_Step(entity, world);
    if (!own.timesOut)
    {
        EntityPropsJiggy_UpdateIndicator(entity, world);
    }
    else if (own.timeLeft != 0.0f)
    {
        own.timeLeft = std::max(own.timeLeft - entity->frameTime, 0.0f);
        if (own.timeLeft == 0.0f)
            EntityPropsJiggy_Disintegrate(entity);
    }
}

// 0x82442160
void EntityPropsJiggy_Disintegrate(Entity* entity)
{
    new EntityBreakUpEffect(entity->world, entity, 1, 0, nullptr, nullptr, nullptr, nullptr);
    Entity_RunCallouts(entity, kCalloutJiggyGone, nullptr);
    Entity_RemoveFromPhysicalList(entity, false);
}

// 0x824421F0
void EntityPropsJiggy_UpdateIndicator(Entity* entity, GameWorld* world)
{
    EntityAvatarPropsJiggyState& own = entity->propsJiggy;
    const Entity* const player = World_GetLocalPlayerActor(world);
    if (!player)
        return;
    bool held = player->carriedEntity == entity;
    if (!held && player->ride)
    {
        WorldMessageCheckInContainer message{};
        WorldMessage_Init(&message, kObjMsgBanjoVehicleCheckInContainer);
        message.object = entity;
        SendTo(player->ride, &message);
        held = message.isInside != 0;
    }
    HudIndicatorSet* const indicators = world->level->indicators.levelSet;
    if (held && own.isIndicatorShown)
    {
        HudIndicators_Remove(indicators, player->player, reinterpret_cast<Object*>(entity), nullptr);
        own.isIndicatorShown = 0;
    }
    else if (!held && !own.isIndicatorShown)
    {
        HudIndicators_Add(world, indicators, player->player, reinterpret_cast<Object*>(entity), nullptr,
                          kJiggyIndicator, 1, 0, nullptr, false);
        own.isIndicatorShown = 1;
    }
}

// 0x82442CE0
const ObjectClass* EntityPropsRespawner_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        props_InitClass(&table);
        table.getSize = EntityPropsRespawner_GetSize;
        table.init = EntityPropsRespawner_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsRespawner_HandleMessage;
        table.step = props_Step; // through the jump at 0x823F3CE0
        table.stepAfterPhysics = propsSubclass_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82442CC8. The Xbox's own entity is 3040 bytes.
void EntityPropsRespawner_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(PropsParams);
}

// 0x82442D70
int32_t EntityPropsRespawner_Init(Object* object, const ObjCreateParams* params)
{
    if (!props_Init(object, params))
        return 0;
    Entity* const entity = AsEntity(object);
    entity->propsRespawner.spawnPosition = entity->position;
    Entity_GetWorldAngles(entity, entity->propsRespawner.spawnAngles);
    return 1;
}

// 0x82442DC8
void EntityPropsRespawner_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        new EntityGenerateEffect(entity->world, entity, nullptr, 1.0f, 1.0f, 1.0f, 128, 2.1f, 0);
        avatar_Hide(entity, 1);
        break;
    case kMsgPropDestroyed:
    {
        const auto* const destroyed = static_cast<const WorldMessagePropDestroyed*>(message);
        if (destroyed->prop == entity)
            MakeAnother(entity, destroyed->world);
        break;
    }
    case kObjMsgBanjoChallengeCollectedObject:
    {
        const auto* const collected = static_cast<const WorldMessageCollectedObject*>(message);
        if (collected->vanishes && reinterpret_cast<const Entity*>(collected->object) == entity)
            MakeAnother(entity, entity->world);
        break;
    }
    default:
        break;
    }
    props_HandleMessage(object, message);
}

// 0x82442EF0
const ObjectClass* EntityPropsTarget_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        props_InitClass(&table);
        table.getSize = EntityPropsTarget_GetSize;
        table.init = EntityPropsTarget_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsTarget_HandleMessage;
        table.step = EntityPropsTarget_Step;
        table.stepAfterPhysics = EntityPropsTarget_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82442ED8. The Xbox's own entity is 3152 bytes.
void EntityPropsTarget_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityPropsTargetParams);
}

// 0x82442F80
int32_t EntityPropsTarget_Init(Object* object, const ObjCreateParams* params)
{
    const auto& target = *static_cast<const EntityPropsTargetParams*>(params);
    Entity* const entity = AsEntity(object);
    EntityAvatarPropsTargetState& own = entity->propsTarget;
    StartEffects(entity, kCalloutTarget, &own.effects);
    ++entity->noCarryCount;
    own.spin = Vec4_FromFloats(target.spin);
    own.showDistance = target.showDistance;
    own.unk108 = target.unk2C0;
    own.isShown = 1;
    own.startsHidden = target.startsHidden;
    if (own.showDistance > 0.0f || own.startsHidden)
    {
        avatar_Hide(entity, 1);
        HoldBody(entity);
        own.isShown = 0;
    }
    return 1;
}

// 0x82443090
void EntityPropsTarget_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarPropsTargetState& own = entity->propsTarget;
    if (!own.isShown)
        avatar_Hide(entity, 1);
    if (own.showDistance > 0.0f && !own.isShown)
    {
        const Entity* const player = World_GetLocalPlayerActor(world);
        if (player && Vec4_Length3(Vec4_Sub(player->position, entity->position)) < own.showDistance)
            EntityPropsTarget_SetVisible(entity, 1);
    }
    CalloutEffects_MoveToEntity(entity, &own.effects);
    props_Step(entity, world);
}

// 0x82443178
void EntityPropsTarget_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    const EntityAvatarPropsTargetState& own = entity->propsTarget;
    if (HoverAction* const action = own.hoverAction)
    {
        action->lift = 1.0f;     // flt_82D8F758
        action->bobSize = 0.01f; // flt_82D8F760
        action->bobRate = 0.5f;  // flt_82D8F764
        action->targetAngularVelocity = Vec4{own.spin.x, own.spin.y, own.spin.z, 0.0f};
        action->verticalSpeedKept = 0.5f;   // flt_82D8F76C
        action->horizontalSpeedKept = 0.5f; // flt_82D8F768
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82443220
void EntityPropsTarget_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarPropsTargetState& own = entity->propsTarget;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity)
            DropAction(entity, own.hoverAction);
        break;
    case kObjMsgSceneBegin:
        if (!own.hoverAction)
        {
            GameWorld* const world = entity->world;
            void* const body = entity->rigidBody;
            own.hoverAction = NewAction<HoverAction>(body, world);
            AddAction(&world->physics, own.hoverAction);
            own.hoverAction->lift = 1.0f;
            WakeBody(body);
        }
        break;
    case kMsgIndicatorOverride:
    {
        auto* const indicator = static_cast<MessageIndicatorOverride*>(message);
        indicator->shownObject = entity;
        indicator->showsHologram = 1;
        indicator->shownAsset = 0;
        indicator->arrowRange = own.showDistance;
        return;
    }
    default:
        break;
    }
    props_HandleMessage(object, message);
}

// 0x824433A0
void EntityPropsTarget_SetVisible(Entity* entity, int32_t visible)
{
    EntityAvatarPropsTargetState& own = entity->propsTarget;
    if (visible == own.isShown)
        return;
    if (visible)
    {
        FreeBody(entity);
        Entity_RunCallouts(entity, kCalloutAppear, nullptr);
        new EntityGenerateEffect(entity->world, entity, nullptr, 0.5f, 0.5f, 0.0f, 128, 2.1f, 0);
    }
    else
    {
        avatar_Hide(entity, 1);
        HoldBody(entity);
    }
    own.isShown = visible;
}

// 0x824434A0
const ObjectClass* EntityPropsTerroriumGerm_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        props_InitClass(&table);
        table.getSize = EntityPropsTerroriumGerm_GetSize;
        table.init = EntityPropsTerroriumGerm_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityPropsTerroriumGerm_HandleMessage;
        table.step = EntityPropsTerroriumGerm_Step;
        table.stepAfterPhysics = EntityPropsTerroriumGerm_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82443488. The Xbox's own entity is 3056 bytes.
void EntityPropsTerroriumGerm_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityPropsTerroriumGermParams);
}

// 0x82443530
int32_t EntityPropsTerroriumGerm_Init(Object* object, const ObjCreateParams* params)
{
    const auto& germ = *static_cast<const EntityPropsTerroriumGermParams*>(params);
    EntityAvatarPropsTerroriumGermState& own = AsEntity(object)->propsTerroriumGerm;
    own.hoverAction = nullptr;
    own.turnAction = nullptr;
    own.floats = germ.floats;
    own.horizontalSpeedKept = germ.floatParams[0];
    own.verticalSpeedKept = germ.floatParams[1];
    own.bobRate = germ.floatParams[2];
    own.bobSize = germ.floatParams[3];
    own.hitStrength = germ.hitStrength;
    own.hasDivided = 0;
    return 1;
}

// 0x82443570. The Xbox doesn't check that one dividing floats.
void EntityPropsTerroriumGerm_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarPropsTerroriumGermState& own = entity->propsTerroriumGerm;
    if (!own.hasDivided)
    {
        const auto* const end = InlineArray_End<CollisionContact>(entity->collisionInfo.contacts);
        const CollisionContact* hardest = nullptr;
        float most = -1.0f;
        for (const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts); contact < end; ++contact)
        {
            const float strength = static_cast<const Entity*>(contact->otherEntity)->mass * contact->approachSpeed;
            if (strength > most)
            {
                most = strength;
                hardest = contact;
            }
        }
        if (hardest && most >= 0.0f && own.hoverAction)
        {
            own.hoverAction->stepForce = Vec4_Scaled(hardest->normal, own.hitStrength * entity->mass);
            Entity_PlayAnimByName(entity, "hit", nullptr);
        }
    }
    props_Step(entity, world);
    if (!own.hasDivided && own.health <= 0.0f)
    {
        Entity_PlayAnimByName(entity, "divide", nullptr);
        entity->radiusScale *= kGermGrowth;
        if (own.hoverAction)
        {
            own.hoverAction->horizontalSpeedKept = 0.5f;
            own.hoverAction->verticalSpeedKept = 0.5f;
            own.hoverAction->stepForce = Vec4{};
        }
        own.hasDivided = 1;
    }
}

// 0x824436E8
void EntityPropsTerroriumGerm_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    if (HavokActionAngularDashpot* const action = entity->propsTerroriumGerm.turnAction)
    {
        action->strength = kGermTurn;
        float angles[3];
        Entity_GetWorldAngles(entity, angles);
        float yaw = angles[1];
        if (entity->rigidBody)
        {
            const Vec4 velocity = HavokRigidBody_LinearVelocity(entity->rigidBody);
            if (std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z) > 1.0f)
                yaw = Math_Atan2(velocity.x, velocity.z);
        }
        float sine;
        float cosine;
        Math_SinCos(yaw * 0.5f, &sine, &cosine);
        action->targetRotation = Vec4{0.0f, sine, 0.0f, cosine};
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82443848
void EntityPropsTerroriumGerm_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarPropsTerroriumGermState& own = entity->propsTerroriumGerm;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsertHavok:
    {
        GameWorld* const world = entity->world;
        void* const body = entity->rigidBody;
        if (!own.hoverAction && own.floats)
        {
            own.hoverAction = NewAction<HoverAction>(body, world);
            AddAction(&world->physics, own.hoverAction);
            own.hoverAction->lift = 1.0f;
            own.hoverAction->horizontalSpeedKept = own.horizontalSpeedKept;
            own.hoverAction->verticalSpeedKept = own.verticalSpeedKept;
            own.hoverAction->bobRate = own.bobRate;
            own.hoverAction->bobSize = own.bobSize;
            WakeBody(body);
        }
        if (!own.turnAction)
        {
            own.turnAction = NewAction<HavokActionAngularDashpot>(body);
            AddAction(&world->physics, own.turnAction);
            own.turnAction->targetRotation = entity->rotation;
        }
        break;
    }
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == entity)
        {
            DropAction(entity, own.hoverAction);
            DropAction(entity, own.turnAction);
        }
        break;
    default:
        break;
    }
    props_HandleMessage(object, message);
}
