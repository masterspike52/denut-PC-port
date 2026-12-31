#include <algorithm>
#include <cmath>
#include <new>

#include "core/asset_id.h"
#include "core/frame_timer.h"
#include "core/math.h"
#include "game/avatars_misc_util.h"
#include "game/body_actions.h"
#include "game/collision_info.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/entity_strategy_gruntbot.h"
#include "game/gruntbot_constraint.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_messages.h"
#include "game/world_effects.h"
#include "libraries/havok.h"

using namespace entity_strategy;
using actor_state::Flag;

// The gruntbots that hold on to a vehicle, and the one that sucks its target up.
namespace
{
constexpr int32_t kVehicleType = 267;

struct GruntbotRusterStrategy : GruntbotStrategy // 616 bytes on the Xbox
{
    float explodeDelay;     // 0x260, how long after coming off it explodes
    float explodeDelayLeft; // 0x264, what is left of that
};
struct GruntbotRusterParams : GruntbotStrategyParams
{
    float explodeDelay; // 0x38C
};
static_assert(sizeof(GruntbotRusterParams) == 0x390);

struct GruntbotScofferStrategy : GruntbotStrategy // 644 bytes on the Xbox
{
    uint8_t unk260[4];
    float pullTimeLeft;        // 0x264, what is left of pullTime
    float pullTime;            // 0x268, how long its pull takes to grow full
    float pullImpulse;         // 0x26C, the impulse it pulls with then
    float funnelLength;        // 0x270, the length of its funnels
    float funnelRadius;        // 0x274, and their radius
    float mouthHeight;         // 0x278, how far up its mouth is
    float mouthForward;        // 0x27C, and how far in front
    WindFunnelEffect* funnels; // 0x280, its funnels, or null
};
struct GruntbotScofferParams : GruntbotStrategyParams
{
    float pullTime;     // 0x38C
    float pullImpulse;  // 0x390
    float funnelLength; // 0x394
    float funnelRadius; // 0x398
    float mouthHeight;  // 0x39C
    float mouthForward; // 0x3A0
};
static_assert(sizeof(GruntbotScofferParams) == 0x3A4);

struct GruntbotStealerStrategy : GruntbotStrategy // 688 bytes on the Xbox
{
    float tearTime;      // 0x260, how long it holds on before it tears off what it holds
    float stayTime;      // 0x264, how long it then stays, once it has
    float tearTimeLeft;  // 0x268, what is left of tearTime
    float stayTimeLeft;  // 0x26C, and of stayTime
    float emptyTimeLeft; // 0x270, how long it stays without holding anything
    float partingSpeed;  // 0x274, the speed the two part with
    Vec4 partingImpulse; // 0x280, its impulse then
    int32_t hasParted;   // 0x290, set once they have
    VehicleBlock* heldBlock; // 0x294, the block it holds
    AssetId tearSound; // 0x298, the sound of tearing it off
    AssetId holdCue;   // 0x29C, the cue while it holds on
    AudioEmitterHandle holdSound; // 0x2A0, that
};
struct GruntbotStealerParams : GruntbotStrategyParams
{
    float tearTime;   // 0x38C
    uint8_t unk390[0x10];
    float stayTime;     // 0x3A0
    float partingSpeed; // 0x3A4
    AssetId holdCue;    // 0x3A8
    AssetId tearSound;  // 0x3AC
};
static_assert(sizeof(GruntbotStealerParams) == 0x3B0);

struct GruntbotSwallowerStrategy : GruntbotStrategy // 612 bytes on the Xbox
{
    uint8_t unk260[4];
};

struct GruntbotWeightModifierStrategy : GruntbotStrategy // 660 bytes on the Xbox
{
    float startWeightScale;  // 0x260, how many times its weight is added at the start of a swing
    float middleWeightScale; // 0x264, and half way through
    float swingTime;         // 0x268, how long a swing takes
    float holdTime;          // 0x26C, how long it holds on
    float holdTimeLeft;      // 0x270, what is left of that
    float airborneHoldTime;  // 0x274, how long it does with its vehicle's vehicleState bit 3 clear
    float airborneTimeLeft;  // 0x278, what is left of that
    int32_t addsWeight;      // 0x27C, set when startWeightScale is 0 or more
    int32_t liftsVehicle;    // 0x280, and when it's below
    float liftStartHeight;   // 0x284, how high it was when it took hold, or that bit was last set
    float liftHeight;        // 0x288, how far it rises from there before it lets go
    float initialLinearDamping;            // 0x28C, its body's at the start
    AssetId holdCue;         // 0x290, the cue as it takes hold and lets go
};
struct GruntbotWeightModifierParams : GruntbotStrategyParams
{
    struct Kind // by its body's sizeKind
    {
        float startWeightScale;  // 0x00
        float middleWeightScale; // 0x04
        float swingTime;         // 0x08
        float holdTime;          // 0x0C
        float airborneHoldTime;  // 0x10
        float liftHeight;        // 0x14
    };
    Kind kinds[5];   // 0x38C
    AssetId holdCue; // 0x404
};
static_assert(sizeof(GruntbotWeightModifierParams) == 0x408);

GruntbotScofferStrategy* Scoffer(Object* object)
{
    return static_cast<GruntbotScofferStrategy*>(object);
}
GruntbotStealerStrategy* Stealer(Object* object)
{
    return static_cast<GruntbotStealerStrategy*>(object);
}
GruntbotWeightModifierStrategy* WeightModifier(Object* object)
{
    return static_cast<GruntbotWeightModifierStrategy*>(object);
}

// Has the scoffer's funnels fade out.
void EndFunnels(GruntbotScofferStrategy* self)
{
    if (!self->funnels)
        return;
    self->funnels->stopMode = 1;
    self->funnels = nullptr;
}

uint32_t BlockCount(Entity* vehicle)
{
    if (vehicle->blockGrid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
    return vehicle->blockGrid.blockCount;
}

// One holder fewer for the weight action.
void ReleaseWeight(ActorRigidMover* held)
{
    if (held->actionHoldCount)
        --held->actionHoldCount;
}
} // namespace

// 0x82485028
static void entityStrategyGruntbotRuster_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotRusterStrategy);
    sizes->paramsSize = sizeof(GruntbotRusterParams);
}

// 0x824850D0
static int32_t entityStrategyGruntbotRuster_Init(Object* object, const ObjCreateParams* params)
{
    static_cast<GruntbotRusterStrategy*>(object)->explodeDelay = static_cast<const GruntbotRusterParams*>(params)->explodeDelay;
    return 1;
}

// 0x824850E8
static void entityStrategyGruntbotRuster_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                               GameWorld* world)
{
    auto* const self = static_cast<GruntbotRusterStrategy*>(object);
    if (self->currentStrategy == kActorStrategyDetachedFromVehicle)
    {
        CountDown(&self->explodeDelayLeft, body->entity->frameTime);
        if (self->explodeDelayLeft <= 0.0f)
            actorStrategy_SetState(self, kActorStrategyExplode);
    }
    entityStrategyGruntbot_Step(object, mind, body, entity, world);
}

// 0x82485180
static void entityStrategyGruntbotRuster_HandleMessage(Object* object, void* message)
{
    entityStrategyGruntbot_HandleMessage(object, message);
    if (static_cast<const WorldMessage*>(message)->type == kMsgBanjoAvatarRustBallShouldExplode)
        actorStrategy_SetState(static_cast<ActorStrategy*>(object), kActorStrategyDetachedFromVehicle);
}

// 0x824851D0
static void entityStrategyGruntbotRuster_OnEnter(Object* object, int32_t state, int32_t old)
{
    auto* const self = static_cast<GruntbotRusterStrategy*>(object);
    ActorMind* const mind = self->entity->mind;
    const ActorBody* const body = self->entity->body;
    if (state == kActorStrategyExplode)
    {
        PlayAction(mind, "explode");
        return;
    }
    if (state == kActorStrategyDetachedFromVehicle)
    {
        PlayAction(mind, "wait");
        if (Flag(body, kActorBodyFlagIsAttachedToAttachAvatar))
            body->mover->constraint.isDone = 1;
        self->explodeDelayLeft = self->explodeDelay;
    }
    entityStrategyGruntbot_OnEnter(object, state, old);
}

// 0x82485040
const ObjectClass* EntityStrategyGruntbotRuster_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotRuster_GetSize, entityStrategyGruntbotRuster_Init, ObjectClass_DoNothing,
         entityStrategyGruntbotRuster_HandleMessage, nullptr},
        entityStrategyGruntbotRuster_Step,
        entityStrategyGruntbot_LateStep,
        entityStrategyGruntbotRuster_OnEnter,
        entityStrategyGruntbot_OnLeave,
    };
    return &objectClass;
}

// 0x82485910
static void entityStrategyGruntbotScoffer_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotScofferStrategy);
    sizes->paramsSize = sizeof(GruntbotScofferParams);
}

// 0x824859B8
static int32_t entityStrategyGruntbotScoffer_Init(Object* object, const ObjCreateParams* params)
{
    GruntbotScofferStrategy* const self = Scoffer(object);
    const auto* const own = static_cast<const GruntbotScofferParams*>(params);
    self->pullTime = own->pullTime;
    self->pullImpulse = own->pullImpulse;
    self->funnelRadius = own->funnelRadius;
    self->funnelLength = own->funnelLength;
    self->mouthForward = own->mouthForward;
    self->mouthHeight = own->mouthHeight;
    self->funnels = nullptr;
    return 1;
}

// 0x82485A00
static void entityStrategyGruntbotScoffer_Destroy(Object* object)
{
    EndFunnels(Scoffer(object));
}

// 0x82486190. Where its mouth is.
static Vec4 entityStrategyGruntbotScoffer_GetMouthPosition(const GruntbotScofferStrategy* self)
{
    const Entity* const entity = self->entity;
    const float scale = 1.0f / (entity->modelScale * entity->scaleZ);
    Vec4 up;
    Entity_GetUpAxis(entity, &up);
    return AddScaled(AddScaled(entity->position, up, self->mouthHeight), entity->transform.r[2], scale * self->mouthForward);
}

// 0x824860B8. Starts its funnels, from its mouth to its target.
static void entityStrategyGruntbotScoffer_StartFunnels(GruntbotScofferStrategy* self)
{
    constexpr float kEndRadiusScale = 10.0f;
    const Entity* const entity = self->entity;
    const Vec4 mouth = entityStrategyGruntbotScoffer_GetMouthPosition(self);
    const Vec4 way = Vec3_Normalize(Sub(entity->mind->target->shape.base, mouth));
    self->funnels = new WindFunnelEffect(entity->world, &mouth, &way, self->funnelLength, self->funnelRadius,
                                     self->funnelRadius * kEndRadiusScale);
}

// 0x82485A20
static void entityStrategyGruntbotScoffer_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                                GameWorld* world)
{
    GruntbotScofferStrategy* const self = Scoffer(object);
    if (self->currentStrategy != kActorStrategyAttack)
    {
        if (self->currentStrategy == kActorStrategyEat && !HasGoals(mind) && Flag(body, kActorBodyFlagIsStanding))
            actorStrategy_SetState(self, kActorStrategyFar);
        entityStrategyGruntbot_Step(object, mind, body, entity, world);
        return;
    }
    const bool sucks = Flag(body, kActorBodyFlagIsSucking);
    if (sucks)
    {
        if (self->funnels)
        {
            const Vec4 mouth = entityStrategyGruntbotScoffer_GetMouthPosition(self);
            float angles[3];
            Entity_GetWorldAngles(self->entity, angles);
            self->funnels->center = mouth;
            self->funnels->axis = Vector3_MoveAlongYaw(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, angles[1], 1.0f);
        }
        else
        {
            entityStrategyGruntbotScoffer_StartFunnels(self);
        }
    }
    const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    if (target && sucks)
    {
        // Lets a target go that got behind it.
        Vec4 way = Sub(target->shape.base, entity->position);
        way.y = 0.0f;
        const float scale = 1.0f / (entity->modelScale * entity->scaleZ);
        if (Dot3(way, entity->transform.r[2]) * scale < 0.0f)
            actorMind_SetTarget(entity->mind, nullptr, 0);
    }
    if (!entity->mind || !entity->mind->target)
    {
        actorMind_ClearGoals(mind, nullptr);
        actorStrategy_SetState(self, kActorStrategyFar);
    }
    if (!HasGoals(mind))
    {
        if (Flag(body, kActorBodyFlagIsInKnockDown))
        {
            actorMind_SetTarget(mind, nullptr, 0);
            actorStrategy_SetState(self, kActorStrategyFar);
        }
        if (Flag(body, kActorBodyFlagIsStanding))
            actorStrategy_SetState(self, kActorStrategySuck);
    }
}

// 0x82485E80. Pulls its target to its mouth, harder the longer it has.
static void entityStrategyGruntbotScoffer_PullTarget(GruntbotScofferStrategy* self)
{
    const ActorMind* const mind = self->entity->mind;
    Entity* const held = mind->target->entity;
    void* const body = held->rigidBody;
    if (!body)
        return;
    const Vec4 way = Vec3_Normalize(Sub(entityStrategyGruntbotScoffer_GetMouthPosition(self), held->position));
    CountDown(&self->pullTimeLeft, held->frameTime);
    const Vec4& gravity = held->world->gravity;
    const Vec4 lift{-gravity.x, -gravity.y, -gravity.z, -gravity.w};
    HavokRigidBody_ApplyForceAtPoint(body, &held->position, &lift, held->frameTime);
    const Vec4 none{0.0f, 0.0f, 0.0f, 0.0f};
    const float strength = (1.0f - self->pullTimeLeft / self->pullTime) * self->pullImpulse;
    const Vec4 impulse = AddScaled(none, way, strength * (held->frameTime * kXboxFrameRate));
    hkpRigidBody_applyLinearImpulse(body, &impulse);
}

// 0x82485FB8. Whether its mouth reaches its target.
static bool entityStrategyGruntbotScoffer_IsTargetAtMouth(const GruntbotScofferStrategy* self)
{
    const Entity* const entity = self->entity;
    const TargetBox* const target = entity->mind->target;
    const Vec4 mouth = entityStrategyGruntbotScoffer_GetMouthPosition(self);
    return DistanceXZ(mouth, target->shape.base) < gruntbot::Reach(target->entity) + gruntbot::Reach(entity);
}

// 0x82485CD0
static void entityStrategyGruntbotScoffer_LateStep(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                                GameWorld* world)
{
    GruntbotScofferStrategy* const self = Scoffer(object);
    const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    if (self->currentStrategy == kActorStrategyAttack && target)
    {
        if (target->entity->isHeld)
        {
            DropTarget(mind);
            actorStrategy_SetState(self, kActorStrategyFar);
        }
        else
        {
            if (Flag(body, kActorBodyFlagIsSucking))
                entityStrategyGruntbotScoffer_PullTarget(self);
            if (entityStrategyGruntbotScoffer_IsTargetAtMouth(self))
                actorStrategy_SetState(self, kActorStrategyEat);
        }
    }
    entityStrategyGruntbot_LateStep(object, mind, body, entity, world);
}

// 0x82485DA8
static void entityStrategyGruntbotScoffer_HandleMessage(Object* object, void* message)
{
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgActorMindTargetLost &&
        Flag(static_cast<ActorStrategy*>(object)->entity->body, kActorBodyFlagIsChewing))
        return;
    entityStrategyGruntbot_HandleMessage(object, message);
}

// 0x82485DD8
static void entityStrategyGruntbotScoffer_OnEnter(Object* object, int32_t state, int32_t old)
{
    GruntbotScofferStrategy* const self = Scoffer(object);
    ActorMind* const mind = self->entity->mind;
    if (state == kActorStrategyAttack)
    {
        self->pullTimeLeft = self->pullTime;
        PlayAction(mind, "attack");
    }
    else if (state == kActorStrategyEat)
    {
        PlayAction(mind, "eat");
    }
    else
    {
        entityStrategyGruntbot_OnEnter(object, state, old);
    }
}

// 0x82485E50
static void entityStrategyGruntbotScoffer_OnLeave(Object* object, int32_t old, int32_t state)
{
    if (old == kActorStrategyAttack)
        EndFunnels(Scoffer(object));
    else
        entityStrategyGruntbot_OnLeave(object, old, state);
}

// 0x82485928
const ObjectClass* EntityStrategyGruntbotScoffer_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotScoffer_GetSize, entityStrategyGruntbotScoffer_Init,
         entityStrategyGruntbotScoffer_Destroy, entityStrategyGruntbotScoffer_HandleMessage, nullptr},
        entityStrategyGruntbotScoffer_Step,
        entityStrategyGruntbotScoffer_LateStep,
        entityStrategyGruntbotScoffer_OnEnter,
        entityStrategyGruntbotScoffer_OnLeave,
    };
    return &objectClass;
}

// 0x82486280
static void entityStrategyGruntbotStealer_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotStealerStrategy);
    sizes->paramsSize = sizeof(GruntbotStealerParams);
}

// 0x82486328
static int32_t entityStrategyGruntbotStealer_Init(Object* object, const ObjCreateParams* params)
{
    GruntbotStealerStrategy* const self = Stealer(object);
    const auto* const own = static_cast<const GruntbotStealerParams*>(params);
    self->heldBlock = nullptr;
    self->tearTimeLeft = 0.0f;
    self->tearTime = own->tearTime;
    self->emptyTimeLeft = 2.0f;
    self->stayTime = own->stayTime;
    self->stayTimeLeft = own->stayTime;
    self->partingSpeed = own->partingSpeed;
    self->holdCue = own->holdCue;
    self->tearSound = own->tearSound;
    return 1;
}

// 0x82486838. Throws itself and what it holds apart. Both go the same way, as on the Xbox.
static void entityStrategyGruntbotStealer_ThrowApart(GruntbotStealerStrategy* self, const Entity* held)
{
    constexpr uint32_t kLayerMask = 0x3F;
    constexpr uint8_t kMotionKeyframed = 6;
    constexpr uint8_t kMotionFixed = 7;
    const Entity* const entity = self->entity;
    Vec4 way = Sub(entity->position, held->position);
    way.y = 0.0f;
    way = Vec3_Normalize(way);
    way.y = 1.0f;
    way = Vec3_Normalize(way);
    self->partingImpulse = way;

    const auto impulseFor = [self, &way](void* body) {
        const Vec4 none{0.0f, 0.0f, 0.0f, 0.0f};
        return AddScaled(none, way, self->partingSpeed * hkpRigidBody_getMass(HavokEntity_Motion(body)));
    };
    if (void* const body = held->rigidBody)
    {
        const uint8_t motion = HavokEntity_MotionType(body);
        const uint32_t layer = HavokEntity_FilterInfo(body) & kLayerMask;
        if (motion != kMotionFixed && motion != kMotionKeyframed && layer != 7 && layer != 8)
        {
            const Vec4 impulse = impulseFor(body);
            hkpRigidBody_applyLinearImpulse(body, &impulse);
        }
    }
    self->partingImpulse = impulseFor(entity->rigidBody);
    hkpRigidBody_applyLinearImpulse(entity->rigidBody, &self->partingImpulse);
    self->hasParted = 1;
}

// The holding part of 82486388: true once it's done with what it holds.
static bool HoldOn(GruntbotStealerStrategy* self, ActorBody* body, Entity* entity)
{
    constexpr int32_t kTearSlot = 1;
    ActorRigidMover* const held = body->mover;
    Entity* const other = held->followedEntity;
    if (!other)
    {
        CountDown(&self->emptyTimeLeft, entity->frameTime);
        return self->emptyTimeLeft <= 0.0f;
    }
    if (!held->constraint.constraint)
        return false;
    const bool isVehicle = other->type == kVehicleType;
    bool lastBlock = false;
    if (isVehicle)
    {
        self->heldBlock = held->constraint.targetBlock;
        lastBlock = BlockCount(self->heldBlock->vehicle) == 1;
    }
    if (self->tearTimeLeft <= 0.0f || lastBlock)
    {
        CountDown(&self->stayTimeLeft, entity->frameTime);
        if (!self->hasParted)
            entityStrategyGruntbotStealer_ThrowApart(self, other);
        return self->stayTimeLeft <= 0.0f;
    }

    CountDown(&self->tearTimeLeft, entity->frameTime);
    if (self->tearTimeLeft > 0.0f)
        return false;
    if (isVehicle)
    {
        Entity* const vehicle = self->heldBlock->vehicle;
        if (BlockCount(vehicle) > 1)
        {
            uint32_t origin;
            uint32_t offset;
            Vehicle_SplitOffBlock(vehicle, self->heldBlock, &origin, &offset, 0, true, true, nullptr);
            vehicle->groupsAreStale = 1;
            if (self->tearSound)
                avatar_PlaySlotSound(entity, kTearSlot, &self->tearSound, nullptr, nullptr, 0);
            self->stayTimeLeft = self->stayTime;
        }
    }
    else
    {
        const Vec4 point = held->followPoint;
        const Vec4 way = Sub(GruntbotConstraint_GetWorldPoint(&held->constraint), held->constraint.heldEntity->position);
        const int32_t contact = Entity_GetDamageRow(body->entity, nullptr, nullptr, nullptr);
        Entity_RecordContactAtShapeKey(other, other->rigidBody, entity, entity->rigidBody, &point, &way, &way, -1, contact, 0, nullptr);
    }
    return false;
}

// 0x82486388
static void entityStrategyGruntbotStealer_LateStep(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                                GameWorld* world)
{
    GruntbotStealerStrategy* const self = Stealer(object);
    const bool attached = self->currentStrategy == kActorStrategyAttackAttachedToVehicle &&
                          Flag(body, kActorBodyFlagIsAttachedToAttachAvatar);
    if (self->currentStrategy == kActorStrategyDetachedFromVehicle || (attached && HoldOn(self, body, entity)))
    {
        actorMind_ClearGoals(mind, nullptr);
        actorStrategy_SetState(self, kActorStrategyFar);
    }
    entityStrategyGruntbot_LateStep(object, mind, body, entity, world);
}

// 0x824866B0
static void entityStrategyGruntbotStealer_HandleMessage(Object* object, void* message)
{
    GruntbotStealerStrategy* const self = Stealer(object);
    entityStrategyGruntbot_HandleMessage(object, message);
    if (static_cast<const WorldMessage*>(message)->type == kObjMsgSceneAvatarRemoved && self->heldBlock &&
        static_cast<const WorldMessageAvatarInserted*>(message)->object == self->heldBlock->vehicle)
        self->heldBlock = nullptr;
}

// 0x82486718
static void entityStrategyGruntbotStealer_OnEnter(Object* object, int32_t state, int32_t old)
{
    constexpr int32_t kSoundIndex = 4;
    GruntbotStealerStrategy* const self = Stealer(object);
    Entity* const entity = self->entity;
    if (state == kActorStrategyAttackAttachedToVehicle)
    {
        ++entity->body->attackingCount;
        self->tearTimeLeft = self->tearTime;
        self->hasParted = 0;
        if (self->holdCue)
            AudioEmitter_PlayCue(&entity->world->audioWorkspace, &self->holdSound, &self->holdCue, entity, kSoundIndex, nullptr,
                                 nullptr, 1.0f);
    }
    entityStrategyGruntbot_OnEnter(object, state, old);
}

// 0x824867C0
static void entityStrategyGruntbotStealer_OnLeave(Object* object, int32_t old, int32_t state)
{
    GruntbotStealerStrategy* const self = Stealer(object);
    if (old == kActorStrategyAttackAttachedToVehicle)
    {
        --self->entity->body->attackingCount;
        if (AudioEmitter_IsPlaying(&self->holdSound))
            AudioEmitter_Release(&self->holdSound, true, 0);
    }
    entityStrategyGruntbot_OnLeave(object, old, state);
}

// 0x82486298
const ObjectClass* EntityStrategyGruntbotStealer_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotStealer_GetSize, entityStrategyGruntbotStealer_Init, ObjectClass_DoNothing,
         entityStrategyGruntbotStealer_HandleMessage, nullptr},
        entityStrategyGruntbot_Step,
        entityStrategyGruntbotStealer_LateStep,
        entityStrategyGruntbotStealer_OnEnter,
        entityStrategyGruntbotStealer_OnLeave,
    };
    return &objectClass;
}

// 0x82486A30
static void entityStrategyGruntbotSwallower_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotSwallowerStrategy);
    sizes->paramsSize = sizeof(GruntbotStrategyParams);
}

// 0x82486A48
const ObjectClass* EntityStrategyGruntbotSwallower_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotSwallower_GetSize, ObjectClass_ReturnOne, ObjectClass_DoNothing,
         entityStrategyGruntbot_HandleMessage, nullptr},
        entityStrategyGruntbot_Step,
        entityStrategyGruntbot_LateStep,
        entityStrategyGruntbot_OnEnter,
        entityStrategyGruntbot_OnLeave,
    };
    return &objectClass;
}

// 0x82486AE0
static void entityStrategyGruntbotWeightModifier_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GruntbotWeightModifierStrategy);
    sizes->paramsSize = sizeof(GruntbotWeightModifierParams);
}

// 0x82486B88. As in the base's init, a body without a kind takes the first.
static int32_t entityStrategyGruntbotWeightModifier_Init(Object* object, const ObjCreateParams* params)
{
    GruntbotWeightModifierStrategy* const self = WeightModifier(object);
    const auto* const own = static_cast<const GruntbotWeightModifierParams*>(params);
    const GruntbotWeightModifierParams::Kind& kind =
        own->kinds[std::max(actorBody_GetSizeIndex(self->entity->body), 0)];
    self->holdTime = kind.holdTime;
    self->airborneHoldTime = kind.airborneHoldTime;
    self->middleWeightScale = kind.middleWeightScale;
    self->startWeightScale = kind.startWeightScale;
    self->swingTime = kind.swingTime;
    if (kind.startWeightScale >= 0.0f)
    {
        self->addsWeight = 1;
        self->liftsVehicle = 0;
    }
    else
    {
        self->liftsVehicle = 1;
        self->addsWeight = 0;
        self->liftHeight = kind.liftHeight;
        self->liftStartHeight = 0.0f;
    }
    self->holdCue = own->holdCue;
    return 1;
}

// 0x82487010. Lets go of its vehicle.
static void entityStrategyGruntbotWeightModifier_LetGo(GruntbotWeightModifierStrategy* self)
{
    const Entity* const entity = self->entity;
    ActorMind* const mind = entity->mind;
    ReleaseWeight(entity->body->mover);
    if (self->holdCue)
        World_PlayCue(entity->world, &self->holdCue, &entity->position, nullptr, 1.0f);
    actorMind_ClearGoals(mind, nullptr);
    actorStrategy_SetState(self, kActorStrategyFar);
}

// 0x824870C0. Has it let go in time once its vehicle's vehicleState bit 3 is clear, or it rose far enough.
static void entityStrategyGruntbotWeightModifier_UpdateLift(GruntbotWeightModifierStrategy* self,
                                                                       const Entity* vehicle)
{
    constexpr uint32_t kVehicleWheelsOnGround = 8;
    const Entity* const entity = self->entity;
    const float height = entity->position.y;
    if (vehicle->vehicleState & kVehicleWheelsOnGround)
    {
        self->airborneTimeLeft = self->airborneHoldTime;
        self->liftStartHeight = height;
        CountDown(&self->holdTimeLeft, entity->frameTime);
        if (self->holdTimeLeft <= 0.0f)
            entityStrategyGruntbotWeightModifier_LetGo(self);
        return;
    }
    CountDown(&self->airborneTimeLeft, vehicle->frameTime);
    if (self->airborneTimeLeft <= 0.0f || height > self->liftHeight + self->liftStartHeight)
        entityStrategyGruntbotWeightModifier_LetGo(self);
}

// 0x82486EB0
static void entityStrategyGruntbotWeightModifier_UpdateHold(GruntbotWeightModifierStrategy* self)
{
    const Entity* const entity = self->entity;
    ActorRigidMover* const held = entity->body->mover;
    Entity* const vehicle = held->followedEntity;
    if (!vehicle)
        return;
    if (!held->action)
    {
        held->action = avatars_misc::NewAction<GravityModifierAction>(entity->rigidBody, self->startWeightScale, self->middleWeightScale, self->swingTime);
        held->actionHoldCount = 0;
    }
    if (vehicle->type != kVehicleType)
        return;
    if (vehicle->editorCount > 0 || vehicle->isPickedUp)
    {
        ReleaseWeight(held);
        return;
    }
    if (!held->actionHoldCount)
        held->actionHoldCount = 1;
    if (self->addsWeight)
    {
        CountDown(&self->holdTimeLeft, entity->frameTime);
        if (self->holdTimeLeft <= 0.0f)
            entityStrategyGruntbotWeightModifier_LetGo(self);
    }
    if (self->liftsVehicle)
        entityStrategyGruntbotWeightModifier_UpdateLift(self, vehicle);
}

// 0x82486C38
static void entityStrategyGruntbotWeightModifier_LateStep(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                                       GameWorld* world)
{
    constexpr float kHeldLinearDamping = 3.0f;
    GruntbotWeightModifierStrategy* const self = WeightModifier(object);
    if (self->liftsVehicle)
    {
        void* const rigid = entity->rigidBody;
        const float value =
            self->currentStrategy == kActorStrategyAttackAttachedToVehicle ? kHeldLinearDamping : self->initialLinearDamping;
        HavokRigidBody_SetDamping(rigid, value, HavokRigidBody_AngularDamping(rigid));
    }
    if (self->currentStrategy == kActorStrategyAttackAttachedToVehicle)
    {
        if (Flag(body, kActorBodyFlagIsAttachedToAttachAvatar))
            entityStrategyGruntbotWeightModifier_UpdateHold(self);
    }
    else
    {
        if (body->mover->action)
            ReleaseWeight(body->mover);
        if (self->currentStrategy == kActorStrategyDetachedFromVehicle && !Flag(body, kActorBodyFlagIsAttackingAttachAvatar))
            entityStrategyGruntbotWeightModifier_LetGo(self);
    }
    entityStrategyGruntbot_LateStep(object, mind, body, entity, world);
}

// 0x82486D50
static void entityStrategyGruntbotWeightModifier_HandleMessage(Object* object, void* message)
{
    constexpr int32_t kFirstKind = 72; // Object::tag of the gruntbots that count
    constexpr int32_t kLastKind = 76;
    constexpr uint32_t kVehicleWheelsOnGround = 8;
    GruntbotWeightModifierStrategy* const self = WeightModifier(object);
    entityStrategyGruntbot_HandleMessage(object, message);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgAvatarSceneInsertHavok)
    {
        self->initialLinearDamping = HavokRigidBody_LinearDamping(self->entity->rigidBody);
    }
    else if (type == kVehicleMsgGruntbotAdded && self->liftsVehicle)
    {
        const auto* const added = static_cast<const VehicleMessageGruntbot*>(message);
        const int32_t kind = added->gruntbot->tag;
        if (kind >= kFirstKind && kind <= kLastKind && (added->vehicle->vehicleState & kVehicleWheelsOnGround))
            self->holdTimeLeft = self->holdTime;
    }
}

// 0x82486DF0
static void entityStrategyGruntbotWeightModifier_OnEnter(Object* object, int32_t state, int32_t old)
{
    GruntbotWeightModifierStrategy* const self = WeightModifier(object);
    const Entity* const entity = self->entity;
    if (state == kActorStrategyAttackAttachToVehicle)
    {
        self->holdTimeLeft = self->holdTime;
        self->airborneTimeLeft = self->airborneHoldTime;
        if (self->holdCue)
            World_PlayCue(entity->world, &self->holdCue, &entity->position, nullptr, 1.0f);
    }
    else if (state == kActorStrategyAttackAttachedToVehicle)
    {
        self->liftStartHeight = entity->body->mover->followedEntity->position.y;
    }
    entityStrategyGruntbot_OnEnter(object, state, old);
}

// 0x82486AF8
const ObjectClass* EntityStrategyGruntbotWeightModifier_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGruntbotWeightModifier_GetSize, entityStrategyGruntbotWeightModifier_Init, ObjectClass_DoNothing,
         entityStrategyGruntbotWeightModifier_HandleMessage, nullptr},
        entityStrategyGruntbot_Step,
        entityStrategyGruntbotWeightModifier_LateStep,
        entityStrategyGruntbotWeightModifier_OnEnter,
        entityStrategyGruntbot_OnLeave,
    };
    return &objectClass;
}
