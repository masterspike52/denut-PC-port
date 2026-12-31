#pragma once

#include <cstdint>
#include <cstring>

#include "core/array.h"
#include "core/io/file_streamer.h"
#include "core/io/file_requests.h"
#include "core/memory.h"
#include "game/actor_body.h"
#include "game/entity_strategy.h"
#include "game/level_shapes.h"
#include "game/vehicle_spawn.h"

// The strategies of actors that drive a vehicle.
const ObjectClass* EntityStrategyBroomstick_GetClass();     // 0x8247B7C0
const ObjectClass* EntityStrategyFatOaf_GetClass();         // 0x8247DDF8
const ObjectClass* EntityStrategyFortress_GetClass();       // 0x8247F068
const ObjectClass* EntityStrategyGunner_GetClass();         // 0x82487938
const ObjectClass* EntityStrategyJogger_GetClass();         // 0x82236978
const ObjectClass* EntityStrategyNineBall_GetClass();       // 0x8248A8A8
const ObjectClass* EntityStrategyRacer_GetClass();          // 0x82256AF0
const ObjectClass* EntityStrategyRammer_GetClass();         // 0x82490878
const ObjectClass* EntityStrategySpringBreak_GetClass();    // 0x82491488
const ObjectClass* EntityStrategySumo_GetClass();           // 0x82491FE8
const ObjectClass* EntityStrategyTapOn_GetClass();          // 0x82492478
const ObjectClass* EntityStrategyTestPathEngine_GetClass(); // 0x82494048
const ObjectClass* EntityStrategyTestPC_GetClass();         // 0x82494460

// The slots several of them share.
void entityStrategyBroomstick_OnLeave(Object* object, int32_t old, int32_t state); // 0x8247BE10
void entityStrategyFatOaf_LateStep(Object* object, ActorMind* mind, ActorBody* body, Entity* entity,
                                GameWorld* world);                             // 0x82492188
void entityStrategyFortress_OnEnter(Object* object, int32_t state, int32_t old); // 0x824916D8
void entityStrategyFortress_OnLeave(Object* object, int32_t old, int32_t state); // 0x8248B458
void entityStrategySpringBreak_Destroy(Object* object);                        // 0x824925C8

struct WorldMessageVehicleImpact: WorldMessage // objMsgId_Banjo_Actor_VehicleImpact
{
    uint8_t unk04[0x20];
    Entity* vehicle; // 0x24, a vehicle
};

constexpr uint32_t kVehicleHandbrakeOn = 0x1000000;     // in a vehicle's vehicleState
constexpr uint32_t kVehicleStateBits17To20 = 0x1E0000; // replay event 31's bits 17 to 20
constexpr uint32_t kShapeQueryFlags = 0x1400;          // the shape flags 0x400 and 0x1000

// Port-only helpers for the code these strategies inline.
namespace entity_strategy
{
constexpr size_t kActionParamsSize = 0xB0;  // the SpecospyParams a vehicle's hkpAction takes its values from
constexpr size_t kBuggyActionParams = 0x28; // where they are in a buggy's asset, after its ten floats

inline void LoadActionParams(const AssetId* asset, uint8_t* out, size_t at = 0)
{
    void* const data = Asset_Get(asset, 0);
    std::memcpy(out, static_cast<const uint8_t*>(data) + at, kActionParamsSize);
    Asset_Release(data);
}
// Puts the left stick of the entity's pad there.
inline void SetStick(Entity* entity, float x, float y)
{
    PadSample& sample = entity->pad->state.samples[entity->pad->state.latestIndex];
    sample.leftX = x;
    sample.leftY = y;
}
// Leaves the counter actorStrategy_OnEnter raised for the state as it was.
inline void LeaveState(ActorStrategy* strategy, int32_t old)
{
    if (old == kActorStrategyDying || old == kActorStrategyExitExclusionRegion || old == kActorStrategyStall)
        --strategy->busyCount;
}
// Gives its entity a box in the target list unless it has one.
inline void EnsureTargetBox(const Entity* entity)
{
    if (!entity->targetBox)
        actorBody_AddTargetBox(entity->body);
}
// The mind's target, or a new one the search finds, which it then follows.
inline TargetBox* FindTarget(ActorStrategy* strategy, ActorMind* mind)
{
    if (mind->target)
        return mind->target;
    TargetBox* const found = actorStrategy_FindTarget(strategy);
    if (found)
        actorMind_SetTarget(mind, found, 0);
    return found;
}
// The boxes its search takes, or null while it looks for none.
inline Array* ListTargets(const ActorStrategy* strategy)
{
    Entity* const own = strategy->entity;
    return strategy->findsNoTarget ? nullptr
                           : World_ListTargetsInRadius(own->world, own, strategy->targetKinds, strategy->searchFlags, strategy->searchRadius, 1,
                                                  own->targetKind, static_cast<int32_t>(strategy->maxTargetPursuers), strategy->targetObjectType);
}
// Every period lists its targets again, and fires at them if its weapon does.
inline void FireAtTargets(ActorStrategy* strategy, StrategyWeapon* weapon, Array** targets, float* time, float period,
                          float step)
{
    *time -= step;
    if (*time <= 0.0f)
    {
        *time += period;
        if (*targets)
            Mem_Free(*targets);
        *targets = ListTargets(strategy);
    }
    if (weapon->maxFireTime > 0.0f)
        StrategyWeapon_FireAtTargets(strategy, weapon, *targets);
}
void JoinElementPath(ActorMind* mind, const Entity* owner); // the path the owner's level element belongs to

void FireBlocks(Entity* vehicle, int32_t kind); // the vehicle's blocks of the kind that fire
// The angles a vehicle turns to, and what the turn keeps of its last step.
struct VehicleTurn
{
    float* wanted;    // three; the roll is set to lean into the turn
    float* last;      // three, the vehicle's angles
    int32_t* lastSet; // set once last is
    int32_t* useAxes; // set while the angles come from the vehicle's axes
};
// Turns the vehicle, looking ahead by lead of its last turn; returns how hard it rolls.
float TurnVehicle(Entity* vehicle, const VehicleTurn& turn, float lead);
void MoveVehicleToward(const Entity* entity, Entity* vehicle, const Vec4& point, float scale); // along the ground
// The world's first shape with the id that has no flag 0x4000, or null.
inline LevelShape* FindShape(const Entity* entity, int32_t id)
{
    constexpr uint32_t kSkipped = 0x4000;
    const LevelShapes& shapes = entity->world->levelShapes;
    for (LevelShape* it = shapes.begin; it < shapes.end; ++it)
    {
        if (it->id == id && !(it->flags & kSkipped))
            return it;
    }
    return nullptr;
}
inline float WrapAngle(float angle) // to within pi of 0
{
    const float turns = angle * 0.15915494f;
    return static_cast<float>((turns - std::nearbyint(turns)) * 6.283185482025146);
}
} // namespace entity_strategy

// Turns the vehicle off its own controls and gives its action the params.
inline void entity_strategy_TakeControls(Entity* vehicle, const void* params)
{
    Vehicle_SetControllersOff(vehicle, 1);
    vehicle->wantsSpecospyAction = 1;
    vehicle->vehicleState &= ~kVehicleStateBits17To20;
    Vehicle_SetSpecospyParams(vehicle, params);
}
