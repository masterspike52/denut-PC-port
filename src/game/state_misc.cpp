#include "game/state_misc.h"

#include <algorithm>
#include <cmath>

#include "core/caff.h"
#include "core/memory.h"
#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/actuator.h"
#include "game/avatar_callouts.h"
#include "game/avatar_projectile.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_script.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"

using namespace actor_state;

namespace
{
constexpr int32_t kStateEat = 46;
constexpr int32_t kStateReorient = 98;
constexpr uint32_t kAllCounters = 63;
constexpr int32_t kCalloutExplode = 77; // avatarCalloutId_Explode

struct EntityStateCoast : ActorState
{
    float drag;               // 0x60, its drag
    float startDrag;              // 0x64, that at the speed it started with
    float easeTimeLeft;       // 0x68, how long it takes yet to fall as fast as it's to
    float easeDuration;       // 0x6C, of this
    float easeTime;           // 0x70
    float downForce;          // 0x74, how hard it's pulled down
    float airForceScale;      // 0x78, scales that off the floor
    float restSpeed;          // 0x7C, slower than this counts as at rest
    float restTimeLeft;       // 0x80, how long it can be at rest for before it rights itself
    int32_t hasImpulse;       // 0x84, set, impulse is still to push it
    Vec4 impulse;             // 0x90, an impulse
    int32_t impulseWaitSteps; // 0xA0, the steps it has waited for that
    float unkA8;              // 0xA8
    float unkAC;              // 0xAC
    int32_t unkB0;            // 0xB0, a state
    int32_t moveState;        // 0xB4, the state it moves off with
};
struct EntityStateCoastParams : ActorStateParams
{
    float drag;          // 0xA8
    float easeTime;      // 0xAC
    float downForce;     // 0xB0
    float airForceScale; // 0xB4
    float restSpeed;     // 0xB8
    float restTime;      // 0xBC
    float unkC0;
    char unkC4[0x40];
    char moveState[0x40]; // 0x104
};
static_assert(sizeof(EntityStateCoastParams) == 0x144);

struct EntityStateDialog : ActorState
{
    int32_t activeFlag;      // 0x60, a flag it sets
    int32_t tiltsWithGround; // 0x64, set, it tilts with the ground
};
struct EntityStateDialogParams : ActorStateParams
{
    char activeFlag[0x40];   // 0xA8
    int32_t tiltsWithGround; // 0xE8
};
static_assert(sizeof(EntityStateDialogParams) == 0xEC);

struct EntityStateDie : ActorState
{
    int32_t phase;  // 0x60, 1 once its animation is over
    float stayTime; // 0x64, how long it stays after that
    uint8_t unk68;  // 0x68
};
struct EntityStateDieParams : ActorStateParams
{
    int32_t removesGridBox; // 0xA8, set, its grid box goes
    float stayTime;         // 0xAC
    uint8_t unkB0[4];
};
static_assert(sizeof(EntityStateDieParams) == 0xB4);

struct EntityStateDisableGadgets : ActorState
{
    float waitTime;     // 0x60, how long before its projectile goes
    float waitTimeLeft; // 0x64, how long is left of that
    int32_t afterState; // 0x68, the state after it
    AvatarProjectile* projectile; // 0x6C, the projectile
    uint32_t phase;          // 0x70, 0 waiting, 1 once it's gone, 2 done
    WispTrailEffect* trail; // 0x74, the trail it shows as it waits
};
struct EntityStateDisableGadgetsParams : ActorStateParams
{
    char afterState[0x40]; // 0xA8
    struct
    {
        float waitTime;     // 0x00
        AssetId projectile; // 0x04, the projectile
    } kinds[5]; // 0xE8, by the body's sizeKind
    AssetId trailTexture; // 0x110, the trail's texture
};
static_assert(sizeof(EntityStateDisableGadgetsParams) == 0x114);

struct ProjectileParams : AvatarParams
{
    uint8_t unk1C0[0x80];
    uint32_t source; // 0x240, the entity it comes from, as a 32-bit address
};
static_assert(sizeof(ProjectileParams) == 0x244);

struct EntityStateEat : ActorState
{
    Entity* food;        // 0x60, what it eats
    float eatTime;       // 0x64, how long that takes
    float eatTimeLeft;   // 0x68, how long is left
    Vec4 foodPosition;   // 0x70, where it was
    Vec4 foodScale;      // 0x80, and its scale
    int32_t bodyRemoved; // 0x90, set once it has a body no more
};

struct ActorDiedMessage : WorldMessage
{
    Entity* entity;   // 0x04, who died
    Entity* attacker; // 0x08, and by whom
};

void ClearForce(Entity* entity)
{
    if (entity->shiftsCenterOfMass)
    {
        entity->shiftsCenterOfMass = 0;
        entity->takesCenterOfMass = 1;
    }
}

void ClearSync(Entity* entity)
{
    entity->hasNewTarget = 0;
    entity->stopsActuator = 1;
    entity->holdsTarget = 0;
}

void EndTrail(EntityStateDisableGadgets* self)
{
    if (!self->trail)
        return;
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgEffectKill);
    self->trail->HandleMessage(&message);
    self->trail = nullptr;
}
} // namespace

// 0x823A31B8
void Entity_SendDied(Entity* entity)
{
    actorBody_SendDying(entity->body);
    ActorDiedMessage died;
    WorldMessage_Init(&died, kMsgSceneActorDied);
    died.entity = entity;
    died.attacker = entity->body->blamedEntity;
    ScriptEvents_Add(&entity->world->scriptEvents, &died, nullptr, 0.0f, 0.0f);
    StateEntityMessage message;
    WorldMessage_Init(&message, kMsgActorDieDeleteNotification);
    message.entity = died.attacker;
    Send(entity, &message);
}

// 0x823A3140
void Entity_Die(Entity* entity)
{
    Entity_SendDied(entity);
    const ActorHitReactions* const kind = entity->body->hitReactions;
    if (!(kind && kind->staysWhenDead) && !Entity_IsLocalHumanPlayer(entity))
        Entity_RemoveWithChildren(entity, 0);
}

// 0x82455998. The Xbox gives its own 192 bytes.
void entityStateCoast_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateCoast);
    sizes->paramsSize = sizeof(EntityStateCoastParams);
}

// 0x824559B0
int32_t entityStateCoast_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateCoast*>(object);
    const auto* const own = static_cast<const EntityStateCoastParams*>(params);
    ActorBody* const body = self->body;
    if (body->physicsKind != 1)
        return 0;
    self->drag = own->drag;
    self->airForceScale = own->airForceScale;
    self->easeTime = own->easeTime;
    self->downForce = own->downForce;
    self->restTimeLeft = own->restTime;
    self->hasImpulse = 0;
    self->restSpeed = own->restSpeed;
    self->impulseWaitSteps = 0;
    self->unkAC = own->unkC0;
    self->unkA8 = own->unkC0;
    self->unkB0 = StateByName(own->unkC4);
    self->moveState = StateByName(own->moveState);
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    self->easeDuration = self->easeTime;
    self->easeTimeLeft = self->easeTime;
    self->startDrag = self->drag * Length3(body->entity->velocity);
    return 1;
}

// 0x82455AF8
void entityStateCoast_Destroy(Object* object)
{
    Entity* const entity = static_cast<EntityStateCoast*>(object)->body->entity;
    ClearForce(entity);
    ClearSync(entity);
}

// 0x82455B30
void entityStateCoast_LateStep(Object* object, ActorBody* body, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateCoast*>(object);
    void* const havok = entity->rigidBody;
    const Vec4 velocity = HavokRigidBody_LinearVelocity(havok);
    const float speedSq = velocity.x * velocity.x + velocity.y * velocity.y + velocity.z * velocity.z;
    if (self->hasImpulse)
    {
        if (++self->impulseWaitSteps > 2)
        {
            ClearSync(entity);
            const Vec4 impulse = self->impulse;
            hkpRigidBody_applyLinearImpulse(havok, &impulse);
            self->hasImpulse = 0;
        }
        if (self->hasImpulse)
            return;
    }

    float stick[2];
    Entity_GetStick(entity, entity->pad, stick, 0);
    if (self->moveState && std::sqrt(stick[1] * stick[1] + stick[0] * stick[0]) >= 0.1f)
    {
        self->nextState = self->moveState;
        return;
    }
    if (speedSq <= self->restSpeed * self->restSpeed)
    {
        self->restTimeLeft -= entity->frameTime;
        if (self->restTimeLeft < 0.0f)
        {
            Entity* const own = self->body->entity;
            Vec4 up;
            Entity_GetUpAxis(own, &up);
            const Vec4 moving = HavokRigidBody_LinearVelocity(own->rigidBody);
            if (-(up.x * moving.x + up.y * moving.y + up.z * moving.z) >= 0.0f)
            {
                self->nextState = kStateReorient;
                return;
            }
        }
    }
    if (self->easeTimeLeft != 0.0f)
        self->easeTimeLeft = CountDown(self->easeTimeLeft, entity->frameTime);
    const float eased = 1.0f - self->easeTimeLeft / self->easeDuration;
    const float scale = entity->modelScale * entity->capsuleRadius * entity->scaleZ;
    Entity* const own = body->entity;
    ClearForce(own);
    const float pull = Flag(body, kActorBodyFlagIsOnTheFloor) ? self->downForce : self->airForceScale * self->downForce;
    own->centerOfMassShift = Vec4{0.0f, -(pull * scale * eased), 0.0f, 0.0f};
    own->takesCenterOfMass = 1;
    own->shiftsCenterOfMass = 1;
    const float drag = -(self->drag * 0.0099999998f);
    const Vec4 force{velocity.x * drag, velocity.y * drag, velocity.z * drag, velocity.w * drag};
    HavokRigidBody_ApplyForce(havok, entity->frameTime, &force);
}

// 0x8226E218
const ObjectClass* EntityStateCoast_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateCoast_GetSize, entityStateCoast_Init,
                                                entityStateCoast_Destroy, actorState_HandleMessage, nullptr},
                                               actorState_Step,
                                               entityStateCoast_LateStep};
    return &objectClass;
}

// 0x82455DF0. The Xbox gives its own 104 bytes.
void entityStateDialog_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateDialog);
    sizes->paramsSize = sizeof(EntityStateDialogParams);
}

// 0x82455E78
int32_t entityStateDialog_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateDialog*>(object);
    const auto* const own = static_cast<const EntityStateDialogParams*>(params);
    ActorBody* const body = self->body;
    self->activeFlag = FlagByName(own->activeFlag);
    if (self->activeFlag)
        SetFlag(body, self->activeFlag);
    self->tiltsWithGround = own->tiltsWithGround;
    body->leftStickByCamera = 1;
    body->rightStickByCamera = 0;
    if (body->capsule)
        body->capsule->flags |= 0x80u;
    return 1;
}

// 0x82455F30
void entityStateDialog_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateDialog*>(object);
    ActorBody* const body = self->body;
    if (body->capsule)
        body->capsule->flags &= ~0x80u;
    if (self->activeFlag)
        ClearFlag(body, self->activeFlag);
}

// 0x82455F80
void entityStateDialog_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateDialog*>(object);
    self->runTime += entity->frameTime;
    const Entity* const other = entity->mind ? entity->mind->focusEntity : nullptr;
    if (other && other->mind && other->mind->focusEntity == entity)
        actorBody_TurnToPoint(body, &other->position);
    else
        actorBody_StandUpright(body);
    if (self->tiltsWithGround)
        actorBody_TiltWithGround(body);
    if (!entity->dialogCount)
        self->nextState = actorState_GetStandState(body);
}

// 0x82455E08
const ObjectClass* EntityStateDialog_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateDialog_GetSize, entityStateDialog_Init,
                                                entityStateDialog_Destroy, actorState_HandleMessage, nullptr},
                                               entityStateDialog_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

// 0x82456080. The Xbox gives its own 108 bytes.
void entityStateDie_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateDie);
    sizes->paramsSize = sizeof(EntityStateDieParams);
}

// 0x82456108
int32_t entityStateDie_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateDie*>(object);
    const auto* const own = static_cast<const EntityStateDieParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    SetFlag(body, kActorBodyFlagIsDying);
    body->leftStickByCamera = 1;
    ++body->noInputCount;
    self->stayTime = own->stayTime;
    actorBody_AddInvulnerability(body, kAllCounters);
    if (own->removesGridBox && entity->targetBox)
    {
        TargetBox_Destroy(&entity->world->targets, entity->targetBox);
        entity->targetBox = nullptr;
    }
    if (ActorMind* const mind = entity->mind)
    {
        mind->focusEntity = nullptr;
        actorMind_SetTarget(mind, nullptr, 0);
        mind->secondTarget = nullptr;
    }
    self->phase = 0;
    self->unk68 = 1;
    actorBody_SendDying(body);
    if (body->physicsKind == 1)
    {
        float facing[3];
        Entity_GetWorldAngles(entity, facing);
        const float angles[3] = {0.0f, facing[1], 0.0f};
        HoldRotation(body, Quat_Normalize(Quat_FromEuler(angles)));
    }
    return 1;
}

// 0x82456680
void entityStateDie_Destroy(Object* object)
{
    ActorBody* const body = static_cast<EntityStateDie*>(object)->body;
    --body->noInputCount;
    actorBody_RemoveInvulnerability(body, kAllCounters);
    if (body->physicsKind == 1)
    {
        body->mover->hasGoalRotation = 0;
        body->mover->usesSphere = 0;
        body->mover->sphereUseChanged = 1;
    }
}

// 0x824566F0
void entityStateDie_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateDie*>(object);
    self->runTime += entity->frameTime;
    actorBody_StandUpright(body);
    if (self->phase == 0)
    {
        if (!entity->animSlots || Avatar_IsBaseAnimFinished(entity))
            self->phase = 1;
        return;
    }
    if (self->phase != 1)
        return;
    if (self->stayTime != 0.0f)
        self->stayTime = CountDown(self->stayTime, entity->frameTime);
    if (self->stayTime <= 0.0f)
    {
        if (body->physicsKind == 1)
            Entity_RunCallouts(entity, kCalloutExplode, nullptr);
        Entity_Die(entity);
    }
}

// 0x82456098
const ObjectClass* EntityStateDie_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateDie_GetSize, entityStateDie_Init, entityStateDie_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               entityStateDie_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}

// 0x82456AB8. 0 turns the body upright and starts the wait, 1 sends the projectile off from the entity, 2 ends it.
void entityStateDisableGadgets_SetPhase(EntityStateDisableGadgets* self, uint32_t phase)
{
    Entity* const entity = self->body->entity;
    self->phase = phase;
    if (phase == 0)
    {
        ActorBody* const body = entity->body;
        float facing[3];
        Entity_GetWorldAngles(body->entity, facing);
        const float angles[3] = {0.0f, facing[1], 0.0f};
        body->mover->goalRotation = Quat_Normalize(Quat_FromEuler(angles));
        body->mover->hasGoalRotation = 1;
        self->waitTimeLeft = self->waitTime;
    }
    else if (phase == 1)
    {
        PlaceAt(self->projectile, entity->position);
        self->projectile->bodyFlags |= 4u;
        entityAvatarProjectile_SetState(self->projectile, kProjectileStateLaunched);
        EndTrail(self);
    }
    else if (phase == 2)
    {
        self->nextState = self->afterState;
    }
}

// 0x824567C8. The Xbox gives its own 120 bytes.
void entityStateDisableGadgets_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateDisableGadgets);
    sizes->paramsSize = sizeof(EntityStateDisableGadgetsParams);
}

// 0x82456850. A body of no kind reads before the params' five entries, as on the Xbox.
int32_t entityStateDisableGadgets_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntityStateDisableGadgets*>(object);
    const auto* const own = static_cast<const EntityStateDisableGadgetsParams*>(params);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const auto& entry = own->kinds[actorBody_GetSizeIndex(body)];
    self->waitTime = entry.waitTime;
    self->waitTimeLeft = 0.0f;
    self->afterState = StateByName(own->afterState);
    auto* const projectile = static_cast<ProjectileParams*>(Asset_AllocCopy(&entry.projectile));
    projectile->source = Caff_Address(entity);
    projectile->worldAddress = Caff_Address(entity->world);
    self->projectile = reinterpret_cast<AvatarProjectile*>(
        Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(projectile)), projectile, nullptr));
    Mem_Free(projectile);
    self->trail = new WispTrailEffect(entity->world, entity, &own->trailTexture);
    body->mover->usesSphere = 1;
    body->mover->sphereUseChanged = 1;
    entityStateDisableGadgets_SetPhase(self, 0);
    return 1;
}

// 0x82456960
void entityStateDisableGadgets_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateDisableGadgets*>(object);
    if (self->projectile)
    {
        entityAvatarProjectile_Orphan(self->projectile);
        self->projectile = nullptr;
    }
    ReleaseRotation(self->body);
    EndTrail(self);
}

// 0x824569F8
void entityStateDisableGadgets_Step(Object* object, ActorBody*, Entity*, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateDisableGadgets*>(object);
    if (self->phase == 1 && (!self->projectile || !self->projectile->state))
        entityStateDisableGadgets_SetPhase(self, 2);
}

// 0x82456A30
void entityStateDisableGadgets_LateStep(Object* object, ActorBody*, Entity* entity, GameWorld*)
{
    auto* const self = static_cast<EntityStateDisableGadgets*>(object);
    if (self->phase)
        return;
    if (self->waitTimeLeft != 0.0f)
        self->waitTimeLeft = CountDown(self->waitTimeLeft, entity->frameTime);
    if (self->waitTimeLeft <= 0.0f)
        entityStateDisableGadgets_SetPhase(self, 1);
}

// 0x82456A80
void entityStateDisableGadgets_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateDisableGadgets*>(object);
    if (static_cast<const WorldMessage*>(message)->type != kObjMsgSceneAvatarRemoved)
        actorState_HandleMessage(object, message);
    else if (self->projectile && static_cast<const StateEntityMessage*>(message)->entity == self->projectile)
        self->projectile = nullptr;
}

// 0x824567E0
const ObjectClass* EntityStateDisableGadgets_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateDisableGadgets_GetSize, entityStateDisableGadgets_Init,
                                                entityStateDisableGadgets_Destroy,
                                                entityStateDisableGadgets_HandleMessage, nullptr},
                                               entityStateDisableGadgets_Step,
                                               entityStateDisableGadgets_LateStep};
    return &objectClass;
}

// 0x8245E808. The Xbox gives its own 160 bytes.
void entityStateEat_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateEat);
    sizes->paramsSize = sizeof(ActorStateParams);
}

// 0x8245E890
int32_t entityStateEat_Init(Object* object, const ObjCreateParams*)
{
    auto* const self = static_cast<EntityStateEat*>(object);
    ActorBody* const body = self->body;
    Entity* const entity = body->entity;
    const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    if (!target)
        return 0;
    Entity* const food = target->entity;
    self->food = food;
    self->foodPosition = food->position;
    self->foodScale = Vec4{food->scaleX, food->scaleY, food->scaleZ, food->scaleW};
    self->eatTime = Actor_GetAnimSlotDuration(entity, 0);
    self->eatTimeLeft = self->eatTime;
    if (body->physicsKind == 1)
        HoldRotation(body, entity->rotation);
    return 1;
}

// 0x8245E950
void entityStateEat_Destroy(Object* object)
{
    auto* const self = static_cast<EntityStateEat*>(object);
    ActorBody* const body = self->body;
    if (body->physicsKind == 1)
        ReleaseRotation(body);
    ClearFlag(body, kActorBodyFlagIsChewing);
    if (self->bodyRemoved && self->food)
    {
        Entity_RemoveWithChildren(self->food, 0);
        self->food = nullptr;
    }
}

// 0x8245E9F8. Draws what it eats in, shrinking it by the square of the time left.
void entityStateEat_Step(Object* object, ActorBody* body, Entity* entity, GameWorld*, WorldPad*)
{
    auto* const self = static_cast<EntityStateEat*>(object);
    if (!self->food)
    {
        self->nextState = actorState_GetStandState(body);
        return;
    }
    if (self->eatTimeLeft != 0.0f)
    {
        self->eatTimeLeft = CountDown(self->eatTimeLeft, self->food->frameTime);
        if (self->eatTimeLeft == 0.0f)
        {
            SetFlag(body, kActorBodyFlagIsChewing);
            Entity_RemoveWithChildren(self->food, 0);
            self->food = nullptr;
            self->nextState = kStateEat;
            return;
        }
    }
    const float left = self->eatTimeLeft / self->eatTime;
    const Vec4& to = entity->position;
    const Vec4& from = self->foodPosition;
    PlaceAt(self->food, Vec4{to.x + (from.x - to.x) * left, to.y + (from.y - to.y) * left,
                              to.z + (from.z - to.z) * left, to.w + (from.w - to.w) * left});
    const float size = left * left;
    const Vec4 scale{self->foodScale.x * size, self->foodScale.y * size, self->foodScale.z * size, self->foodScale.w * size};
    Entity_SetScaleVector(self->food, &scale, 0);
}

// 0x8245EBB8
void entityStateEat_LateStep(Object* object, ActorBody*, Entity*, GameWorld*)
{
    auto* const self = static_cast<EntityStateEat*>(object);
    if (self->food && !self->bodyRemoved && self->food->rigidBody)
    {
        Entity_RemoveFromPhysics(self->food);
        self->bodyRemoved = 1;
    }
}

// 0x8245EC10
void entityStateEat_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateEat*>(object);
    if (static_cast<const WorldMessage*>(message)->type != kObjMsgSceneAvatarRemoved)
        actorState_HandleMessage(object, message);
    else if (static_cast<const StateEntityMessage*>(message)->entity == self->food)
        self->food = nullptr;
}

// 0x8245E820
const ObjectClass* EntityStateEat_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateEat_GetSize, entityStateEat_Init, entityStateEat_Destroy,
                                                entityStateEat_HandleMessage, nullptr},
                                               entityStateEat_Step,
                                               entityStateEat_LateStep};
    return &objectClass;
}

// 0x824625E8
int32_t entityStateHidden_Init(Object* object, const ObjCreateParams*)
{
    ActorBody* const body = static_cast<ActorState*>(object)->body;
    Entity* const entity = body->entity;
    ++body->stunnedCount;
    if (entity->targetBox)
        ++entity->targetBox->untargetableCount;
    body->leftStickByCamera = 0;
    body->rightStickByCamera = 0;
    ++body->unk6F;
    actorBody_AddInvulnerability(body, kAllCounters);
    ++body->noSlideCount;
    body->slideRestarted = 1;
    body->slideAmount = 0.0f;
    actorBody_ApplySlideAmount(body);
    ++body->noCollisionCount;
    avatar_Hide(entity, 1);
    return 1;
}

// 0x824626B0
void entityStateHidden_Destroy(Object* object)
{
    ActorBody* const body = static_cast<ActorState*>(object)->body;
    Entity* const entity = body->entity;
    if (entity->targetBox)
        --entity->targetBox->untargetableCount;
    --body->unk6F;
    actorBody_RemoveInvulnerability(body, kAllCounters);
    --body->noSlideCount;
    actorBody_EndNoCollision(body);
    avatar_Show(entity, entity->world);
    if (body->physicsKind == 1)
    {
        body->mover->hasGoalPosition = 0;
        body->mover->hasGoalRotation = 0;
    }
}

// 0x82462578
const ObjectClass* EntityStateHidden_GetClass()
{
    static const ActorPartClass objectClass = {{actorState_GetSize, entityStateHidden_Init, entityStateHidden_Destroy,
                                                actorState_HandleMessage, nullptr},
                                               actorState_Step,
                                               ObjectClass_DoNothing};
    return &objectClass;
}
