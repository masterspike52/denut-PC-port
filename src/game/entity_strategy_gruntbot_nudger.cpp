#include <cmath>

#include "core/caff.h"
#include "core/inline_array.h"
#include "game/actor_drone.h"
#include "game/avatar_buggy.h"
#include "game/avatar_callouts.h"
#include "game/avatar_navigation.h"
#include "game/avatar_projectiles.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/entity_strategy_gruntbot.h"
#include "game/entity_strategy_vehicle.h"
#include "game/input.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/script_conditions.h"

using namespace entity_strategy;
using actor_state::Flag;
using actor_state::Random;

namespace
{
constexpr int32_t kTag122 = 122;
constexpr uint8_t kLightValue = 6; // the model's value that is 1 while it hunts in its buggy

struct GruntbotNudgerStrategy : GruntbotStrategy // 648 bytes on the Xbox
{
    float buggyRange;           // 0x260, how far it looks for a buggy
    float buggySearchDelay;     // 0x264, the time until it does again
    float leaveWheelDelay;      // 0x268, the time until it goes from the wheel to leaveWheelStrategy
    float vehicleAttackDelay;   // 0x26C, and until it attacks from it again
    float fireAngle;            // 0x270, half the angle it fires within
    int32_t approachPhase;      // 0x274, the GruntbotPhase its approach is for
    AssetId ownBuggyAsset;      // 0x278, the buggy it brought, or 0
    Entity* ownBuggy;           // 0x27C, that
    int32_t takesBuggyAlong;    // 0x280, set, that leaves the world along with it
    int32_t leaveWheelStrategy; // 0x284, a strategy
};
struct GruntbotNudgerParams : GruntbotStrategyParams
{
    float buggyRange;                  // 0x38C
    float fireAngle;                   // 0x390, in degrees, whole
    AssetId ownBuggyAsset;             // 0x394
    int32_t takesBuggyAlong;           // 0x398
    char leaveWheelStrategyName[0x40]; // 0x39C
};
static_assert(sizeof(GruntbotNudgerParams) == 0x3DC);

struct GruntbotSaveOurStatueStrategy : GruntbotNudgerStrategy // 664 bytes on the Xbox
{
    AssetId approachSound;      // 0x288, its approach's sound, or 0
    int32_t unk28C;             // 0x28C, 0
    int32_t playsApproachSound; // 0x290, set while that plays
    float nextAttackDelay;      // 0x294, the time until it may attack again
};
struct GruntbotSaveOurStatueParams : GruntbotNudgerParams
{
    AssetId approachSound; // 0x3DC
};
static_assert(sizeof(GruntbotSaveOurStatueParams) == 0x3E0);

struct CoopUsesBuggyMessage: WorldMessage // objMsgId_Banjo_Actor_Gruntbot_CoopUsesBuggy, 8 bytes on the Xbox
{
    uint8_t bringsBuggy; // 0x04, set by a gruntbot that brings its own
};

struct BuggySearch // 48 bytes on the Xbox
{
    AvatarBuggy* nearestTaken; // 0x00, the nearest one another gruntbot means to drive
    AvatarBuggy* nearestFree;  // 0x04, and the nearest free one
    float takenDistance;       // 0x08, how far nearestTaken is
    float freeDistance;        // 0x0C, and nearestFree
    Vec4 origin;               // 0x10, from here
};

GruntbotNudgerStrategy* Nudger(Object* object)
{
    return static_cast<GruntbotNudgerStrategy*>(object);
}
AvatarBuggy* Buggy(const Entity* entity)
{
    return static_cast<AvatarBuggy*>(entity->buggy);
}
bool Approaches(int32_t state)
{
    return state >= kActorStrategyApproach && state <= kActorStrategyApproachSwim;
}
} // namespace

// 0x82483F20
void entityStrategyGruntbotNudger_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotNudgerStrategy);
    sizes->paramsSize = sizeof(GruntbotNudgerParams);
}

// 0x82484F10. Brings the buggy into the world where the gruntbot is, and has it get in.
static void entityStrategyGruntbotNudger_Init_helper(GruntbotNudgerStrategy* self, const AssetId* asset,
                                                     GameWorld* world)
{
    Entity* const entity = self->entity;
    const Vec4 position = entity->position;
    const Vec4 rotation = entity->rotation;
    auto* const buggy = static_cast<AvatarBuggy*>(
        reinterpret_cast<Entity*>(Common_util_82384248(world, asset, &position, &rotation)));
    Vec4 seat;
    Common_util_823FB140(buggy, &seat, nullptr);
    const Vec4 place = Sub(position, seat);
    buggy->translation = Common_util_82217A50(buggy) ? TransformPoint(place, buggy->attachment->inverseParentFrame) : place;
    buggy->wantedPosition = buggy->translation;
    buggy->hasTransform = 0;
    Common_util_82217AC8(buggy);
    buggy->bodyFlags |= 4;
    entity->buggy = buggy;
    buggy->intendedDriver = entity;
    self->entryStrategy = kActorStrategyEnterBuggy;
    self->ownBuggy = buggy;
}

// 0x824841F8
static int32_t entityStrategyGruntbotNudger_Init(Object* object, const ObjCreateParams* params)
{
    constexpr float kToRadians = 0.017453292f;
    GruntbotNudgerStrategy* const self = Nudger(object);
    const auto* const own = static_cast<const GruntbotNudgerParams*>(params);
    self->buggyRange = own->buggyRange;
    self->buggySearchDelay = 0.0f;
    self->leaveWheelDelay = 0.1f;
    self->vehicleAttackDelay = Random() + 1.0f;
    self->takesBuggyAlong = own->takesBuggyAlong;
    self->leaveWheelStrategy = gruntbot::StrategyByName(own->leaveWheelStrategyName);
    self->fireAngle = own->fireAngle * kToRadians * 0.5f;
    if (own->ownBuggyAsset)
    {
        self->ownBuggyAsset = own->ownBuggyAsset;
        entityStrategyGruntbotNudger_Init_helper(self, &own->ownBuggyAsset,
                                                 reinterpret_cast<GameWorld*>(Caff_Pointer(own->worldAddress)));
    }
    return 1;
}

// 0x82484BC0
static int32_t entityStrategyGruntbotNudger_Slot5_callback(void* entry, void* context)
{
    auto* const search = static_cast<BuggySearch*>(context);
    auto* const buggy = static_cast<AvatarBuggy*>(static_cast<Entity*>(static_cast<ObjectGridEntry*>(entry)->owner));
    if (buggy->driver)
        return 1;
    const float distance = Distance(buggy->position, search->origin);
    if (buggy->intendedDriver)
    {
        if (distance < search->takenDistance)
        {
            search->takenDistance = distance;
            search->nearestTaken = buggy;
        }
    }
    else if (distance < search->freeDistance)
    {
        search->freeDistance = distance;
        search->nearestFree = buggy;
    }
    return 1;
}

// 0x82484A90. Picks the nearest buggy, one another gruntbot is after only when it's nearer to it than that one.
static void entityStrategyGruntbotNudger_Slot5_helper(GruntbotNudgerStrategy* self)
{
    constexpr int32_t kGridTypeBuggy = 8;
    constexpr float kFarthest = 99999.898f;
    Entity* const entity = self->entity;
    BuggySearch search{nullptr, nullptr, kFarthest, kFarthest, entity->position};
    ObjectGrid* const grid = &entity->world->objectGrid;
    const int32_t slot = Common_util_82230050(grid);
    Common_util_8222BB58(grid, &search.origin, self->buggyRange, kGridTypeBuggy, entityStrategyGruntbotNudger_Slot5_callback,
                         slot, &search);
    grid->slotsInUse[slot] = 0;

    AvatarBuggy* chosen = search.nearestFree;
    if (search.freeDistance >= search.takenDistance)
    {
        if (!search.nearestTaken)
            return;
        if (search.takenDistance < Distance(search.nearestTaken->position, search.nearestTaken->intendedDriver->position))
            chosen = search.nearestTaken;
    }
    if (!chosen)
        return;
    entity->buggy = chosen;
    chosen->intendedDriver = entity;
    Common_util_8227E238(entity->mind, chosen->targetBox, 0);
}

// 0x82484CA0. Whether its buggy is gone or another's; it gives up on it then unless it's just getting in.
static bool entityStrategyGruntbotNudger_Slot5_helper_82484CA0(GruntbotNudgerStrategy* self, Entity* entity)
{
    constexpr uint32_t kBodyFlag31 = 31;
    const AvatarBuggy* const buggy = Buggy(entity);
    const bool lost = !buggy || (buggy->driver && buggy->driver != entity) || (buggy->intendedDriver && buggy->intendedDriver != entity);
    if (!lost)
        return false;
    if (!Flag(entity->body, kBodyFlag31))
    {
        DropTarget(entity->mind);
        Common_util_8227E078(entity->mind, nullptr);
        entity->buggy = nullptr;
        actorStrategy_SetState(self, kActorStrategyFar);
    }
    return true;
}

// 0x8253B9F8
bool entityStrategyGruntbotNudger_Slot5_helper_8253B9F8(Entity* entity, float angle)
{
    constexpr uint32_t kPadAttack = 0x1000;
    const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    if (!target)
        return false;
    const float scale = 1.0f / (entity->modelScale * entity->scaleZ);
    const Vec4 way = Vec3_Normalize(Sub(BoxMiddle(target), entity->position));
    if (Dot3(entity->transform.r[2], way) * scale <= 1.0f - angle)
        return false;
    if (entity->pad)
        PadState_OrButtons(entity->pad, kPadAttack);
    return true;
}

// 0x82484D68
static bool entityStrategyGruntbotNudger_Slot5_helper_82484D68(GruntbotNudgerStrategy* self, Entity* entity)
{
    const bool attacked = entityStrategyGruntbotNudger_Slot5_helper_8253B9F8(entity, self->fireAngle);
    if (attacked && CountDown(&self->vehicleAttackDelay, entity->frameTime))
    {
        self->vehicleAttackDelay = Random() + 1.0f;
        self->leaveWheelDelay = Random() + 2.0f;
    }
    return attacked;
}

// 0x82484E70
static void UsesStr_approachair(GruntbotNudgerStrategy* self)
{
    Entity_AC4* const mind = self->entity->mind;
    self->approachPhase = self->phase;
    Common_util_8227E078(mind, nullptr);
    switch (self->approachPhase)
    {
    case kGruntbotPhaseWalk:
        PlayAction(mind, "approach");
        break;
    case kGruntbotPhaseWater:
        PlayAction(mind, "approachwater");
        break;
    case kGruntbotPhaseAir:
        PlayAction(mind, "approachair");
        break;
    default:
        break;
    }
}

// Has it look for a buggy every 1.5 seconds while it has none, then get in the one it found.
static int32_t LookForBuggy(GruntbotNudgerStrategy* self, const Entity* entity)
{
    constexpr float kSearchTime = 1.5f;
    if (!entity->buggy)
    {
        self->buggySearchDelay -= entity->frameTime;
        if (self->buggySearchDelay <= 0.0f)
        {
            self->buggySearchDelay += kSearchTime;
            entityStrategyGruntbotNudger_Slot5_helper(self);
        }
    }
    return entity->buggy ? kActorStrategyEnterBuggy : kActorStrategyNull;
}

// 0x82484320
void entityStrategyGruntbotNudger_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                        GameWorld* world)
{
    constexpr int32_t kCalloutLeavesWheel = 190;
    constexpr uint32_t kBodyFlag53 = 53;
    GruntbotNudgerStrategy* const self = Nudger(object);
    if (self->ownBuggy && Flag(body, kActorBodyFlagIsDying))
    {
        Common_util_82384340(self->ownBuggy, 0);
        self->ownBuggy = nullptr;
    }
    if (!Common_util_822012A8(self->entity))
    {
        entityStrategyGruntbot_Slot5(object, mind, body, entity, world);
        return;
    }
    if (entity->tag == kTag122 && entity->buggy && entity->targetShape &&
        !LevelShape_ContainsPoint(&entity->position, entity->targetShape))
    {
        Entity* const buggy = entity->buggy;
        gruntbot::TakeOut(entity);
        gruntbot::TakeOut(buggy);
        return;
    }

    int32_t next = kActorStrategyNull;
    switch (self->currentStrategy)
    {
    case kActorStrategyApproach:
    case kActorStrategyApproachFly:
    case kActorStrategyApproachSwim:
        if (!entity->buggy)
            next = LookForBuggy(self, entity);
        break;
    case kActorStrategyFar:
        next = LookForBuggy(self, entity);
        break;
    case kActorStrategyAttack:
        if (self->approachPhase != self->phase)
            UsesStr_approachair(self);
        break;
    case kActorStrategyAttackFromVehicle:
        if (!entityStrategyGruntbotNudger_Slot5_helper_82484CA0(self, entity))
            entityStrategyGruntbotNudger_Slot5_helper_82484D68(self, entity);
        break;
    case kActorStrategyDriveBuggy:
        if (entityStrategyGruntbotNudger_Slot5_helper_82484CA0(self, entity))
            break;
        if (entityStrategyGruntbot_util_824812F8(self, mind) && self->mayAttack)
        {
            self->leaveWheelDelay -= entity->frameTime;
            if (self->leaveWheelDelay < 0.0f)
            {
                Common_util_82223698(entity, kCalloutLeavesWheel, nullptr);
                actorStrategy_SetState(self, self->leaveWheelStrategy);
            }
        }
        if (!HasGoals(mind))
            next = kActorStrategyDriveBuggy;
        break;
    case kActorStrategyEnterBuggy:
        if (!entityStrategyGruntbotNudger_Slot5_helper_82484CA0(self, entity) && !HasGoals(mind) &&
            Flag(body, kBodyFlag53))
            next = kActorStrategyDriveBuggy;
        break;
    default:
        break;
    }
    if (next != kActorStrategyNull)
        actorStrategy_SetState(self, next);
    entityStrategyGruntbot_Slot5(object, mind, body, entity, world);
}

// 0x824845D0
void entityStrategyGruntbotNudger_HandleMessage(Object* object, void* message)
{
    GruntbotNudgerStrategy* const self = Nudger(object);
    const EntityAC8* const body = self->entity->body;
    Entity* const entity = body->entity;
    entityStrategyGruntbot_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgActorFindAttackReaction:
    {
        auto* const ask = static_cast<AttackReactionMessage*>(message);
        if (!body->attackingCount || ask->isAnswered)
            return;
        const Entity_AC4* const mind = self->entity->mind;
        Entity* const target = mind && mind->target ? mind->target->entity : nullptr;
        if (!target)
            return;
        const Entity* const other = ask->source->hitter;
        if (ask->asker != entity || other != target)
        {
            // Its target hits another, is hit, or is in what does: it goes for it itself.
            if (other != target && ask->asker != target)
            {
                const Entity* const parent = Common_util_822179F0(target);
                if (!parent || other != parent)
                    return;
            }
            if (self->currentStrategy != kActorStrategyAttack)
                actorStrategy_SetState(self, kActorStrategyAttack);
        }
        ask->reaction = 0;
        ask->isAnswered = 1;
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        const void* const removed = static_cast<const WorldMessageAvatarInserted*>(message)->object;
        if (removed == entity && self->ownBuggy && self->takesBuggyAlong)
        {
            Common_util_82384340(self->ownBuggy, 0);
            self->ownBuggy = nullptr;
        }
        if (self->ownBuggy && removed == self->ownBuggy)
        {
            Common_util_82384340(self->ownBuggy, 0);
            self->ownBuggy = nullptr;
        }
        break;
    }
    case kObjMsgSceneBegin:
        if (entity->buggy)
            self->ownBuggy = entity->buggy;
        break;
    case kMsgBanjoActorGruntbotCoopUsesBuggy:
        static_cast<CoopUsesBuggyMessage*>(message)->bringsBuggy = self->ownBuggyAsset != 0;
        break;
    default:
        break;
    }
}

// 0x82484780
void entityStrategyGruntbotNudger_Slot7(Object* object, int32_t state, int32_t old)
{
    constexpr uint32_t kBoxFlag40 = 0x40;
    GruntbotNudgerStrategy* const self = Nudger(object);
    Entity_AC4* const mind = self->entity->mind;
    const Entity* const entity = mind->entity;
    AvatarBuggy* const buggy = Buggy(entity);
    ModelInstance_8C* const values = &gruntbot::Model(entity)->objectValues;
    if (Approaches(state) || state == kActorStrategyAttack)
    {
        if (buggy && buggy->canFire)
            buggy->wantsToFire = 1;
        ++self->entity->body->attackingCount;
        if (state == kActorStrategyAttack)
        {
            UsesStr_approachair(self);
            return;
        }
    }
    else if (state == kActorStrategyAttackFromVehicle)
    {
        if (const TargetBox* const target = entity->mind ? entity->mind->target : nullptr)
        {
            const bool rams = !(target->flags & kBoxFlag40);
            if (buggy->canFire)
                buggy->wantsToFire = rams;
            const char* name = rams ? "buggyram" : "buggyramwait";
            if (buggy->buggyKind == kBuggyPlane)
                name = "buggyattackplane";
            else if (buggy->canFire)
                name = "buggyattack";
            PlayAction(mind, name);
        }
        Common_util_822E8258(values, kLightValue, 1);
    }
    else if (state == kActorStrategyDriveBuggy)
    {
        Common_util_822E8258(values, kLightValue, 1);
        if (buggy->buggyKind == kBuggyCar)
            PlayAction(mind, "wanderbuggy");
        else if (buggy->buggyKind == kBuggyPlane)
            PlayAction(mind, "wanderplane");
        else if (buggy->buggyKind == kBuggyBoat)
            PlayAction(mind, "wanderboat");
    }
    else if (state == kActorStrategyEnterBuggy)
    {
        if (buggy->targetBox)
            Common_util_8227E238(mind, buggy->targetBox, 0);
        PlayAction(mind, "drivebuggy");
    }
    entityStrategyGruntbot_Slot7(object, state, old);
}

// 0x824849B0
void entityStrategyGruntbotNudger_Slot8(Object* object, int32_t old, int32_t state)
{
    GruntbotNudgerStrategy* const self = Nudger(object);
    Entity_AC4* const mind = self->entity->mind;
    const Entity* const entity = mind->entity;
    AvatarBuggy* const buggy = Buggy(entity);
    if (buggy && buggy->canFire)
        buggy->wantsToFire = 0;
    if (Approaches(old) || old == kActorStrategyAttack)
        --self->entity->body->attackingCount;
    else if (old == kActorStrategyAttackFromVehicle || old == kActorStrategyDriveBuggy)
        Common_util_822E8258(&gruntbot::Model(entity)->objectValues, kLightValue, 0);
    else if (old == kActorStrategyEnterBuggy)
        DropTarget(mind);
    entityStrategyGruntbot_Slot8(object, old, state);
}

// 0x82484168
const ObjectClass* EntityStrategyGruntbotNudger_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotNudger_GetSize, entityStrategyGruntbotNudger_Init, ObjectClass_DoNothing,
         entityStrategyGruntbotNudger_HandleMessage, nullptr},
        entityStrategyGruntbotNudger_Slot5,
        entityStrategyGruntbot_Slot6,
        entityStrategyGruntbotNudger_Slot7,
        entityStrategyGruntbotNudger_Slot8,
    };
    return &objectClass;
}

// 0x82483FC8
static int32_t entityStrategyGruntbotMrPatch_Init(Object* object, const ObjCreateParams*)
{
    constexpr uint32_t kAllCounters = 63;
    Entity* const entity = static_cast<Entity_AC0*>(object)->entity;
    Common_util_8227B178(entity->body, kAllCounters);
    if (entity->navigation)
    {
        avatar_util_823975A8(entity->navigation);
        entity->navigation = nullptr;
    }
    return 1;
}

// 0x82484018. It explodes once its buggy is gone or hits anything.
static void entityStrategyGruntbotMrPatch_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                                GameWorld* world)
{
    constexpr uint32_t kContactSkipped = 4;
    GruntbotNudgerStrategy* const self = Nudger(object);
    AvatarBuggy* const buggy = Buggy(entity);
    if (buggy)
        buggy->unkBDC = 1;
    if (!Flag(body, kActorBodyFlagIsDying))
    {
        if (!buggy || buggy->hasHitSomething)
        {
            actorStrategy_SetState(self, kActorStrategyDying);
            return;
        }
        const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
        const auto* const end = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
        for (const auto* it = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records); it < end; ++it, ++contact)
        {
            const auto* const other = static_cast<const Entity*>(contact->otherEntity);
            if ((it->flags & kContactSkipped) || !other)
                continue;
            if (other->tag != entity->tag && other->tag != buggy->tag)
            {
                actorStrategy_SetState(self, kActorStrategyDying);
                return;
            }
        }
    }
    entityStrategyGruntbotNudger_Slot5(object, mind, body, entity, world);
}

// 0x824840F8
static void entityStrategyGruntbotMrPatch_Slot7(Object* object, int32_t state, int32_t old)
{
    if (state == kActorStrategyDying || state == kActorStrategyExplode)
        PlayAction(static_cast<Entity_AC0*>(object)->entity->mind, "explode");
    entityStrategyGruntbotNudger_Slot7(object, state, old);
}

// 0x82483F38
const ObjectClass* EntityStrategyGruntbotMrPatch_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotNudger_GetSize, entityStrategyGruntbotMrPatch_Init, ObjectClass_DoNothing,
         entityStrategyGruntbotNudger_HandleMessage, nullptr},
        entityStrategyGruntbotMrPatch_Slot5,
        entityStrategyGruntbot_Slot6,
        entityStrategyGruntbotMrPatch_Slot7,
        entityStrategyGruntbotNudger_Slot8,
    };
    return &objectClass;
}

// 0x82485290
static void entityStrategyGruntbotSaveOurStatue_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotSaveOurStatueStrategy);
    sizes->paramsSize = sizeof(GruntbotSaveOurStatueParams);
}

// 0x82485338
static int32_t entityStrategyGruntbotSaveOurStatue_Init(Object* object, const ObjCreateParams* params)
{
    constexpr uint32_t kAllCounters = 63;
    auto* const self = static_cast<GruntbotSaveOurStatueStrategy*>(object);
    Entity* const entity = self->entity;
    self->approachSound = static_cast<const GruntbotSaveOurStatueParams*>(params)->approachSound;
    self->unk28C = 0;
    Common_util_8227B178(entity->body, kAllCounters);
    if (entity->navigation)
    {
        avatar_util_823975A8(entity->navigation);
        entity->navigation = nullptr;
    }
    return 1;
}

// 0x82485868. Whether it lost its buggy or touches something that isn't of its tag or the buggy's.
static bool entityStrategyGruntbotSaveOurStatue_Slot5_helper(const GruntbotSaveOurStatueStrategy* self)
{
    constexpr uint32_t kRecordSkipped = 4;
    constexpr uint32_t kContactSkipped = 1;
    const Entity* const entity = self->entity;
    if (Flag(entity->body, kActorBodyFlagIsDying))
        return false;
    const Entity* const buggy = entity->buggy;
    if (!buggy)
        return true;
    const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts);
    const auto* const end = InlineArray_End<CollisionContactRecord>(entity->collisionInfo.records);
    for (const auto* it = InlineArray_Begin<CollisionContactRecord>(entity->collisionInfo.records); it < end; ++it, ++contact)
    {
        const auto* const other = static_cast<const Entity*>(contact->otherEntity);
        if ((it->flags & kRecordSkipped) || (contact->flags & kContactSkipped) || !other)
            continue;
        if (other->tag != entity->tag && other->tag != buggy->tag)
            return true;
    }
    return false;
}

// 0x824853A0
static void entityStrategyGruntbotSaveOurStatue_Slot5(Object* object, Entity_AC4* mind, EntityAC8* body, Entity* entity,
                                                      GameWorld* world)
{
    constexpr int32_t kSoundSlot = 4;
    constexpr float kLookTime = 2.0f;
    auto* const self = static_cast<GruntbotSaveOurStatueStrategy*>(object);
    const AvatarBuggy* const buggy = Buggy(entity);
    if (Common_util_822012A8(self->entity) && entityStrategyGruntbotSaveOurStatue_Slot5_helper(self))
    {
        actorStrategy_SetState(self, kActorStrategyDying);
        return;
    }
    bool sounds = false;
    switch (self->currentStrategy)
    {
    case kActorStrategyApproach:
    case kActorStrategyApproachFly:
    case kActorStrategyApproachSwim:
        if (entityStrategyGruntbot_util_8253B530(entity, self))
            actorStrategy_SetState(self, kActorStrategyExplode);
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
        sounds = true;
        break;
    case kActorStrategyAttackDiveBomb:
        if (entity->collisionInfo.contacts.count || (buggy && buggy->hasHitSomething))
            actorStrategy_SetState(self, kActorStrategyExplode);
        break;
    case kActorStrategyAttackFromVehicle:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyAttackDiveBomb);
        if (entityStrategyGruntbot_util_8253B530(entity, self))
            actorStrategy_SetState(self, kActorStrategyExplode);
        sounds = true;
        break;
    case kActorStrategyFar:
    {
        FindTarget(self, mind);
        self->nextAttackDelay -= entity->frameTime;
        bool attacks = false;
        if (self->nextAttackDelay <= 0.0f)
        {
            self->nextAttackDelay += kLookTime;
            attacks = mind->target && self->mayAttack;
        }
        if (attacks)
            actorStrategy_SetState(self, kActorStrategyAttackFromVehicle);
        else if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    }
    default:
        break;
    }

    if (!sounds && self->playsApproachSound)
    {
        Common_util_8239F790(&entity->soundSlots[kSoundSlot].handle, true, 0);
        self->playsApproachSound = 0;
    }
    else if (sounds && !self->playsApproachSound && self->approachSound)
    {
        avatar_PlaySlotSound(entity, kSoundSlot, &self->approachSound, nullptr, nullptr, 0);
        self->playsApproachSound = 1;
    }
    entityStrategyGruntbotNudger_Slot5(object, mind, body, entity, world);
}

// 0x82485790
static void entityStrategyGruntbotSaveOurStatue_HandleMessage_helper(const Entity_AC0* self)
{
    const Entity* owner = self->entity;
    Entity_AC4* const mind = owner->mind;
    if (!owner->elementId)
        owner = owner->ride;
    if (owner)
        JoinElementPath(mind, owner);
}

// 0x824855F0
static void entityStrategyGruntbotSaveOurStatue_HandleMessage(Object* object, void* message)
{
    entityStrategyGruntbotNudger_HandleMessage(object, message);
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgSceneBegin)
        entityStrategyGruntbotSaveOurStatue_HandleMessage_helper(static_cast<Entity_AC0*>(object));
}

// 0x82485640
static void entityStrategyGruntbotSaveOurStatue_Slot7(Object* object, int32_t state, int32_t old)
{
    const Entity* const entity = static_cast<Entity_AC0*>(object)->entity;
    Entity_AC4* const mind = entity->mind;
    if (Approaches(state))
    {
        PlayAction(mind, "circletarget");
        return;
    }
    if (state == kActorStrategyAttackFromVehicle)
    {
        PlayAction(mind, "approachplanesaveourstatue");
        ++entity->body->attackingCount;
        return;
    }
    if (state == kActorStrategyAttackDiveBomb)
    {
        PlayAction(mind, "divebomb");
        if (AvatarBuggy* const buggy = Buggy(entity))
        {
            buggy->countsAnyContact = 1;
            buggy->soundsFullThrottle = 1;
        }
    }
    else if (state == kActorStrategyDying || state == kActorStrategyExplode)
    {
        PlayAction(mind, "explode");
    }
    entityStrategyGruntbotNudger_Slot7(object, state, old);
}

// 0x82485768
static void entityStrategyGruntbotSaveOurStatue_Slot8(Object* object, int32_t old, int32_t state)
{
    AvatarBuggy* const buggy = Buggy(static_cast<Entity_AC0*>(object)->entity);
    if (old == kActorStrategyAttackDiveBomb && buggy)
        buggy->soundsFullThrottle = 0;
    entityStrategyGruntbotNudger_Slot8(object, old, state);
}

// 0x824852A8
const ObjectClass* EntityStrategyGruntbotSaveOurStatue_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotSaveOurStatue_GetSize, entityStrategyGruntbotSaveOurStatue_Init,
         entityStrategySpringBreak_Destroy, entityStrategyGruntbotSaveOurStatue_HandleMessage, nullptr},
        entityStrategyGruntbotSaveOurStatue_Slot5,
        entityStrategyGruntbot_Slot6,
        entityStrategyGruntbotSaveOurStatue_Slot7,
        entityStrategyGruntbotSaveOurStatue_Slot8,
    };
    return &objectClass;
}
