#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/multiplayer.h"
#include "game/objects.h"
#include "game/vehicle_join.h"
#include "game/water_query.h"
#include "game/worlds.h"

class Actuator;
struct CollisionContact;
struct EntityBones;
struct LevelScript;
struct ModelInstance;
struct VehicleEditor;

// The vehicle class's params, 0x1DC bytes in its asset.
struct VehicleParams : AvatarParams
{
    int32_t driver;       // 0x1C0, the addresses of its first riders, for its parts of kind 2, 4 and 8
    int32_t secondRider;  // 0x1C4
    int32_t passenger;    // 0x1C8
    uint32_t unk1CC;      // 0x1CC
    AssetId blueprint;    // 0x1D0, its blueprint
    uint32_t gripFadeCue; // 0x1D4, the two cues the vehicle takes
    uint32_t gripLostCue; // 0x1D8
};
static_assert(sizeof(VehicleParams) == 0x1DC);

// A vehicle's probeListener (vtable 0x82160A08, 64 bytes on the Xbox): while isEnabled and isOffGround are set, adds an
// angular impulse from angularPush and a level linear one from linearPush to the probe's lists each step.
class VehicleImpulseListener final : public RigidBodyProbeListener
{
public:
    void AdjustForces(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime) override;
    void OnForcesApplied(void*, RigidBodyProbe*, float) override {} // 0x824E3AD0, does nothing

    int32_t isEnabled = 0;   // 0x04
    int32_t isOffGround = 0; // 0x08
    uint8_t unk0C[8]{};
    float unk14 = 0.0f; // 0x14
    float unk18 = 0.0f; // 0x18
    uint8_t unk1C[4]{};
    Vec4 linearPush{};  // 0x20, scaled by the body's mass
    Vec4 angularPush{}; // 0x30, scaled by the body's local inertia
};

// A vehicle's buoyancyListener (vtable 0x82160BE0, 12 bytes on the Xbox), which changes the probe's first impulses.
class VehicleBuoyancyListener final : public RigidBodyProbeListener
{
public:
    void AdjustForces(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime) override; // 0x825E9E50
    void OnForcesApplied(void*, RigidBodyProbe*, float) override {} // 0x824E3AD0, does nothing

    int32_t buoyancyMode = 0;   // 0x04, 1 cuts them to the body's weight, 2 drops them, 3 scales them by buoyancyScale
    float buoyancyScale = 1.0f; // 0x08
};

// What the vehicle code inlines.
namespace vehicle_core
{
constexpr float kMphPerSpeed = 2.2369974f;
constexpr float kPi = 3.14159274f; // flt_82109804

template <typename T>
inline void Send(T* object, void* message)
{
    reinterpret_cast<WorldActorObject*>(object)->HandleMessage(message);
}

inline bool IsLocal(const Entity* entity)
{
    return entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
}

// The angle less its nearest whole number of turns.
inline float WrapAngle(float angle)
{
    const float turns = angle * 0.15915494f;
    return static_cast<float>((static_cast<double>(turns) - std::nearbyint(turns)) * 6.283185482025146);
}

// What is left of the time after the step, 0 at the least.
inline float RunDown(float time, float step)
{
    return std::max(time - step, 0.0f);
}

inline void EndEffect(Effect*& effect)
{
    if (!effect)
        return;
    effect->isActive = 0;
    effect->isFinished = 1;
    effect = nullptr;
}

inline void StopSound(AudioEmitterHandle* sound)
{
    if (AudioEmitter_IsPlaying(sound))
        AudioEmitter_Release(sound, true, 0);
}

// The bones of the slot the entity's world draws, or null.
inline const EntityBones* BoneSlot(const Entity* entity)
{
    if (!entity->world || !entity->model)
        return nullptr;
    const auto* const instance = reinterpret_cast<const ModelInstance*>(entity->model);
    return static_cast<const EntityBones*>(instance->boneSlots[entity->world->frameIndex]);
}

inline bool Holds(const InlineArray& array, const Entity* entity)
{
    Entity** const end = InlineArray_End<Entity*>(array);
    return std::find(InlineArray_Begin<Entity*>(array), end, entity) != end;
}
} // namespace vehicle_core

// vehicle_class.cpp
const ObjectClass* Vehicle_GetClass();                             // 0x825D9710
void Vehicle_GetSize(ObjectSizes* sizes);       // 0x825D96F8
int32_t Vehicle_Init(Object* object, const ObjCreateParams* createParams); // 0x825DBA20
void Vehicle_CreateControllers(Entity* vehicle);                // 0x825DC068, makes its engine, flight and boat
void Vehicle_InitSounds(Entity* vehicle, const VehicleParams* params); // 0x825F9560, its sounds
void Vehicle_ReleaseResources(Object* object);                     // 0x825E7740
void Vehicle_HandleMessage(Object* object, void* message);     // 0x821E9AE8, its messages
bool Vehicle_StartFlip(Entity* vehicle, int32_t rightsItself, int32_t evenIfHeld, int32_t ignoresUpVector,
                                               const Vec4& position, const Vec4& rotation);         // 0x825EF6B8
void Vehicle_EnterWorld(Entity* vehicle, const WorldMessageWorld* message); // 0x825EF358
void Vehicle_SpawnQueuedBlockEffects(Entity* vehicle);             // 0x825EF118
void Vehicle_MoveLooseBlocksToLevel(Entity* vehicle, GameWorld* world); // 0x825EDF00
void Vehicle_UpdateLocalBounds(Entity* vehicle);   // 0x825EC440, its bounding shapes
void Vehicle_ForgetWheelContactsWithEntity(Entity* vehicle, const void* entity); // 0x825F7790
void Vehicle_ForgetWheelContactsWithBody(Entity* vehicle, const void* body);   // 0x825F76C8
void Vehicle_LeaveWorld(Entity* vehicle, GameWorld* world); // 0x825EF480, it leaves

// vehicle_class_step.cpp
void Vehicle_Step(Entity* vehicle, GameWorld* world); // 0x82220038
void Vehicle_StepAfterPhysics(Entity* vehicle, GameWorld* world); // 0x821ECA98
void Vehicle_UpdateAirControl(Entity* vehicle, float dt); // 0x821E5420, the stick turns it in the air
void Vehicle_UpdateTrailAndRumble(Entity* vehicle, float dt); // 0x825E8E18, its trails and rumble
void Vehicle_UpdateChameleon(Entity* vehicle, float dt); // 0x825EA058, its chameleon state
void Vehicle_UpdateMending(Entity* vehicle);           // 0x825EA750, its robofix
Vec4 Vehicle_GetMendedBlockAxis(const Entity* vehicle);                         // 0x825EA858
void Vehicle_UpdateRefuelling(Entity* vehicle, float dt); // 0x825EAA18, its fuel comes back
bool Vehicle_PlayRefuelCue(Entity* vehicle, const uint32_t* cue); // 0x825EAD28
void Vehicle_UpdateReloading(Entity* vehicle, float dt); // 0x825EAE00, its ammo comes back
bool Vehicle_PlayReloadCue(Entity* vehicle, const uint32_t* cue); // 0x825EAF90
void Vehicle_StepBreakableConstraint(Entity* vehicle, float dt); // 0x825F7970, in vehicle_spawn.cpp

// vehicle_draw.cpp
WorldDrawEntry* Vehicle_AddToDrawList(Entity* vehicle, void* const* avatars,
                                                                WorldDrawList* list); // 0x8221D918
// Sets how each viewport draws the entry's block; the arrays are per viewport.
void Vehicle_FillBlockDraw(GameWorld* world, Entity* vehicle, VehicleBlock* block,
                                               void* const* avatars, const Vec4* colour, const int32_t* hidden,
                                               Profile* const* players, VehicleEditor* const* editors,
                                               LevelScript* script, VehicleBlockEntry* out); // 0x8260AEE8
void VehicleBlockEntry_Assign(VehicleBlockEntry* to, const VehicleBlockEntry* from); // 0x825E7B30
// The block's damage stage and flash as the tint's four floats; left alone while an editor holds its vehicle.
void vehicleBlock_GetDamageTint(VehicleBlock* block, Entity* vehicle, LevelScript* script,
                           float* tint); // 0x8260B4B0
void LevelScript_GetReplayDamage(LevelScript* script, VehicleBlock* block, Entity* vehicle, uint32_t* stage,
                                  float* flash); // 0x825171C8, what a replay has for them
// Draws a block missing from the vehicle, see-through, at the packed position.
WorldDrawEntry* Vehicle_DrawMissingBlock(GameWorld* world, Entity* vehicle,
                                                                       uint32_t position, int32_t rotation,
                                                                       ModelInstance* model,
                                                                       WorldDrawList* list); // 0x8254BF88
void Vehicle_DrawEditorCursor(Entity* vehicle, WorldDrawList* list,
                                               int32_t slot); // 0x825E8B40, its editor's cursor

// vehicle_damage.cpp
void Vehicle_FireSeatBlockByButtons(Entity* vehicle, VehicleBlock* block); // 0x825D8840
void Vehicle_FireBlockByButtons(Entity* vehicle, Entity* target,
                                               VehicleBlock* block); // 0x825D88F8
bool Vehicle_CanUseControls(const Entity* vehicle);                    // 0x825DC4F0
int32_t Vehicle_GetBlockReadiness(const Entity* vehicle, const uint32_t* key); // 0x825D8AC0
bool Vehicle_HasEnergyShield(const Entity* vehicle, const VehicleBlock* block);                // 0x825D9C00
void Vehicle_SpawnDestructionDerbyDestroyedEffect(Entity* vehicle);                            // 0x825DA550
bool vehicleBlock_TakeDamage(VehicleBlock* block, float damage);                               // 0x821D3648
void Vehicle_DamageBlock(Entity* vehicle, VehicleBlock* block, float damage, const Vec4* normal,
                             bool spread, const CollisionContact* contact); // 0x825DA988
void Vehicle_SpreadBlockDamage(Entity* vehicle, VehicleBlock* block, const Vec4* normal, float damage,
                           uint8_t depth, InlineArray* visited); // 0x825DADF0
void Vehicle_SpawnInvulnerableEffect(Entity* vehicle);           // 0x825DAAE0
int CollisionContact_CompareByEntity(const void* a, const void* b);         // 0x822A2678
void Entity_SortCollisionContacts(Entity* vehicle);                     // 0x822A0878
void Vehicle_ApplyContactDamage(Entity* vehicle); // 0x825DAC70
void Vehicle_UpdateInvulnerability(Entity* vehicle, float dt); // 0x825DB100
void Vehicle_UpdateRecovery(Entity* vehicle, float dt); // 0x825DB288
void Vehicle_UpdateHealthBadges(Entity* vehicle);           // 0x825DB3C0
void Vehicle_SetAttachedVehicles(Entity* vehicle, const InlineArray* attached); // 0x825DB658
// Adds the vehicle and those its blocks connect it to.
void Vehicle_CollectAttachedVehicles(Entity* vehicle, InlineArray* list, int32_t depth); // 0x825DB958

// vehicle_step.cpp
void Actuator_Disable(ActuatorHold* hold, Entity* entity, void* body, Actuator* actuator); // 0x822AAF90
void avatar_UpdateKeyframedMotion(Entity* entity);                       // 0x822ACB08, by its keyframedCount
void Actuator_SetTurnTarget(Actuator* actuator, const Vec4& rotation);     // 0x82334800, turns it only
void Vehicle_SeatWaitingRiders(Entity* vehicle);                                    // 0x821D65D8, puts the waiting riders in
void Vehicle_UpdateContactAndFlightState(Entity* vehicle);         // 0x821D6068, vehicleState for the step
void Vehicle_FireAllBlocks(Entity* vehicle);         // 0x8223F618, fires its blocks
bool Vehicle_ConsumeResource(Entity* vehicle, int32_t resource, float amount); // 0x82246278, false when it lacks it
void Vehicle_UpdateAttachedVehicles(Entity* vehicle);                  // 0x821D56A0, its attached vehicles
void Vehicle_UpdateAmbientLight(Entity* vehicle);         // 0x821E2970, its blocks' ambient light
void Vehicle_UpdateDamageAndImpacts(Entity* vehicle, float dt); // 0x8223ECC8, its contacts
void Vehicle_TrackSpins(Entity* vehicle);         // 0x8223E7F0, counts its turns
int32_t Vehicle_GetHitSide(Entity* vehicle, const Vec4* direction);   // 0x82216C78, 0 front, 1 left, 2 right, 3 rear
void Vehicle_StepControllersAfterPhysics(Entity* vehicle, float dt); // 0x821E2A98, its parts' second step
void Vehicle_UpdateRiderProperties(Entity* vehicle);         // 0x821D5D98, its body's rider properties
void Vehicle_UpdateEditorAndPickUpHold(Entity* vehicle, float dt); // 0x821D5868, held by an editor or a mover
void Vehicle_FollowCutsceneActor(Entity* vehicle);         // 0x8224E7D0, follows its cutscene actor
Vec4 Vehicle_GetCentreFromGridMiddle(Entity* vehicle, const Vec4& rotation); // 0x825E73F8
int32_t Vehicle_HasGroundUnder(Entity* vehicle, const Vec4* position); // 0x825E7580
void Vehicle_SetDriverStickFromTurn(Entity* vehicle);         // 0x825E7658, its driver's stick follows
bool Vehicle_RaiseDriverRumble(Entity* vehicle, float a, float b);           // 0x825E9480, rumbles its driver's pad
void Vehicle_SpawnDisabledSparks(Entity* vehicle, float chance);         // 0x825E9530
void Vehicle_CreateBuoyancyListener(Entity* vehicle);         // 0x825E9710, makes its buoyancyListener
void Vehicle_CreateSpecospyAction(Entity* vehicle);         // 0x825E97B8, makes its specospyAction
void Vehicle_MoveKeyframedBody(Entity* vehicle);         // 0x825E9920, moves its keyframed body
void Vehicle_ApplyRequestedPhysics(Entity* vehicle);         // 0x8224E5A8, those three as they're wanted
void Vehicle_UpdateWaterAndWheelState(Entity* vehicle);         // 0x8224E280, its cars' vehicleState bits
void Vehicle_SplitOffLooseGroups(Entity* vehicle);         // 0x8224EDF0, splits its loose groups off
float Vehicle_GetForwardSpeed(const Entity* vehicle);  // 0x822BABA8, its speed forward
void Vehicle_UpdateCars(Entity* vehicle, GameWorld* world, float dt); // 0x82241E00

// A search for the angle nearest one of several, by index.
struct AngleSearch
{
    float wantedAngle;      // 0x00, the angle looked for
    int32_t candidateCount; // 0x04, the candidates so far
    int32_t bestIndex;      // 0x08, the best one's index
    float bestAngle;        // 0x0C, and its angle
};
void AngleSearch_ConsiderCandidate(AngleSearch* search, float angle); // 0x82369950
