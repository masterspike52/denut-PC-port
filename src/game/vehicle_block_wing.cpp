#include "game/vehicle_block_wing.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "core/inline_array.h"
#include "core/thread_context.h"
#include "game/actuator.h"
#include "game/asset_handlers.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/replay_recorder.h"
#include "game/replay_saving.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_slots.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "game/vehicle_surfaces.h"
#include "game/water_query.h"
#include "game/world_query.h"
#include "libraries/havok.h"

using namespace BlockMath;

namespace
{
constexpr int32_t kNoBone = 255;
constexpr uint32_t kFlapRole = 79; // the first of three
constexpr uint32_t kTipRole = 82;  // likewise
constexpr uint8_t kFoldingValue = 1; // its model's value
constexpr float kFoldTime = 0.9f;

enum WingState : int32_t
{
    kUnfolding = 1,
    kOut = 2,
    kFolding = 3,
};

VehicleBlockWing* Wing(VehicleBlock* block)
{
    return static_cast<VehicleBlockWing*>(block);
}

HavokReferencedObject* AllocHavokObject(int32_t size, int32_t memoryClass)
{
    auto* const object =
        static_cast<HavokReferencedObject*>(hkThreadMemory_allocateChunk(t_havokThreadMemory, size, memoryClass));
    object->memSizeAndFlags = static_cast<uint16_t>(size);
    return object;
}

HavokReferencedObject* MakePhantom(const Vec4& half)
{
    constexpr int32_t kBoxSize = 0x30;
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr int32_t kPhantomSize = 0x160;
    constexpr int32_t kPhantomMemoryClass = 49;
    constexpr uint32_t kPhantomFilter = 7;
    const Matrix44 transform{
        {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}};
    HavokReferencedObject* const box =
        hkpBoxShape_ctor_2(AllocHavokObject(kBoxSize, kShapeMemoryClass), &half, 0.0f);
    HavokReferencedObject* const phantom = hkpSimpleShapePhantom_ctor(
        AllocHavokObject(kPhantomSize, kPhantomMemoryClass), box, &transform, kPhantomFilter);
    HavokReferencedObject_RemoveReference(box);
    return phantom;
}

float Toward(float value, float target, float step)
{
    return value + std::clamp(target - value, -step, step);
}

// The sine that many whole turns into its wobble.
float Wave(float turns)
{
    return Math_Sin_8221C130((turns - std::nearbyint(turns)) * 6.2831855f);
}

// How far the tip bends t into its wobble, which dies away.
float TipWobble(float t)
{
    constexpr float kTurns = 8.0f;
    constexpr float kMost = 0.33333334f;
    return Wave(t * kTurns) * (kMost - t * kMost);
}

void ShowLocators(const VehicleBlockWing* self)
{
    if (self->vapourTrail)
        Common_util_821DDB40(self->vapourTrail);
    if (self->barrelRollVapourTrail)
        Common_util_821DDB40(self->barrelRollVapourTrail);
}

void HideLocators(const VehicleBlockWing* self)
{
    if (self->vapourTrail)
        Common_util_821DA768(self->vapourTrail);
    if (self->barrelRollVapourTrail)
        Common_util_821DA768(self->barrelRollVapourTrail);
}

// Calls the visitor with each of the block's surfaces on the vehicle's flight.
template <typename Visitor>
void VisitSurfaces(const Entity* vehicle, int32_t id, Visitor visitor)
{
    const auto* const flight = static_cast<const VehicleFlight1064*>(vehicle->controllers[1]);
    if (!flight)
        return;
    auto** const surfaces = static_cast<VehicleSurface82160ACC**>(flight->surfaces.data);
    for (int32_t i = 0; i < flight->surfaces.size; ++i)
    {
        if (surfaces[i]->blockId == id)
            visitor(surfaces[i]);
    }
}

void SwitchSurfaces(const VehicleBlockWing* self, const Entity* vehicle)
{
    VisitSurfaces(vehicle, self->id,
                  [self](VehicleSurface82160ACC* surface) { surface->isEnabled = self->isUnfolded != 0; });
}

// Has the vehicle's probe take in the block's shapes only while it's out.
void SwitchProbeShift(const VehicleBlockWing* self, const Entity* vehicle)
{
    const auto* const action = static_cast<const HavokActionRigidBodyPhysics*>(vehicle->probeAction);
    if (!action || !self->usesProbeShift || !self->probeShift || !action->probe)
        return;
    const uint32_t bit = 1u << self->probeShift;
    if (self->isUnfolded)
        action->probe->groupMask |= bit;
    else
        action->probe->groupMask &= ~bit;
}

// Who steers the vehicle; null while its disabledCount, or an attached one's, is positive.
const Entity_18E8_08* Driver(const Entity* vehicle)
{
    if (vehicle->disabledCount > 0 || std::any_of(vehicle->attached, vehicle->attachedEnd,
                                            [](const Entity* attached) { return attached->disabledCount > 0; }))
        return nullptr;
    return Common_util_82201350(vehicle, false);
}

void SwitchOffWings(Entity* vehicle)
{
    constexpr uint16_t kFoldingWing = 9;
    for (Entity_1498* entry = vehicle->blocks; entry < vehicle->blocksEnd; ++entry)
    {
        VehicleBlock* const block = entry->block;
        if (block->kind != kFoldingWing)
            continue;
        int32_t off[2] = {0, 0};
        static_cast<const VehicleBlockTable*>(block->objectClass)->takeNetPair(block, vehicle, off);
    }
}

void PlaceHinges(VehicleBlockWing* self, Entity* vehicle)
{
    const Vec4& turn = kBlockTurns[self->turn];
    const Vec4 position = Add(self->localTransform.r[3], Quat_Rotate(turn, self->hingeRoot));
    const Vec4 rotation = Quat_Multiply(turn, kBlockTurns[self->hingeTurn]);
    if (vehicle->editorCount > 0 || vehicle->isPickedUp)
        return;
    vehicleBlockWing_InitClass_callback_helper_8254A2E8(&self->hinges, vehicle, vehicle->rigidBody, &position, &rotation);
    self->hinges.unkF0 = self->unk734;
    vehicleBlockWing_InitClass_callback_helper_8254AC90(&self->hinges);
    WingHinges_Unfold(&self->hinges);
}

// A folding wing's step: its switch, and unfolding or folding.
void StepFolding(VehicleBlockWing* self, Entity* vehicle, float dt)
{
    constexpr float kTip = 3.8f;
    constexpr float kRoot = -1.3f;
    if (self->switchedOn != self->countedSwitch)
    {
        self->countedSwitch = self->switchedOn;
        self->unfoldRequests += self->switchedOn ? 1 : -1;
    }
    if ((self->isUnfolded != 0) != (self->unfoldRequests > 0))
        vehicleBlockWing_InitClass_callback_helper_8262C248(vehicle, self);
    if (self->foldTimeLeft <= 0.0f)
        return;
    self->foldTimeLeft = ToZero(self->foldTimeLeft, vehicle->frameTime);
    if (self->foldTimeLeft == 0.0f)
    {
        --vehicle->activeCounts[3];
        if (self->isUnfolded)
        {
            vehicleBlockWing_DestroyHinges(&self->hinges);
            Common_util_8260FDC8(self, kFoldingValue, 1);
        }
        return;
    }
    vehicleBlockWing_InitClass_callback_helper(&self->hinges, dt);
    if (self->isUnfolded)
        vehicleBlockWing_InitClass_callback_helper_8262CA88(self, TransformPoint(Scale(kAxisX, kRoot), self->transform),
                                                            TransformPoint(Scale(kAxisX, kTip), self->transform));
}
} // namespace

// 0x8262AEB8. The Xbox gives its own 1904 bytes.
void vehicleBlockWing_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockWing);
    sizes->paramsSize = sizeof(VehicleBlockWingParams);
}

// 0x8262AED0
const ObjectClass* VehicleBlockWing_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockWing_InitClass>();
}

// 0x8262AF18
void vehicleBlockWing_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockWing_GetSize;
    table->init = vehicleBlockWing_Init;
    table->destroy = vehicleBlockWing_Destroy;
    table->handleMessage = vehicleBlockWing_HandleMessage;
    table->attachToVehicle = vehicleBlockWing_Slot5;
    table->detachFromVehicle = vehicleBlockWing_Slot6;
    table->update = vehicleBlockWing_Slot7;
    table->secondUpdate = vehicleBlockWing_InitClass_callback;
    table->enterWorld = vehicleBlockWing_Slot9;
    table->leaveWorld = vehicleBlockWing_Slot10;
    table->addShapes = vehicleBlockWing_Slot11;
    table->onMerged = vehicleBlock_Slot13;
    table->onSplit = vehicleBlock_Slot14;
    table->addToPhysicsLists = vehicleBlockWing_Slot15;
    table->readPhysicsLists = vehicleBlockWing_Slot16;
    table->fire = vehicleBlockWing_Slot18;
    table->takeNetPair = vehicleBlockWing_Slot20;
    table->fillNetPair = vehicleBlockWing_InitClass_callback_821E2F30;
    table->sendsNetPair = ObjectClass_ReturnOne;
    table->canFire = vehicleBlockHorn_Slot24;
}

// 0x8262B030
int32_t vehicleBlockWing_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kLocked = 3;
    constexpr int32_t kNoHinge = 3;
    auto* const self = static_cast<VehicleBlockWing*>(object);
    const auto* const params = static_cast<const VehicleBlockWingParams*>(created);
    std::memcpy(&self->surfaceEntry, params->surfaceEntry, offsetof(VehicleSurfaceEntry, block));
    self->firstFlapTarget = 0.0f;
    self->secondFlapTarget = 0.0f;
    const uint8_t* const roles = Block_BoneRoles(self);
    for (uint32_t i = 0; i < 3; ++i)
    {
        self->flaps[i].bone = roles ? roles[kFlapRole + i] : kNoBone;
        self->flaps[i].angle = 0.0f;
        self->tipBones[i] = roles ? roles[kTipRole + i] : kNoBone;
    }
    self->tipBend = 0.0f;
    self->folds = params->folds;
    self->foldTimeLeft = kFoldTime;
    self->isUnfolded = 0;
    if (self->folds)
    {
        Block_ChangeState(self, kFolding, kLocked);
        Common_util_8260FDC8(self, kFoldingValue, 0);
        self->hinges.isInWorld = 0;
        self->hinges.hinge = kNoHinge;
        self->hinges.params = params->hingeParams;
        UsesStr_vapourTrailLocator_helper(&self->hinges);
        self->hingeRoot = Vec4{params->hingeRoot[0], params->hingeRoot[1], params->hingeRoot[2], 0.0f};
        self->hingeTurn = params->hingeTurn;
        self->unk734 = params->unk4C0;
        self->roomHalfSize = Vec4{1.9f, 0.25f, 1.0f, 0.0f};
        self->roomCentre = Vec4{0.8f, 0.0f, 0.5f, 0.0f};
        self->roomPhantom = MakePhantom(self->roomHalfSize);
    }
    self->vapourTrail = LocatorList_FindByName(&self->model->effects, "vapourTrailLocator");
    self->barrelRollVapourTrail = LocatorList_FindByName(&self->model->effects, "barrelRollVapourTrailLocator");
    self->unfoldSoundHandle = nullptr;
    self->unfoldSound = params->unfoldSound;
    self->foldSoundHandle = nullptr;
    self->foldSound = params->foldSound;
    return 1;
}

// 0x8262B420
void vehicleBlockWing_Destroy(Object* object)
{
    auto* const self = static_cast<VehicleBlockWing*>(object);
    if (self->folds)
        WingHinges_Destroy(&self->hinges);
    if (self->roomPhantom)
        HavokReferencedObject_RemoveReference(self->roomPhantom);
    self->roomPhantom = nullptr;
}

// 0x8262B4B8
void vehicleBlockWing_HandleMessage(Object* object, void* message)
{
    constexpr float kWobbleTime = 2.0f;
    auto* const self = static_cast<VehicleBlockWing*>(object);
    switch (*static_cast<const int32_t*>(message))
    {
    case kVehicleMsgVehicleRemoved:
        Block_StopSound(self->vehicle, self, self->unfoldSoundHandle);
        Block_StopSound(self->vehicle, self, self->foldSoundHandle);
        break;
    case kBlockMsgVehicleBlockCollision:
        self->wobbleTime = kWobbleTime;
        break;
    case kObjMsgBanjoVehicleBlockBeingEditedChange:
        self->unfoldRequests += static_cast<const VehicleMessageInt*>(message)->unk04 ? 1 : -1;
        break;
    case kObjMsgBanjoVehicleBlockGetFreezeProperties:
        static_cast<WorldMessageFreezeProperties*>(message)->hidesCrystal = self->isUnfolded == 0;
        return;
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x8262B598
int32_t vehicleBlockWing_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position, int32_t rotation,
                               uint32_t* shift, uint32_t flags)
{
    constexpr uint32_t kSlot5Flags = 0x603003;
    constexpr uint32_t kFoldingFlag = 0x10000;
    auto* const self = Wing(block);
    ++vehicle->weightCounts[1];
    flags |= kSlot5Flags;
    if (self->folds)
    {
        flags |= kFoldingFlag;
        if (self->foldTimeLeft > 0.0f)
            ++vehicle->activeCounts[3];
    }
    if (!vehicleBlock_Slot5(self, vehicle, position, rotation, shift, flags))
        return 0;
    self->unfoldSoundHandle = Block_MakeSound(vehicle, self->unfoldSound, MultiRef_callback_825F9890);
    self->foldSoundHandle = Block_MakeSound(vehicle, self->foldSound, MultiRef_callback_825F9890);
    return 1;
}

// 0x8262B678
void vehicleBlockWing_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Wing(block);
    --vehicle->weightCounts[1];
    Block_DropSound(vehicle, self, self->unfoldSoundHandle);
    Block_DropSound(vehicle, self, self->foldSoundHandle);
    if (self->folds && self->foldTimeLeft > 0.0f)
        --vehicle->activeCounts[3];
    vehicleBlock_Slot6(self, vehicle, world);
}

// 0x82254928
void vehicleBlockWing_Slot7(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Wing(block);
    vehicleBlock_Slot7(self, vehicle, dt);
    Block_TakeNetPair(self, vehicle);
    const bool allOut = self->isUnfolded && self->foldTimeLeft == 0.0f;
    if (self->folds)
    {
        if (allOut)
            ShowLocators(self);
        else if (!self->isUnfolded)
            HideLocators(self);
    }
    if (!self->folds || allOut)
        vehicleBlockWing_UpdateVapourTrails(vehicle, self);
}

// 0x821D9B68
void vehicleBlockWing_InitClass_callback(VehicleBlock* block, Entity* vehicle, float dt)
{
    auto* const self = Wing(block);
    const Entity_18E8_08* const driver = Driver(vehicle);
    if (!self->hasStepped)
    {
        self->hasStepped = 1;
        if (self->folds)
            SwitchProbeShift(self, vehicle);
    }
    if (self->roomPhantom)
    {
        const Vec4 rotation = Quat_FromMatrix(self->transform);
        Matrix44 transform;
        hkRotation_setFromQuaternion(&transform, &rotation);
        transform.r[3] = TransformPoint(self->roomCentre, self->transform);
        Common_util_829784F8(self->roomPhantom, &transform);
    }
    VisitSurfaces(vehicle, self->id, [self](const VehicleSurface82160ACC* surface) {
        const auto* const own = static_cast<const VehicleSurface82003CF8*>(surface);
        self->firstFlapTarget = own->firstFlapTarget;
        self->secondFlapTarget = own->secondFlapTarget;
    });
    vehicleBlockWing_InitClass_callback_helper_8262BB40(vehicle, self, dt, driver);
    if (self->folds)
        StepFolding(self, vehicle, dt);
    Common_util_8260F5C8(self, vehicle, dt);
    self->usesFoldedPhantom = 1;
}

// 0x8262B720
void vehicleBlockWing_Slot9(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Wing(block);
    if (self->roomPhantom)
    {
        hkpWorld_AddPhantom(t_threadContext.world, self->roomPhantom);
        HavokWorldObject_SetUserData(self->roomPhantom, vehicle);
        self->foldedPhantom = self->roomPhantom;
    }
    vehicleBlock_Slot9(self, vehicle, world);
}

// 0x8262B780
void vehicleBlockWing_Slot10(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = Wing(block);
    if (self->folds)
        vehicleBlockWing_DestroyHinges(&self->hinges);
    if (self->roomPhantom)
    {
        HavokWorldObject_SetUserData(self->roomPhantom, nullptr);
        if (void* const physics = HavokPhantom_World(self->roomPhantom))
            hkpWorld_RemovePhantom(physics, self->roomPhantom);
        self->foldedPhantom = nullptr;
    }
    vehicleBlock_Slot10(self, vehicle, world);
}

// 0x8262B800. Its surface lies as the block does, its area that of its shapes' faces.
void vehicleBlockWing_Slot11(VehicleBlock* block, Entity* vehicle)
{
    constexpr float kLeast = 0.01f;
    auto* const self = Wing(block);
    Vec4 position;
    VehicleBlockGrid_GridPosToCentroidSpace(&vehicle->blockGrid, &self->cell, &position);
    const int32_t up = vehicleBlockWeapon_util_82367EF0(kBlockTurnYAxes[self->turn]);
    self->isUpsideDown = up == 2 || up == 3 || up == 4;
    const float side = self->isUpsideDown ? -1.0f : 1.0f;

    VehicleSurfaceEntry& surface = self->surfaceEntry;
    const Vec4 across = Scale(kBlockTurnNegativeXAxes[self->turn], side);
    const Vec4& along = kBlockTurnZAxes[self->turn];
    surface.position[0] = position.x;
    surface.position[1] = position.y;
    surface.position[2] = position.z;
    surface.across[0] = across.x;
    surface.across[1] = across.y;
    surface.across[2] = across.z;
    surface.along[0] = along.x;
    surface.along[1] = along.y;
    surface.along[2] = along.z;
    surface.unk18 = 0.0f;
    for (auto* record = InlineArray_Begin<VehicleBlockShape>(self->shapes);
         record < InlineArray_End<VehicleBlockShape>(self->shapes); ++record)
    {
        const ProbeShape* const shape = Common_util_8234E620(record->kind);
        for (int32_t i = 0; i < 6; ++i)
        {
            ProbeFaceParams& face = record->faces[i];
            const float divisor = face.airLift.w;
            face.airLift = Scale(record->faceDirections[i], side);
            face.airLift.w = divisor;
            const float kept = face.waterLift.w;
            face.waterLift = Scale(record->secondFaceDirections[i], side);
            face.waterLift.w = kept;
            if (divisor > kLeast)
                surface.unk18 += shape->faces[i].area / divisor;
        }
    }
    surface.block = self;
    vehicleBlock_Slot11(self, vehicle);
}

// 0x8262BA48
void vehicleBlockWing_Slot15(VehicleBlock* block, VehiclePhysicsLists* lists)
{
    *static_cast<VehicleSurfaceEntry*>(InlineArray_Push(&lists->surfaces)) = Wing(block)->surfaceEntry;
}

// 0x8262BA88
void vehicleBlockWing_Slot16(VehicleBlock* block, VehiclePhysicsLists*)
{
    const auto* const self = Wing(block);
    if (self->folds)
        SwitchSurfaces(self, self->vehicle);
}

// 0x8262BAF8. Nothing switches while one of the vehicle's wings is on its way, or an EMP has it.
void vehicleBlockWing_Slot18(VehicleBlock* block, Entity* vehicle, int32_t)
{
    auto* const self = Wing(block);
    if (self->folds && !vehicle->activeCounts[3] && !(vehicle->vehicleFlags & 1))
        self->switchedOn = self->countedSwitch == 0;
}

// 0x8262BB30
void vehicleBlockWing_Slot20(VehicleBlock* block, Entity*, int32_t* pair)
{
    Wing(block)->switchedOn = pair[0];
}

// 0x821E2F30
void vehicleBlockWing_InitClass_callback_821E2F30(VehicleBlock* block, Entity*, int32_t* pair)
{
    pair[0] = Wing(block)->countedSwitch;
    pair[1] = 0;
}

// 0x8262BB40
void vehicleBlockWing_InitClass_callback_helper_8262BB40(Entity* vehicle, VehicleBlockWing* wing, float dt,
                                                         const Entity_18E8_08* driver)
{
    constexpr float kTipAngle = 0.05236f;
    constexpr float kFlapAngle = 0.7853982f; // flt_82DA32F4
    const float side = wing->isUpsideDown ? -1.0f : 1.0f;
    vehicleBlockWing_InitClass_callback_helper_8262BC70(vehicle, wing, dt, side, driver);
    vehicleBlockWing_InitClass_callback_helper_8262BFC8(wing, dt, driver);
    if (!Block_Bones(wing))
        return;
    for (const int32_t bone : wing->tipBones)
    {
        if (bone != kNoBone)
            Common_util_82211AD0(wing, static_cast<uint32_t>(bone), kAxisZ, wing->tipBend * side * kTipAngle);
    }
    for (const auto& flap : wing->flaps)
    {
        if (flap.bone != kNoBone)
            Common_util_82211AD0(wing, static_cast<uint32_t>(flap.bone), kAxisX, flap.angle * side * kFlapAngle);
    }
}

// 0x8262BC70. Out, the tip bends against the way the block moves up or down.
void vehicleBlockWing_InitClass_callback_helper_8262BC70(Entity* vehicle, VehicleBlockWing* wing, float dt,
                                                         float side, const Entity_18E8_08* driver)
{
    constexpr float kWobbleTime = 2.0f;
    constexpr float kHit = 2.0f;
    constexpr float kPerSpeed = 0.06666667f;
    if (wing->wobbleTime > 0.0f)
    {
        wing->wobbleTime = ToZero(wing->wobbleTime, vehicle->frameTime);
        wing->tipBend = TipWobble(Math_Remap(wing->wobbleTime, kWobbleTime, 0.0f, 0.0f, 1.0f)) * kHit;
        return;
    }
    switch (wing->animState)
    {
    case kUnfolding:
    case kFolding:
        wing->tipBend = TipWobble(vehicleBlockWing_util(wing));
        break;
    case kOut:
    {
        float target = 0.0f;
        if (const void* const body = driver ? wing->vehicle->rigidBody : nullptr)
        {
            const Vec4 arm = Sub(wing->transform.r[3], HavokEntity_CenterOfMass(body));
            const Vec4 velocity =
                Add(Vec3_Cross(HavokRigidBody_AngularVelocity(body), arm), HavokRigidBody_LinearVelocity(body));
            const Vec4 down = Quat_Rotate(wing->vehicle->rotation, Scale(kBlockTurnYAxes[wing->turn], -side));
            target = Dot3(velocity, down) * kPerSpeed;
        }
        wing->tipBend = Toward(wing->tipBend, target, dt);
        break;
    }
    default:
        break;
    }
}

// 0x8262BFC8. Its flaps try themselves out as it unfolds, then follow its flight surface.
void vehicleBlockWing_InitClass_callback_helper_8262BFC8(VehicleBlockWing* wing, float dt,
                                                         const Entity_18E8_08* driver)
{
    constexpr float kFlapRate = 6.0f;
    constexpr float kMeanRate = 2.0f;
    constexpr float kFoldRate = 0.5f;
    constexpr int32_t kStates = 8;
    float& first = wing->flaps[0].angle;
    float& second = wing->flaps[1].angle;
    float& third = wing->flaps[2].angle;
    if (wing->animState == kUnfolding)
    {
        const float t = vehicleBlockWing_util(wing);
        first = Wave(t * 4.0f) * t;
        second = Wave(t * 2.0f) * t;
        third = Wave(t) * t;
    }
    else if (wing->animState == kFolding)
    {
        for (auto& flap : wing->flaps)
            flap.angle = Toward(flap.angle, 0.0f, dt * kFoldRate);
    }
    else if (wing->animState >= kOut && wing->animState < kStates)
    {
        if (driver)
        {
            first = Toward(first, wing->firstFlapTarget, dt * kFlapRate);
            second = Toward(second, wing->secondFlapTarget, dt * kFlapRate);
            third = Toward(third, (first + second) * 0.5f, dt * kMeanRate);
        }
        else
        {
            for (auto& flap : wing->flaps)
                flap.angle = Toward(flap.angle, 0.0f, dt);
        }
    }
}

// 0x8262C248
void vehicleBlockWing_InitClass_callback_helper_8262C248(Entity* vehicle, VehicleBlockWing* wing)
{
    constexpr uint32_t kReplayOut = 2;
    constexpr uint32_t kReplayIn = 4;
    constexpr int32_t kLocked = 3;
    wing->isUnfolded = wing->isUnfolded == 0;
    const bool out = wing->isUnfolded != 0;
    vehicleBlockStickyBall_util_824DCA88(Common_util_82261A88(), vehicle, out ? kReplayOut : kReplayIn);
    SwitchSurfaces(wing, vehicle);
    SwitchProbeShift(wing, vehicle);
    if (wing->foldTimeLeft == 0.0f)
        ++vehicle->activeCounts[3];
    wing->foldTimeLeft = kFoldTime;
    if (out)
    {
        PlaceHinges(wing, vehicle);
    }
    else
    {
        HideLocators(wing);
        Common_util_8260FDC8(wing, kFoldingValue, 0);
        wing->hinges.unkF0 = 0.0f;
        vehicleBlockWing_DestroyHinges(&wing->hinges);
    }

    Common_util_821C95F8(wing, 0);
    Block_ChangeState(wing, out ? kUnfolding : kFolding, kLocked);
    Entity_1390_Handle* const sound = out ? wing->unfoldSoundHandle : wing->foldSoundHandle;
    Block_StopSound(vehicle, wing, out ? wing->foldSoundHandle : wing->unfoldSoundHandle);
    Block_PlayAtVehicle(vehicle, wing, sound);
    Block_SetSlider(vehicle, wing, sound, "editing_duck", vehicle->editingDuck);
}

// 0x8262C8B8
void vehicleBlockWing_UpdateVapourTrails(Entity* vehicle, VehicleBlockWing* wing)
{
    constexpr float kPerSpeed = 0.013f;
    if (!vehicle->hasLastPosition || !vehicle->world->effectManager)
        return;
    const float speed = Length3(Sub(vehicle->position, vehicle->lastPosition)) / vehicle->frameTime;
    const float strength = std::clamp(speed * kPerSpeed, 0.0f, 1.0f);
    if (wing->vapourTrail)
        wing->vapourTrail->strength = strength;
    if (!wing->barrelRollVapourTrail)
        return;
    if (vehicle->isFlyingLevel)
    {
        wing->barrelRollVapourTrail->strength = strength;
        Common_util_821DDB40(wing->barrelRollVapourTrail);
    }
    else
    {
        Common_util_821DA768(wing->barrelRollVapourTrail);
    }
}

// 0x8262C9B8
void vehicleBlockWing_InitClass_callback_helper_8262C9B8(Entity* vehicle)
{
    SwitchOffWings(vehicle);
    for (Entity** attached = vehicle->attached; attached < vehicle->attachedEnd; ++attached)
        SwitchOffWings(*attached);
}

// 0x8262CA88
int32_t vehicleBlockWing_InitClass_callback_helper_8262CA88(VehicleBlockWing* wing, const Vec4& from, const Vec4& to)
{
    constexpr uint32_t kLayers = 0x2010F8BE;
    constexpr uint32_t kMask = 4;
    constexpr float kSpan = 3.8f;
    constexpr float kMargin = 1.5f;
    Entity* const vehicle = wing->vehicle;
    if (!vehicleBlockWing_util_8260F288(wing))
        return 1;
    int32_t clear = 1;
    WorldQuery* const query = Common_util_8223A330(vehicle->world->queries);
    query->collisionLayers = kLayers;
    *static_cast<void**>(InlineArray_Push(&query->ignored)) = vehicle;
    Vec4 hit = to;
    if (Common_util_82241C30(query, &from, &hit, kMask, 1, 0) &&
        Length3(Sub(from, hit)) < (1.0f - wing->foldTimeLeft / kFoldTime) * kSpan + kMargin)
    {
        vehicleBlockWing_InitClass_callback_helper_8262C9B8(vehicle);
        clear = 0;
    }
    query->ignored.count = 0;
    query->ignored.end = query->ignored.data;
    query->world->objectGrid.slotsInUse[query->slot] = 0;
    return clear;
}
