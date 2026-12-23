#include "game/vehicle_block_wheel.h"

#include <algorithm>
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
#include "game/asset_handlers.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/garage_block_sets.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/physics_audio.h"
#include "game/replay_recorder.h"
#include "game/script_conditions.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_physics.h"
#include "game/vehicle_spawn.h"
#include "game/vertex_word.h"
#include "game/world_effects.h"
#include "libraries/havok.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kNoBone = 255;
constexpr uint32_t kNoShape = 0xFFFFFFFFu;
constexpr uint32_t kSteers = 1;
constexpr uint32_t kDriven = 2;
constexpr uint32_t kGripReduced = 2;
constexpr float kLeastSkid = 0.001f;
constexpr float kSkidStep = 0.03f; // how much of the texture a skid mark's quad takes

enum WheelSetting : int32_t
{
    kAutomatic,
    kFree,
    kOnlyDriven,
    kOnlySteers,
    kDrivenAndSteers,
};

// 0x820FE9B8, what the editor lists for a wheel.
const ComponentInfoSetting kWheelSettings[5] = {
    {"setting_automatic", kAutomatic},
    {"setting_wheeldriven", kOnlyDriven},
    {"setting_wheelsteering", kOnlySteers},
    {"setting_wheeldrivensteering", kDrivenAndSteers},
    {"setting_wheelfree", kFree},
};

// The surfaceEffects entries.
enum WheelEffect
{
    kHit,
    kHardHit,
    kRolling,
    kRollingFast,
    kSkidding,
};

// The "wheelfxsettings" asset.
struct WheelFxSettings
{
    float leastHit;         // 0x00, the least hit with an effect
    float hardHit;          // 0x04, a hard one
    float longestHit;       // 0x08, and the hit whose effect lasts longest
    float leastHitTime;     // 0x0C, how long the least lasts
    float longestHitTime;   // 0x10, and the longest
    float rollingSpeed;     // 0x14, the speed it has a rolling effect from
    float fastRollingSpeed; // 0x18, and the fast one
    float rollingDelay;     // 0x1C, how long it rolls first
};

// A "wheelmarks_table" entry, 8 bytes: what a surface takes.
struct WheelMarks
{
    int32_t makesSkid;  // 0x00, set for skid marks
    int32_t makesTrack; // 0x04, set for tracks
};

// What replay event 25 takes, 128 bytes.
struct WheelQuadEvent
{
    Vec4 corners[4];
    Vec4 values;    // 0x40
    uint32_t id;    // 0x50
    float uvs[8];   // 0x54
    float lifetime; // 0x74
    uint8_t unk78[8];
};
static_assert(sizeof(WheelQuadEvent) == 128);

VehicleBlockWheel* Wheel(VehicleBlock* block)
{
    return static_cast<VehicleBlockWheel*>(block);
}

HavokVehicleWheelInfo& WheelInfo(const VehicleBlockWheel* self)
{
    return static_cast<HavokVehicleWheelInfo*>(self->car->wheelInfos.data)[self->wheelIndex];
}

VehicleWheelCollideWheel& CollideWheel(const VehicleBlockWheel* self)
{
    return static_cast<VehicleWheelCollideWheel*>(self->car->wheelCollide->wheels.data)[self->wheelIndex];
}

void SetModelValues(ModelInstance* model, uint32_t bits)
{
    constexpr uint8_t kFirstValue = 1;
    for (uint8_t i = 0; i < 4; ++i)
        Common_util_822E8258(&model->objectValues, kFirstValue + i, (bits >> i) & 1);
}

void RemoveEffect(const GameWorld* world, Effect*& effect)
{
    if (effect)
        Common_util_821ED860(world->effectManager, effect);
    effect = nullptr;
}

void MoveEffect(const Effect* effect, const Vec4& position, const Vec4& axis)
{
    Effect* const owner = effect->instance->ownerEffect;
    owner->position = position;
    owner->placedPosition = position;
    owner->axis = axis;
    owner->placedAxis = axis;
}

// 0x8262AEA0, as a hit's effect ends.
void HitEffectRemoved(Effect*, void* context)
{
    auto* const self = static_cast<VehicleBlockWheel*>(context);
    self->hitEffect = nullptr;
    self->hitSpeed = 0.0f;
}

// Port-only: the inlined effect that lasts, moved along while it's still the right one and made again otherwise.
bool KeepEffect(GameWorld* world, const AssetId* id, Effect*& effect, bool same, const Vec4& position,
                const Vec4& axis)
{
    constexpr float kForever = -1.0f;
    if (effect && same)
    {
        MoveEffect(effect, position, axis);
        return false;
    }
    RemoveEffect(world, effect);
    effect = World_SpawnEffect(world, id, &position, kForever, &axis, nullptr, nullptr, nullptr);
    return true;
}

void SpawnHitEffect(GameWorld* world, VehicleBlockWheel* self, const WheelFxSettings& fx, const Vec4& position)
{
    const float hit = std::fabs(Dot3(self->groundVelocity, self->contactNormal));
    if (!(hit > fx.leastHit))
        return;
    RemoveEffect(world, self->hitEffect);
    const AssetId* const effects = self->surfaceEffects[hit >= fx.hardHit ? kHardHit : kHit];
    if (!effects || !effects[self->surface])
        return;
    const float time = Math_Remap(hit, fx.leastHit, fx.longestHit, fx.leastHitTime, fx.longestHitTime);
    Effect* const effect = World_SpawnEffect(world, &effects[self->surface], &position, time, &self->contactNormal, nullptr,
                                             HitEffectRemoved, self);
    self->hitSpeed = hit;
    self->hitEffect = effect;
}

// False while it isn't rolling fast enough for its effect.
bool StepRollingEffect(Entity* vehicle, VehicleBlockWheel* self, const WheelFxSettings& fx, const Vec4& position)
{
    const float speedSq = Dot3(self->groundVelocity, self->groundVelocity);
    const float up = std::fabs(self->groundVelocity.y);
    if (!(speedSq > fx.rollingSpeed * fx.rollingSpeed) || (std::fabs(self->groundVelocity.x) <= up && std::fabs(self->groundVelocity.z) <= up))
        return false;
    self->rollingTime += vehicle->frameTime;
    if (self->rollingTime <= fx.rollingDelay)
        return true;
    self->rollingTime = fx.rollingDelay;
    const int32_t fast = speedSq >= fx.fastRollingSpeed * fx.fastRollingSpeed;
    const AssetId* const effects = self->surfaceEffects[fast ? kRollingFast : kRolling];
    if (!effects || !effects[self->surface])
        return true;
    if (KeepEffect(vehicle->world, &effects[self->surface], self->rollingEffect,
                   self->rollingEffectIsFast == fast && self->rollingEffectSurface == self->surface, position,
                   Vec3_Normalize(Scale(self->groundVelocity, -1.0f))))
    {
        self->rollingEffectIsFast = fast;
        self->rollingEffectSurface = self->surface;
    }
    return true;
}

void StepSkidEffect(Entity* vehicle, VehicleBlockWheel* self, const Vec4& position)
{
    constexpr float kFullSkid = 0.1f;
    const AssetId* const effects = self->surfaceEffects[kSkidding];
    if (!effects || !effects[self->surface])
        return;
    if (KeepEffect(vehicle->world, &effects[self->surface], self->skidEffect, self->skidEffectSurface == self->surface, position,
                   Scale(self->lastSkidDirection, -1.0f)))
        self->skidEffectSurface = self->surface;
    if (self->skidEffect)
        self->skidEffect->strength = Math_Remap(self->skid, kLeastSkid, kFullSkid, 0.0f, 1.0f);
}

// How dark a skid's mark is.
float SkidValue(float skid)
{
    constexpr float kDarkest = 0.4f;
    return Math_Remap(skid, kLeastSkid, kDarkest, 0.0f, 1.0f);
}

// The side of a mark's older end: the last mark's when the new one doesn't point away from it.
const Vec4& OldSide(const VehicleBlockWheel* self, const Vec4& side)
{
    return Dot3(side, self->lastMarkSide) < 0.0f ? side : self->lastMarkSide;
}

// A mark's quad from one point to the next, over the ground by lift.
void MarkCorners(const VehicleBlockWheel* self, const Vec4& now, const Vec4& side, const Vec4& last,
                 const Vec4& lastSide, float lift, Vec4* corners)
{
    const float half = self->wheelEntry.width * 0.5f;
    const Vec4 up = Scale(self->contactNormal, lift);
    const Vec4 lastUp = Scale(self->lastMarkNormal, lift);
    corners[0] = Add(MulAdd(side, -half, now), up);
    corners[1] = Add(MulAdd(side, half, now), up);
    corners[2] = Add(MulAdd(lastSide, half, last), lastUp);
    corners[3] = Add(MulAdd(lastSide, -half, last), lastUp);
}

void LaySkid(Entity* vehicle, VehicleBlockWheel* self, const Vec4& now, const Vec4& side, float value)
{
    constexpr float kLift = 0.05f;
    Vec4 corners[4];
    MarkCorners(self, now, side, self->lastMarkPosition, OldSide(self, side), kLift, corners);
    const float old = SkidValue(self->lastMarkSkid);
    const Vec4 values{value, value, old, old};
    const float v = self->skidTextureOffset;
    self->skidTextureOffset = v + kSkidStep;
    const float uvs[8] = {0.0f, v + kSkidStep, 1.0f, v + kSkidStep, 1.0f, v, 0.0f, v};
    vehicleBlockWheel_InitClass_callback_helper_826297D0(vehicle, corners, &values, uvs);
}

// Fades its last skid mark out a little past its end.
void EndSkid(Entity* vehicle, VehicleBlockWheel* self)
{
    constexpr float kPast = -0.2f;
    const Vec4 side = Vec3_Normalize(Vec3_Cross(self->contactNormal, self->lastSkidDirection));
    LaySkid(vehicle, self, MulAdd(self->lastSkidDirection, kPast, self->lastMarkPosition), side, 0.0f);
    self->lastMarkSide = side;
}

// Where its next mark starts from.
void KeepMark(VehicleBlockWheel* self)
{
    self->lastMarkSkid = self->skid;
    self->lastMarkPosition = self->contactPoint;
    self->lastMarkNormal = self->contactNormal;
    self->lastMarkSurface = self->surface;
}

void ContinueSkid(Entity* vehicle, VehicleBlockWheel* self)
{
    constexpr float kShortest = 0.1f;
    constexpr float kLongest = 3.0f;
    const Vec4 along = Sub(self->lastMarkPosition, self->contactPoint);
    const float length = Length3(along);
    if (!(length > kShortest))
        return;
    const Vec4 direction = Vec3_Normalize(along);
    const Vec4 side = Vec3_Normalize(Vec3_Cross(self->contactNormal, direction));
    if (length < kLongest)
        LaySkid(vehicle, self, self->contactPoint, side, SkidValue(self->skid));
    else
        self->skidTextureOffset += kSkidStep;
    KeepMark(self);
    self->lastMarkSide = side;
    self->lastSkidDirection = direction;
}

// Lays its track's quads up to the point, each as long as the last.
void LayTrack(const Entity* vehicle, VehicleBlockWheel* self, const Vec4& ahead)
{
    constexpr float kLift = 0.12f;
    constexpr float kWidth = 0.2f;
    constexpr float kWidthScale = 1.3f;
    constexpr uint8_t kSolid = 127;
    constexpr float kUvs[8] = {0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.9999f, 0.0f, 0.9999f};
    Vec4 direction = Sub(ahead, self->lastMarkPosition);
    const float width = self->wheelEntry.width;
    for (float left = Length3(direction); left > self->trackQuadLength; left -= self->trackQuadLength)
    {
        direction = Vec3_Normalize(direction);
        RandomUnit();
        RandomUnit();
        const Vec4 now = MulAdd(direction, self->trackQuadLength, self->lastMarkPosition);
        const Vec4 side = Vec3_Normalize(Vec3_Cross(self->contactNormal, direction));
        const Vec4* lastSide = &side;
        float value = 0.0f;
        if (self->startsTrack)
        {
            self->startsTrack = 0;
        }
        else
        {
            lastSide = &OldSide(self, side);
            value = lastSide == &side ? 0.0f : 1.0f;
            if (!self->trackQuads->isSuspended)
            {
                QuadListVertex* const vertices = &self->trackQuads->vertices[self->lastTrackQuad * 4];
                vertices[0].packedCorner = (vertices[0].packedCorner & 0xFFFFFF) | VertexBytes(kSolid, 0, 0, 0);
                vertices[1].packedCorner = (vertices[1].packedCorner & 0xFFFFFF) | VertexBytes(kSolid, 0, 0, 0);
            }
        }
        Vec4 corners[4];
        MarkCorners(self, now, side, self->lastMarkPosition, *lastSide, kLift, corners);
        const float values[4] = {0.0f, 0.0f, value, value};
        self->lastMarkPosition = now;
        self->lastMarkSide = side;
        self->lastMarkNormal = self->contactNormal;
        vehicleBlockWheel_InitClass_callback_helper_82300900(vehicle->world, self->trackQuads, corners, kUvs, values,
                                                             width * 0.5f, self->trackQuadLength * 0.5f,
                                                             width * kWidth * kWidthScale, &self->lastTrackQuad);
    }
}

// The surface it's on: its collision's, or what the body itself is given.
void TakeSurface(VehicleBlockWheel* self, const VehicleWheelCollideWheel& collide)
{
    constexpr uint32_t kPropertySurface = 0x2020;
    constexpr uint32_t kPropertySurfaceFlags = 0x2021;
    self->surface = collide.surface;
    self->surfaceFlags = collide.surfaceFlags;
    if (self->surface || !HavokEntity_HasProperty(collide.entity, kPropertySurface))
        return;
    self->surface = static_cast<uint8_t>(HavokEntity_PropertyValue(collide.entity, kPropertySurface));
    self->surfaceFlags = HavokEntity_HasProperty(collide.entity, kPropertySurfaceFlags)
                       ? HavokEntity_PropertyValue(collide.entity, kPropertySurfaceFlags)
                       : 0;
}

// A slowing surface has the vehicle's grip lowered for a time.
void SlowVehicle(Entity* vehicle)
{
    constexpr uint32_t kSlowedFlag = 0x200;
    constexpr int kTime = 11; // "vehicledefaultsettings" floats
    constexpr int kGrip = 12;
    const auto* const settings = static_cast<const float*>(vehicle->world->level->vehicleParams.defaultSettings);
    vehicle->vehicleParts.gripScale = settings[kGrip];
    vehicle->vehicleFlags |= kSlowedFlag;
    vehicle->lessGripTimeLeft = std::max(vehicle->lessGripTimeLeft, settings[kTime]);
}

void TouchGround(VehicleBlockWheel* self, Entity* vehicle, const VehicleWheelCollideWheel& collide,
                 const HavokVehicleWheelInfo& info)
{
    constexpr uint8_t kMotionKeyframed = 6;
    constexpr uint8_t kMotionFixed = 7;
    constexpr uint32_t kSlowing = 0x10000000;
    constexpr int32_t kNoContact = -2;
    void* const ground = collide.entity;
    const uint8_t motion = HavokEntity_MotionType(ground);
    self->groundIsFixed = motion == kMotionFixed || motion == kMotionKeyframed;
    TakeSurface(self, collide);
    if (self->surfaceFlags & kSlowing)
        SlowVehicle(vehicle);
    const Vec4 arm = Sub(self->contactPoint, HavokEntity_CenterOfMass(vehicle->rigidBody));
    self->groundVelocity = Direction(Add(Vec3_Cross(HavokRigidBody_AngularVelocity(vehicle->rigidBody), arm),
                                         HavokRigidBody_LinearVelocity(vehicle->rigidBody)));
    if (collide.shapeKey == kNoShape || self->touchedGround)
        return;
    const Vec4 point = Direction(info.contactPoint);
    const Vec4 normal = Direction(info.contactNormal);
    Common_util_823A89A0(static_cast<Entity*>(HavokEntity_UserData(ground)), ground, vehicle, nullptr, &point, &normal,
                         &self->groundVelocity, static_cast<int32_t>(collide.shapeKey), kNoContact, 0, nullptr);
}

// Gives its wheel in the car its friction, less while its vehicle's grip is lowered.
void SetFriction(VehicleBlockWheel* self, const Entity* vehicle, const HavokVehicleWheelInfo& info)
{
    constexpr int32_t kDriverSeat = 2;
    auto& params = static_cast<HavokVehicleWheelParams*>(self->car->vehicleData->wheelParams.data)[self->wheelIndex];
    self->contactFriction = std::sqrt(info.contactFriction * params.friction);
    float friction = self->wheelEntry.friction;
    if (vehicle->attachedList.count && !Vehicle_util_825F6710(vehicle, kDriverSeat, 0, 0))
        friction = std::min(friction, 1.0f);
    params.friction = friction * vehicle->vehicleParts.gripScale;
    params.viscosity = self->wheelEntry.viscosityFriction * vehicle->vehicleParts.gripScale;
}

void RumbleSkid(const VehicleBlockWheel* self, Entity* vehicle)
{
    constexpr float kLeft = 0.4f;
    constexpr float kRight = 0.2f;
    const Entity* const driver = Common_util_82200AA0(vehicle);
    if (driver && Common_util_82206CB0(driver) && Common_util_822012A8(driver) && self->skid > 0.0f)
        Vehicle_util_825E9480(vehicle, self->skid * kLeft, self->skid * kRight);
}
} // namespace

// 0x82629698. The Xbox gives its own 1808 bytes.
void vehicleBlockWheel_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockWheel);
    sizes->paramsSize = sizeof(VehicleBlockWheelParams);
}

// 0x826296B0
const ObjectClass* VehicleBlockWheel_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockWheel_InitClass>();
}

// 0x826296F8
void vehicleBlockWheel_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockWheel_GetSize;
    table->init = vehicleBlockWheel_Init;
    table->destroy = vehicleBlockWheel_Destroy;
    table->handleMessage = UsesStr_setting_automatic;
    table->attachToVehicle = vehicleBlockWheel_Slot5;
    table->detachFromVehicle = vehicleBlockWheel_Slot6;
    table->update = vehicleBlockWheel_InitClass_callback_8222CF70;
    table->secondUpdate = vehicleBlockWheel_InitClass_callback;
    table->enterWorld = vehicleBlockWheel_Slot9;
    table->leaveWorld = vehicleBlockWheel_Slot10;
    table->addShapes = vehicleBlockWheel_Slot11;
    table->onMerged = vehicleBlock_Slot13;
    table->onSplit = vehicleBlock_Slot14;
    table->addToPhysicsLists = vehicleBlockWheel_Slot15;
    table->readPhysicsLists = vehicleBlockWheel_Slot16;
}

// 0x826297D0. The vehicle's skidLength keeps the longest.
int32_t vehicleBlockWheel_InitClass_callback_helper_826297D0(Entity* vehicle, const Vec4* corners, const Vec4* values,
                                                             const float* uvs)
{
    constexpr float kForever = 9999999.0f;
    if (Block_IsReplaying())
        return 0;
    const int32_t laid =
        FnTable821007C8_util_822FFE58(vehicle->world, vehicle->quads, corners, values, uvs, kForever);
    if (laid)
    {
        vehicleBlockWheel_InitClass_callback_helper_8252EAC0(vehicle, corners, values, uvs);
        vehicle->skidLength = std::max(vehicle->skidLength, Length3(Sub(corners[1], corners[3])));
    }
    return laid;
}

// 0x82629A50
void UsesStr_setting_automatic_helper(const VehicleBlockWheel* wheel, ModelInstance* model, int32_t setting)
{
    uint32_t bits = 0;
    switch (setting)
    {
    case kAutomatic:
    {
        // Unlike slot 16 it goes by automaticFlags, and has the driven and steering values the other way round.
        const uint32_t flags = wheel->wheelEntry.automaticFlags;
        if (flags & kSteers)
            bits = wheel->modelValues[flags & kDriven ? 3 : 1];
        else
            bits = wheel->modelValues[flags & kDriven ? 2 : 0];
        break;
    }
    case kFree:
        bits = wheel->modelValues[0];
        break;
    case kOnlyDriven:
        bits = wheel->modelValues[1];
        break;
    case kOnlySteers:
        bits = wheel->modelValues[2];
        break;
    case kDrivenAndSteers:
        bits = wheel->modelValues[3];
        break;
    default:
        break;
    }
    SetModelValues(model, bits);
}

// 0x82629B08
void UsesStr_setting_automatic_helper_82629B08(const VehicleBlockWheel* wheel, ModelInstance* model, int32_t setting)
{
    constexpr float kDrop = 0.75f;
    const Entity* const vehicle = wheel->vehicle;
    const uint32_t flags = wheel->wheelEntry.automaticFlags;
    const bool steers = setting == kOnlySteers || setting == kDrivenAndSteers ||
                        (setting == kAutomatic && (flags & kSteers));
    const bool driven = setting == kOnlyDriven || setting == kDrivenAndSteers ||
                        (setting == kAutomatic && (flags & kDriven));
    const float steer = steers ? vehicle->previewSteer : 0.0f;
    const float spin = driven ? vehicle->previewSpin : 0.0f;
    auto* const bones = static_cast<EntityBones*>(model->boneSlots[vehicle->world->frameIndex]);
    Group82211B58(model, bones, wheel->steeringBone, kAxisY, -steer);
    Group8222BFA8(model, bones, wheel->suspensionBone, Scale(kAxisY, -wheel->wheelEntry.suspensionLength * kDrop));
    Group82211B58(model, bones, wheel->spinningBone, kAxisX, spin);
    if (wheel->secondSpinningBone != kNoBone)
        Group82211B58(model, bones, wheel->secondSpinningBone, kAxisX, spin);
}

// 0x8262A000. Has the shapes it's there with only for a value join the vehicle's layer 11.
void vehicleBlockWheel_Slot9(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    constexpr int32_t kShapesByValue = 2;
    constexpr uint32_t kWheelValue = 5;
    constexpr uint32_t kFilter = 11;
    if (block->shapeKind == kShapesByValue && block->shapeAsset)
    {
        bool changed = false;
        auto* const shapes = static_cast<HavokListShape*>(vehicle->listShape);
        const HavokShapesChunk* const chunk = Common_util_82257208(block->shapeAsset);
        const auto* const records = reinterpret_cast<const BlockShapeRecord*>(Caff_Pointer(chunk->blockShapes));
        for (int32_t i = 0; i < chunk->shapeCount; ++i)
        {
            if (records[i].unk00 <= 0 || records[i].modelValueIndex != kWheelValue || records[i].modelValue != 1)
                continue;
            hkpListShape_setCollisionFilterInfo(shapes, block->firstShapeIndex + i, kFilter);
            changed = true;
        }
        if (changed)
        {
            hkpListShape_recalcAabbExtents(shapes);
            hkpWorld_UpdateCollisionFilterOnEntity(HavokEntity_World(vehicle->rigidBody), vehicle->rigidBody, 0, 1);
        }
    }
    vehicleBlock_Slot9(block, vehicle, world);
}

// 0x8262A0E8
void vehicleBlockWheel_Slot10(VehicleBlock* block, Entity* vehicle, GameWorld*)
{
    auto* const self = Wheel(block);
    self->car = nullptr;
    self->wheelIndex = -1;
    vehicle->blockWeight = std::max(vehicle->blockWeight - self->weight, 0.0f);
}

// 0x8262A120. Its suspension starts at its spinning bone and points down the block.
void vehicleBlockWheel_Slot11(VehicleBlock* block, Entity* vehicle)
{
    auto* const self = Wheel(block);
    vehicleBlock_Slot11(self, vehicle);
    const SkeletonBone* const bone = Common_util_82212020(reinterpret_cast<void**>(self->model), self->spinningBone);
    VehicleWheelEntry& entry = self->wheelEntry;
    entry.axle = kBlockTurnNegativeXAxes[self->turn];
    entry.suspensionDirection = Scale(kBlockTurnYAxes[self->turn], -1.0f);
    entry.forward = Vec3_Cross(entry.axle, entry.suspensionDirection);
    entry.position = TransformPoint(Vec4{bone->position[0], bone->position[1], bone->position[2], 0.0f}, self->localTransform);
    entry.restPosition = MulAdd(entry.suspensionDirection, entry.suspensionLength, entry.position);
    self->suspensionLength = entry.suspensionLength;
}

// 0x8262A250. Faces it the way the seat does.
void vehicleBlockWheel_Slot15(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    auto* const self = Wheel(block);
    VehicleWheelEntry& own = self->wheelEntry;
    own.blockGroup = self->group;
    auto* const added = static_cast<VehicleWheelEntry*>(InlineArray_Push(&lists->wheels));
    *added = own;
    const Entity* const vehicle = self->vehicle;
    if (vehicle->hasSeatAxes && Dot3(vehicle->seatAxisZ, own.forward) < 0.0f)
    {
        added->forward = Scale(own.forward, -1.0f);
        added->axle = Scale(own.axle, -1.0f);
        own.forward = added->forward;
        own.axle = added->axle;
    }
    added->block = self;
}

// 0x8262A310
void vehicleBlockWheel_Slot16(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    auto* const self = Wheel(block);
    self->lastWheelFlags = self->wheelEntry.flags;
    for (auto* entry = InlineArray_Begin<VehicleWheelEntry>(lists->wheels);
         entry < InlineArray_End<VehicleWheelEntry>(lists->wheels); ++entry)
    {
        if (entry->block == self)
        {
            self->wheelEntry = *entry;
            break;
        }
    }
    const uint32_t flags = self->wheelEntry.flags;
    const uint32_t bits = self->modelValues[(flags & kDriven ? 1 : 0) + (flags & kSteers ? 2 : 0)];
    if (self->model)
        SetModelValues(self->model, bits);
    WheelInfo(self).suspensionLength = self->suspensionLength;
}

// 0x8262A458
int32_t vehicleBlockWheel_Init(Object* object, const ObjCreateParams* created)
{
    constexpr uint32_t kSteeringRole = 64;
    constexpr uint32_t kSuspensionRole = 65;
    constexpr uint32_t kSpinningRole = 66;
    constexpr uint32_t kSecondSpinningRole = 90;
    constexpr float kTurn = 6.2831855f;
    static_assert(offsetof(VehicleWheelEntry, mass) - offsetof(VehicleWheelEntry, flags) ==
                  sizeof(VehicleBlockWheelParams::wheelEntry));
    auto* const self = static_cast<VehicleBlockWheel*>(object);
    const auto* const params = static_cast<const VehicleBlockWheelParams*>(created);
    self->landingCue = params->landingCue;
    self->landingRumble = params->landingRumble;
    std::memcpy(&self->wheelEntry.flags, params->wheelEntry, sizeof(params->wheelEntry));
    self->wheelEntry.mass = self->massProperties.mass;
    self->lastWheelFlags = 0;
    self->fullSkidSlip = params->fullSkidSlip;
    self->skidStartSlip = params->skidStartSlip;
    self->surface = 0;
    self->lastMarkSurface = 0;
    self->skid = 0.0f;
    self->lastMarkSkid = 0.0f;
    self->suspensionCue = params->suspensionCue;
    self->suspensionVolumeScale = params->suspensionVolumeScale;
    const uint8_t* const roles = Block_BoneRoles(self);
    self->steeringBone = roles ? roles[kSteeringRole] : kNoBone;
    self->suspensionBone = roles ? roles[kSuspensionRole] : kNoBone;
    self->spinningBone = roles ? roles[kSpinningRole] : kNoBone;
    self->secondSpinningBone = roles ? roles[kSecondSpinningRole] : kNoBone;
    self->touchesGround = 0;
    self->reducedGripTime = 0.0f;
    self->touchedGround = 0;
    self->gripFlags = 0;
    self->trackQuadLength = self->wheelEntry.radius * kTurn / params->trackQuadCount;
    std::copy(std::begin(params->modelValues), std::end(params->modelValues), std::begin(self->modelValues));
    self->trackQuads = nullptr;
    self->makesEffects = 1;
    for (int i = 0; i < 5; ++i)
    {
        if (params->surfaceEffects[i])
            self->surfaceEffects[i] = static_cast<const AssetId*>(Asset_Get(&params->surfaceEffects[i], 0));
    }
    return 1;
}

// 0x8262A6D0
void vehicleBlockWheel_Destroy(Object* object)
{
    for (const AssetId* const effects : static_cast<VehicleBlockWheel*>(object)->surfaceEffects)
    {
        if (effects)
            Asset_Release(const_cast<AssetId*>(effects));
    }
}

// 0x821E3598
void UsesStr_setting_automatic(Object* object, void* message)
{
    constexpr uint8_t kNoSurface = 25;
    auto* const self = static_cast<VehicleBlockWheel*>(object);
    switch (*static_cast<const int32_t*>(message))
    {
    case kObjMsgAvatarDeleteShapeReferences:
    {
        const auto* const range = static_cast<const WorldMessageRange*>(message);
        const VehicleWheelCollideWheel& collide = CollideWheel(self);
        if (!collide.entity || collide.shapeKey == kNoShape)
            break;
        for (auto* contact = static_cast<const VehicleSpringContact*>(range->begin); contact < range->end; ++contact)
        {
            if (contact->entity == collide.entity && contact->shapeKey == collide.shapeKey)
            {
                WheelInfo(self).contactBody = nullptr;
                WheelInfo(self).contactShapeKey = kNoShape;
            }
        }
        break;
    }
    case kVehicleMsgReduceGrip:
    {
        auto* const grip = static_cast<VehicleMessageGrip*>(message);
        self->reducedGripTime += grip->duration;
        self->gripFlags |= kGripReduced;
        grip->handled = 1;
        break;
    }
    case kVehicleMsgGetCombinedFriction:
        if (self->touchesGround)
        {
            auto* const friction = static_cast<VehicleMessageFriction*>(message);
            ++friction->wheelsOnGround;
            friction->totalFriction += self->contactFriction;
        }
        break;
    case kVehicleMsgVehicleRemoved:
    {
        const GameWorld* const world = self->vehicle->world;
        RemoveEffect(world, self->hitEffect);
        RemoveEffect(world, self->rollingEffect);
        RemoveEffect(world, self->skidEffect);
        break;
    }
    case kVehicleMsgGetAdvancedSettingsList:
    {
        auto* const settings = static_cast<VehicleMessageSettingsList*>(message);
        settings->settings = kWheelSettings;
        settings->settingCount = static_cast<int32_t>(std::size(kWheelSettings));
        break;
    }
    case kVehicleMsgSetUpModelForSetting:
    {
        const auto* const setting = static_cast<const VehicleMessageSettingModel*>(message);
        UsesStr_setting_automatic_helper(self, setting->model, setting->setting);
        break;
    }
    case kVehicleMsgTickModelForSetting:
    {
        const auto* const setting = static_cast<const VehicleMessageSettingModel*>(message);
        UsesStr_setting_automatic_helper_82629B08(self, setting->model, setting->setting);
        break;
    }
    case kVehicleMsgGetContactedSurface:
    {
        auto* const surface = static_cast<VehicleMessageSurface*>(message);
        surface->surface = self->touchesGround ? self->surface : kNoSurface;
        surface->flags = self->touchesGround ? self->surfaceFlags : 0;
        surface->skid = self->skid;
        break;
    }
    case kObjMsgBanjoVehicleSampleRegisterWheel:
    {
        const auto* const wheel = static_cast<const VehicleRegisterWheelMessage*>(message);
        self->car = wheel->car;
        self->wheelIndex = wheel->wheelIndex;
        break;
    }
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8262A748
int32_t vehicleBlockWheel_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                                uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x43023;
    auto* const self = Wheel(block);
    const int32_t turned = vehicleBlockWheel_util_8262A7E0(self, vehicle, rotation);
    if (!vehicleBlock_Slot5(self, vehicle, position, turned, shift, flags | kSlot5Flags))
        return 0;
    ++vehicle->wheelCount;
    self->car = nullptr;
    self->surface = 0;
    self->lastMarkSurface = 0;
    self->touchesGround = 0;
    self->touchedGround = 0;
    return 1;
}

// 0x8262A7C8
void vehicleBlockWheel_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    --vehicle->wheelCount;
    vehicleBlock_Slot6(block, vehicle, world);
}

// 0x8222CF70
void vehicleBlockWheel_InitClass_callback_8222CF70(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Wheel(block);
    vehicleBlock_Slot7(self, vehicle, dt);
    vehicleBlockWheel_InitClass_callback_helper_8262A8C0(vehicle, self);
    vehicleBlockWheel_InitClass_callback_helper_8262A9D0(vehicle, self);
    vehicleBlockWheel_InitClass_callback_helper_8222C410(vehicle, self);
    vehicleBlockWheel_InitClass_callback_helper(vehicle, self);
    if (self->reducedGripTime == 0.0f)
        return;
    self->reducedGripTime = std::max(self->reducedGripTime - vehicle->frameTime, 0.0f);
    if (self->reducedGripTime == 0.0f)
        self->gripFlags &= ~kGripReduced;
}

// 0x82200B18
void vehicleBlockWheel_InitClass_callback(VehicleBlock* block, Entity* vehicle, float)
{
    auto* const self = Wheel(block);
    const VehicleCar820037CC* const car = self->car;
    if (car && car->isEnabled && HavokEntity_World(vehicle->rigidBody))
    {
        const VehicleWheelCollideWheel& collide = CollideWheel(self);
        const HavokVehicleWheelInfo& info = WheelInfo(self);
        self->touchedGround = self->touchesGround;
        self->touchesGround = collide.entity != nullptr;
        if (collide.entity)
        {
            TouchGround(self, vehicle, collide, info);
        }
        else
        {
            self->surface = 0;
            self->surfaceFlags = 0;
            self->groundIsFixed = 0;
            self->groundVelocity = kNowhere;
        }
        self->spinAngle = info.spinAngle;
        self->steeringAngle = static_cast<const float*>(car->wheelSteeringAngles.data)[self->wheelIndex];
        self->suspensionLength = std::max(info.suspensionLength, 0.0f) * vehicle->vehicleParts.suspensionShare;
        self->contactPoint = Direction(info.contactPoint);
        self->contactNormal = Direction(info.contactNormal);
        self->sideForce = info.sideForce;
        self->spinAxis = info.spinAxis;
        self->skid = Math_Remap(info.skidEnergy, self->skidStartSlip, std::max(self->fullSkidSlip, info.skidEnergy), 0.0f, 1.0f);
        RumbleSkid(self, vehicle);
        auto& spring = static_cast<VehicleSuspensionSpring*>(car->suspension->springs.data)[self->wheelIndex];
        self->suspensionClosingSpeed = spring.closingSpeed;
        spring.closingSpeed = 0.0f;
        self->carSteps = 1;
        SetFriction(self, vehicle, info);
    }
    else
    {
        self->carSteps = 0;
        self->touchesGround = 0;
        self->surfaceFlags = 0;
        self->skid = 0.0f;
    }
    if (vehicle->isKeyframed)
        self->suspensionLength = self->wheelEntry.suspensionLength * vehicle->suspensionShare;
}

// 0x8262A8C0. The first of the vehicle's wheels to land in a step sounds; the hardest suspension's cue is kept.
void vehicleBlockWheel_InitClass_callback_helper_8262A8C0(Entity* vehicle, VehicleBlockWheel* wheel)
{
    constexpr float kRumbleHit = 5.0f;
    constexpr float kLeastClosing = 0.01f;
    if (wheel->touchesGround && !wheel->touchedGround && !vehicle->playedWheelSound)
    {
        const float hit = std::fabs(Dot3(wheel->groundVelocity, wheel->contactNormal));
        if (hit > 0.0f)
        {
            PhysicsObject_TryPlayImpactAudio(vehicle, hit, &wheel->landingCue, vehicle->position);
            if (hit > kRumbleHit && wheel->landingRumble)
                Common_util_825E93B8(vehicle, &wheel->landingRumble);
            vehicle->playedWheelSound = 1;
        }
    }
    const float closing = std::fabs(wheel->suspensionClosingSpeed);
    if (closing > kLeastClosing && wheel->suspensionCue)
    {
        const float strength = closing * wheel->suspensionVolumeScale;
        if (strength > vehicle->hardestSuspensionHit)
        {
            vehicle->hardestSuspensionHit = strength;
            vehicle->suspensionCue = wheel->suspensionCue;
        }
    }
}

// 0x8262A9D0
void vehicleBlockWheel_InitClass_callback_helper_8262A9D0(Entity* vehicle, VehicleBlockWheel* wheel)
{
    constexpr float kLift = 0.27f;
    if (!wheel->makesEffects)
        return;
    GameWorld* const world = vehicle->world;
    const auto& fx = *static_cast<const WheelFxSettings*>(world->level->vehicleParams.wheelFxSettings);
    bool rolling = false;
    bool skidding = false;
    if (wheel->touchesGround)
    {
        const Vec4 position = MulAdd(wheel->contactNormal, kLift, wheel->contactPoint);
        if (!wheel->touchedGround)
        {
            SpawnHitEffect(world, wheel, fx, position);
        }
        else
        {
            if (wheel->hitEffect)
                MoveEffect(wheel->hitEffect, wheel->contactPoint, wheel->contactNormal);
            rolling = StepRollingEffect(vehicle, wheel, fx, position);
            skidding = wheel->skid > kLeastSkid;
            if (skidding)
                StepSkidEffect(vehicle, wheel, position);
        }
    }
    if (!skidding)
        RemoveEffect(world, wheel->skidEffect);
    if (rolling || !(wheel->rollingTime > 0.0f))
        return;
    wheel->rollingTime = std::max(wheel->rollingTime - vehicle->frameTime, 0.0f);
    if (wheel->rollingTime == 0.0f)
        RemoveEffect(world, wheel->rollingEffect);
}

// 0x8222C410. In an editor it sways to show what it does.
void vehicleBlockWheel_InitClass_callback_helper_8222C410(Entity* vehicle, VehicleBlockWheel* wheel)
{
    constexpr int32_t kDriverSeat = 2;
    constexpr float kLeastFuel = 0.1f;
    const VehicleWheelEntry& entry = wheel->wheelEntry;
    if (vehicle->editorCount > 0)
    {
        const bool steers = (entry.flags & kSteers) && Vehicle_util_825F6710(vehicle, kDriverSeat, 0, 0) > 0;
        const bool driven = (entry.flags & kDriven) && vehicle->fuelCapacity > kLeastFuel && vehicle->engineCount;
        wheel->steeringAngle = steers ? vehicle->previewSteer : 0.0f;
        wheel->spinAngle = driven ? vehicle->previewSpin : 0.0f;
    }
    Common_util_82211AD0(wheel, wheel->steeringBone, kAxisY, -wheel->steeringAngle);
    wheel->shownSteeringAngle = wheel->steeringAngle;
    Vec4 offset = Scale(entry.suspensionDirection, wheel->suspensionLength);
    if (entry.suspensionDirection.y > 0.0f)
        offset.y = std::fabs(offset.y);
    Common_util_8222C388(wheel, wheel->suspensionBone, InverseRotate(kBlockTurns[wheel->turn], offset));
    wheel->shownSuspensionLength = wheel->suspensionLength;
    Common_util_82211AD0(wheel, wheel->spinningBone, kAxisX, wheel->spinAngle);
    if (wheel->secondSpinningBone != kNoBone)
        Common_util_82211AD0(wheel, wheel->secondSpinningBone, kAxisX, wheel->spinAngle);
    wheel->shownSpinAngle = wheel->spinAngle;
}

// 0x821E8CD0. A track is laid a little ahead of the wheel, a skid mark up to it.
void vehicleBlockWheel_InitClass_callback_helper(Entity* vehicle, VehicleBlockWheel* wheel)
{
    constexpr float kAhead = 0.033333335f;
    if (!wheel->touchesGround)
    {
        if (wheel->lastMarkSkid != 0.0f)
        {
            EndSkid(vehicle, wheel);
        }
        else
        {
            const Vec4 direction = Vec3_Normalize(Sub(wheel->lastMarkPosition, wheel->contactPoint));
            wheel->lastMarkSide = Vec3_Normalize(Vec3_Cross(wheel->contactNormal, direction));
        }
        KeepMark(wheel);
        wheel->skidTextureOffset = RandomUnit();
        return;
    }

    const auto* const marks = static_cast<const WheelMarks*>(vehicle->world->physics.wheelmarksTable);
    const WheelMarks& now = marks[wheel->surface];
    const WheelMarks& last = marks[wheel->lastMarkSurface];
    const Vec4 ahead = MulAdd(wheel->groundVelocity, kAhead, wheel->contactPoint);
    if (now.makesTrack && (!last.makesTrack || !wheel->touchedGround))
    {
        wheel->lastMarkSurface = wheel->surface;
        wheel->startsTrack = 1;
        wheel->lastMarkPosition = wheel->contactPoint;
        wheel->lastMarkNormal = wheel->contactNormal;
        return;
    }
    if (now.makesSkid && last.makesSkid && wheel->skid != 0.0f && wheel->groundIsFixed)
    {
        ContinueSkid(vehicle, wheel);
        return;
    }
    if (last.makesSkid && wheel->lastMarkSkid != 0.0f)
    {
        EndSkid(vehicle, wheel);
        KeepMark(wheel);
    }
    else
    {
        wheel->lastMarkSurface = wheel->surface;
        wheel->lastMarkSkid = wheel->skid;
        if (now.makesTrack && last.makesTrack)
            LayTrack(vehicle, wheel, ahead);
    }
    wheel->skidTextureOffset = RandomUnit();
}

// 0x8252EAC0. In multiplayer a vehicle records no more than 36 in two seconds.
void vehicleBlockWheel_InitClass_callback_helper_8252EAC0(Entity* vehicle, const Vec4* corners, const Vec4* values,
                                                          const float* uvs)
{
    constexpr int32_t kQuadEvent = 25;
    constexpr float kForever = 9999999.0f;
    constexpr float kPeriod = 2.0f;
    constexpr uint32_t kMostRecorded = 35;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    ScriptHandle* const entry = ScriptHandles_Find(&script->handles, vehicle, 0);
    if (!entry)
        return;
    if (g_isOnline)
    {
        const float now = Time_SinceStartup();
        if (now - entry->word3.quadPeriodStart >= kPeriod)
        {
            entry->word3.quadPeriodStart = now;
            entry->word3.quadsInPeriod = 0;
        }
        else if (entry->word3.quadsInPeriod > kMostRecorded)
        {
            return;
        }
        ++entry->word3.quadsInPeriod;
    }
    WheelQuadEvent event{};
    std::copy(corners, corners + 4, event.corners);
    event.values = *values;
    event.id = entry->id;
    std::copy(uvs, uvs + 8, event.uvs);
    event.lifetime = kForever;
    script->recorder->vf4(script, kQuadEvent, &event);
}
