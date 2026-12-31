#include "game/vehicle_block_jet.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/anim_player.h"
#include "game/asset_handlers.h"
#include "game/avatar_projectile.h"
#include "game/avatars_misc_util.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/garage_block_sets.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/render_graph.h"
#include "game/replay_recorder.h"
#include "game/replay_saving.h"
#include "game/script_conditions.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_core.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/vehicle_surfaces.h"
#include "game/world_query.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kJetEngineKind = 8; // its blocks' kind
constexpr int32_t kResourceUsed = 0;
constexpr int32_t kResourceFuel = 2;
constexpr int32_t kDriverPart = 2;
constexpr uint32_t kHitByEmp = 1; // the vehicle's vehicleFlags
constexpr int32_t kNoBone = 0xFF;
constexpr int32_t kRoleFirst = 77;
constexpr int32_t kRoleSecond = 78;
constexpr int32_t kRunningState = 1;
constexpr int32_t kStoppedState = 3;
constexpr uint8_t kSwitchValue = 2; // the model value of its blades unfolded
constexpr float kNoValue = -1.0f;
constexpr float kSwitchTime = 0.60000002f;
constexpr float kUpright = 0.99000001f;
constexpr float kLeastPush = 0.0099999998f;
constexpr float kQuarterTurn = 1.5707964f;
constexpr float kTurn = 6.2831855f;

// The settings its editor offers, as vehicleBlockJetEngine_GetThrustDirection takes them.
constexpr int32_t kSettingAutomatic = 0;
constexpr int32_t kSettingPush = 5;
constexpr int32_t kSettingPull = 6;

// 0x820FECA8
const ComponentInfoSetting kPropellerSettings[3] = {
    {"setting_automatic", kSettingAutomatic},
    {"setting_proppush", kSettingPush},
    {"setting_proppull", kSettingPull},
};

class JetEngineBoneHook final : public AnimBoneHook
{
public:
    // 0x826141C0
    void PlaceBone(const RenderGraph*, uint32_t, void* context, const Matrix44* parent, const Matrix44* local,
             Matrix44* out) const override
    {
        Matrix44 move, rotation, own;
        Matrix_Translation(&move, local->r[3].x, local->r[3].y, local->r[3].z);
        Matrix_RotationAxis(&rotation, 'z', *static_cast<const float*>(context));
        Matrix_MultiplyReversed(&move, &rotation, &own);
        Matrix_MultiplyReversed(parent, &own, out);
    }
};
const JetEngineBoneHook kJetEngineBoneHook{}; // 0x82D9F5E8

VehicleBlockJetEngine* Jet(VehicleBlock* block)
{
    return static_cast<VehicleBlockJetEngine*>(block);
}

HavokReferencedObject* AllocHavokObject(int32_t size, int32_t memoryClass)
{
    auto* const object =
        static_cast<HavokReferencedObject*>(hkThreadMemory_allocateChunk(t_havokThreadMemory, size, memoryClass));
    object->memSizeAndFlags = static_cast<uint16_t>(size);
    return object;
}

// The model value that shows the way it pushes.
uint8_t SettingValue(const VehicleBlockJetEngine* self)
{
    return self->hasSwitch ? 3 : 1;
}

bool IsSwitchedOff(const VehicleBlockJetEngine* self)
{
    return self->hasSwitch && !self->isSwitchedOn;
}

// Whether the vehicle's state has it driven.
bool IsInUse(const VehicleBlockJetEngine* self, const Entity* vehicle)
{
    return self->pushesWithoutFlying || vehicle->engineCount;
}

// How fast the blades turn for a share of all it has.
float TurnSpeed(const VehicleBlockJetEngine* self, float share)
{
    const float speed = (self->fastestTurnSpeed - self->slowestTurnSpeed) * share;
    return share >= 0.0f ? speed + self->slowestTurnSpeed : speed - self->slowestTurnSpeed;
}

float RampSine(float ramp)
{
    return Math_PolynomialSin(ramp * kQuarterTurn);
}

void RemoveEffect(const GameWorld* world, Effect*& effect)
{
    if (!effect)
        return;
    EffectManager_RemoveEffect(world->effectManager, effect);
    effect = nullptr;
}

void SwitchEffects(Effect* const (&effects)[5], bool on)
{
    for (Effect* const effect : effects)
    {
        if (effect && on)
            Effect_Activate(effect);
        else if (effect)
            Effect_Deactivate(effect);
    }
}

// The model's first five effects of the name, null past the last.
void FindEffects(const VehicleBlockJetEngine* self, const char* name, Effect* (&found)[5])
{
    const ModelInstanceEffects* const effects = &self->model->effects;
    std::fill(std::begin(found), std::end(found), nullptr);
    found[0] = LocatorList_FindByName(effects, name);
    for (size_t i = 1; i < std::size(found) && found[i - 1]; ++i)
        found[i] = LocatorList_FindNextByName(effects, name, found[i - 1]);
}

void FindInstances(Effect* const (&effects)[5], EffectInstance* (&found)[5])
{
    for (size_t i = 0; i < std::size(found); ++i)
        found[i] = effects[i] ? effects[i]->instance : nullptr;
}

int32_t FindParameter(const VehicleBlockJetEngine* self, const char* name)
{
    const RenderGraph* const graph = self->model->renderGraph->graph;
    const RenderGraphProperty* property = nullptr;
    if (!RenderGraph_FindAnimProperty(graph, name, 0, &property))
        return -1;
    int32_t index;
    RenderGraph_GetAnimPropertyIndex(graph, property, &index);
    return index;
}

void SetParameter(const VehicleBlockJetEngine* self, int32_t index, float value)
{
    const RenderGraphInstance* const graph = self->model->renderGraph;
    float* bound = nullptr;
    if (RenderGraph_GetPropertyFloat(graph->graph, graph->graphData, index, &bound) && bound)
        *bound = value;
}

// The way it pushes before its setting, turned with the block.
Vec4 TurnedAxis(const VehicleBlockJetEngine* self)
{
    return Quat_Rotate(kBlockTurns[self->turn], Direction(self->localDirection));
}

// Has the flight step its surfaces only while it's switched on.
void SwitchSurfaces(const VehicleBlockJetEngine* self, const Entity* vehicle)
{
    const auto* const flight = static_cast<const VehicleFlight*>(vehicle->controllers[1]);
    if (!flight)
        return;
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        VehicleFlightSurface* const surface = static_cast<VehicleFlightSurface**>(flight->surfaces.data)[i];
        if (surface->blockId == self->id)
            surface->isEnabled = self->isSwitchedOn != 0;
    }
}

// Whether a body that isn't the vehicle's is where its blades go.
bool IsObstructed(const VehicleBlockJetEngine* self, const Entity* vehicle)
{
    class Collector final : public HavokCdBodyPairCollector
    {
    public:
        explicit Collector(const Entity* own) : vehicle(own) {}
        void AddCdBodyPair(const HavokCdBody*, const HavokCdBody* other) override
        {
            while (const HavokCdBody* const parent = HavokCdBody_Parent(other))
                other = parent;
            void* const body = HavokCollidable_Entity(other);
            const void* const owner = body ? HavokEntity_UserData(body) : nullptr;
            if (owner && owner != vehicle)
                found = true;
        }

        const Entity* vehicle;
        bool found = false;
    };
    Collector collector(vehicle);
    HavokPhantom_GetPenetrations(self->bladePhantom, &collector);
    return collector.found;
}

float StepBy(float value, float target, float step)
{
    return value + std::fmin(std::fmax(target - value, -step), step);
}

// The second blades' part of a step, once their wait is over.
void TurnSecond(VehicleBlockJetEngine* self, float ramp, float step)
{
    self->secondBladeRamp = ramp;
    self->secondBladeAngle -= RampSine(ramp) * step;
}

// Its driver left: the blades run down from the speed they had then.
float CoastWithoutDriver(VehicleBlockJetEngine* self, const Entity* vehicle, float dt)
{
    constexpr float kSecondWait = 0.75f;
    if (!(self->undrivenCoastTime > 0.0f))
        return 0.0f;
    self->undrivenCoastTime = std::fmax(self->undrivenCoastTime - vehicle->frameTime, 0.0f);
    const float step = self->undrivenCoastSpeed * dt;
    self->bladeRamp = std::fmax(self->bladeRamp - dt / self->bladeStopTime, 0.0f);
    const float turned = RampSine(self->bladeRamp) * step;
    self->bladeAngle += turned;
    if (self->secondBladeBone != kNoBone && self->undrivenCoastTime > kSecondWait)
    {
        TurnSecond(self, std::fmax(self->secondBladeRamp - dt / (self->bladeStopTime - kSecondWait), 0.0f), step);
        self->secondBladeDelay = kSecondWait;
    }
    return turned;
}

// It has no fuel or is off: the same from the speed it had as that began.
float CoastUnfed(VehicleBlockJetEngine* self, const Entity* vehicle, float dt)
{
    if (!(self->unfedCoastTime > 0.0f))
        return 0.0f;
    self->unfedCoastTime = std::fmax(self->unfedCoastTime - vehicle->frameTime, 0.0f);
    const float step = self->unfedCoastSpeed * dt;
    self->bladeRamp = std::fmax(self->bladeRamp - dt / self->bladeStopTime, 0.0f);
    const float turned = RampSine(self->bladeRamp) * step;
    self->bladeAngle += turned;
    if (self->secondBladeBone != kNoBone)
    {
        if (self->secondBladeDelay > dt)
        {
            self->secondBladeDelay -= dt;
        }
        else
        {
            TurnSecond(self, std::fmax(self->secondBladeRamp - dt / self->bladeStopTime, 0.0f), step);
            self->secondBladeDelay = 0.0f;
        }
    }
    return turned;
}

// Has the throttle follow the vehicle's pitch while its flags ask for that; false leaves it to the driver's.
bool FollowPitch(VehicleBlockJetEngine* self, const Entity* vehicle, float dt, float pitch, float throttle)
{
    constexpr uint32_t kFlagInFlight = 0x400; // of the vehicle's vehicleState
    constexpr uint32_t kFlagHelicopter = 0x2000;
    constexpr float kLeastPitch = 0.39269909f;
    constexpr float kMostPitch = 1.1780972f;
    constexpr float kStalled = -0.30000001f;
    constexpr float kMostThrottle = 1.5f;
    if (!(vehicle->vehicleState & kFlagInFlight) || (vehicle->vehicleState & kFlagHelicopter) || !(throttle >= 0.0f))
        return false;
    const auto* const flight = static_cast<const VehicleFlight*>(vehicle->controllers[1]);
    const float share = flight ? flight->liftToWeight : 0.0f;
    if (share < 1.0f && pitch <= -kLeastPitch)
    {
        const float step = std::clamp(1.0f - share, 0.0f, 1.0f) * self->pitchUpSlowRate * dt;
        self->smoothedThrottle = StepBy(self->smoothedThrottle, kStalled, step);
        return true;
    }
    if (pitch >= kLeastPitch)
    {
        const float step = (Math_Remap(throttle, 0.0f, 1.0f, 0.0f, 0.5f) + 0.5f) * self->pitchDownSpeedRate * dt;
        self->smoothedThrottle = StepBy(self->smoothedThrottle, Math_Remap(pitch, kLeastPitch, kMostPitch, 1.0f, kMostThrottle), step);
        return true;
    }
    return false;
}

// Turns the blades for the throttle, which passes through 0 before they turn the other way.
float RunDriven(VehicleBlockJetEngine* self, float dt, float throttle, bool followed)
{
    constexpr float kRampRate = 0.33333334f;
    float rate;
    if (followed)
    {
        rate = std::fmax(self->smoothedThrottle, 0.0f);
    }
    else
    {
        if ((throttle > 0.0f && !self->pushedForward) || (throttle < 0.0f && self->pushedForward))
            self->isReversing = 1;
        const float step = (self->smoothedThrottle < throttle ? self->throttleUpRate : self->throttleDownRate) * dt;
        self->smoothedThrottle = StepBy(self->smoothedThrottle, self->isReversing ? 0.0f : std::fabs(throttle), step);
        if (self->isReversing && self->smoothedThrottle <= 0.0f)
        {
            self->smoothedThrottle = 0.0f;
            self->isReversing = 0;
        }
        self->pushedForward = throttle >= 0.0f;
        rate = std::fmax(self->smoothedThrottle, -1.0f);
    }
    self->bladeSpeedShare = std::fmin(rate, 1.0f);
    const float step = TurnSpeed(self, self->bladeSpeedShare) * dt;
    self->bladeRamp = std::fmin(dt * kRampRate + self->bladeRamp, 1.0f);
    const float turned = RampSine(self->bladeRamp) * step;
    self->bladeAngle += turned;
    if (self->secondBladeBone != kNoBone)
    {
        if (self->secondBladeDelay > dt)
        {
            self->secondBladeDelay -= dt;
        }
        else
        {
            TurnSecond(self, std::fmin(dt * kRampRate + self->secondBladeRamp, 1.0f), step);
            self->secondBladeDelay = 0.0f;
        }
    }
    return turned;
}

// Opens its nozzles with the thrust, trembling while they're open wide enough.
void StepNozzles(VehicleBlockJetEngine* self, float dt)
{
    constexpr float kWobbleRate = 8.0f;
    constexpr float kOpenRate = 3.0f;
    constexpr float kCloseRate = 2.0f;
    constexpr float kPerThrust = 0.67500001f;
    constexpr float kLeastOpen = 0.30000001f;
    constexpr float kLeastWobble = 0.29000002f;
    constexpr float kWobble = 0.025f;
    if (self->nozzleParameter == -1 && self->secondNozzleParameter == -1)
        return;
    self->nozzleWobble += dt * kWobbleRate;
    if (self->nozzleWobble >= 1.0f)
        self->nozzleWobble -= 1.0f;
    const float open = self->wasDriven ? std::fabs(self->thrustShare) * kPerThrust + kLeastOpen : 0.0f;
    const float rate = self->wasDriven ? kOpenRate : kCloseRate;
    self->nozzleOpening += std::fmin(rate * dt, 1.0f) * (open - self->nozzleOpening);
    const auto wobbled = [self](float turn) {
        const float wobble = self->nozzleOpening < kLeastWobble ? 0.0f : Math_PolynomialSin(turn * kTurn);
        return wobble * kWobble + self->nozzleOpening;
    };
    if (self->nozzleParameter != -1)
        SetParameter(self, self->nozzleParameter, wobbled(self->nozzleWobble));
    if (self->secondNozzleParameter != -1)
        SetParameter(self, self->secondNozzleParameter, wobbled(1.0f - self->nozzleWobble));
}

void ShowBlades(VehicleBlockJetEngine* self, float first, float second)
{
    if (self->bladeBone == kNoBone)
        return;
    vehicleBlock_TurnBone(self, static_cast<uint32_t>(self->bladeBone), kAxisZ, first);
    if (self->secondBladeBone != kNoBone)
        vehicleBlock_TurnBone(self, static_cast<uint32_t>(self->secondBladeBone), kAxisZ, second);
}

Vec4 Min(const Vec4& a, const Vec4& b)
{
    return Vec4{std::fmin(a.x, b.x), std::fmin(a.y, b.y), std::fmin(a.z, b.z), std::fmin(a.w, b.w)};
}

Vec4 Max(const Vec4& a, const Vec4& b)
{
    return Vec4{std::fmax(a.x, b.x), std::fmax(a.y, b.y), std::fmax(a.z, b.z), std::fmax(a.w, b.w)};
}

// Shows what the asset has for the material the ray meets; false when it meets none with an effect.
bool BlowGround(const VehicleBlockJetEngine* self, GameWorld* world, const AssetId* ids, const Vec4& from,
                Vec4 to, Effect** effect, uint8_t* material, Vec4* point)
{
    constexpr uint32_t kLayers = 26;
    projectile::Query query(world);
    query.entry->collisionLayers = kLayers;
    query.Ignore(self->vehicle);
    if (!WorldQuery_CastRayInPhantom(query.entry, &from, &to, self->groundPhantom))
        return false;
    const CastHit& hit = query.First(0);
    const AssetId* const id = &ids[hit.surface];
    if (!*id)
        return false;
    if (hit.surface != *material)
        RemoveEffect(world, *effect);
    *point = MulAdd(hit.normal, 0.5f, hit.position);
    if (*effect)
    {
        Effect* const placed = (*effect)->instance->ownerEffect;
        placed->position = *point;
        placed->placedPosition = *point;
        placed->axis = hit.normal;
        placed->placedAxis = hit.normal;
    }
    else
    {
        *effect = World_SpawnEffect(world, id, point, -1.0f, &hit.normal, nullptr, nullptr, nullptr);
    }
    *material = hit.surface;
    return true;
}
} // namespace

// 0x8260FF78. The Xbox gives its own 2240 bytes.
void vehicleBlockJetEngine_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockJetEngine);
    sizes->paramsSize = sizeof(VehicleBlockJetEngineParams);
}

// 0x8260FF90
const ObjectClass* VehicleBlockJetEngine_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockJetEngine_InitClass>();
}

// 0x8260FFD8
void vehicleBlockJetEngine_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockJetEngine_GetSize;
    table->init = vehicleBlockJetEngine_Init;
    table->destroy = vehicleBlockJetEngine_Destroy;
    table->handleMessage = vehicleBlockJetEngine_HandleMessage;
    table->attachToVehicle = vehicleBlockJetEngine_AttachToVehicle;
    table->detachFromVehicle = vehicleBlockJetEngine_DetachFromVehicle;
    table->update = vehicleBlockJetEngine_Update;
    table->secondUpdate = vehicleBlockJetEngine_SecondUpdate;
    table->enterWorld = vehicleBlockJetEngine_EnterWorld;
    table->leaveWorld = vehicleBlockJetEngine_LeaveWorld;
    table->addShapes = vehicleBlockJetEngine_AddShapes;
    table->onDriverEntered = vehicleBlockJetEngine_OnDriverEntered;
    table->onDriverLeft = vehicleBlockJetEngine_OnDriverLeft;
    table->addToPhysicsLists = vehicleBlockJetEngine_AddToPhysicsLists;
    table->readPhysicsLists = vehicleBlockJetEngine_ReadPhysicsLists;
    table->fire = vehicleBlockJetEngine_Fire;
    table->takeNetPair = vehicleBlockJetEngine_TakeNetPair;
    table->fillNetPair = vehicleBlock_FillNetPairFromSwitch<VehicleBlockJetEngine>;
    table->sendsNetPair = ObjectClass_ReturnOne;
    table->canFire = vehicleBlock_CanFireUnlessEmp;
}

// 0x826100F0
int32_t vehicleBlockJetEngine_Init(Object* object, const ObjCreateParams* created)
{
    constexpr float kDegree = 0.017453292f;
    constexpr float kFirstSwitchDelay = 0.75f;
    constexpr float kReach = 24.1f;
    constexpr uint32_t kGroundFilter = 9;
    constexpr uint32_t kBladeFilter = 2;
    constexpr int32_t kCylinderSize = 0x60;
    constexpr int32_t kPhantomSize = 0x160;
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr int32_t kPhantomMemoryClass = 49;
    constexpr float kBladeRadius = 1.1f;
    constexpr float kBladePadding = 0.05f;
    auto* const self = static_cast<VehicleBlockJetEngine*>(object);
    const auto* const params = static_cast<const VehicleBlockJetEngineParams*>(created);
    self->consumption = params->consumption;
    self->fullThrust = params->fullThrust;
    self->waterThrustScale = params->waterThrustScale;
    self->pushesWithoutFlying = params->pushesWithoutFlying;
    self->hasAdvancedSettings = params->hasAdvancedSettings;
    self->unk540 = params->unk3D8;
    self->runsWhere = params->runsWhere;
    self->canRunHere = 1;
    self->couldRunHere = 0;
    self->switchDelay = kSwitchTime;
    self->hasSwitch = params->hasSwitch;
    self->fuel = params->fuel;
    self->forceOffset = kNowhere;
    self->localDirection = kAxisZ;
    self->startSoundHandle = nullptr;
    self->startSound = params->startSound;
    self->stopSoundHandle = nullptr;
    self->stopSound = params->stopSound;
    self->runningSoundHandle = nullptr;
    self->runningSound = params->runningSound;
    self->switchOnSoundHandle = nullptr;
    self->switchOnSound = params->switchOnSound;
    self->switchOffSoundHandle = nullptr;
    self->switchOffSound = params->switchOffSound;
    self->heardThrottle = 0.0f;
    self->nozzleParameter = FindParameter(self, "NOZZLE");
    self->secondNozzleParameter = FindParameter(self, "NOZZLE1");
    self->nozzleOpening = 0.0f;
    self->nozzleWobble = 0.0f;
    const uint8_t* const roles = Block_BoneRoles(self);
    self->bladeBone = static_cast<int16_t>(roles ? roles[kRoleFirst] : kNoBone);
    self->secondBladeBone = static_cast<int16_t>(roles ? roles[kRoleSecond] : kNoBone);
    self->secondBladeDelay = kFirstSwitchDelay;
    self->bladeSpeedShare = 0.0f;
    self->bladeAngle = 0.0f;
    self->bladeRamp = 0.0f;
    self->secondBladeAngle = 0.0f;
    self->secondBladeRamp = 0.0f;
    self->unfedCoastSpeed = 0.0f;
    self->unfedCoastTime = 0.0f;
    self->undrivenCoastSpeed = 0.0f;
    self->undrivenCoastTime = 0.0f;
    self->unk718 = 0;
    self->unk714 = static_cast<float>(params->unk440) * kDegree;
    self->bladeStopTime = params->bladeStopTime;
    self->unk730 = params->unk43C;
    self->smoothedThrottle = 0.0f;
    self->throttleDownRate = 1.0f / params->throttleDownTime;
    self->throttleUpRate = 1.0f / params->throttleUpTime;
    self->pitchUpSlowRate = 1.0f / params->pitchUpSlowTime;
    self->pitchDownSpeedRate = 1.0f / params->pitchDownSpeedTime;
    self->slowestTurnSpeed = kTurn / params->slowestTurnTime;
    self->fastestTurnSpeed = kTurn / params->fastestTurnTime;
    self->isInWater = 0;
    self->waterChangeDelay = 0.0099999998f;
    self->propellerBlur = params->propellerBlur;
    self->stepsSinceForward = 0;
    self->stepsWithoutThrust = 0;
    self->showsPushDirection = params->showsPushDirection;
    self->isEdited = 0;
    self->wasDriven = 0;
    self->isDriven = 0;
    self->restartsSounds = 0;
    std::memcpy(&self->thrusterEntry, params->thrusterEntry, offsetof(VehicleThrusterEntry, block));
    self->unfoldedModelValue = params->unfoldedModelValue;
    if (self->unfoldedModelValue != kNoValue)
        vehicleBlock_SetModelValue(self, static_cast<uint8_t>(self->unfoldedModelValue), 0);
    self->isUnfolded = 0;
    self->wantsUnfolded = 0;

    const LevelScript* const script = Level_CurrentScript();
    if (!g_isOnline && !(script && script->isReplay && script->replayWasOnline))
    {
        if (params->groundEffects)
            self->groundEffects = static_cast<AssetId*>(Asset_Get(&params->groundEffects, 0));
        if (params->lowGroundEffects)
            self->lowGroundEffects = static_cast<AssetId*>(Asset_Get(&params->lowGroundEffects, 0));
        self->unk888 = params->unk5E4;
        self->unk88C = params->unk5E8;
        if (self->groundEffects || self->lowGroundEffects)
        {
            self->groundBoxMin = Vec4{-kReach, -kReach, -kReach, -kReach};
            self->groundBoxMax = Vec4{kReach, kReach, kReach, kReach};
            self->groundPhantom = static_cast<HavokAabbPhantom*>(
                avatars_misc::NewPhantom(self->groundBoxMin, self->groundBoxMax, kGroundFilter));
        }
    }

    self->ownsAnimPlayer = 0;
    self->isSwitchedOn = 0;
    if (self->hasSwitch || self->unfoldedModelValue != kNoValue)
    {
        Block_ChangeState(self, kStoppedState, 3);
        vehicleBlock_SetModelValue(self, 1, 1);
        vehicleBlock_SetModelValue(self, kSwitchValue, 0);
        const Vec4 back{0.0f, 0.0f, -0.30000001f, 0.0f};
        const Vec4 front{0.0f, 0.0f, 0.30000001f, 0.0f};
        HavokReferencedObject* const shape = hkpCylinderShape_ctor(AllocHavokObject(kCylinderSize, kShapeMemoryClass),
                                                                   &back, &front, kBladeRadius, kBladePadding);
        const Matrix44 transform{
            {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}};
        self->bladePhantom = hkpSimpleShapePhantom_ctor(AllocHavokObject(kPhantomSize, kPhantomMemoryClass), shape,
                                                  &transform, kBladeFilter);
        HavokReferencedObject_RemoveReference(shape);
    }
    if (self->showsPushDirection)
        vehicleBlock_SetModelValue(self, SettingValue(self), 0);

    FindEffects(self, "heatHazeLocator", self->heatHazes);
    FindEffects(self, "Flare", self->flares);
    FindInstances(self->flares, self->flareInstances);
    FindEffects(self, "frontSmoke", self->frontSmokes);
    FindEffects(self, "rearSmoke", self->rearSmokes);
    FindEffects(self, "firingParticlesEffect", self->firingEffects);
    FindInstances(self->firingEffects, self->firingInstances);
    FindEffects(self, "bubbles", self->bubbles);
    return 1;
}

// 0x82610A70
void vehicleBlockJetEngine_Destroy(Object* object)
{
    auto* const self = static_cast<VehicleBlockJetEngine*>(object);
    if (self->bladePhantom)
        hkReferencedObject_removeReference(self->bladePhantom);
    self->bladePhantom = nullptr;
    if (self->groundPhantom)
        hkReferencedObject_removeReference(self->groundPhantom);
    self->groundPhantom = nullptr;
    if (self->groundEffects)
        Asset_Release(self->groundEffects);
    if (self->lowGroundEffects)
        Asset_Release(self->lowGroundEffects);
}

// 0x82610AF0
void vehicleBlockJetEngine_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<VehicleBlockJetEngine*>(object);
    switch (*static_cast<const int32_t*>(message))
    {
    case kVehicleMsgRestartEngineSounds:
        self->restartsSounds = 1;
        break;
    case kVehicleMsgVehicleRemoved:
        for (BlockSoundHandle* const sound : {self->startSoundHandle, self->stopSoundHandle, self->runningSoundHandle, self->switchOnSoundHandle, self->switchOffSoundHandle})
            Block_StopSound(self->vehicle, self, sound);
        RemoveEffect(self->vehicle->world, self->groundEffect);
        RemoveEffect(self->vehicle->world, self->lowGroundEffect);
        break;
    case kVehicleMsgGetAdvancedSettingsList:
        if (self->hasAdvancedSettings)
        {
            auto* const settings = static_cast<VehicleMessageSettingsList*>(message);
            settings->settings = kPropellerSettings;
            settings->settingCount = static_cast<int32_t>(std::size(kPropellerSettings));
        }
        break;
    case kVehicleMsgSetUpModelForSetting:
        if (self->hasAdvancedSettings)
        {
            const auto* const setting = static_cast<const VehicleMessageSettingModel*>(message);
            Vec4 direction;
            const int32_t forward = vehicleBlockJetEngine_GetThrustDirection(self, &direction, setting->setting);
            ModelObjectValues_Set(&setting->model->objectValues, SettingValue(self), forward ? 1 : 2);
        }
        break;
    case kVehicleMsgTickModelForSetting:
        if (self->hasAdvancedSettings && self->bladeBone != kNoBone)
        {
            const auto* const setting = static_cast<const VehicleMessageSettingModel*>(message);
            const Entity* const vehicle = self->vehicle;
            ModelInstance* const model = setting->model;
            Vec4 direction;
            float angle = vehicle->previewPropellerAngle;
            if (vehicleBlockJetEngine_GetThrustDirection(self, &direction, setting->setting))
                angle = -angle;
            auto* const bones = static_cast<EntityBones*>(model->boneSlots[vehicle->world->frameIndex]);
            ModelInstance_TurnBone(model, bones, static_cast<uint32_t>(self->bladeBone), kAxisZ, angle);
            if (self->secondBladeBone != kNoBone)
                ModelInstance_TurnBone(model, bones, static_cast<uint32_t>(self->secondBladeBone), kAxisZ, -angle);
        }
        break;
    case kObjMsgBanjoVehicleBlockBeingEditedChange:
    {
        const int32_t edited = static_cast<const VehicleMessageInt*>(message)->value;
        if (self->hasSwitch)
            self->onRequests += edited ? 1 : -1;
        if (!edited && self->showsPushDirection)
            vehicleBlock_SetModelValue(self, SettingValue(self), 0);
        self->isEdited = edited != 0;
        break;
    }
    case kObjMsgBanjoVehicleBlockGetEditHelperSwitch:
    {
        auto* const helper = static_cast<WorldMessageEditHelperSwitch*>(message);
        helper->modelValue = 0;
        helper->modelValueIndex = SettingValue(self);
        return;
    }
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82610E00. While a replay plays both bones give the pose it recorded.
int32_t vehicleBlockJetEngine_AttachToVehicle(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                    uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x4243003;
    constexpr uint32_t kSwitchedFlags = 0x8010000;
    auto* const self = Jet(block);
    flags |= kSlot5Flags;
    if (self->hasSwitch)
    {
        flags |= kSwitchedFlags;
        if (self->switchDelay > 0.0f)
            ++vehicle->activeCounts[4];
    }
    if (!vehicleBlock_AttachToVehicle(self, vehicle, position, rotation, shift, flags))
        return 0;
    ++(self->pushesWithoutFlying ? vehicle->selfPoweredJetCount : vehicle->engineJetCount);
    vehicle->engineFuelUse += self->consumption;
    vehicle->thirdCapacity += self->fuel;
    vehicle->resourcesLeft[kResourceFuel] = std::fmin(vehicle->resourcesLeft[kResourceFuel] + self->fuel, vehicle->thirdCapacity);
    self->startSoundHandle = Block_MakeSound(vehicle, self->startSound, vehicleBlockJetEngine_UpdateEngineAnimProps);
    self->stopSoundHandle = Block_MakeSound(vehicle, self->stopSound, vehicleBlock_PlaceSoundAtVehicle);
    self->runningSoundHandle = Block_MakeSound(vehicle, self->runningSound, vehicleBlockJetEngine_UpdateEngineAnimProps);
    if (vehicle->blockSounds && self->startSoundHandle)
    {
        if (BlockSoundGroup* const group = self->startSoundHandle->group)
        {
            group->callbackContext = vehicle;
            group->onSlotEmptied = Vehicle_RestartEngineSounds;
        }
    }
    const bool replaying = Block_IsReplaying();
    if (self->hasSwitch)
    {
        if (self->bladeBone != kNoBone && Block_KeepAnimPlayer(self))
        {
            if (replaying)
                Block_HookBone(self, static_cast<uint32_t>(self->bladeBone), kAnimBoneHook, self);
            else
                Block_HookBone(self, static_cast<uint32_t>(self->bladeBone), kJetEngineBoneHook, &self->bladeAngle);
        }
        self->switchOnSoundHandle = Block_MakeSound(vehicle, self->switchOnSound, vehicleBlock_PlaceAndDuckSound);
        self->switchOffSoundHandle = Block_MakeSound(vehicle, self->switchOffSound, vehicleBlock_PlaceAndDuckSound);
    }
    if (replaying && (self->bladeBone != kNoBone || self->secondBladeBone != kNoBone) && Block_KeepAnimPlayer(self))
    {
        AnimPlayer_ClearBoneHooks(self->animPlayer);
        Block_HookBone(self, static_cast<uint32_t>(self->bladeBone), kAnimBoneHook, self);
        Block_HookBone(self, static_cast<uint32_t>(self->secondBladeBone), kAnimBoneHook, self);
    }
    return 1;
}

// 0x82611160
void vehicleBlockJetEngine_DetachFromVehicle(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Jet(block);
    --(self->pushesWithoutFlying ? vehicle->selfPoweredJetCount : vehicle->engineJetCount);
    vehicle->engineFuelUse = std::fmax(vehicle->engineFuelUse - self->consumption, 0.0f);
    vehicle->thirdCapacity -= self->fuel;
    Vehicle_ConsumeResource(vehicle, kResourceFuel, self->fuel);
    Block_DropSound(vehicle, self, self->startSoundHandle);
    Block_DropSound(vehicle, self, self->stopSoundHandle);
    Block_DropSound(vehicle, self, self->runningSoundHandle);
    Block_DropSound(vehicle, self, self->switchOnSoundHandle);
    Block_DropSound(vehicle, self, self->switchOffSoundHandle);
    if (self->unfoldedModelValue != kNoValue)
        vehicleBlock_SetModelValue(self, static_cast<uint8_t>(self->unfoldedModelValue), 0);
    if (self->hasSwitch && self->switchDelay > 0.0f)
        --vehicle->activeCounts[4];
    vehicleBlock_DetachFromVehicle(self, vehicle, world);
}

// 0x8222E850
void vehicleBlockJetEngine_Update(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Jet(block);
    GameWorld* const world = vehicle->world;
    vehicleBlock_Update(self, vehicle, dt);
    const bool fed = Vehicle_ConsumeResource(vehicle, kResourceUsed, std::fabs(self->thrustShare) * self->consumption * dt);
    if ((!fed && self->isFed) || (self->wasSwitchedOn && IsSwitchedOff(self)))
    {
        self->unfedCoastTime = self->bladeStopTime;
        self->unfedCoastSpeed = TurnSpeed(self, self->bladeSpeedShare);
        self->bladeSpeedShare = 0.0f;
        vehicleBlock_SetNamedEffectsRunning(self, world, "nofuel", true, true);
    }
    self->isFed = fed;
    self->wasSwitchedOn = self->isSwitchedOn;

    float depth = 0.0f;
    const bool inWater = vehicleBlock_IsInWater(self, vehicle, &depth);
    const float power = vehicleBlockJetEngine_UpdateWaterThrust(self, dt, inWater);
    Vec4 direction;
    self->facesForward = vehicleBlockJetEngine_GetThrustDirection(self, &direction, static_cast<int32_t>(self->setting));
    const Vec4 turn = kBlockTurns[self->turn];
    const Vec4 position = self->localTransform.r[3];
    self->worldPosition = self->transform.r[3];
    self->worldDirection = Quat_Rotate(vehicle->rotation, Quat_Rotate(turn, Direction(direction)));
    const Vec4 push = Scale(direction, power);
    const bool enabled = !IsSwitchedOff(self) && self->canRunHere && fed;
    self->thrustShare = Vehicle_RequestBlockForce(vehicle, self->id, &self->forceOffset, &push, &turn, &position, 0, 0,
                                            self->pushesWithoutFlying ? 0.0f : self->thrusterEntry.thrustShare, enabled, &self->forcePoint,
                                            &self->pointForce, &self->bodyForce, &self->torque);
    self->currentThrust = self->thrustShare * power;
    self->pointForceLength = Length3(self->pointForce);
    self->bodyForceLength = Length3(self->bodyForce);
    self->torqueLength = Length3(self->torque);
    if (!Vehicle_CountRiders(vehicle, kDriverPart))
    {
        self->thrustShare = 0.0f;
        self->currentThrust = 0.0f;
    }
    // What a flying vehicle's driver set only shows, and pushes nothing by itself.
    if (self->driverThrustShare != 0.0f)
    {
        self->thrustShare = self->driverThrustShare;
        self->currentThrust = self->driverThrustShare * power;
    }
    vehicleBlockJetEngine_UpdateThrustEffects(self, world);
    float angles[3];
    Entity_GetWorldAngles(vehicle, angles);
    vehicleBlockJetEngine_UpdateBlades(self, vehicle, dt, angles[0], self->thrustShare, depth, inWater);
    if (self->driverThrustShare != 0.0f)
    {
        self->thrustShare = 0.0f;
        self->currentThrust = 0.0f;
    }
    if (self->isEdited && self->showsPushDirection)
        vehicleBlock_SetModelValue(self, SettingValue(self), vehicle->isPickedUp ? 0 : self->facesForward ? 1 : 2);

    if (IsInUse(self, vehicle))
    {
        const auto start = [&] {
            Block_StopSound(vehicle, self, self->stopSoundHandle);
            Block_QueueAtVehicle(vehicle, self, self->startSoundHandle);
        };
        if (self->restartsSounds)
        {
            if (self->wasDriven && self->isDriven && Vehicle_CountRiders(vehicle, kDriverPart) > 0)
                start();
            self->restartsSounds = 0;
        }
        else if (self->isDriven != self->wasDriven)
        {
            if (self->isDriven)
                start();
            else
                vehicleBlockJetEngine_StopEngineSounds(vehicle, self);
            self->wasDriven = self->isDriven;
        }
        else if (self->isDriven && !Vehicle_IsBlockSoundPlaying(vehicle, self, self->startSoundHandle) &&
                 !Vehicle_IsBlockSoundPlaying(vehicle, self, self->runningSoundHandle))
        {
            Block_PlayAtBlock(vehicle, self, self->runningSoundHandle);
        }
    }

    const bool stalled = self->smoothedThrottle < 0.0f && !IsSwitchedOff(self);
    if (stalled != (self->stallEffectsRun != 0))
    {
        vehicleBlock_SetNamedEffectsRunning(self, world, "stall", stalled, stalled);
        self->stallEffectsRun = stalled;
    }
    Block_TakeNetPair(self, vehicle);
}

// 0x8223FF30. The machine whose vehicle it is gives it the force; its shapes follow its switch.
void vehicleBlockJetEngine_SecondUpdate(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Jet(block);
    void* const body = vehicle->rigidBody;
    if (body && HavokEntity_World(body) && (vehicle->world->levelNumber != 1 || vehicle->isProbeInWater) &&
        (vehicle->netObject ? NetObj_IsLocal(vehicle->netObject) : vehicle->isLocal != 0))
    {
        const float speedLimit = vehicle->driveSummary.topSpeed;
        const float wingLimit = vehicle->driveSummary.thrusterTopSpeed;
        if (self->pointForceLength > 0.0f)
        {
            const Vec4 way = Scale(self->pointForce, 1.0f / self->pointForceLength);
            const float amount =
                std::fmin(RigidBody_GetTopSpeedFade(body, &way, speedLimit, wingLimit),
                          Vehicle_GetSpinLimitShare(vehicle, body, &way, &self->forcePoint));
            if (amount > 0.0f)
            {
                const Vec4 point = self->forcePoint;
                const Vec4 force = Scale(self->pointForce, amount);
                hkpEntity_Activate(body);
                HavokMotion_ApplyPointForce(HavokEntity_Motion(body), dt, &force, &point);
            }
        }
        if (self->bodyForceLength > 0.0f)
        {
            const Vec4 way = Scale(self->bodyForce, 1.0f / self->bodyForceLength);
            const float amount = RigidBody_GetTopSpeedFade(body, &way, speedLimit, wingLimit);
            if (amount > 0.0f)
            {
                const Vec4 force = Scale(self->bodyForce, amount);
                HavokRigidBody_ApplyForce(body, dt, &force);
            }
        }
        if (self->torqueLength > 0.0f)
        {
            Matrix44 transform;
            hkpMotion_approxTransformAt(HavokEntity_Motion(body), hkpWorld_GetCurrentTime(HavokEntity_World(body)), &transform);
            const Vec4 own = Direction(self->torque);
            Vec4 torque;
            hkVector4_setRotatedDir(&torque, &transform, &own);
            HavokRigidBody_ApplyTorque(body, dt, &torque);
        }
    }
    vehicleBlockJetEngine_UpdateGroundEffects(self, vehicle->world);
    if (self->bladePhantom)
        vehicleBlockJetEngine_PlaceBladePhantom(self);

    if (self->hasSwitch)
    {
        if (self->nextSwitchState != self->switchState)
        {
            self->switchState = self->nextSwitchState;
            self->onRequests += self->switchState ? 1 : -1;
        }
        if (self->isSwitchedOn ? self->onRequests <= 0 : self->onRequests > 0)
            vehicleBlockJetEngine_ToggleSwitch(vehicle, self);
        if (self->switchDelay > 0.0f)
        {
            self->switchDelay = std::fmax(self->switchDelay - vehicle->frameTime, 0.0f);
            if (self->switchDelay == 0.0f)
                --vehicle->activeCounts[4];
        }
    }

    const bool on = self->hasSwitch && self->isSwitchedOn;
    if ((self->unfoldedModelValue != kNoValue || on) && self->wantsUnfolded != self->isUnfolded)
    {
        const uint8_t value = on ? kSwitchValue : static_cast<uint8_t>(self->unfoldedModelValue);
        if (self->wantsUnfolded)
        {
            vehicleBlock_SetModelValue(self, value, on ? 0 : 1);
            self->isUnfolded = 1;
        }
        else if (!IsObstructed(self, vehicle))
        {
            vehicleBlock_SetModelValue(self, value, on ? 1 : 0);
            self->isUnfolded = 0;
        }
    }
    vehicleBlock_UpdateShapeCollision(self, vehicle, dt);
}

// 0x826112E0. It raises the vehicle's byte 0xDED where vehicleBlockJetEngine_LeaveWorld lowers 0xDD8, as on the Xbox.
void vehicleBlockJetEngine_EnterWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Jet(block);
    if (self->bladePhantom)
    {
        vehicleBlockJetEngine_PlaceBladePhantom(self);
        if (world->physics.havokWorld)
            hkpWorld_AddPhantom(world->physics.havokWorld, self->bladePhantom);
    }
    if (self->groundPhantom)
    {
        hkpWorld_AddPhantom(t_threadContext.world, self->groundPhantom);
        HavokWorldObject_SetUserData(self->groundPhantom, vehicle);
    }
    if (std::fabs(TurnedAxis(self).y) > kUpright)
        ++vehicle->activeCounts[2];
    vehicleBlock_EnterWorld(self, vehicle, world);
}

// 0x82611458
void vehicleBlockJetEngine_LeaveWorld(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Jet(block);
    if (self->bladePhantom && HavokPhantom_World(self->bladePhantom) && world->physics.havokWorld)
        hkpWorld_RemovePhantom(world->physics.havokWorld, self->bladePhantom);
    if (std::fabs(TurnedAxis(self).y) > kUpright)
        --vehicle->selfPoweredJetCount;
    if (self->groundPhantom)
    {
        HavokWorldObject_SetUserData(self->groundPhantom, nullptr);
        if (void* const physics = HavokPhantom_World(self->groundPhantom))
            hkpWorld_RemovePhantom(physics, self->groundPhantom);
    }
    vehicleBlock_LeaveWorld(self, vehicle, world);
}

// 0x82611600
void vehicleBlockJetEngine_AddShapes(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Jet(block);
    vehicleBlock_AddShapes(self, vehicle);
    Vector3_Store(self->thrusterEntry.position, self->localTransform.r[3]);
    Vector3_Zero(self->thrusterEntry.direction);
    self->thrusterEntry.block = self;
    self->thrusterEntry.strength = 0.0f;
}

// 0x826116B8
void vehicleBlockJetEngine_OnDriverEntered(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Jet(block);
    vehicleBlock_OnDriverEntered(self, vehicle);
    self->isDriven = !IsSwitchedOff(self) && vehicle->fuelCapacity > 0.0f && IsInUse(self, vehicle);
    if (!self->isDriven && self->pushesWithoutFlying)
        Block_ChangeState(self, 0, 3);
    const GameWorld* const world = vehicle->world;
    if (self->isDriven && world)
    {
        vehicleBlock_SetNamedEffectsRunning(self, world, "startup", true, true);
        vehicleBlock_SetNamedEffectsRunning(self, world, "running", true, false);
    }
    self->wantsUnfolded = 1;
}

// 0x826118A0
void vehicleBlockJetEngine_OnDriverLeft(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Jet(block);
    vehicleBlock_OnDriverLeft(self, vehicle);
    self->undrivenCoastTime = self->bladeStopTime;
    self->undrivenCoastSpeed = TurnSpeed(self, self->bladeSpeedShare);
    self->bladeSpeedShare = 0.0f;
    self->isDriven = 0;
    if (const GameWorld* const world = vehicle->world)
    {
        for (const char* const name : {"startup", "running", "nofuel", "stall"})
            vehicleBlock_SetNamedEffectsRunning(self, world, name, false, false);
    }
    self->wantsUnfolded = 0;
    if (self->pushesWithoutFlying)
        vehicleBlock_SetAnimMode(self, 0);
}

// 0x826119A8
void vehicleBlockJetEngine_AddToPhysicsLists(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    auto* const self = Jet(block);
    Vec4 direction;
    vehicleBlockJetEngine_GetThrustDirection(self, &direction, static_cast<int32_t>(self->setting));
    Vector3_Store(self->thrusterEntry.direction, Quat_Rotate(kBlockTurns[self->turn], Direction(direction)));
    *static_cast<VehicleThrusterEntry*>(InlineArray_Push(&lists->thrusters)) = self->thrusterEntry;
}

// 0x82611AE0
void vehicleBlockJetEngine_ReadPhysicsLists(VehicleBlock* block, VehiclePhysicsLists*)
{
    const auto* const self = Jet(block);
    if (self->hasSwitch)
        SwitchSurfaces(self, self->vehicle);
}

// 0x82611B50
void vehicleBlockJetEngine_Fire(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Jet(block);
    if (self->hasSwitch && !vehicle->activeCounts[4] && !(vehicle->vehicleFlags & kHitByEmp))
        self->nextSwitchState = !self->switchState;
}

// 0x82611B88
void vehicleBlockJetEngine_TakeNetPair(VehicleBlock* block, Entity*, int32_t* pair)
{
    Jet(block)->nextSwitchState = pair[0];
}

// 0x82611BB0
void vehicleBlockJetEngine_UpdateEngineAnimProps(BlockSoundHandle* handle, int32_t, VehicleBlock* block,
                                                 Vec4* position)
{
    constexpr float kLeastBank = 0.19634955f;
    constexpr float kHalfTurn = 3.1415927f;
    constexpr float kMostAngle = 90.0f;
    constexpr float kWhole = 100.0f;
    constexpr float kLeastThrottle = -0.30000001f;
    constexpr float kMostThrottle = 1.5f;
    constexpr float kLeastSlider = -30.0f;
    constexpr float kMostSlider = 150.0f;
    auto* const self = Jet(block);
    Entity* const vehicle = self->vehicle;
    float angles[3];
    Entity_GetWorldAngles(vehicle, angles);
    float bank = 0.0f;
    float pitch = 0.0f;
    float throttle = 0.0f;
    if (vehicle->aimedWeaponCount)
    {
        throttle = Math_Remap(self->heardThrottle, 0.0f, 1.0f, 0.0f, kWhole);
    }
    else
    {
        const float roll = std::fabs(angles[2]);
        if (roll > kQuarterTurn)
            bank = Math_Remap(roll, kQuarterTurn, kHalfTurn, kMostAngle, 0.0f);
        else if (roll > kLeastBank)
            bank = Math_Remap(roll, 0.0f, kQuarterTurn, 0.0f, kMostAngle);
        pitch = Math_Remap(angles[0], -kQuarterTurn, 0.0f, kMostAngle, 0.0f);
        const auto heard = [&](float value) {
            return Math_Remap(value, kLeastThrottle, kMostThrottle, kLeastSlider, kMostSlider);
        };
        if (self->bladeSpeedShare < 0.0f)
            throttle = Math_Remap(std::fabs(self->smoothedThrottle), 0.0f, 1.0f, 0.0f, kWhole);
        else if (vehicle->resourcesLeft[kResourceUsed] == 0.0f)
            throttle = self->unfedCoastTime > 0.0f ? heard(self->smoothedThrottle * self->bladeRamp) : 0.0f;
        else if (std::fabs(self->thrustShare) >= kLeastPush)
            throttle = heard(self->smoothedThrottle);
    }
    const float chameleon = Math_Remap(vehicle->chameleonEngine, 0.0f, 1.0f, 0.0f, kWhole);

    const auto set = [&](const char* name, float value, float& last) {
        constexpr float kChange = 0.0099999998f;
        if (value >= last - kChange && value <= last + kChange)
            return;
        Block_SetSlider(vehicle, self, handle, name, value);
        last = value;
    };
    set("engine_prop_bankangle", bank, self->lastBankSlider);
    set("engine_prop_pitchangle", pitch, self->lastPitchSlider);
    set("engine_throttle_prop", throttle, self->lastThrottleSlider);
    set("chameleon_engine", chameleon, self->lastChameleonSlider);
    *position = vehicle->position;
}

// 0x82611EE0. By itself one facing backwards on the vehicle pushes forwards still.
int32_t vehicleBlockJetEngine_GetThrustDirection(const VehicleBlockJetEngine* self, Vec4* out, int32_t kind)
{
    if (!self->hasAdvancedSettings)
        kind = kSettingPull;
    *out = self->localDirection;
    const bool backwards =
        kind == kSettingPush || (kind == kSettingAutomatic && !(TurnedAxis(self).z >= -kUpright));
    if (!backwards)
        return 1;
    *out = Scale(self->localDirection, -1.0f);
    return 0;
}

// 0x82612020. While the vehicle is edited its blades show the editor's angle in place of their own.
void vehicleBlockJetEngine_UpdateBlades(VehicleBlockJetEngine* self, Entity* vehicle, float dt, float pitch, float throttle,
                          float depth, bool inWater)
{
    constexpr float kBlurPerAngle = 10.0f;
    constexpr float kLeastBubbleBlur = 2.0f;
    constexpr float kLeastBubbleDepth = 5.0f;
    float turned;
    if (!Vehicle_CountRiders(vehicle, kDriverPart))
    {
        turned = CoastWithoutDriver(self, vehicle, dt);
        self->unk718 = 0;
    }
    else
    {
        const bool followed = FollowPitch(self, vehicle, dt, pitch, throttle);
        if (vehicle->resourcesLeft[kResourceUsed] == 0.0f || !IsInUse(self, vehicle) || IsSwitchedOff(self))
        {
            turned = CoastUnfed(self, vehicle, dt);
            self->unk718 = 0;
        }
        else
        {
            turned = RunDriven(self, dt, throttle, followed);
            self->unk718 = self->unk714 != 0.0f;
        }
    }
    self->bladeAngle = WrapAngle(self->bladeAngle);
    self->secondBladeAngle = WrapAngle(self->secondBladeAngle);
    ShowBlades(self, self->bladeAngle, self->secondBladeAngle);

    if (dt > 0.0f)
    {
        const float blur = turned * kBlurPerAngle;
        vehicleBlockJetEngine_SetPropellerBlurParams(self, vehicle, blur);
        if (Effect* const bubbles = self->bubbles[0])
            bubbles->isActive = blur > kLeastBubbleBlur && inWater && depth > kLeastBubbleDepth;
    }
    StepNozzles(self, dt);

    if (vehicle->editorCount > 0)
    {
        self->bladeAngle = 0.0f;
        if (vehicle->fuelCapacity != 0.0f && IsInUse(self, vehicle))
            self->bladeAngle = self->facesForward ? vehicle->previewPropellerAngle : -vehicle->previewPropellerAngle;
        self->secondBladeAngle = -self->bladeAngle;
        ShowBlades(self, self->bladeAngle, -self->secondBladeAngle);
    }
    if (vehicle->aimedWeaponCount)
    {
        constexpr float kMostTilt = 0.52359879f;
        constexpr float kPerRise = -0.055555556f;
        const float tilt = Math_Remap(pitch, -kMostTilt, kMostTilt, -1.0f, 1.0f);
        const float rise = std::fmin(std::fmax(vehicle->velocity.y * kPerRise, -1.0f), 1.0f);
        const float most = rise >= 0.0f ? std::fmax(tilt, rise) : std::fmin(tilt, rise);
        const float asked = RandomUnit() * 0.1f + most * 0.32499999f + 0.55000001f;
        self->heardThrottle += (asked - self->heardThrottle) * Frame_ShareOver(0.1f, dt);
    }
}

// 0x82612908
void vehicleBlockJetEngine_SetPropellerBlurParams(const VehicleBlockJetEngine* self, const Entity* vehicle, float blur)
{
    constexpr int32_t kParamBlur = 9;
    constexpr int32_t kParamRadius = 10;
    constexpr char kName[] = "propellerBlur";
    if (!vehicle->world->effectManager)
        return;
    const ModelInstanceEffects* const effects = &self->model->effects;
    for (EffectInstance* effect = LocatorList_FindInstanceByName(effects, kName); effect;)
    {
        effect->SetParameter(kParamBlur, std::bit_cast<uint32_t>(blur * 0.1f));
        effect->SetParameter(kParamRadius, std::bit_cast<uint32_t>(self->propellerBlur));
        const Effect* const next = LocatorList_FindNextByName(effects, kName, effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}

// 0x826129D8
void vehicleBlockJetEngine_StopEngineSounds(Entity* vehicle, VehicleBlockJetEngine* self)
{
    if (self->startSoundHandle && Vehicle_IsBlockSoundPlaying(vehicle, self, self->startSoundHandle))
    {
        Block_StopSound(vehicle, self, self->startSoundHandle);
        Block_PlayAtBlock(vehicle, self, self->stopSoundHandle);
    }
    Block_StopSound(vehicle, self, self->runningSoundHandle);
}

// 0x82612AB8. Going into water or out of it counts once it has been there a third of a second.
float vehicleBlockJetEngine_UpdateWaterThrust(VehicleBlockJetEngine* self, float dt, bool inWater)
{
    constexpr float kRate = 3.0f;
    constexpr int32_t kOutOfWater = 0;
    constexpr int32_t kInWater = 1;
    self->couldRunHere = self->canRunHere;
    if (inWater != (self->isInWater != 0))
    {
        self->waterChangeDelay -= dt * kRate;
        if (self->waterChangeDelay <= 0.0f)
        {
            self->isInWater = inWater;
            self->waterChangeDelay = 1.0f;
            if (self->runsWhere == kOutOfWater)
                self->canRunHere = !inWater;
            else if (self->runsWhere == kInWater)
                self->canRunHere = inWater;
        }
    }
    else
    {
        self->waterChangeDelay = 1.0f;
    }
    return self->isInWater ? self->waterThrustScale * self->fullThrust : self->fullThrust;
}

// 0x82612C88. It won't unfold into something: then every one on the vehicle is asked off again.
void vehicleBlockJetEngine_ToggleSwitch(Entity* vehicle, VehicleBlockJetEngine* self)
{
    constexpr uint32_t kReplaySwitched = 128;
    if (!self->isSwitchedOn && vehicle->editorCount <= 0 && !vehicle->isPickedUp && IsObstructed(self, vehicle))
    {
        Vehicle_SwitchOffJetEngines(vehicle);
        return;
    }
    self->isSwitchedOn = !self->isSwitchedOn;
    PlayerRewinds_AddVehicleFlags(PlayerRewinds_Get(), vehicle, kReplaySwitched);
    SwitchSurfaces(self, vehicle);
    if (self->switchDelay == 0.0f)
        ++vehicle->activeCounts[4];
    self->switchDelay = kSwitchTime;
    if (!Vehicle_CountRiders(vehicle, kDriverPart) || !self->isSwitchedOn)
        vehicleBlock_SetModelValue(self, kSwitchValue, static_cast<uint8_t>(self->isSwitchedOn));

    const GameWorld* const world = vehicle->world;
    BlockSoundHandle* played;
    if (self->isSwitchedOn)
    {
        self->isDriven =
            Vehicle_CountRiders(vehicle, kDriverPart) > 0 && vehicle->fuelCapacity > 0.0f && vehicle->engineCount;
        vehicleBlock_SetAnimMode(self, 0);
        Block_ChangeState(self, kRunningState, 3);
        vehicleBlock_SetNamedEffectsRunning(self, world, "propellerBlur", true, false);
        Block_StopSound(vehicle, self, self->switchOffSoundHandle);
        played = self->switchOnSoundHandle;
    }
    else
    {
        self->isDriven = 0;
        vehicleBlock_SetAnimMode(self, 0);
        Block_ChangeState(self, kStoppedState, 3);
        for (const char* const name : {"startup", "running", "nofuel", "stall", "propellerBlur"})
            vehicleBlock_SetNamedEffectsRunning(self, world, name, false, false);
        Block_StopSound(vehicle, self, self->switchOnSoundHandle);
        played = self->switchOffSoundHandle;
    }
    Block_PlayAtVehicle(vehicle, self, played);
    Block_SetSlider(vehicle, self, played, "editing_duck", vehicle->editingDuck);
}

// 0x82613268. Smokes behind as it pushes, or in front as it brakes; the smoke behind lasts some steps longer.
void vehicleBlockJetEngine_UpdateThrustEffects(VehicleBlockJetEngine* self, const GameWorld* world)
{
    constexpr uint32_t kSmokeSteps = 10;
    constexpr uint32_t kFlareSteps = 30;
    constexpr int32_t kFlareStart = 5;
    constexpr int32_t kParticlesStart = 6;
    if (!self->model || !world || !world->effectManager)
        return;
    if (self->wasDriven)
        Effect_Activate(self->heatHazes[0]);
    else
        Effect_Deactivate(self->heatHazes[0]);

    if (self->thrustShare > 0.0f && !self->vehicle->isRewinding)
    {
        SwitchEffects(self->rearSmokes, true);
        for (EffectInstance* const flare : self->flareInstances)
        {
            if (flare && self->stepsSinceForward > kFlareSteps)
                flare->SetParameter(kFlareStart, 0);
        }
        for (EffectInstance* const particles : self->firingInstances)
        {
            if (particles)
                particles->SetParameter(kParticlesStart, 0);
        }
        SwitchEffects(self->frontSmokes, false);
        self->stepsSinceForward = 0;
        self->stepsWithoutThrust = 0;
        return;
    }
    ++self->stepsSinceForward;
    if (self->thrustShare < 0.0f)
    {
        SwitchEffects(self->rearSmokes, false);
        SwitchEffects(self->frontSmokes, true);
        return;
    }
    if (self->stepsWithoutThrust > kSmokeSteps)
    {
        SwitchEffects(self->rearSmokes, false);
        SwitchEffects(self->frontSmokes, false);
    }
    ++self->stepsWithoutThrust;
}

// 0x82613490. What it blows up from the ground behind it; where that finds nothing a second ray looks a little lower.
// The Xbox then asks vehicleBlockJetEngine_IsRayEndUnderWater about that ray and ignores the answer.
void vehicleBlockJetEngine_UpdateGroundEffects(VehicleBlockJetEngine* self, GameWorld* world)
{
    constexpr float kRange = 19.1f;
    constexpr float kLowRange = 6.0f;
    constexpr float kLowAngle = -0.40000001f; // flt_82DA32DC
    constexpr float kNear = 13.0f;
    constexpr float kFar = 19.0f;
    constexpr float kBoxMargin = 2.0f;
    const Entity* const driver = Vehicle_GetDriver(self->vehicle);
    if (!self->groundEffects || !driver || !Entity_IsLocalHumanPlayer(driver))
    {
        RemoveEffect(world, self->groundEffect);
        RemoveEffect(world, self->lowGroundEffect);
        return;
    }
    const float sign = self->thrustShare >= 0.0f ? 1.0f : -1.0f;
    const Vec4 way = Scale(self->worldDirection, -sign);
    const Vec4 origin = self->transform.r[3];
    const Vec4 start = MulAdd(way, self->boxReach, origin);
    const Vec4 end = MulAdd(way, self->boxReach + kRange, origin);
    const auto inBox = [self](const Vec4& point) { return Max(Min(point, self->groundBoxMax), self->groundBoxMin); };
    const Vec4 from = inBox(start);
    bool found = false;
    bool foundLow = false;
    Vec4 point;
    if (self->thrustShare > kLeastPush &&
        BlowGround(self, world, self->groundEffects, from, inBox(end), &self->groundEffect, &self->groundMaterial, &point))
    {
        if (self->groundEffect)
            self->groundEffect->strength = Math_Remap(Length3(Sub(point, start)), kNear, kFar, 1.0f, 0.0f);
        found = true;
    }

    const Vec4 axis = Vec3_Normalize(Quat_Rotate(Quat_Normalize(Quat_FromMatrix(self->transform)), kAxisX));
    float sine;
    float cosine;
    Math_SinCos(sign * kLowAngle * 0.5f, &sine, &cosine);
    const Vec4 lower = Quat_Rotate(Vec4{axis.x * sine, axis.y * sine, axis.z * sine, cosine}, Direction(way));
    const Vec4 lowEnd = MulAdd(lower, kLowRange, start);
    if (!found && self->thrustShare > kLeastPush && self->lowGroundEffects &&
        !vehicleBlockJetEngine_IsRayEndUnderWater(self, way, start, end))
        foundLow =
            BlowGround(self, world, self->lowGroundEffects, from, inBox(lowEnd), &self->lowGroundEffect, &self->lowGroundMaterial, &point);

    if (self->groundPhantom)
    {
        const Vec4 margin{kBoxMargin, kBoxMargin, kBoxMargin, kBoxMargin};
        self->groundBoxMin = Sub(Min(start, Min(end, lowEnd)), margin);
        self->groundBoxMax = Add(Max(start, Max(end, lowEnd)), margin);
        const Vec4 aabb[2] = {self->groundBoxMin, self->groundBoxMax};
        hkpAabbPhantom_SetAabb(self->groundPhantom, aabb);
    }
    if (!found)
        RemoveEffect(world, self->groundEffect);
    if (!foundLow)
        RemoveEffect(world, self->lowGroundEffect);
}

// 0x82613DC0. Whether the ray going down ends under water.
bool vehicleBlockJetEngine_IsRayEndUnderWater(const VehicleBlockJetEngine* self, const Vec4& direction,
                                                              const Vec4& start, const Vec4& end)
{
    constexpr float kLeastDown = -0.1f;
    constexpr int32_t kStepMask = 7; // it looks one step in 8
    constexpr float kLeastFall = 0.0099999998f;
    const GameWorld* const world = self->vehicle->world;
    if (!(direction.y < kLeastDown) || (world->clock.frameCount & kStepMask) || !world->water)
        return false;
    float height;
    return LevelWater_GetHeight(world->water, &end.x, &height, nullptr, 0) && end.y <= height &&
           std::fabs(end.y - start.y) > kLeastFall;
}

// 0x82613E90
void vehicleBlockJetEngine_PlaceBladePhantom(const VehicleBlockJetEngine* self)
{
    Matrix44 transform = Matrix44_RotationQuaternion(Quat_Normalize(Quat_FromMatrix(self->transform)));
    transform.r[3] = self->transform.r[3];
    hkpShapePhantom_setTransform(self->bladePhantom, &transform);
}

// 0x826140F0
void Vehicle_SwitchOffJetEngines(Entity* vehicle)
{
    const auto switchOff = [](Entity* owner) {
        for (VehicleBlockEntry* entry = owner->blocks; entry < owner->blocksEnd; ++entry)
        {
            if (entry->block->kind != kJetEngineKind)
                continue;
            int32_t pair[2] = {0, 0};
            reinterpret_cast<VehicleBlockClass*>(entry->block)->TakeNetPair(owner, pair);
        }
    };
    switchOff(vehicle);
    for (Entity** it = vehicle->attached; it < vehicle->attachedEnd; ++it)
        switchOff(*it);
}

// 0x8225D698
float Vehicle_GetSpinLimitShare(const Entity* vehicle, const void* body, const Vec4* direction,
                                                      const Vec4* point)
{
    constexpr float kFreeShare = 0.82999998f;
    const Vec4 angular = HavokRigidBody_AngularVelocity(body);
    float speed;
    if (direction && point)
    {
        const Vec4 arm = Sub(*point, HavokRigidBody_Transform(body).r[3]);
        speed = Dot3(angular, Vec3_Normalize(Vec3_Cross(arm, *direction)));
    }
    else
    {
        speed = Length3(angular);
    }
    const float most = vehicle->driveSummary.topAngularSpeed;
    return Math_Remap(speed, most * kFreeShare, most, 1.0f, 0.0f);
}

// 0x82270280. The word at the property's offset in the data is the float's address.
bool RenderGraph_GetPropertyFloat(const RenderGraph* graph, const RenderGraphInstanceData* data, int32_t index,
                                   float** out)
{
    const auto* const properties = reinterpret_cast<const RenderGraphProperties*>(Caff_Pointer(graph->animProperties));
    if (!properties || index < 0 || index >= static_cast<int32_t>(RenderGraphProperties_GetCount(properties)))
        return false;
    const RenderGraphProperty* property;
    RenderGraphProperties_GetAt(properties, index, &property);
    uint32_t offset;
    RenderGraphProperty_GetValueIfGiven(property, &offset);
    const uint32_t address = *reinterpret_cast<const uint32_t*>(reinterpret_cast<const uint8_t*>(data) + offset);
    *out = reinterpret_cast<float*>(Caff_Pointer(address));
    return true;
}
