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
    void vf0(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime) override;
    void vf1(void*, RigidBodyProbe*, float) override {} // 0x824E3AD0, does nothing

    int32_t isEnabled = 0;   // 0x04
    int32_t isOffGround = 0; // 0x08
    uint8_t unk0C[8]{};
    float unk14 = 0.0f; // 0x14
    float unk18 = 0.0f; // 0x18
    uint8_t unk1C[4]{};
    Vec4 linearPush{};  // 0x20, scaled by the body's mass
    Vec4 angularPush{}; // 0x30, turned by the motion's vf5 3x3
};

// A vehicle's buoyancyListener (vtable 0x82160BE0, 12 bytes on the Xbox), which changes the probe's first impulses.
class VehicleBuoyancyListener final : public RigidBodyProbeListener
{
public:
    void vf0(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime) override; // 0x825E9E50
    void vf1(void*, RigidBodyProbe*, float) override {} // 0x824E3AD0, does nothing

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
    reinterpret_cast<WorldActorObject*>(object)->vf3(message);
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
        Common_util_8239F790(sound, true, 0);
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
void Vehicle_GetClass_callback_825D96F8(ObjectSizes* sizes);       // 0x825D96F8
int32_t UsesStr_weldarsbreath_825DBA20(Object* object, const ObjCreateParams* createParams); // 0x825DBA20
void UsesStr_fxBlobsVehicleSplash(Entity* vehicle);                // 0x825DC068, makes its engine, flight and boat
void UsesStr_weldarsbreath_helper_825F9560(Entity* vehicle, const VehicleParams* params); // 0x825F9560, its sounds
void Vehicle_ReleaseResources(Object* object);                     // 0x825E7740
void Vehicle_GetClass_callback(Object* object, void* message);     // 0x821E9AE8, its messages
bool Vehicle_GetClass_callback_helper_825EF6B8(Entity* vehicle, int32_t rightsItself, int32_t evenIfHeld, int32_t ignoresUpVector,
                                               const Vec4& position, const Vec4& rotation);         // 0x825EF6B8
void Vehicle_GetClass_callback_helper_825EF358(Entity* vehicle, const WorldMessageWorld* message); // 0x825EF358
void Vehicle_SpawnQueuedBlockEffects(Entity* vehicle);             // 0x825EF118
void Vehicle_GetClass_callback_helper_825EDF00(Entity* vehicle, GameWorld* world); // 0x825EDF00
void Vehicle_GetClass_callback_helper_825EC440(Entity* vehicle);   // 0x825EC440, its bounding shapes
void Vehicle_GetClass_callback_helper_825F7790(Entity* vehicle, const void* entity); // 0x825F7790
void Vehicle_GetClass_callback_helper_825F76C8(Entity* vehicle, const void* body);   // 0x825F76C8
void Vehicle_GetClass_callback_helper_825EF480(Entity* vehicle, GameWorld* world); // 0x825EF480, it leaves

// vehicle_class_step.cpp
void Vehicle_GetClass_callback_82220038(Entity* vehicle, GameWorld* world); // 0x82220038
void Vehicle_GetClass_callback_821ECA98(Entity* vehicle, GameWorld* world); // 0x821ECA98
void Vehicle_GetClass_callback_helper_821E5420(Entity* vehicle, float dt); // 0x821E5420, the stick turns it in the air
void Vehicle_GetClass_callback_helper_825E8E18(Entity* vehicle, float dt); // 0x825E8E18, its trails and rumble
void Vehicle_GetClass_callback_helper_825EA058(Entity* vehicle, float dt); // 0x825EA058, its chameleon state
void Vehicle_GetClass_callback_helper_825EA750(Entity* vehicle);           // 0x825EA750, its robofix
Vec4 Vehicle_util_825EA858(const Entity* vehicle);                         // 0x825EA858
void Vehicle_GetClass_callback_helper_825EAA18(Entity* vehicle, float dt); // 0x825EAA18, its fuel comes back
bool Vehicle_GetClass_callback_helper_825EAD28(Entity* vehicle, const uint32_t* cue); // 0x825EAD28
void Vehicle_GetClass_callback_helper_825EAE00(Entity* vehicle, float dt); // 0x825EAE00, its ammo comes back
bool Vehicle_GetClass_callback_helper_825EAF90(Entity* vehicle, const uint32_t* cue); // 0x825EAF90
void Vehicle_GetClass_callback_helper_825F7970(Entity* vehicle, float dt); // 0x825F7970, in vehicle_spawn.cpp

// vehicle_draw.cpp
WorldDrawEntry* Vehicle_GetClass_callback_8221D918(Entity* vehicle, void* const* avatars,
                                                                WorldDrawList* list); // 0x8221D918
// Sets how each viewport draws the entry's block; the arrays are per viewport.
void Vehicle_GetClass_callback_helper_8260AEE8(GameWorld* world, Entity* vehicle, VehicleBlock* block,
                                               void* const* avatars, const Vec4* colour, const int32_t* hidden,
                                               Profile* const* players, VehicleEditor* const* editors,
                                               LevelScript* script, Entity_1498* out); // 0x8260AEE8
void Vehicle_GetClass_callback_helper_825E7B30(Entity_1498* to, const Entity_1498* from); // 0x825E7B30
// The block's damage stage and flash as the tint's four floats; left alone while an editor holds its vehicle.
void Vehicle_util_8260B4B0(VehicleBlock* block, Entity* vehicle, LevelScript* script,
                           float* tint); // 0x8260B4B0
void Vehicle_util_helper_825171C8(LevelScript* script, VehicleBlock* block, Entity* vehicle, uint32_t* stage,
                                  float* flash); // 0x825171C8, what a replay has for them
// Draws a block missing from the vehicle, see-through, at the packed position.
WorldDrawEntry* Vehicle_GetClass_callback_helper_8254BF88(GameWorld* world, Entity* vehicle,
                                                                       uint32_t position, int32_t rotation,
                                                                       ModelInstance* model,
                                                                       WorldDrawList* list); // 0x8254BF88
void Vehicle_GetClass_callback_helper_825E8B40(Entity* vehicle, WorldDrawList* list,
                                               int32_t slot); // 0x825E8B40, its editor's cursor

// vehicle_damage.cpp
void Vehicle_GetClass_callback_helper_825D8840(Entity* vehicle, VehicleBlock* block); // 0x825D8840
void Vehicle_GetClass_callback_helper_825D88F8(Entity* vehicle, Entity* target,
                                               VehicleBlock* block); // 0x825D88F8
bool Common_util_825DC4F0(const Entity* vehicle);                    // 0x825DC4F0
int32_t Vehicle_GetClass_callback_helper_825D8AC0(const Entity* vehicle, const uint32_t* key); // 0x825D8AC0
bool Vehicle_HasEnergyShield(const Entity* vehicle, const VehicleBlock* block);                // 0x825D9C00
void Vehicle_SpawnDestructionDerbyDestroyedEffect(Entity* vehicle);                            // 0x825DA550
bool Vehicle_shared_821D3648(VehicleBlock* block, float damage);                               // 0x821D3648
void Vehicle_shared_825DA988(Entity* vehicle, VehicleBlock* block, float damage, const Vec4* normal,
                             bool spread, const CollisionContact* contact); // 0x825DA988
void Vehicle_shared_helper(Entity* vehicle, VehicleBlock* block, const Vec4* normal, float damage,
                           uint8_t depth, InlineArray* visited); // 0x825DADF0
void Vehicle_SpawnInvulnerableEffect(Entity* vehicle);           // 0x825DAAE0
int Vehicle_util_callback(const void* a, const void* b);         // 0x822A2678
void Vehicle_util_822A0878(Entity* vehicle);                     // 0x822A0878
void Vehicle_GetClass_callback_helper_825DAC70(Entity* vehicle); // 0x825DAC70
void Vehicle_GetClass_callback_helper_825DB100(Entity* vehicle, float dt); // 0x825DB100
void Vehicle_GetClass_callback_helper_825DB288(Entity* vehicle, float dt); // 0x825DB288
void Vehicle_GetClass_callback_helper_825DB3C0(Entity* vehicle);           // 0x825DB3C0
void Vehicle_GetClass_callback_helper_825DB658(Entity* vehicle, const InlineArray* attached); // 0x825DB658
// Adds the vehicle and those its blocks connect it to.
void Vehicle_CollectAttachedVehicles(Entity* vehicle, InlineArray* list, int32_t depth); // 0x825DB958

// vehicle_step.cpp
void Actuator_Disable(Entity_310* hold, Entity* entity, void* body, Actuator* actuator); // 0x822AAF90
void avatar_UpdateKeyframedMotion(Entity* entity);                       // 0x822ACB08, by its keyframedCount
void Common_util_82334800(Actuator* actuator, const Vec4& rotation);     // 0x82334800, turns it only
void Vehicle_shared(Entity* vehicle);                                    // 0x821D65D8, puts the waiting riders in
void Vehicle_GetClass_callback_helper_821D6068(Entity* vehicle);         // 0x821D6068, vehicleState for the step
void Vehicle_GetClass_callback_helper_8223F618(Entity* vehicle);         // 0x8223F618, fires its blocks
bool Vehicle_ConsumeResource(Entity* vehicle, int32_t resource, float amount); // 0x82246278, false when it lacks it
void Vehicle_GetClass_callback_helper(Entity* vehicle);                  // 0x821D56A0, its attached vehicles
void Vehicle_GetClass_callback_helper_821E2970(Entity* vehicle);         // 0x821E2970, its blocks' ambient light
void Vehicle_GetClass_callback_helper_8223ECC8(Entity* vehicle, float dt); // 0x8223ECC8, its contacts
void Vehicle_GetClass_callback_helper_8223E7F0(Entity* vehicle);         // 0x8223E7F0, counts its turns
int32_t Vehicle_util_82216C78(Entity* vehicle, const Vec4* direction);   // 0x82216C78, 0 front, 1 left, 2 right, 3 rear
void Vehicle_GetClass_callback_helper_821E2A98(Entity* vehicle, float dt); // 0x821E2A98, its parts' second step
void Vehicle_GetClass_callback_helper_821D5D98(Entity* vehicle);         // 0x821D5D98, its body's rider properties
void Vehicle_GetClass_callback_helper_821D5868(Entity* vehicle, float dt); // 0x821D5868, held by an editor or a mover
void Vehicle_GetClass_callback_helper_8224E7D0(Entity* vehicle);         // 0x8224E7D0, follows its cutscene actor
Vec4 Vehicle_GetClass_callback_helper_825E73F8(Entity* vehicle, const Vec4& rotation); // 0x825E73F8
int32_t Vehicle_GetClass_callback_helper_825E7580(Entity* vehicle, const Vec4* position); // 0x825E7580
void Vehicle_GetClass_callback_helper_825E7658(Entity* vehicle);         // 0x825E7658, its driver's stick follows
bool Vehicle_util_825E9480(Entity* vehicle, float a, float b);           // 0x825E9480, rumbles its driver's pad
void Vehicle_SpawnDisabledSparks(Entity* vehicle, float chance);         // 0x825E9530
void Vehicle_GetClass_callback_helper_825E9710(Entity* vehicle);         // 0x825E9710, makes its buoyancyListener
void Vehicle_GetClass_callback_helper_825E97B8(Entity* vehicle);         // 0x825E97B8, makes its specospyAction
void Vehicle_GetClass_callback_helper_825E9920(Entity* vehicle);         // 0x825E9920, moves its keyframed body
void Vehicle_GetClass_callback_helper_8224E5A8(Entity* vehicle);         // 0x8224E5A8, those three as they're wanted
void Vehicle_GetClass_callback_helper_8224E280(Entity* vehicle);         // 0x8224E280, its cars' vehicleState bits
void Vehicle_GetClass_callback_helper_8224EDF0(Entity* vehicle);         // 0x8224EDF0, splits its loose groups off
float Vehicle_GetClass_callback_helper_822BABA8(const Entity* vehicle);  // 0x822BABA8, its speed forward
void Vehicle_GetClass_callback_helper_82241E00(Entity* vehicle, GameWorld* world, float dt); // 0x82241E00

// A search for the angle nearest one of several, by index.
struct AngleSearch
{
    float wantedAngle;      // 0x00, the angle looked for
    int32_t candidateCount; // 0x04, the candidates so far
    int32_t bestIndex;      // 0x08, the best one's index
    float bestAngle;        // 0x0C, and its angle
};
void AngleSearch_ConsiderCandidate(AngleSearch* search, float angle); // 0x82369950
