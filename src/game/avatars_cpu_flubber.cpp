#include "game/avatars_cpu_flubber.h"

#include <algorithm>
#include <cmath>

#include "game/avatar_callouts.h"
#include "game/avatars_misc_util.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/rope.h"
#include "game/rope_ends.h"
#include "game/vehicle_messages.h"
#include "game/world_effects.h"

using namespace avatars_misc;

namespace
{
struct WorldMessageEnclosedPoint : WorldMessage // objMsgId_Avatar_InEnclosedAccessPoint, 12 bytes on the Xbox
{
    EnclosedArea* unk04;
    EnclosedAreaBox* enclosedArea; // 0x08
};

constexpr int32_t kCalloutSponge = 62;
constexpr float kRopePoint = 1.8f; // flt_820FF1F8
constexpr float kFullSponge = 0.01f;

constexpr const char* kTabletLocator = "tabletLocator";
constexpr uint32_t kTabletHeld = 0;
constexpr uint32_t kTabletMade = 1;
constexpr uint32_t kTabletTaken = 2;
constexpr uint8_t kKeyframedMotion = 6;
constexpr uint8_t kFixedMotion = 7;
constexpr float kShortestStep = 0.0001f; // a 30th on the Xbox, flt_82109E44, where no frame is shorter

EntityAvatarCPUFlubberFallState& Fall(Entity* entity)
{
    return entity->cpuFlubberFall;
}
EntityAvatarCPUFlubberSpongeState& Hanger(Entity* entity)
{
    return entity->cpuFlubberSponge;
}
EntityAvatarCPUFlubberSpongeSpongeState& Sponge(Entity* entity)
{
    return entity->cpuFlubberSpongeSponge;
}
EntityAvatarCPUFlubberUnitState& Unit(Entity* entity)
{
    return entity->cpuFlubberUnit;
}

void Remove(Entity*& entity)
{
    if (entity)
        Entity_RemoveWithChildren(entity, 0);
    entity = nullptr;
}

// Moves the other's count of being hidden one nearer to the entity's.
void HideAlike(Entity* other, int32_t hidden)
{
    if (!other || static_cast<int32_t>(other->hiddenCount) == hidden)
        return;
    if (hidden)
        Hide(other);
    else
        Unhide(other);
}

// Puts the sponge and what it hangs from back, and has the rope made again.
void ResetSponge(Entity* entity, float challengeLength)
{
    EntityAvatarCPUFlubberSpongeState& own = Hanger(entity);
    GameWorld* const world = entity->world;
    own.hasRope = 0;
    own.areBothInWorld = 0;
    MoveTo(own.mount, entity->position);
    Vec4 below = entity->position;
    below.y -= own.respawnDepth;
    if (own.sponge)
        MoveTo(own.sponge, below);
    else
        own.sponge = SpawnAt(world, &own.spongeAsset, below);
    if (world->level->gameRef & own.challengeBits)
        own.ropeLength = challengeLength;
}

// Makes the unit's tablet at the place, turned as the unit is.
void SpawnTablet(Entity* entity, const Vec4& position)
{
    EntityAvatarCPUFlubberUnitState& own = Unit(entity);
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    own.tablet = SpawnAt(entity->world, &own.tabletAsset, position, angles);
}
} // namespace

// 0x82400DD8
const ObjectClass* EntityAvatarCPUFlubberFall_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPUFlubberFall_GetSize;
        table.init = EntityAvatarCPUFlubberFall_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarCPUFlubberFall_HandleMessage;
        table.stepAfterPhysics = EntityAvatarCPUFlubberFall_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82400DC0. The Xbox's own entity is 2816 bytes.
void EntityAvatarCPUFlubberFall_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPUFlubberFallParams);
}

// 0x82400E68
int32_t EntityAvatarCPUFlubberFall_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUFlubberFallState& own = Fall(entity);
    const auto& fall = *static_cast<const EntityAvatarCPUFlubberFallParams*>(params);
    own.halfExtents = Vec4_FromFloats(fall.halfExtents);
    const Vec4 middle = Vec4_Add(entity->position, Vec4_FromFloats(fall.boxOffset));
    own.bounds[0] = Vec4_Sub(middle, own.halfExtents);
    own.bounds[1] = Vec4_Add(middle, own.halfExtents);
    own.phantom = NewPhantom(own.bounds[0], own.bounds[1], 2);
    return 1;
}

// 0x82400F30
void EntityAvatarCPUFlubberFall_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    void* const phantom = Fall(entity).phantom;
    for (int32_t i = 0; i < HavokPhantom_OverlapCount(phantom); ++i)
    {
        if (Entity* const inside = OverlapEntity(phantom, i))
        {
            WorldMessage message;
            WorldMessage_Init(&message, kVehicleMsgInFlubber);
            SendTo(inside, &message);
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82400FE8
void EntityAvatarCPUFlubberFall_HandleMessage(Object* object, void* message)
{
    EntityAvatarCPUFlubberFallState& own = Fall(AsEntity(object));
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgAvatarSceneInsert)
    {
        hkpWorld_AddPhantom(static_cast<const WorldMessageWorld*>(message)->world->physics.havokWorld, own.phantom);
    }
    else if (type == kObjMsgSceneAvatarRemoved)
    {
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == object)
        {
            if (void* const world = HavokPhantom_World(own.phantom))
                hkpWorld_RemovePhantom(world, own.phantom);
            hkReferencedObject_removeReference(own.phantom);
            own.phantom = nullptr;
        }
    }
    avatar_HandleMessage(object, message);
}

// 0x824010B8
const ObjectClass* EntityAvatarCPUFlubberSponge_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPUFlubberSponge_GetSize;
        table.init = EntityAvatarCPUFlubberSponge_Init;
        table.destroy = EntityAvatarCPUFlubberSponge_Destroy;
        table.handleMessage = EntityAvatarCPUFlubberSponge_HandleMessage;
        table.step = EntityAvatarCPUFlubberSponge_Step;
        table.stepAfterPhysics = EntityAvatarCPUFlubberSponge_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x824010A0. The Xbox's own entity is 3040 bytes.
void EntityAvatarCPUFlubberSponge_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPUFlubberSpongeParams);
}

// 0x82401148
int32_t EntityAvatarCPUFlubberSponge_Init(Object* object, const ObjCreateParams* params)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUFlubberSpongeState& own = Hanger(entity);
    const auto& sponge = *static_cast<const EntityAvatarCPUFlubberSpongeParams*>(params);
    own.ropeAnchorOnSponge = Vec4_FromFloats(sponge.ropeAnchorOnSponge);
    own.ropeAnchorOnMount = Vec4_FromFloats(sponge.ropeAnchorOnMount);
    own.ropeLength = sponge.ropeLength;
    own.challengeRopeLength = sponge.challengeRopeLength;
    own.normalRopeLength = sponge.ropeLength;
    own.respawnDepth = sponge.respawnDepth;
    own.unk44 = sponge.unk1D8;
    own.calloutRange = sponge.calloutRange;
    own.releaseForce = sponge.releaseForce;
    own.ropeAsset = sponge.ropeAsset;
    own.mountAsset = sponge.mountAsset;
    own.spongeAsset = sponge.spongeAsset;
    own.unk6C = 0;
    own.unk70 = sponge.unk1F4;
    own.unk74 = sponge.unk1F4;
    own.unk78 = 0;
    own.areBothInWorld = 0;
    own.challengeBits = sponge.challengeBits;
    own.isSpongeHeld = 0;
    StartEffects(entity, kCalloutSponge, &own.spongeEffects);
    return 1;
}

// 0x82401270
void EntityAvatarCPUFlubberSponge_Destroy(Object* object)
{
    EntityAvatarCPUFlubberSpongeState& own = Hanger(AsEntity(object));
    Remove(own.rope);
    Remove(own.mount);
    Remove(own.sponge);
}

// 0x824012F0
void EntityAvatarCPUFlubberSponge_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUFlubberSpongeState& own = Hanger(entity);
    if (own.sponge)
    {
        CalloutEffects_MoveToEntity(entity, &own.spongeEffects);
        const Vec4 position = own.sponge->position;
        CalloutEffects_MoveTo(entity, &own.spongeEffects, &position);
    }
    const auto hidden = static_cast<int32_t>(entity->hiddenCount);
    HideAlike(own.sponge, hidden);
    HideAlike(own.rope, hidden);
    avatar_Step(entity, world);
}

// 0x824013C8. The Xbox reads the sponge without checking there's one.
void EntityAvatarCPUFlubberSponge_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUFlubberSpongeState& own = Hanger(entity);
    if (!own.hasRope)
    {
        if (own.areBothInWorld)
        {
            Remove(own.rope);
            EntityAvatarCPUFlubberSponge_CreateRope(entity);
        }
        else if (own.sponge && own.mount && own.sponge->world && own.mount->world)
        {
            own.areBothInWorld = 1;
        }
    }

    Entity* const sponge = own.sponge;
    const bool stuck = sponge && Sponge(sponge).isStuckToBall;
    if (sponge && (sponge->isHeld || stuck) && own.isSpongeHeld)
    {
        if (const Entity* const nearest = World_GetNearestPlayerActor(world, entity, nullptr))
        {
            RopeEnd* const end = static_cast<Rope*>(own.rope)->startAttachment;
            float value;
            float limit;
            if (stuck)
            {
                const float* const solved = HavokConstraint_Results(static_cast<RopeEndAttachment*>(end)->constraint);
                if (!solved)
                {
                    avatar_StepAfterPhysics(entity, world);
                    return;
                }
                value = Vec4_Length3(Vec4{*solved, *solved, *solved, 0.0f});
                limit = own.releaseForce;
            }
            else
            {
                value = Vec4_Length3(Vec4_Sub(nearest->position, sponge->position));
                limit = own.calloutRange;
            }
            if (value > limit)
            {
                Entity_RunCallouts(entity, kCalloutSponge, nullptr);
                if (end)
                    end->letGo(end);
                own.isSpongeHeld = 0;
            }
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x824015E0
void EntityAvatarCPUFlubberSponge_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUFlubberSpongeState& own = Hanger(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarSceneInsert:
    {
        GameWorld* const world = static_cast<const WorldMessageWorld*>(message)->world;
        Vec4 position = entity->position;
        own.mount = SpawnAt(world, &own.mountAsset, position);
        position.y -= own.ropeLength;
        own.sponge = SpawnAt(world, &own.spongeAsset, position);
        break;
    }
    case kObjMsgSceneAvatarInserted:
    {
        const void* const inserted = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (inserted == own.rope)
        {
            ++own.rope->noCarryCount;
        }
        else if (inserted == own.sponge)
        {
            own.sponge->leavingGameRef = 0;
            own.sponge->gameRef = entity->gameRef;
        }
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == own.sponge)
            own.sponge = nullptr;
        if (removed == own.rope)
            own.rope = nullptr;
        if (removed == own.mount)
            own.mount = nullptr;
        break;
    }
    case kMsgFullyInitialised:
        ResetSponge(entity, own.challengeRopeLength);
        break;
    case kMsgNotifyFinish:
        ResetSponge(entity, own.normalRopeLength);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x824018B8
void EntityAvatarCPUFlubberSponge_CreateRope(Entity* entity)
{
    EntityAvatarCPUFlubberSpongeState& own = Hanger(entity);
    RopeAttachPoint start;
    RopeAttachPoint_Init(&start, entity, &own.ropeAnchorOnSponge, &kUnitY, &kUnitY, kRopePoint);
    start.copiesLayer = 0;
    RopeAttachPoint end;
    RopeAttachPoint_Init(&end, entity, &own.ropeAnchorOnMount, &kUnitY, &kUnitY, kRopePoint);
    end.body = own.mount->rigidBody;
    start.body = own.sponge->rigidBody;
    const Vec4 position = entity->position;
    own.rope = AsEntity(World_CreateRope(entity->world, &own.ropeAsset, &position, &position, own.ropeLength, false, &start,
                                              false, &end, 0, 1));
    own.hasRope = 1;
    own.isSpongeHeld = 1;
}

// 0x824019A8
const ObjectClass* EntityAvatarCPUFlubberSpongeSponge_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPUFlubberSpongeSponge_GetSize;
        table.init = EntityAvatarCPUFlubberSpongeSponge_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarCPUFlubberSpongeSponge_HandleMessage;
        table.step = EntityAvatarCPUFlubberSpongeSponge_Step;
        return table;
    }();
    return &objectClass;
}

// The Xbox shares this with the flower head's; its own entity is 2784 bytes.
void EntityAvatarCPUFlubberSpongeSponge_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPUFlubberSpongeSpongeParams);
}

// 0x82401A38. The Xbox leaves isInChallenge as it finds it.
int32_t EntityAvatarCPUFlubberSpongeSponge_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarCPUFlubberSpongeSpongeState& own = Sponge(AsEntity(object));
    const auto& sponge = *static_cast<const EntityAvatarCPUFlubberSpongeSpongeParams*>(params);
    own.fillTimeLeft = sponge.fillTime;
    own.fillTime = sponge.fillTime;
    own.isInEnclosedArea = 0;
    own.isInFlubber = 0;
    own.isStuckToBall = 0;
    own.fullColour = sponge.fullColour;
    return 1;
}

// 0x82401A70
void EntityAvatarCPUFlubberSpongeSponge_Step(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUFlubberSpongeSpongeState& own = Sponge(entity);
    if (own.isInEnclosedArea || own.isInFlubber || entity->isProbeInWater)
        own.fillTimeLeft = std::min(std::max(own.fillTimeLeft - Entity_GetUnpausedFrameTime(entity), 0.0f), own.fillTime);
    const float full = own.isInChallenge ? 1.0f - own.fillTimeLeft / own.fillTime : 1.0f;
    float colour[4];
    Color_UnpackArgb(own.fullColour, colour);
    const Vec4 tint{colour[0], colour[1], colour[2], colour[3]};
    avatar_SetTintColor(entity, &tint, full, 1);
    ModelInstance_SetGlow(Model(entity), full, 0.0f, 1, 0);
    own.isInFlubber = 0;
    avatar_Step(entity, world);
}

// 0x82401B90
void EntityAvatarCPUFlubberSpongeSponge_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUFlubberSpongeSpongeState& own = Sponge(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarInEnclosedAccessPoint:
        if (static_cast<const WorldMessageEnclosedPoint*>(message)->enclosedArea->surfaceKind == 0)
            own.isInEnclosedArea = 1;
        break;
    case kObjMsgAvatarLeftEnclosedArea:
        own.isInEnclosedArea = 0;
        break;
    case kObjMsgAvatarHitByLiquid:
    case kVehicleMsgInFlubber:
        own.isInFlubber = 1;
        break;
    case kObjMsgObjectGetInteractState:
        static_cast<WorldMessageInteractState*>(message)->state = own.fillTimeLeft / own.fillTime >= kFullSponge;
        return;
    case kObjMsgObjectGetHealth:
        static_cast<WorldMessageHealth*>(message)->health = 1.0f - own.fillTimeLeft / own.fillTime;
        return;
    case kObjMsgBanjoAvatarStickyBallAttach:
        own.isStuckToBall = 1;
        break;
    case kObjMsgBanjoAvatarStickyBallDetach:
        own.isStuckToBall = 0;
        break;
    case kMsgFullyInitialised:
        own.isInEnclosedArea = 0;
        if (InChallenge(entity))
            own.isInChallenge = 1;
        own.fillTimeLeft = own.fillTime;
        break;
    case kMsgNotifyFinish:
        own.fillTimeLeft = own.fillTime;
        own.isInEnclosedArea = 0;
        own.isInChallenge = 0;
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82401CE0
const ObjectClass* EntityAvatarCPUFlubberUnit_GetClass()
{
    static const AvatarClass objectClass = [] {
        AvatarClass table{};
        avatar_InitClass(&table);
        table.getSize = EntityAvatarCPUFlubberUnit_GetSize;
        table.init = EntityAvatarCPUFlubberUnit_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntityAvatarCPUFlubberUnit_HandleMessage;
        table.stepAfterPhysics = EntityAvatarCPUFlubberUnit_StepAfterPhysics;
        return table;
    }();
    return &objectClass;
}

// 0x82401CC8. The Xbox's own entity is 2816 bytes.
void EntityAvatarCPUFlubberUnit_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(Entity);
    sizes->paramsSize = sizeof(EntityAvatarCPUFlubberUnitParams);
}

// 0x82401D70
int32_t EntityAvatarCPUFlubberUnit_Init(Object* object, const ObjCreateParams* params)
{
    EntityAvatarCPUFlubberUnitState& own = Unit(AsEntity(object));
    const auto& unit = *static_cast<const EntityAvatarCPUFlubberUnitParams*>(params);
    own.startsWithTablet = unit.startsWithTablet;
    own.tabletAsset = unit.tabletAsset;
    own.tabletState = kTabletTaken;
    return 1;
}

// 0x82401D98
void EntityAvatarCPUFlubberUnit_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    EntityAvatarCPUFlubberUnitState& own = Unit(entity);
    if (own.tabletState == kTabletHeld)
    {
        if (own.tabletBody)
        {
            const uint8_t motion = HavokEntity_MotionType(own.tabletBody);
            if (motion != kKeyframedMotion && motion != kFixedMotion)
                hkpRigidBody_SetMotionType(static_cast<HavokRigidBody*>(own.tabletBody), kKeyframedMotion, 1, 0);
            hkpKeyFrameUtility_applyHardKeyFrame(&own.tabletPosition, &own.tabletRotation, 1.0f / std::max(kShortestStep, entity->frameTime), own.tabletBody);
        }
    }
    else if (own.tabletState == kTabletMade)
    {
        const Vec4 rotation = entity->rotation;
        Vec4 position;
        if (EntityAvatarCPUFlubberUnit_GetTabletLocator(entity, &position))
        {
            own.tabletPosition = position;
            own.tabletRotation = rotation;
            own.tabletState = kTabletHeld;
        }
    }
    avatar_StepAfterPhysics(entity, world);
}

// 0x82401EB8. Its tablet is made where the locator is, past the unit's own place at the start but not at a finish.
void EntityAvatarCPUFlubberUnit_HandleMessage(Object* object, void* message)
{
    Entity* const entity = AsEntity(object);
    EntityAvatarCPUFlubberUnitState& own = Unit(entity);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneAvatarInserted:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == own.tablet)
        {
            own.tabletBody = own.tablet->rigidBody;
            own.tabletState = kTabletMade;
            EntityAvatarCPUFlubberUnit_ShowTabletLocator(entity, 1);
        }
        break;
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == own.tablet)
        {
            own.tablet = nullptr;
            own.tabletBody = nullptr;
        }
        if (removed == object)
            Remove(own.tablet);
        break;
    }
    case kObjMsgSceneBegin:
        if (own.startsWithTablet && !own.tablet)
        {
            Vec4 position{};
            EntityAvatarCPUFlubberUnit_GetTabletLocator(entity, &position);
            SpawnTablet(entity, Vec4_Add(entity->position, position));
        }
        break;
    case kObjMsgBanjoChallengeObjectsInitialised:
        if (own.tabletState == kTabletHeld && own.tablet && entity->gameRef == entity->world->level->gameRef)
        {
            Entity_RemoveWithChildren(own.tablet, 0);
            own.tabletState = kTabletTaken;
            EntityAvatarCPUFlubberUnit_ShowTabletLocator(entity, 0);
        }
        break;
    case kMsgNotifyFinish:
        if (!own.tablet)
        {
            Vec4 position{};
            EntityAvatarCPUFlubberUnit_GetTabletLocator(entity, &position);
            SpawnTablet(entity, position);
            own.tabletState = kTabletMade;
        }
        EntityAvatarCPUFlubberUnit_ShowTabletLocator(entity, 1);
        break;
    default:
        break;
    }
    avatar_HandleMessage(object, message);
}

// 0x82402098
int32_t EntityAvatarCPUFlubberUnit_GetTabletLocator(Entity* entity, Vec4* position)
{
    EntityAvatarCPUFlubberUnitState& own = Unit(entity);
    const ModelInstanceEffects* const effects = &Model(entity)->effects;
    if (!own.tabletLocator)
        own.tabletLocator = LocatorList_FindByName(effects, kTabletLocator);
    if (!own.tabletLocator)
        return 0;
    if (position)
    {
        EffectInstance_UpdatePlacement(LocatorList_FindInstanceByName(effects, kTabletLocator), entity->world, true);
        *position = own.tabletLocator->placedPosition;
    }
    return 1;
}

// 0x82402128
void EntityAvatarCPUFlubberUnit_ShowTabletLocator(Entity* entity, int32_t shown)
{
    if (HasEffects(entity))
        ShowLocators(entity, kTabletLocator, shown != 0);
}
