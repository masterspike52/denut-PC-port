#include "game/entity_strategy_vehicle.h"

using namespace entity_strategy;

namespace
{
struct GunnerStrategy : BanjoActorStrategy // 208 bytes on the Xbox
{
    float unkA0;           // 0xA0
    Array* targets;        // 0xA4, its target, as a StrategyTarget
    StrategyWeapon weapon; // 0xA8
    int32_t ownSideBits;   // 0xCC, its entity's targetKind at first
};

struct GunnerParams : BanjoActorStrategyParams
{
    float unk278;         // 0x278, unkA0
    float weaponTimes[6]; // 0x27C, weapon's
};
static_assert(sizeof(GunnerParams) == 0x294);

GunnerStrategy* Self(Object* object)
{
    return static_cast<GunnerStrategy*>(object);
}
} // namespace

// 0x82487920
static void entityStrategyGunner_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(GunnerStrategy);
    sizes->paramsSize = sizeof(GunnerParams);
}

// 0x824879C8
static int32_t entityStrategyGunner_Init(Object* object, const ObjCreateParams* objParams)
{
    GunnerStrategy* const self = Self(object);
    const auto* const params = static_cast<const GunnerParams*>(objParams);
    self->unkA0 = params->unk278;
    self->targets = Array_Create(sizeof(StrategyTarget), 1);
    StrategyWeapon_Init(&self->weapon, params->weaponTimes);
    self->ownSideBits = self->entity->targetKind;
    return 1;
}

// 0x82487A18
static void entityStrategyGunner_Destroy(Object* object)
{
    Mem_Free(Self(object)->targets);
}

// 0x82487A30
static void entityStrategyGunner_Step(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                       GameWorld* world)
{
    GunnerStrategy* const self = Self(object);
    banjoactorStrategy_Step(object, mind, body, entity, world);
    switch (self->currentStrategy)
    {
    case kActorStrategyAttackGunner:
    {
        if (!mind->target)
            actorStrategy_SetState(self, kActorStrategyFar);
        int32_t kind = self->ownSideBits;
        if (actor_state::Flag(body, kActorBodyFlagIsGunner))
        {
            if (!HasGoals(mind))
                actorStrategy_SetState(self, kActorStrategyAttackGunner);
        }
        else if (actor_state::Flag(body, kActorBodyFlagIsDriver))
        {
            StrategyWeapon_FireAtTargets(self, &self->weapon, self->targets);
            kind = self->ownSideBits;
        }
        else
        {
            kind = 1;
        }
        if (entity->targetBox)
            entity->targetBox->allegiance = kind;
        entity->targetKind = kind;
        break;
    }
    case kActorStrategyEnterGunnerSeat:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, actor_state::Flag(body, kActorBodyFlagIsInVehicle) ? kActorStrategyFar
                                                                                            : kActorStrategyWait);
        break;
    case kActorStrategyFar:
        if (FindTarget(self, mind))
            actorStrategy_SetState(self, kActorStrategyAttackGunner);
        break;
    case kActorStrategyWait:
        if (!HasGoals(mind))
            actorStrategy_SetState(self, kActorStrategyFar);
        break;
    }
}

// 0x82487B90
static void entityStrategyGunner_HandleMessage(Object* object, void* message)
{
    GunnerStrategy* const self = Self(object);
    banjoactorStrategy_HandleMessage(object, message);
    const int32_t type = static_cast<const WorldMessage*>(message)->type;
    if (type == kObjMsgSceneBegin)
        EnsureTargetBox(self->entity);
    else if (type == kObjMsgSceneTargetRemoved && self->targets)
        RemoveTarget(self->targets, static_cast<const WorldMessageTargetRemoved*>(message)->target);
}

// 0x82487C30
static void entityStrategyGunner_OnEnter(Object* object, int32_t state, int32_t old)
{
    GunnerStrategy* const self = Self(object);
    ActorMind* const mind = Mind(self);
    const ActorBody* const body = self->entity->body;
    switch (state)
    {
    case kActorStrategyAttackGunner:
        SetOnlyTarget(&self->targets, mind->target);
        if (actor_state::Flag(body, kActorBodyFlagIsGunner))
            PlayAction(mind, "attack");
        break;
    case kActorStrategyEnterGunnerSeat:
        PlayAction(mind, "entergunnerseat");
        break;
    case kActorStrategyFar:
        if (!actor_state::Flag(body, kActorBodyFlagIsDriver) && !actor_state::Flag(body, kActorBodyFlagIsGunner))
            actorStrategy_SetState(self, kActorStrategyEnterGunnerSeat);
        break;
    case kActorStrategyWait:
        PlayAction(mind, "wait");
        break;
    case kActorStrategyExitExclusionRegion:
        ++self->busyCount;
        break;
    default:
        actorStrategy_OnEnter(object, state, old);
        break;
    }
}

// 0x82487938
const ObjectClass* EntityStrategyGunner_GetClass()
{
    static const ActorStrategyClass objectClass = {
        {entityStrategyGunner_GetSize, entityStrategyGunner_Init, entityStrategyGunner_Destroy,
         entityStrategyGunner_HandleMessage, nullptr},
        entityStrategyGunner_Step,
        ObjectClass_DoNothing,
        entityStrategyGunner_OnEnter,
        actorStrategy_OnLeave};
    return &objectClass;
}
