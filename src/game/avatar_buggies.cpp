#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/caff.h"
#include "core/frame_timer.h"
#include "game/achievements.h"
#include "game/actuator.h"
#include "game/asset_handlers.h"
#include "game/avatar_buggy.h"
#include "game/avatar_callouts.h"
#include "game/avatars_nutty_acres_util.h"
#include "game/collision_info.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/specospy_action.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/worlds.h"

using nutty_acres::Vec4_Dot3;
using nutty_acres::Vec4_Length3;
using nutty_acres::Vec4_Scaled;
using nutty_acres::Vec4_Sub;

namespace
{
constexpr int32_t kPlaneType = 57;
constexpr int32_t kVehicleType = 267;
constexpr int32_t kMsgHitByActor = 40; // objMsgId_Avatar_HitByActor
constexpr int32_t kNoBone = 0xFF;
constexpr int32_t kLawHitByBuggy = 1742; // what the police buggy's messages say was broken
constexpr float kPi = 3.1415927f;
constexpr float kHalfPi = 1.5707964f;
constexpr float kTwoPi = 6.2831855f;
constexpr Vec4 kAxisX = {1.0f, 0.0f, 0.0f, 0.0f};
constexpr Vec4 kAxisY = {0.0f, 1.0f, 0.0f, 0.0f};
constexpr Vec4 kZero = {0.0f, 0.0f, 0.0f, 0.0f};

// Per kind, the action's params of the one made last, as every one of the kind takes them.
uint8_t g_boatParams[kSpecospyParamsSize];   // unk_82E0FD88
uint8_t g_carParams[kSpecospyParamsSize];    // unk_82E0FE38
uint8_t g_planeParams[kSpecospyParamsSize];  // unk_82E0FF08
uint8_t g_policeParams[kSpecospyParamsSize]; // unk_82E0FFB8

template <typename T>
T* As(Object* object)
{
    return static_cast<T*>(reinterpret_cast<Entity*>(object));
}

template <typename T>
const AvatarClass* MakeClass(T init)
{
    static const AvatarClass objectClass = [init] {
        AvatarClass table{};
        entityAvatarBuggy_InitClass(&table);
        table.destroy = ObjectClass_DoNothing;
        init(&table);
        return table;
    }();
    return &objectClass;
}

int32_t TypeOf(const void* object)
{
    return static_cast<const Entity*>(object)->type;
}

VehicleBlock* SoundBlock(AvatarBuggy* self)
{
    return reinterpret_cast<VehicleBlock*>(self);
}

// The model's bone for the role, kNoBone for none.
int32_t BoneOfRole(const Entity* entity, size_t role)
{
    constexpr int32_t kBoneRoles = 6; // a model chunk
    const ModelAsset* const model = reinterpret_cast<const ModelInstance*>(entity->model)->asset;
    const auto* const roles = static_cast<const uint8_t*>(
        reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->parts))->chunks[kBoneRoles]);
    return roles ? roles[role] : kNoBone;
}

BlockSoundHandle* NewSound(AvatarBuggy* self, const BlockSoundRecord* record, VehicleBlockSoundCallback callback)
{
    return self->sounds ? BlockSounds_AcquireHandle(self->sounds, record, callback) : nullptr;
}

void StopSound(AvatarBuggy* self, BlockSoundHandle* sound)
{
    if (sound && self->sounds)
        BlockSounds_Stop(self->sounds, sound, SoundBlock(self));
}

void PlaySound(AvatarBuggy* self, BlockSoundHandle* sound)
{
    if (sound && self->sounds)
        BlockSounds_Play(self->sounds, sound, SoundBlock(self), &self->position);
}

void ReleaseSound(AvatarBuggy* self, BlockSoundHandle*& sound)
{
    if (!sound)
        return;
    entityAvatarBuggy_ReleaseSound(self, sound);
    sound = nullptr;
}

// Starts or stops the engine's sound as engineSoundState asks; its smoothed throttle starts from 0.
void StepEngineSound(AvatarBuggy* self, BlockSoundHandle* engine, BlockSoundHandle* stopping, float* throttle)
{
    if (self->engineSoundState == kBuggySoundStop)
    {
        StopSound(self, engine);
        PlaySound(self, stopping);
        self->engineSoundState = kBuggySoundOff;
    }
    else if (self->engineSoundState == kBuggySoundStart)
    {
        StopSound(self, stopping);
        if (engine)
            *throttle = 0.0f;
        PlaySound(self, engine);
        self->engineSoundState = kBuggySoundRuns;
    }
}

// Flies it, or has it start to.
void StepFlight(AvatarBuggy* self)
{
    if (self->activeState == 1)
        entityAvatarBuggy_SetActiveState(self, 2);
    else if (self->activeState == 2)
        entityAvatarBuggy_SteerByDriverPad(self);
}

// Likewise for one that hovers, which only starts to once it's high enough.
void StepHover(AvatarBuggy* self, float a, float b, float c, float d)
{
    if (self->activeState == 1)
    {
        if (entityAvatarBuggy_SetHoverGravity(self, a, b, c, d))
            entityAvatarBuggy_SetActiveState(self, 2);
    }
    else if (self->activeState == 2)
    {
        entityAvatarBuggy_SetHoverGravity(self, a, b, c, d);
        entityAvatarBuggy_SteerByDriverPad(self);
    }
}

// Sends the value to the sound's slider when it's off by more than least from the one sent last.
void SendSlider(AvatarBuggy* self, BlockSoundHandle* handle, const char* slider, float value, float least,
                float* last)
{
    if (*last >= value - least && *last <= value + least)
        return;
    if (handle && self->sounds)
        BlockSoundHandle_SetSlider(handle, SoundBlock(self), slider, value);
    *last = value;
}

int32_t BreakLaw(const AvatarBuggy* self, Entity* who)
{
    return Entity_ReportCrime(kLawHitByBuggy, who, self->driver, self->driver, who->targetBox);
}
} // namespace

// 0x823FD190
const ObjectClass* EntityAvatarBuggyBoat_GetClass()
{
    return MakeClass([](AvatarClass* table) {
        table->getSize = EntityAvatarBuggyBoat_GetSize;
        table->init = EntityAvatarBuggyBoat_Init;
        table->handleMessage = EntityAvatarBuggyBoat_HandleMessage;
        table->step = EntityAvatarBuggyBoat_Step;
        table->stepAfterPhysics = EntityAvatarBuggyBoat_StepAfterPhysics;
    });
}

// 0x823FD178
void EntityAvatarBuggyBoat_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(AvatarBuggyBoat);
    sizes->paramsSize = sizeof(AvatarBuggyBoatParams);
}

// 0x823FD220
int32_t EntityAvatarBuggyBoat_Init(Object* object, const ObjCreateParams* createParams)
{
    constexpr size_t kPropeller = 0x4D;
    auto* const self = As<AvatarBuggyBoat>(object);
    const auto* const params = static_cast<const AvatarBuggyBoatParams*>(createParams);
    std::memcpy(g_boatParams, self->flightActionParams, sizeof(g_boatParams));
    self->engineSound = nullptr;
    self->engineThrottle = 0.0f;
    self->engineSoundRecord = params->engineSoundRecord;
    self->engineStopSound = nullptr;
    self->engineStopSoundRecord = params->engineStopSoundRecord;
    self->buggyKind = kBuggyBoat;
    self->propellerBone = BoneOfRole(self, kPropeller);
    self->propellerSpeed = 0.0f;
    self->propellerAngle = 0.0f;
    return 1;
}

// 0x823FD2D0
void EntityAvatarBuggyBoat_Step(Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<AvatarBuggyBoat*>(entity);
    StepEngineSound(self, self->engineSound, self->engineStopSound, &self->engineThrottle);
    if (self->propellerBone != kNoBone)
    {
        const float dt = self->frameTime;
        if (self->engineSoundState == kBuggySoundStart || self->engineSoundState == kBuggySoundRuns)
        {
            const float wanted = self->engineThrottle * kPi;
            if (self->propellerSpeed < wanted)
                self->propellerSpeed = std::min(self->propellerSpeed + dt * kTwoPi, wanted);
            else if (self->propellerSpeed > wanted)
                self->propellerSpeed = std::max(self->propellerSpeed - dt * kTwoPi, wanted);
        }
        else if (self->propellerSpeed > 0.0f)
        {
            self->propellerSpeed = std::max(self->propellerSpeed - dt * kHalfPi, 0.0f);
        }
        if (self->propellerSpeed != 0.0f)
        {
            const float turns = (self->propellerSpeed * dt + self->propellerAngle) * 0.15915494f;
            self->propellerAngle = (turns - std::trunc(turns)) * kTwoPi;
        }
        Entity_TurnBone(self, static_cast<uint16_t>(self->propellerBone), kAxisX, self->propellerAngle);
    }
    entityAvatarBuggy_Step(self, world);
}

// 0x823FD4D0. Its driver is moved along with it.
void EntityAvatarBuggyBoat_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<AvatarBuggyBoat*>(entity);
    if (Entity* const driver = self->driver)
    {
        driver->shiftsCenterOfMass = 1;
        driver->takesCenterOfMass = 1;
        driver->centerOfMassShift = Vec4_Sub(self->position, driver->position);
    }
    StepFlight(self);
    if (self->flightAction)
        self->engineThrottle +=
            (self->flightAction->throttle - self->engineThrottle) * Frame_ShareOver(0.1f, self->frameTime);
    entityAvatarBuggy_StepAfterPhysics(self, world);
}

// 0x823FD5A0
void EntityAvatarBuggyBoat_HandleMessage(Object* object, void* message)
{
    auto* const self = As<AvatarBuggyBoat>(object);
    entityAvatarBuggy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        std::memcpy(self->flightAction->specospyParams, g_boatParams, sizeof(g_boatParams));
        self->engineSound = NewSound(self, &self->engineSoundRecord, EntityAvatarBuggyBoat_UpdateEngineThrottle);
        self->engineStopSound = NewSound(self, &self->engineStopSoundRecord, entityAvatarBuggy_GetSoundPosition);
        break;
    case kObjMsgSceneEnd:
        ReleaseSound(self, self->engineSound);
        ReleaseSound(self, self->engineStopSound);
        break;
    default:
        break;
    }
}

// 0x823FD698
void EntityAvatarBuggyBoat_UpdateEngineThrottle(BlockSoundHandle* handle, int32_t, VehicleBlock* block,
                                                Vec4* position)
{
    if (!block)
        return;
    auto* const self = reinterpret_cast<AvatarBuggyBoat*>(block);
    const float throttle = Math_Remap(std::fabs(self->engineThrottle), 0.0f, 0.30000001f, 0.0f, 100.0f);
    SendSlider(self, handle, "engine_throttle", throttle, 0.0099999998f, &self->sentEngineThrottle);
    *position = self->position;
}

// 0x823FD780
const ObjectClass* EntityAvatarBuggyCar_GetClass()
{
    return MakeClass([](AvatarClass* table) {
        table->getSize = EntityAvatarBuggyCar_GetSize;
        table->init = EntityAvatarBuggyCar_Init;
        table->handleMessage = EntityAvatarBuggyCar_HandleMessage;
        table->step = EntityAvatarBuggyCar_Step;
        table->stepAfterPhysics = EntityAvatarBuggyCar_StepAfterPhysics;
    });
}

// 0x823FD768
void EntityAvatarBuggyCar_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(AvatarBuggyCar);
    sizes->paramsSize = sizeof(AvatarBuggyCarParams);
}

// 0x823FD810
int32_t EntityAvatarBuggyCar_Init(Object* object, const ObjCreateParams* createParams)
{
    auto* const self = As<AvatarBuggyCar>(object);
    const auto* const params = static_cast<const AvatarBuggyCarParams*>(createParams);
    self->hoverNearDistance = params->hoverSettings[0];
    self->hoverFarDistance = params->hoverSettings[1];
    self->hoverNearGravity = params->hoverSettings[2];
    self->hoverFarGravity = params->hoverSettings[3];
    self->engineSound = nullptr;
    self->engineSoundRecord = params->engineSoundRecord;
    self->engineStopSound = nullptr;
    self->engineStopSoundRecord = params->engineStopSoundRecord;
    std::memcpy(g_carParams, self->flightActionParams, sizeof(g_carParams));
    self->buggyKind = kBuggyCar;
    return 1;
}

// 0x823FD898
void EntityAvatarBuggyCar_Step(Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<AvatarBuggyCar*>(entity);
    StepEngineSound(self, self->engineSound, self->engineStopSound, &self->smoothedThrottle);
    entityAvatarBuggy_Step(self, world);
}

// 0x823FD998
void EntityAvatarBuggyCar_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<AvatarBuggyCar*>(entity);
    StepHover(self, self->hoverNearDistance, self->hoverFarDistance, self->hoverNearGravity, self->hoverFarGravity);
    if (self->flightAction)
        self->smoothedThrottle +=
            (self->flightAction->throttle - self->smoothedThrottle) * Frame_ShareOver(0.1f, self->frameTime);
    entityAvatarBuggy_StepAfterPhysics(self, world);
}

// 0x823FDA70
void EntityAvatarBuggyCar_HandleMessage(Object* object, void* message)
{
    auto* const self = As<AvatarBuggyCar>(object);
    entityAvatarBuggy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        std::memcpy(self->flightAction->specospyParams, g_carParams, sizeof(g_carParams));
        self->engineSound = NewSound(self, &self->engineSoundRecord, entityAvatarBuggy_UpdateEngineThrottleVar);
        self->engineStopSound = NewSound(self, &self->engineStopSoundRecord, entityAvatarBuggy_GetSoundPosition);
        break;
    case kObjMsgSceneEnd:
        ReleaseSound(self, self->engineSound);
        ReleaseSound(self, self->engineStopSound);
        break;
    default:
        break;
    }
}

// 0x823FDD08
const ObjectClass* EntityAvatarBuggyPlane_GetClass()
{
    return MakeClass([](AvatarClass* table) {
        table->getSize = EntityAvatarBuggyPlane_GetSize;
        table->init = EntityAvatarBuggyPlane_Init;
        table->handleMessage = EntityAvatarBuggyPlane_HandleMessage;
        table->step = EntityAvatarBuggyPlane_Step;
        table->stepAfterPhysics = EntityAvatarBuggyPlane_StepAfterPhysics;
    });
}

// 0x823FDCF0
void EntityAvatarBuggyPlane_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(AvatarBuggyPlane);
    sizes->paramsSize = sizeof(AvatarBuggyPlaneParams);
}

// 0x823FDD98
int32_t EntityAvatarBuggyPlane_Init(Object* object, const ObjCreateParams* createParams)
{
    constexpr size_t kYawBone = 0x4F;
    constexpr size_t kPitchBone = 0x50;
    constexpr size_t kSecondPitchBone = 0x51;
    auto* const self = As<AvatarBuggyPlane>(object);
    const auto* const params = static_cast<const AvatarBuggyPlaneParams*>(createParams);
    std::memcpy(g_planeParams, self->flightActionParams, sizeof(g_planeParams));
    self->engineSound = nullptr;
    self->engineThrottle = 0.0f;
    self->engineSoundRecord = params->engineSoundRecord;
    self->engineStopSound = nullptr;
    self->engineStopSoundRecord = params->engineStopSoundRecord;
    self->smoothedYaw = 0.0f;
    self->buggyKind = kBuggyPlane;
    self->smoothedPitch = 0.0f;
    self->yawBoneAngle = 0.0f;
    self->yawBone = BoneOfRole(self, kYawBone);
    self->pitchBoneAngle = 0.0f;
    self->pitchBone = BoneOfRole(self, kPitchBone);
    self->secondPitchBoneAngle = 0.0f;
    self->secondPitchBone = BoneOfRole(self, kSecondPitchBone);
    return 1;
}

// 0x823FDEA0. The lower of two planes that touch loses control.
void EntityAvatarBuggyPlane_Step(Entity* entity, GameWorld* world)
{
    constexpr uint32_t kContactProjectile = 0x10;
    constexpr float kMostYaw = -0.39269909f;
    constexpr float kMostPitch = -0.52359879f;
    auto* const self = static_cast<AvatarBuggyPlane*>(entity);
    const auto* const end = InlineArray_End<CollisionContact>(self->collisionInfo.contacts);
    for (const auto* contact = InlineArray_Begin<CollisionContact>(self->collisionInfo.contacts); contact < end; ++contact)
    {
        auto* const other = static_cast<Entity*>(contact->otherEntity);
        const Entity* const parent = other->type == kPlaneType ? nullptr : Entity_GetParent(other);
        if ((other->type == kPlaneType || (parent && parent != self && parent->type == kPlaneType)) &&
            self->position.y < other->position.y && self->outOfControlTime <= 0.0f)
            self->outOfControlTime += self->knockTime;
        if (contact->flags & kContactProjectile)
            self->outOfControlTime += self->knockTime;
    }

    StepEngineSound(self, self->engineSound, self->engineStopSound, &self->engineThrottle);
    if (self->yawBone != kNoBone)
    {
        self->yawBoneAngle = self->smoothedYaw * kMostYaw;
        Entity_TurnBone(self, static_cast<uint16_t>(self->yawBone), kAxisY, self->yawBoneAngle);
    }
    if (self->pitchBone != kNoBone)
    {
        self->pitchBoneAngle = self->smoothedPitch * kMostPitch;
        Entity_TurnBone(self, static_cast<uint16_t>(self->pitchBone), kAxisX, self->pitchBoneAngle);
    }
    if (self->secondPitchBone != kNoBone)
    {
        self->secondPitchBoneAngle = self->smoothedPitch * kMostPitch;
        Entity_TurnBone(self, static_cast<uint16_t>(self->secondPitchBone), kAxisX, self->secondPitchBoneAngle);
    }
    entityAvatarBuggy_Step(self, world);
}

// 0x823FE0E0
void EntityAvatarBuggyPlane_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    auto* const self = static_cast<AvatarBuggyPlane*>(entity);
    StepFlight(self);
    if (const SpecospyAction* const action = self->flightAction)
    {
        const float turned = Frame_ShareOver(0.167f, self->frameTime);
        self->engineThrottle += (action->throttle - self->engineThrottle) * Frame_ShareOver(0.2f, self->frameTime);
        self->smoothedYaw += (action->yaw - self->smoothedYaw) * turned;
        self->smoothedPitch += (action->pitch - self->smoothedPitch) * turned;
    }
    entityAvatarBuggy_StepAfterPhysics(self, world);
}

// 0x823FE1B8
void EntityAvatarBuggyPlane_HandleMessage(Object* object, void* message)
{
    auto* const self = As<AvatarBuggyPlane>(object);
    entityAvatarBuggy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgSceneBegin:
        std::memcpy(self->flightAction->specospyParams, g_planeParams, sizeof(g_planeParams));
        self->engineSound = NewSound(self, &self->engineSoundRecord, EntityAvatarBuggyPlane_UpdateEngineAudioVars);
        self->engineStopSound = NewSound(self, &self->engineStopSoundRecord, entityAvatarBuggy_GetSoundPosition);
        break;
    case kObjMsgSceneEnd:
        ReleaseSound(self, self->engineSound);
        ReleaseSound(self, self->engineStopSound);
        break;
    default:
        break;
    }
}

// 0x823FE2B0
void EntityAvatarBuggyPlane_UpdateEngineAudioVars(BlockSoundHandle* handle, int32_t, VehicleBlock* block,
                                                  Vec4* position)
{
    constexpr float kLeastChange = 0.050000001f;
    constexpr float kLeastBank = 0.19634955f;
    if (!block)
        return;
    auto* const self = reinterpret_cast<AvatarBuggyPlane*>(block);
    float angles[3];
    Entity_GetWorldAngles(self, angles);
    const float roll = std::fabs(angles[2]);
    float bank = 0.0f;
    if (roll > kHalfPi)
        bank = Math_Remap(roll, kHalfPi, kPi, 90.0f, 0.0f);
    else if (roll > kLeastBank)
        bank = Math_Remap(roll, 0.0f, kHalfPi, 0.0f, 90.0f);
    float pitch = Math_Remap(angles[0], -kHalfPi, 0.0f, 90.0f, 0.0f);
    float throttle = Math_Remap(std::fabs(self->engineThrottle), 0.0f, 1.0f, 0.0f, 100.0f);
    if (self->soundsFullThrottle)
    {
        pitch = 0.0f;
        throttle = 100.0f;
        bank = 90.0f;
    }
    SendSlider(self, handle, "engine_prop_bankangle", bank, kLeastChange, &self->sentBankAngle);
    SendSlider(self, handle, "engine_prop_pitchangle", pitch, kLeastChange, &self->sentPitchAngle);
    SendSlider(self, handle, "engine_throttle_prop", throttle, kLeastChange, &self->sentPropThrottle);
    if (handle && self->sounds)
        BlockSoundHandle_SetSlider(handle, block, "engine_throttle_prop", throttle);
    *position = self->position;
}

// 0x8222D960
const ObjectClass* EntityAvatarBuggyPolice_GetClass()
{
    return MakeClass([](AvatarClass* table) {
        table->getSize = EntityAvatarBuggyPolice_GetSize;
        table->init = EntityAvatarBuggyPolice_Init;
        table->destroy = EntityAvatarBuggyPolice_Destroy;
        table->handleMessage = EntityAvatarBuggyPolice_HandleMessage;
        table->step = EntityAvatarBuggyPolice_Step;
        table->stepAfterPhysics = EntityAvatarBuggyPolice_StepAfterPhysics;
    });
}

// 0x823FE500
void EntityAvatarBuggyPolice_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(AvatarBuggyPolice);
    sizes->paramsSize = sizeof(AvatarBuggyPoliceParams);
}

// 0x823FE518
int32_t EntityAvatarBuggyPolice_Init(Object* object, const ObjCreateParams* createParams)
{
    constexpr uint32_t kDrawnWhenTiny = 0x400000;
    auto* const self = As<AvatarBuggyPolice>(object);
    const auto* const params = static_cast<const AvatarBuggyPoliceParams*>(createParams);
    self->hoverNearDistance = params->hoverAndCrimeSettings[0];
    self->hoverFarDistance = params->hoverAndCrimeSettings[1];
    self->hoverNearGravity = params->hoverAndCrimeSettings[2];
    self->hoverFarGravity = params->hoverAndCrimeSettings[3];
    self->crimeSpeed = params->hoverAndCrimeSettings[4];
    self->engineSound = nullptr;
    self->onSideTimeLeft = 2.5f;
    self->engineSoundRecord = params->engineSoundRecord;
    std::memcpy(g_policeParams, self->flightActionParams, sizeof(g_policeParams));
    self->buggyKind = kBuggyPolice;
    self->drawFlags |= kDrawnWhenTiny;
    self->breaksUpWhenStuck = 1;
    return 1;
}

// 0x823FE5D0
void EntityAvatarBuggyPolice_Destroy(Object* object)
{
    constexpr uint32_t kAchievement = 33;
    if (As<AvatarBuggyPolice>(object)->props.health == 0.0f)
        Player_AwardAchievement(g_session.players[0], kAchievement);
}

// 0x823FE600. Without a driver it leaves the world.
void EntityAvatarBuggyPolice_Step(Entity* entity, GameWorld* world)
{
    constexpr int32_t kCalloutLeaves = 77;
    auto* const self = static_cast<AvatarBuggyPolice*>(entity);
    if (!self->killsThrownGruntbot)
        self->killsThrownGruntbot = 1;
    if (!self->driver)
    {
        Entity_RunCallouts(self, kCalloutLeaves, nullptr);
        Entity_RemoveWithChildren(self, 0);
        return;
    }
    StepEngineSound(self, self->engineSound, nullptr, &self->smoothedThrottle);
    EntityAvatarBuggyPolice_CheckContacts(self);
    entityAvatarBuggy_Step(self, world);
}

// 0x823FE6E8
void EntityAvatarBuggyPolice_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    constexpr float kOnItsSide = 70.0f; // taken as radians, so its cosine is 0.63
    constexpr float kSideTime = 2.5f;
    constexpr float kPush = 20.0f;
    auto* const self = static_cast<AvatarBuggyPolice*>(entity);
    StepHover(self, self->hoverNearDistance, self->hoverFarDistance, self->hoverNearGravity, self->hoverFarGravity);
    if (self->flightAction)
        self->smoothedThrottle += (self->flightAction->throttle - self->smoothedThrottle) *
                                  Frame_ShareOver(self->throttleFollowRate, self->frameTime);

    Vec4 up;
    Entity_GetUpAxis(self, &up);
    if (up.y < Math_PolynomialCos(kOnItsSide) && self->onSideTimeLeft != 0.0f)
    {
        const float left = self->onSideTimeLeft - self->frameTime;
        self->onSideTimeLeft = left <= 0.0f ? 0.0f : left;
        if (self->onSideTimeLeft == 0.0f)
        {
            self->onSideTimeLeft = kSideTime;
            if (void* const body = self->rigidBody)
            {
                const Vec4 impulse = Vec4_Scaled(kAxisY, hkpRigidBody_getMass(HavokEntity_Motion(body)) * kPush);
                hkpRigidBody_applyLinearImpulse(body, &impulse);
            }
        }
    }

    if (self->rammedVehicle)
    {
        if (void* const body = self->rammedVehicle->rigidBody)
        {
            hkpEntity_Activate(body);
            HavokMotion_ApplyPointImpulse(HavokEntity_Motion(body), &self->ramImpulse, &self->ramPoint);
        }
        self->ramPoint = kZero;
        self->rammedVehicle = nullptr;
        self->ramImpulse = kZero;
    }
    entityAvatarBuggy_StepAfterPhysics(self, world);
}

// 0x823FE8E0
void EntityAvatarBuggyPolice_HandleMessage(Object* object, void* message)
{
    auto* const self = As<AvatarBuggyPolice>(object);
    entityAvatarBuggy_HandleMessage(object, message);
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kObjMsgAvatarFlip:
    {
        Entity* const who = static_cast<const WorldMessageFlip*>(message)->flipper;
        if (self->driver && who)
            BreakLaw(self, who);
        break;
    }
    case kMsgHitByActor:
        if (self->driver)
        {
            Entity* const player = World_GetLocalPlayerActor(self->driver->world);
            if (player && player == static_cast<const WorldMessageHitByActor*>(message)->attacker)
                BreakLaw(self, player);
        }
        break;
    case kObjMsgSceneAvatarRemoved:
        if (self->rammedVehicle && static_cast<const WorldMessageAvatarInserted*>(message)->object == self->rammedVehicle)
        {
            self->rammedVehicle = nullptr;
            self->ramImpulse = kZero;
            self->ramPoint = kZero;
        }
        break;
    case kObjMsgSceneBegin:
        std::memcpy(self->flightAction->specospyParams, g_policeParams, sizeof(g_policeParams));
        self->engineSound = NewSound(self, &self->engineSoundRecord, entityAvatarBuggy_UpdateEngineThrottleVar);
        if (!self->killsThrownGruntbot)
            self->killsThrownGruntbot = 1;
        break;
    case kObjMsgSceneEnd:
        ReleaseSound(self, self->engineSound);
        break;
    case kVehicleMsgHitByFire:
        if (self->driver)
        {
            if (Entity* const player = World_GetLocalPlayerActor(self->driver->world))
                BreakLaw(self, player);
        }
        break;
    default:
        break;
    }
}

// 0x823FEA80
void EntityAvatarBuggyPolice_CheckContacts(AvatarBuggyPolice* self)
{
    constexpr float kLeastImpulse = 3.0f;
    if (!self->driver)
        return;
    const auto* const end = InlineArray_End<CollisionContact>(self->collisionInfo.contacts);
    for (const auto* contact = InlineArray_Begin<CollisionContact>(self->collisionInfo.contacts); contact < end; ++contact)
    {
        if (!contact->otherEntity)
            continue;
        if (TypeOf(contact->otherEntity) == kVehicleType)
            EntityAvatarBuggyPolice_CheckVehicleContact(self, contact);
        Entity* const player = World_GetLocalPlayerActor(self->world);
        // What the player holds hit it.
        if (player && player->carriedBody && player->carriedBody == contact->otherBody && contact->approachSpeed > kLeastImpulse)
            BreakLaw(self, player);
    }
}

// 0x823FEB38
int32_t EntityAvatarBuggyPolice_CheckVehicleContact(AvatarBuggyPolice* self,
                                                                  const CollisionContact* contact)
{
    constexpr int32_t kStrategyApproach = 1004;
    auto* const vehicle = static_cast<Entity*>(contact->otherEntity);
    Entity* const driver = self->driver;
    if (contact->otherBody && driver && driver->strategy->currentStrategy == kStrategyApproach)
    {
        const float most = static_cast<float>(static_cast<int32_t>(self->ramStrength));
        const float strength = Math_Remap(Vec4_Length3(self->velocity), 0.0f, self->topSpeed, 0.0f, most);
        self->rammedVehicle = vehicle;
        self->ramImpulse = Vec4_Scaled(Vec3_Normalize(self->velocity), strength);
        self->ramPoint = contact->point;
    }

    Entity* const rider = Vehicle_GetDriverSeatRider(vehicle);
    if (!rider || rider != World_GetLocalPlayerActor(self->world))
        return 0;
    const TargetBox* const target = driver->mind ? driver->mind->target : nullptr;
    if (target && target->entity == rider)
        return 0;
    if (Vec4_Length3(vehicle->velocity) < self->crimeSpeed)
        return 0;
    const Vec4 toSelf = Vec3_Normalize(Vec4_Sub(self->position, vehicle->position));
    if (Vec4_Dot3(toSelf, Vec3_Normalize(vehicle->velocity)) < 0.0f)
        return 0;
    if (self->outOfControlTime <= 0.0f)
        self->outOfControlTime += self->knockTime;
    BreakLaw(self, rider);
    return 1;
}

// 0x82542458
int32_t Entity_ReportCrime(int32_t id, Entity* entity, Entity* victim, Entity* officer, TargetBox* box)
{
    constexpr int32_t kLawSpeeding = 1748;
    if (id == kLawSpeeding)
        return 0;
    WorldMessageLawBroken message{};
    WorldMessage_Init(&message, kObjMsgBanjoShowdownTownLawBroken);
    message.crime = static_cast<uint32_t>(id);
    message.offender = entity;
    message.victim = victim;
    message.officer = officer;
    message.target = box;
    WorldMessages_Post(entity->world, &message);
    return message.wasAnswered;
}

// 0x823FF030
const ObjectClass* EntityAvatarBuggyTrain_GetClass()
{
    return MakeClass([](AvatarClass* table) {
        table->init = EntityAvatarBuggyTrain_Init;
        table->handleMessage = EntityAvatarBuggyTrain_HandleMessage;
        table->step = EntityAvatarBuggyTrain_Step;
        table->stepAfterPhysics = EntityAvatarBuggyTrain_StepAfterPhysics;
    });
}

// 0x823FF0C0
int32_t EntityAvatarBuggyTrain_Init(Object* object, const ObjCreateParams*)
{
    As<AvatarBuggy>(object)->buggyKind = kBuggyTrain;
    return 1;
}

// 0x823FF0D8
void EntityAvatarBuggyTrain_Step(Entity* entity, GameWorld* world)
{
    entityAvatarBuggy_Step(entity, world);
}

// 0x823FF0E0
void EntityAvatarBuggyTrain_StepAfterPhysics(Entity* entity, GameWorld* world)
{
    entityAvatarBuggy_StepAfterPhysics(entity, world);
}

// 0x823FF0E8
void EntityAvatarBuggyTrain_HandleMessage(Object* object, void* message)
{
    entityAvatarBuggy_HandleMessage(object, message);
}
