#include "game/vehicle_block_stickyball.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/caff.h"
#include "core/inline_array.h"
#include "core/memory.h"
#include "core/thread_context.h"
#include "game/asset_handlers.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/havok_constraints.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/replay_recorder.h"
#include "game/replay_saving.h"
#include "game/rope.h"
#include "game/rope_ends.h"
#include "game/rope_physics.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_common.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_math.h"
#include "game/vehicle_core.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_spawn.h"
#include "libraries/havok.h"

using namespace BlockMath;

namespace
{
constexpr uint32_t kHitByEmp = 1;  // the vehicle's vehicleFlags
constexpr uint8_t kHeldValue = 1;  // the model value that shows the ball in its block
constexpr int32_t kEnd = 1;        // the rope's end the ball is at
constexpr uint32_t kReplayFired = 8;
constexpr uint32_t kReplayIn = 16;

struct WorldMessageWinch : WorldMessage // the winch's four, 8 bytes on the Xbox
{
    VehicleBlockStickyBall_480* winch; // 0x04, left out of FireOut and RopeGrown
};

VehicleBlockStickyBall* StickyBall(VehicleBlock* block)
{
    return static_cast<VehicleBlockStickyBall*>(block);
}

HavokReferencedObject* AllocHavokObject(int32_t size, int32_t memoryClass)
{
    auto* const object =
        static_cast<HavokReferencedObject*>(hkThreadMemory_allocateChunk(t_havokThreadMemory, size, memoryClass));
    object->memSizeAndFlags = static_cast<uint16_t>(size);
    return object;
}

bool BallHolds(const Rope* rope)
{
    return rope && rope->endAttachment->isHolding(rope->endAttachment);
}

void TellBallsEnd(Rope* rope, int32_t sticks, int32_t isDriven)
{
    if (rope->endAttachment->setEnabled)
        rope->endAttachment->setEnabled(rope->endAttachment, sticks, isDriven);
}

HavokReferencedObject* FirstBody(const VehicleBlockStickyBall_480* winch)
{
    const PhysicsRope* const physics = winch->rope->physicsRope;
    return physics->bodies[physics->firstActive];
}

int32_t SegmentsOut(const Rope* rope)
{
    return rope->physicsRope ? rope->physicsRope->endActive - rope->physicsRope->firstActive : 0;
}

float FirstSegmentLength(const Rope* rope)
{
    const int32_t first = rope->physicsRope->firstActive;
    if (first == 0)
        return rope->firstLength;
    return first == rope->segmentCount - 1 ? rope->lastLength : rope->segmentLength;
}

void Tell(const VehicleBlockStickyBall_480* winch, int32_t type, VehicleBlockStickyBall_480* about)
{
    WorldMessageWinch message{};
    WorldMessage_Init(&message, type);
    message.winch = about;
    winch->block->objectClass->handleMessage(winch->block, &message);
}

void ForgetRope(Entity* vehicle, const Rope* rope)
{
    for (Entity** it = InlineArray_Begin<Entity*>(vehicle->ropes); it < InlineArray_End<Entity*>(vehicle->ropes);
         ++it)
    {
        if (*it != rope)
            continue;
        InlineArray_Remove(&vehicle->ropes, it);
        return;
    }
}

void KeepRope(Entity* vehicle, Rope* rope)
{
    vehicle->isAttached = 1;
    vehicle->isAttachedStale = 1;
    *static_cast<Entity**>(InlineArray_Push(&vehicle->ropes)) = rope;
}

// The winch lets go of the rope, its constraint with it.
void ForgetWinchRope(VehicleBlockStickyBall_480* winch)
{
    if (winch->rope && !winch->isWoundIn)
        vehicleBlockStickyBall_DestroyConstraint(winch);
    winch->rope = nullptr;
}

// Another segment comes out behind the first, which the slide then holds.
void AddSegment(VehicleBlockStickyBall_480* winch)
{
    vehicleBlockStickyBall_DestroyConstraint(winch);
    vehicleBlockStickyBall_InitClass_callback_helper_82551728(winch);
    vehicleBlockStickyBall_shared(winch->rope);
}

// The ball's hold on a point lasts a while at most, and not while the vehicle moves fast along the rope.
void StepBallsHold(VehicleBlockStickyBall_480* winch, float dt)
{
    constexpr float kLongest = 3.5f;
    constexpr float kFastest = 40.0f;
    Rope* const rope = winch->rope;
    winch->pointHoldTime += dt;
    if (winch->pointHoldTime > kLongest)
        Rope_RemoveEndConstraint(rope, kEnd);
    Vec4 position;
    Vec4 rotation;
    vehicleBlockStickyBall_shared_825518D8(winch, &position, &rotation, 1, winch->segmentLength * -0.5f);
    const Vec4 held = TransformPoint(rope->endHoldPoint, rope->ropeOwner->transform);
    const Vec4 along = Vec3_Normalize(Sub(position, held));
    const void* const body = winch->vehicle->rigidBody;
    const Vec4 arm = Sub(position, HavokRigidBody_CenterOfMass(body));
    const Vec4 velocity =
        Add(Vec3_Cross(HavokRigidBody_AngularVelocity(body), arm), HavokRigidBody_LinearVelocity(body));
    if (std::fabs(Dot3(velocity, along)) > kFastest)
        Rope_RemoveEndConstraint(rope, kEnd);
}

// Runs the slide's motor for what the winch is to do.
void DriveSlide(VehicleBlockStickyBall_480* winch)
{
    constexpr float kSpeed = 11.0f;
    void* const data = HavokConstraint_Data(winch->constraint);
    switch (winch->state)
    {
    case StickyBallWinch::Free:
        vehicleBlockStickyBall_InitClass_callback_helper_8296DC08(data, winch->constraint, false);
        break;
    case StickyBallWinch::In:
        vehicleBlockStickyBall_InitClass_callback_helper_8296DC08(data, winch->constraint, true);
        HavokPrismatic_SetMotorTarget(data, -(winch->segmentLength * kSpeed));
        break;
    case StickyBallWinch::Out:
        vehicleBlockStickyBall_InitClass_callback_helper_8296DC08(data, winch->constraint, true);
        HavokPrismatic_SetMotorTarget(data, kSpeed);
        break;
    default:
        break;
    }
}

// The rope running out: once a segment has slid all the way, the next one follows, or it's all out.
void StepOut(VehicleBlockStickyBall_480* winch, float slid, float dt)
{
    constexpr float kEndOfSlide = 0.0001f;
    Rope* const rope = winch->rope;
    winch->runOutTime += dt;
    if (rope->endConstraint)
        winch->motion = 2;
    if (winch->runOutTime <= 0.0f || slid >= kEndOfSlide)
        return;
    winch->runOutTime = 0.0f;
    winch->unk78 = 0;
    if (rope->physicsRope->firstActive)
    {
        AddSegment(winch);
        vehicleBlockStickyBall_shared_82550F40(winch);
        Tell(winch, kBlockMsgStickyBallRopeGrown, nullptr);
        return;
    }
    vehicleBlockStickyBall_DestroyConstraint(winch);
    Tell(winch, kBlockMsgStickyBallFullyExtended, winch);
    winch->isAllOut = 1;
    winch->isStill = 1;
    vehicleBlockStickyBall_CreateBallSocketConstraint(winch);
    Rope_RemoveEndConstraint(winch->rope, kEnd);
}

// Winding in: once a segment has slid all the way it's taken off, and too long over one ends it all.
void StepIn(VehicleBlockStickyBall_480* winch, float slid, float dt)
{
    constexpr float kLongest = 1.5f;
    constexpr float kEndOfSlide = 0.0001f;
    constexpr int32_t kFewest = 2;
    winch->motion = 1;
    winch->windInTime += dt;
    if (winch->windInTime > kLongest)
    {
        winch->windInTime = 0.0f;
        Tell(winch, kBlockMsgStickyBallFullyRetracted, winch);
        return;
    }
    if (winch->windInTime <= 0.0f || slid <= winch->segmentLength - kEndOfSlide)
        return;
    winch->windInTime = 0.0f;
    winch->unk7C = 0;
    if (SegmentsOut(winch->rope) <= kFewest)
    {
        Tell(winch, kBlockMsgStickyBallFullyRetracted, winch);
        return;
    }
    vehicleBlockStickyBall_DestroyConstraint(winch);
    Rope_RemoveStartSegments(winch->rope, 1);
    vehicleBlockStickyBall_shared_82550F40(winch);
}

// What the winch is told to do this step, with whether the ball is to stick; -1 leaves it as it is.
int32_t ChooseState(VehicleBlockStickyBall* self, Entity* vehicle, int32_t* looks, int32_t* driven)
{
    constexpr int32_t kAsItIs = -1;
    const VehicleBlockStickyBall_480& winch = self->winch;
    if (winch.rope && winch.rope->endConstraint && self->letGoTimeLeft == 0.0f)
        return static_cast<int32_t>(StickyBallWinch::Free);

    const bool pressed = winch.awaitsFirstRun && !vehicle->stickyBallsOut && self->buttonIsHeld && !self->shapesAreHeld;
    if ((pressed || self->wantsFire) && !self->hasFired)
    {
        self->hasFired = 1;
        if (self->fireRumble)
            Common_util_825E93B8(vehicle, &self->fireRumble);
        if (self->fireIsRemote)
        {
            self->wantsFire = 0;
            self->buttonIsHeld = 0;
            self->fireIsRemote = 0;
        }
        return static_cast<int32_t>(StickyBallWinch::Fire);
    }

    const bool letGo = (self->buttonIsHeld && self->canWindIn) || self->grabbedTimeLeft > 0.0f || self->letGoTimeLeft > 0.0f ||
                       vehicle->editorCount > 0 || vehicle->isPickedUp || (vehicle->vehicleFlags & kHitByEmp) ||
                       vehicle->isRewinding || vehicle->isGhost || !Common_util_825DC4F0(vehicle);
    if (letGo)
    {
        *driven = 0;
        if (self->grabbedTimeLeft != 0.0f)
        {
            *looks = 0;
            return static_cast<int32_t>(StickyBallWinch::Free);
        }
        if (self->buttonIsHeld)
        {
            self->hasFired = 1;
            self->canWindIn = 0;
            *looks = 0;
        }
        return static_cast<int32_t>(StickyBallWinch::LetGo);
    }
    if (!BallHolds(winch.rope) || winch.state == StickyBallWinch::LetGo)
        return kAsItIs;
    *driven = 0;
    return static_cast<int32_t>(StickyBallWinch::Hold);
}

// Online, the ball only holds a thing for so long, the rope pulsing toward the end of it.
void StepHoldTime(VehicleBlockStickyBall* self, const Entity* vehicle)
{
    constexpr float kPulse = 4.0f;
    if (self->holdTimeLeft <= 0.0f)
        return;
    const float before = self->holdTimeLeft;
    self->holdTimeLeft = std::max(before - vehicle->frameTime, 0.0f);
    if (self->holdTimeLeft == 0.0f)
    {
        self->letGoTimeLeft = 1.0f;
    }
    else if (before > self->pulseStartTime && self->holdTimeLeft < self->pulseStartTime)
    {
        Rope* const rope = self->rope;
        rope->pulseStartTime = rope->world->clock.time;
        rope->pulseTimeLeft = self->pulseSpeed;
        rope->pulseStrength = kPulse;
    }
}

// Swaps the sound for the way the winch runs once it has kept that up a moment.
void StepWinchSounds(VehicleBlockStickyBall* self, Entity* vehicle, float dt)
{
    constexpr float kSettled = 0.2f;
    self->lastMotion = self->winch.motion;
    if (self->lastMotion == self->soundMotion || self->motionChangeTime <= kSettled)
    {
        self->motionChangeTime += dt;
        return;
    }
    self->motionChangeTime = 0.0f;
    self->soundMotion = self->lastMotion;
    Block_StopSound(vehicle, self, self->windInSoundHandle);
    Block_StopSound(vehicle, self, self->runOutSoundHandle);
    if (self->soundMotion)
    {
        const Vec4 position = self->transform.r[3];
        Common_util_825F9708(vehicle, self, self->soundMotion == 1 ? self->windInSoundHandle : self->runOutSoundHandle, false, &position);
    }
}

// Gives the rope the block's colour, recording it for the replay.
void PaintRope(const VehicleBlockStickyBall* self, Rope* rope)
{
    constexpr uint8_t kPainted = 0x80;
    const uint32_t colour = self->drawFlags & kPainted ? self->colour : self->assetColour;
    if (colour == rope->drawColor)
        return;
    LevelScript* const script = Level_CurrentScript();
    if (script && script->keepsHandles && !script->isReplay)
    {
        ScriptHandle* const entry = ScriptHandles_Find(&script->handles, static_cast<Entity*>(rope), 0);
        if (entry && (!entry->entityRecord.hasRecordedColour || entry->entityRecord.recordedColour != colour))
        {
            entry->entityRecord.recordedColour = colour;
            entry->entityRecord.hasRecordedColour = 1;
            vehicleBlockStickyBall_util_8252E0F8(script, entry);
        }
    }
    rope->drawColor = colour;
}

// Gives the rope the vehicle's fading and the block's tint.
void TintRope(VehicleBlockStickyBall* self, Entity* vehicle, Rope* rope)
{
    const bool fading = vehicle->isChameleonOn || vehicle->isChameleonEnding;
    Common_util_8229D778(rope, fading);
    if (fading)
    {
        rope->firstOpacity = vehicle->firstChameleonOpacity;
        rope->secondOpacity = vehicle->secondChameleonOpacity;
    }
    float tint[4];
    Vehicle_util_8260B4B0(self, vehicle, Level_CurrentScript(), tint);
    rope->colour = Vec4{tint[0], tint[1], tint[2], tint[3]};
    Common_util_825299F8(rope);
    rope->colourWeight = 1.0f;
}

// How hard the taut rope pulls on a vehicle that moves back against what hangs from it.
void MeasurePull(VehicleBlockStickyBall* self, const Entity* vehicle, float dt)
{
    constexpr float kLeastDown = 0.1f;
    constexpr float kMostAlong = -0.1f;
    constexpr float kPart = 1.01f;
    constexpr float kSlowest = 0.25f;
    constexpr float kTime = 0.5f;
    const Rope* const rope = self->rope;
    if (!rope->isStraight)
        return;
    const Vec4 along = rope->meanDirection;
    const float down = -along.y;
    const Vec4 velocity = HavokRigidBody_LinearVelocity(vehicle->rigidBody);
    if (down <= kLeastDown || Dot3(Vec3_Normalize(velocity), along) >= kMostAlong)
        return;
    const float gravity = Length3(HavokWorld_Gravity(t_threadContext.world));
    const float mass = hkpRigidBody_getMass(HavokEntity_Motion(vehicle->rigidBody));
    const float weight = vehicleBlockStickyBall_InitClass_callback_helper(rope) * gravity * down;
    self->tautPullTime = down * kTime;
    const float stopping = kPart / dt * (kSlowest - Dot3(velocity, along)) * mass;
    self->tautPull = Scale(along, std::min(stopping, weight));
}

// Has the winch hold the new rope's first body, winding it in the first time.
void SetUpWinch(VehicleBlockStickyBall* self, Entity* vehicle)
{
    constexpr float kFront = 0.5f;
    VehicleBlockStickyBall_480* const winch = &self->winch;
    Vec4 position;
    Vec4 rotation;
    vehicleBlockStickyBall_InitClass_callback_helper_826219B8(self, &position, &rotation, kFront);
    winch->vehicle = vehicle;
    winch->block = self;
    winch->rope = self->rope;
    winch->localPosition = position;
    winch->localRotation = rotation;
    winch->segmentLength = FirstSegmentLength(self->rope);
    self->needsWinchBody = !vehicleBlockStickyBall_shared_82550D90(winch);
    if (self->needsWindIn)
    {
        self->needsWindIn = 0;
        vehicleBlockStickyBall_shared_826218B0(self);
    }
}
} // namespace

// 0x826201A0. The Xbox gives its own 1872 bytes.
void vehicleBlockStickyBall_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(VehicleBlockStickyBall);
    sizes->paramsSize = sizeof(VehicleBlockStickyBallParams);
}

// 0x826201B8
const ObjectClass* VehicleBlockStickyBall_GetClass()
{
    return VehicleBlockTable_Get<vehicleBlockStickyBall_InitClass>();
}

// 0x82620200
void vehicleBlockStickyBall_InitClass(VehicleBlockTable* table)
{
    vehicleBlock_InitClass(table);
    table->getSize = vehicleBlockStickyBall_GetSize;
    table->init = vehicleBlockStickyBall_Init;
    table->destroy = vehicleBlockStickyBall_Destroy;
    table->handleMessage = vehicleBlockStickyBall_HandleMessage;
    table->attachToVehicle = vehicleBlockStickyBall_Slot5;
    table->detachFromVehicle = vehicleBlockStickyBall_Slot6;
    table->update = vehicleBlockStickyBall_Slot7;
    table->secondUpdate = vehicleBlockStickyBall_Slot8;
    table->enterWorld = vehicleBlockStickyBall_Slot9;
    table->leaveWorld = vehicleBlockStickyBall_Slot10;
    table->fire = vehicleBlockStickyBall_Slot18;
    table->stopFire = vehicleBlockStickyBall_Slot19;
    table->takeNetPair = vehicleBlockStickyBall_Slot20;
    table->fillNetPair = vehicleBlockStickyBall_Slot21;
    table->canFire = vehicleBlockStickyBall_Slot24;
}

// 0x82620300
int32_t vehicleBlockStickyBall_Init(Object* object, const ObjCreateParams* created)
{
    constexpr int32_t kSphereSize = 0x20;
    constexpr int32_t kShapeMemoryClass = 39;
    constexpr int32_t kPhantomSize = 0x160;
    constexpr int32_t kPhantomMemoryClass = 49;
    constexpr uint32_t kPhantomFilter = 13;
    constexpr float kRadius = 1.0f;
    auto* const self = static_cast<VehicleBlockStickyBall*>(object);
    const auto* const params = static_cast<const VehicleBlockStickyBallParams*>(created);
    self->rope = nullptr;
    self->unk510 = 19;
    self->unk514 = 20;
    self->needsWindIn = 1;
    self->ropeAsset = params->ropeAsset;
    self->ropeLength = params->ropeLength;
    self->windInSoundHandle = nullptr;
    self->windInSound = params->windInSound;
    self->allInSoundHandle = nullptr;
    self->allInSound = params->allInSound;
    self->runOutSoundHandle = nullptr;
    self->runOutSound = params->runOutSound;
    self->allOutSoundHandle = nullptr;
    self->allOutSound = params->allOutSound;
    self->unk664 = nullptr;
    self->unk668 = params->unk4D4;
    self->fireSoundHandle = nullptr;
    self->fireSound = params->fireSound;
    self->onlineHoldTime = params->onlineHoldTime;
    self->pulseStartTime = params->pulseStartTime;
    self->pulseSpeed = params->pulseSpeed;
    self->soundMotion = 0;
    self->lastMotion = 0;
    self->motionChangeTime = 0.0f;
    self->fireRumble = params->fireRumble;

    VehicleBlockStickyBall_480& winch = self->winch;
    winch.unk00 = params->unk3C4;
    winch.motorForce = params->motorForce;
    winch.unk08 = params->unk3CC;
    winch.vehicle = nullptr;
    winch.rope = nullptr;
    winch.segmentLength = 1.0f;
    winch.runOutTime = 0.0f;
    winch.windInTime = 0.0f;
    winch.pointHoldTime = 0.0f;
    winch.state = StickyBallWinch::Free;
    winch.motion = 0;
    winch.constraint = nullptr;
    winch.localPosition = kAxisZ;
    winch.localRotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    winch.isWoundIn = 1;
    winch.isAllOut = 0;
    winch.awaitsFirstRun = 1;
    winch.isStill = 0;
    winch.unk78 = 0;
    winch.unk7C = 0;
    Common_util_8260FDC8(self, kHeldValue, 0);

    HavokReferencedObject* const shape = AllocHavokObject(kSphereSize, kShapeMemoryClass);
    hkpSphereShape_ctor_8292ACF0(reinterpret_cast<HavokSphereShape*>(shape), kRadius);
    const Matrix44 transform{
        {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}}};
    self->phantom =
        hkpSimpleShapePhantom_ctor(AllocHavokObject(kPhantomSize, kPhantomMemoryClass), shape, &transform, kPhantomFilter);
    HavokReferencedObject_RemoveReference(shape);
    return 1;
}

// 0x82620520
void vehicleBlockStickyBall_Destroy(Object* object)
{
    auto* const self = static_cast<VehicleBlockStickyBall*>(object);
    if (self->rope)
    {
        Common_util_82384340(self->rope, 0);
        self->rope = nullptr;
    }
    if (self->phantom)
    {
        hkReferencedObject_removeReference(self->phantom);
        self->phantom = nullptr;
    }
}

// 0x82620580
void vehicleBlockStickyBall_HandleMessage(Object* object, void* message)
{
    constexpr float kHardHit = 12.0f;
    auto* const self = static_cast<VehicleBlockStickyBall*>(object);
    Entity* const vehicle = self->vehicle;
    switch (*static_cast<const int32_t*>(message))
    {
    case kObjMsgSceneAvatarRemoved:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == static_cast<Entity*>(self->rope))
        {
            ForgetRope(vehicle, self->rope);
            self->rope = nullptr;
        }
        break;
    case kObjMsgSceneMoveToPositionHavok:
        vehicleBlockStickyBall_shared_826218B0(self);
        return;
    case kBlockMsgStickyBallFullyRetracted:
        Block_PlayAtVehicle(vehicle, self, self->allInSoundHandle);
        vehicleBlockStickyBall_shared_826218B0(self);
        break;
    case kBlockMsgStickyBallFullyExtended:
        Block_PlayAtVehicle(vehicle, self, self->allOutSoundHandle);
        break;
    case kBlockMsgStickyBallFireOut:
        Block_PlayAtVehicle(vehicle, self, self->fireSoundHandle);
        vehicleBlockStickyBall_InitClass_callback_helper_826217C0(self);
        break;
    case kObjMsgBanjoAvatarStickyBallForceDetach:
        if (static_cast<const WorldMessageRopeCount*>(message)->rope == self->rope && Block_IsLocal(self))
            self->letGoTimeLeft = 1.0f;
        break;
    case kObjMsgBanjoAvatarStickyBallConnection:
    {
        const auto* const count = static_cast<const WorldMessageRopeCount*>(message);
        if (g_isOnline && count->rope == self->rope && Block_IsLocal(self) && count->endOrHoldCount == 1)
            self->holdTimeLeft = self->onlineHoldTime;
        break;
    }
    case kObjMsgBanjoAvatarGrabRopeGrabbed:
    case kObjMsgBanjoAvatarDetachRopeAvatar:
        if (static_cast<const WorldMessageRope*>(message)->rope == self->rope)
            self->grabbedTimeLeft = 1.0f;
        break;
    case kVehicleMsgVehicleRemoved:
        if (self->rope)
        {
            ForgetWinchRope(&self->winch);
            Common_util_82384340(self->rope, 0);
            self->rope = nullptr;
        }
        vehicleBlockStickyBall_InitClass_callback_helper_82621B30(vehicle, self);
        break;
    case kVehicleMsgCollision:
        if (g_isOnline && BallHolds(self->winch.rope) &&
            static_cast<const VehicleMessageCollision*>(message)->strength > kHardHit)
        {
            self->letGoTimeLeft = 1.0f;
        }
        break;
    case kObjMsgBanjoVehicleBlockGetStickyballRope:
        static_cast<VehicleMessageEntity*>(message)->entity = self->rope;
        break;
    default:
        break;
    }
    vehicleBlock_HandleMessage(object, message);
}

// 0x82620878. The flags are its own; the ones given are dropped.
int32_t vehicleBlockStickyBall_Slot5(VehicleBlock* block, Entity* vehicle, uint32_t position,
                                     int32_t rotation, uint32_t* shift, uint32_t)
{
    constexpr uint32_t kSlot5Flags = 0x74103;
    auto* const self = StickyBall(block);
    if (!vehicleBlock_Slot5(block, vehicle, position, rotation, shift, kSlot5Flags))
        return 0;
    self->windInSoundHandle = Block_MakeSound(vehicle, self->windInSound, MultiRef_callback_825F9890);
    self->allInSoundHandle = Block_MakeSound(vehicle, self->allInSound, MultiRef_callback_825F9890);
    self->runOutSoundHandle = Block_MakeSound(vehicle, self->runOutSound, MultiRef_callback_825F9890);
    self->allOutSoundHandle = Block_MakeSound(vehicle, self->allOutSound, MultiRef_callback_825F9890);
    self->unk664 = Block_MakeSound(vehicle, self->unk668, MultiRef_callback_825F9890);
    self->fireSoundHandle = Block_MakeSound(vehicle, self->fireSound, MultiRef_callback_825F9890);
    return 1;
}

// 0x826209B8
void vehicleBlockStickyBall_Slot6(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = StickyBall(block);
    Block_DropSound(vehicle, self, self->windInSoundHandle);
    Block_DropSound(vehicle, self, self->allInSoundHandle);
    Block_DropSound(vehicle, self, self->runOutSoundHandle);
    Block_DropSound(vehicle, self, self->allOutSoundHandle);
    Block_DropSound(vehicle, self, self->unk664);
    Block_DropSound(vehicle, self, self->fireSoundHandle);
    vehicleBlock_Slot6(block, vehicle, world);
}

// 0x82620A98
void vehicleBlockStickyBall_Slot7(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kTouchFree = 0.4f; // while it runs a touch leaves the ball's hold alone
    auto* const self = StickyBall(block);
    if (Block_IsReplaying())
    {
        vehicleBlock_Slot7(block, vehicle, dt);
        return;
    }
    Block_TakeNetPair(block, vehicle);
    StepHoldTime(self, vehicle);
    int32_t looks = 1;
    int32_t driven = Common_util_82200AA0(vehicle) != nullptr;
    Rope* const rope = self->rope;
    if (self->wantsFire && rope)
        rope->ignoreTouchTime = kTouchFree;
    const int32_t state = ChooseState(self, vehicle, &looks, &driven);
    if (rope)
        TellBallsEnd(rope, looks, driven);
    if (self->letGoTimeLeft != 0.0f)
        self->letGoTimeLeft = std::max(self->letGoTimeLeft - vehicle->frameTime, 0.0f);
    if (self->grabbedTimeLeft != 0.0f)
        self->grabbedTimeLeft = std::max(self->grabbedTimeLeft - vehicle->frameTime, 0.0f);
    if (state > -1)
        self->winch.state = static_cast<StickyBallWinch>(state);
    StepWinchSounds(self, vehicle, dt);
    if (rope)
    {
        PaintRope(self, rope);
        TintRope(self, vehicle, rope);
    }
    vehicleBlock_Slot7(block, vehicle, dt);
}

// 0x826210D8
void vehicleBlockStickyBall_Slot8(VehicleBlock* block, Entity* vehicle, float dt)
{
    constexpr float kFront = 1.5f;
    auto* const self = StickyBall(block);
    Vec4 position;
    Vec4 rotation;
    vehicleBlockStickyBall_InitClass_callback_helper_826219B8(self, &position, &rotation, kFront);
    const Matrix44 transform{{{1.0f, 0.0f, 0.0f, 0.0f},
                              {0.0f, 1.0f, 0.0f, 0.0f},
                              {0.0f, 0.0f, 1.0f, 0.0f},
                              TransformPoint(position, vehicle->transform)}};
    Common_util_829784F8(self->phantom, &transform);
    if (!Block_IsReplaying() && HavokEntity_World(vehicle->rigidBody))
    {
        if (self->needsWinchBody && self->rope->physicsRope)
            SetUpWinch(self, vehicle);
        if (!self->needsWinchBody)
        {
            vehicleBlockStickyBall_InitClass_callback_helper_82550668(&self->winch, dt);
            MeasurePull(self, vehicle, dt);
            if (self->tautPullTime > 0.0f)
                self->tautPullTime = std::max(self->tautPullTime - vehicle->frameTime, 0.0f);
        }
        if (self->buttonIsHeld && !self->winch.awaitsFirstRun && !self->rope->endConstraint)
            self->canWindIn = !vehicleBlockWing_util_8260F288(self);
    }
    Common_util_8260F5C8(self, vehicle, dt);
    self->usesFoldedPhantom = 1;
}

// 0x82621490
void vehicleBlockStickyBall_Slot9(VehicleBlock* block, Entity* vehicle, GameWorld* world)
{
    auto* const self = StickyBall(block);
    if (Block_IsReplaying())
        return;
    if (!self->rope)
    {
        self->rope = vehicleBlockStickyBall_InitClass_callback_helper_8253D4C0(vehicle->world, &self->ropeAsset,
                                                                                 &kNowhere, self->ropeLength);
        Common_util_823A5D18(self->rope);
    }
    Rope* const rope = self->rope;
    if (!self->winch.isWoundIn)
    {
        ++self->vehicle->stickyBallsOut;
        KeepRope(vehicle, rope);
    }
    rope->ropeOwner = vehicle;
    for (RopeEnd* const end : {rope->startAttachment, rope->endAttachment})
    {
        if (end && end->setEntity)
            end->setEntity(end, vehicle);
    }
    self->needsWinchBody = 1;
    if (self->phantom)
    {
        hkpWorld_AddPhantom(t_threadContext.world, self->phantom);
        HavokWorldObject_SetUserData(self->phantom, vehicle);
        self->foldedPhantom = self->phantom;
    }
    vehicleBlock_Slot9(block, vehicle, world);
}

// 0x826215E0
void vehicleBlockStickyBall_Slot10(VehicleBlock* block, Entity* vehicle, GameWorld*)
{
    auto* const self = StickyBall(block);
    if (self->phantom)
    {
        HavokWorldObject_SetUserData(self->phantom, nullptr);
        if (void* const world = HavokPhantom_World(self->phantom))
            hkpWorld_RemovePhantom(world, self->phantom);
        self->foldedPhantom = nullptr;
    }
    if (!self->winch.isWoundIn)
    {
        --self->vehicle->stickyBallsOut;
        if (self->rope)
            ForgetRope(vehicle, self->rope);
    }
    ForgetWinchRope(&self->winch);
    vehicle->blockWeight = std::max(vehicle->blockWeight - self->weight, 0.0f);
}

// 0x826216C8
void vehicleBlockStickyBall_Slot18(VehicleBlock* block, Entity* vehicle, int32_t)
{
    if (!(vehicle->vehicleFlags & kHitByEmp))
        StickyBall(block)->buttonIsHeld = 1;
}

// 0x826216E0
void vehicleBlockStickyBall_Slot19(VehicleBlock* block, Entity*, int32_t)
{
    auto* const self = StickyBall(block);
    self->hasFired = 0;
    self->buttonIsHeld = 0;
    self->canWindIn = 0;
}

// 0x826216F8
int32_t vehicleBlockStickyBall_Slot24(VehicleBlock* block, Entity* vehicle)
{
    const auto* const self = StickyBall(block);
    if (vehicle->vehicleFlags & kHitByEmp)
        return 2;
    return self->shapesAreHeld || (self->buttonIsHeld && !self->canWindIn) ? 0 : 3;
}

// 0x82621740
void vehicleBlockStickyBall_Slot20(VehicleBlock* block, Entity*, int32_t* pair)
{
    auto* const self = StickyBall(block);
    if (pair[0])
    {
        self->hasFired = 0;
        self->wantsFire = 1;
        self->fireIsRemote = 1;
    }
    else
    {
        self->buttonIsHeld = 0;
        self->letGoTimeLeft = 1.0f;
    }
}

// 0x82621778
void vehicleBlockStickyBall_Slot21(VehicleBlock* block, Entity*, int32_t* pair)
{
    const auto* const self = StickyBall(block);
    pair[0] = !self->winch.awaitsFirstRun;
    pair[1] = pair[0] && self->soundMotion == 1;
}

// 0x826217C0
void vehicleBlockStickyBall_InitClass_callback_helper_826217C0(VehicleBlockStickyBall* block)
{
    VehicleBlockStickyBall_480* const winch = &block->winch;
    vehicleBlockStickyBall_util_824DCA88(Common_util_82261A88(), block->vehicle, kReplayFired);
    Common_util_8260FDC8(block, kHeldValue, 0);
    if (winch->isWoundIn)
    {
        ++block->vehicle->stickyBallsOut;
        KeepRope(block->vehicle, block->rope);
    }
    if (!Block_IsReplaying())
        Common_util_823A5E00(block->rope);
    if (!winch->isWoundIn)
        return;
    winch->isAllOut = 0;
    winch->awaitsFirstRun = 1;
    winch->isWoundIn = 0;
    vehicleBlockStickyBall_shared(winch->rope);
    vehicleBlockStickyBall_shared_82550D90(winch);
    TellBallsEnd(winch->rope, 1, 0);
}

// 0x826218B0
void vehicleBlockStickyBall_shared_826218B0(VehicleBlockStickyBall* block)
{
    VehicleBlockStickyBall_480* const winch = &block->winch;
    vehicleBlockStickyBall_util_824DCA88(Common_util_82261A88(), block->vehicle, kReplayIn);
    if (!winch->isWoundIn)
    {
        ForgetRope(block->vehicle, block->rope);
        --block->vehicle->stickyBallsOut;
    }
    if (block->rope && !Block_IsReplaying())
        Common_util_823A5D18(block->rope);
    if (!winch->isWoundIn)
        vehicleBlockStickyBall_shared_helper_82550E88(winch);
    if (!Block_IsReplaying())
        Common_util_8260FDC8(block, kHeldValue, 1);
}

// 0x826219B8
void vehicleBlockStickyBall_InitClass_callback_helper_826219B8(const VehicleBlockStickyBall* block, Vec4* position,
                                                               Vec4* rotation, float distance)
{
    const Vec4& turn = kBlockTurns[block->turn];
    *position = Add(block->localTransform.r[3], Quat_Rotate(turn, Vec4{0.0f, 0.0f, distance, 0.0f}));
    *rotation = turn;
}

// 0x82621B30
void vehicleBlockStickyBall_InitClass_callback_helper_82621B30(Entity* vehicle, VehicleBlockStickyBall* block)
{
    Block_StopSound(vehicle, block, block->windInSoundHandle);
    Block_StopSound(vehicle, block, block->allInSoundHandle);
    Block_StopSound(vehicle, block, block->runOutSoundHandle);
    Block_StopSound(vehicle, block, block->allOutSoundHandle);
    Block_StopSound(vehicle, block, block->unk664);
    Block_StopSound(vehicle, block, block->fireSoundHandle);
}

// 0x8253D4C0. It's to lie along the direction of the identity quaternion's xyz, which is none, so it ends where it
// starts.
Rope* vehicleBlockStickyBall_InitClass_callback_helper_8253D4C0(GameWorld* world, const AssetId* asset,
                                                                const Vec4* position, float length)
{
    constexpr int32_t kStickyBallEnd = 2;
    auto* const params = static_cast<RopeParams*>(Asset_AllocCopy(asset));
    if (!params)
        return nullptr;
    params->worldAddress = Caff_Address(world);
    params->position[0] = position->x;
    params->position[1] = position->y;
    params->position[2] = position->z;
    params->anglesAndScale[3] = 1.0f;
    const Matrix44 frame{
        {{0.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 0.0f, 1.0f}}};
    const Vec4 rotation = Quat_Normalize(Quat_FromMatrix(frame));
    Common_util_822B9CE8(params, &rotation);
    params->endPosition[0] = position->x;
    params->endPosition[1] = position->y;
    params->endPosition[2] = position->z;
    params->startKind = 0;
    params->ropeLength = length;
    params->endKind = kStickyBallEnd;
    params->limitsActiveCount = 1;
    params->activeCount = 0;
    params->limitsLastActive = 0;
    const int32_t type = ObjectTypes_Find(ObjCreateParams_ClassName(params));
    auto* const rope = reinterpret_cast<Rope*>(Object_Create(type, params, nullptr));
    Mem_Free(params);
    return rope;
}

// 0x82550668. Told it's all in, the block resets the winch before this goes on.
void vehicleBlockStickyBall_InitClass_callback_helper_82550668(VehicleBlockStickyBall_480* winch, float dt)
{
    winch->motion = 0;
    if (!winch->rope || (winch->isWoundIn && winch->state != StickyBallWinch::Fire))
        return;
    if (winch->rope->endConstraint)
        StepBallsHold(winch, dt);
    if (winch->state == StickyBallWinch::Fire)
    {
        vehicleBlockStickyBall_InitClass_callback_helper_82550CC0(winch);
        winch->state = StickyBallWinch::Free;
    }
    if (winch->state == StickyBallWinch::LetGo)
    {
        if (RopeEnd* const end = winch->rope->endAttachment)
            end->letGo(end);
        TellBallsEnd(winch->rope, 0, 0);
        if (winch->isStill && !winch->usesSlide)
        {
            vehicleBlockStickyBall_DestroyConstraint(winch);
            vehicleBlockStickyBall_shared_82550F40(winch);
        }
        winch->isStill = 0;
        winch->state = StickyBallWinch::In;
    }
    if (vehicleBlockStickyBall_InitClass_callback_helper_82551CF8(winch) ||
        vehicleBlockStickyBall_InitClass_callback_helper_82551F00(winch))
    {
        Tell(winch, kBlockMsgStickyBallFullyRetracted, winch);
        return;
    }
    vehicleBlockStickyBall_InitClass_callback_helper_82551FF0(winch);

    if (winch->isAllOut)
    {
        if (winch->state != StickyBallWinch::Free)
        {
            vehicleBlockStickyBall_DestroyConstraint(winch);
            winch->isAllOut = 0;
            vehicleBlockStickyBall_shared_82550F40(winch);
        }
    }
    else if (winch->awaitsFirstRun)
    {
        if (winch->state == StickyBallWinch::Hold)
        {
            winch->isStill = 1;
        }
        else if (winch->state != StickyBallWinch::Free && winch->state != StickyBallWinch::Fire)
        {
            winch->isStill = 0;
        }
        else if (!winch->isStill)
        {
            AddSegment(winch);
            winch->awaitsFirstRun = 0;
            vehicleBlockStickyBall_shared_82550F40(winch);
            winch->runOutTime = 0.0f;
        }
    }

    if (!winch->awaitsFirstRun && !winch->isAllOut && !winch->isStill)
    {
        DriveSlide(winch);
        const float slid = HavokPrismatic_Position(winch->constraint);
        switch (winch->state)
        {
        case StickyBallWinch::Free:
        case StickyBallWinch::Out:
        case StickyBallWinch::Fire:
            StepOut(winch, slid, dt);
            break;
        case StickyBallWinch::In:
            StepIn(winch, slid, dt);
            break;
        case StickyBallWinch::Hold:
            if (winch->usesSlide)
            {
                vehicleBlockStickyBall_DestroyConstraint(winch);
                winch->isStill = 1;
                vehicleBlockStickyBall_CreateBallSocketConstraint(winch);
            }
            break;
        default:
            break;
        }
    }

    Rope* const rope = winch->rope;
    if (!rope)
        return;
    rope->drawsExtraSegment = winch->isStill != 0;
    if (winch->isStill)
        vehicleBlockStickyBall_shared_825518D8(winch, &rope->extraPosition, &rope->extraRotation, 1, winch->segmentLength * -0.5f);
}

// 0x82550CC0. It's held at first to a point a rope's length away.
void vehicleBlockStickyBall_InitClass_callback_helper_82550CC0(VehicleBlockStickyBall_480* winch)
{
    constexpr float kStrength = 0.02f;
    Vec4 position;
    Vec4 end;
    vehicleBlockStickyBall_InitClass_callback_helper_82551BD0(winch, &position, &end);
    Tell(winch, kBlockMsgStickyBallFireOut, nullptr);
    const Vec4 point = TransformPoint(end, winch->vehicle->inverseTransform);
    Rope_CreateEndConstraint(winch->rope, kEnd, &point, kStrength);
    winch->pointHoldTime = 0.0f;
}

// 0x82550D90
int32_t vehicleBlockStickyBall_shared_82550D90(VehicleBlockStickyBall_480* winch)
{
    if (winch->isWoundIn)
        return 1;
    if (!winch->rope->world || !winch->rope->physicsRope)
        return 0;
    Vec4 position;
    Vec4 rotation;
    vehicleBlockStickyBall_shared_825518D8(winch, &position, &rotation, 1, winch->segmentLength * 0.5f);
    Common_util_8296B108(FirstBody(winch), &position, &rotation);
    Common_util_8225FD98(FirstBody(winch), kNowhere, kNowhere);
    if (winch->usesSlide)
        vehicleBlockStickyBall_shared_82550F40(winch);
    else
        vehicleBlockStickyBall_CreateBallSocketConstraint(winch);
    return 1;
}

// 0x82550E88
void vehicleBlockStickyBall_shared_helper_82550E88(VehicleBlockStickyBall_480* winch)
{
    winch->isStill = 0;
    vehicleBlockStickyBall_DestroyConstraint(winch);
    if (Rope* const rope = winch->rope)
    {
        if (rope->endAttachment)
            rope->endAttachment->letGo(rope->endAttachment);
        const int32_t count = SegmentsOut(rope);
        if (count > 0)
            Rope_RemoveStartSegments(rope, count);
    }
    winch->motion = 0;
    winch->state = StickyBallWinch::Free;
    winch->unk78 = 0;
    winch->unk7C = 0;
    winch->isStill = 0;
    winch->isAllOut = 0;
    winch->awaitsFirstRun = 1;
    winch->isWoundIn = 1;
}

// 0x82550F40. The rope's body weighs next to nothing in it.
void vehicleBlockStickyBall_shared_82550F40(VehicleBlockStickyBall_480* winch)
{
    constexpr float kRopesPart = 0.01f;
    const Entity* const vehicle = winch->vehicle;
    winch->segmentLength = FirstSegmentLength(winch->rope);
    HavokReferencedObject* const body = FirstBody(winch);
    const Vec4 along = Quat_Rotate(Quat_Multiply(vehicle->rotation, winch->localRotation), kAxisZ);
    const Vec4 up = Quat_Rotate(HavokRigidBody_Rotation(body), kAxisY);
    const Vec4 across = Vec3_Normalize(MulAdd(along, -(Dot3(up, along) / Dot3(along, along)), up));
    winch->constraint = Constraint_CreatePrismatic(
        body, vehicle->rigidBody, Vec4{winch->segmentLength * -0.5f, 0.0f, 0.0f, 0.0f}, winch->localPosition, kAxisX,
        Quat_Rotate(winch->localRotation, kAxisZ), kAxisY, InverseRotate(vehicle->rotation, across), -winch->segmentLength, 0.0f,
        winch->unk00, winch->motorForce, 1);
    HavokConstraint_SetMassFactors(winch->constraint, 1.0f, kRopesPart);
    hkpWorld_AddConstraint(t_threadContext.world, winch->constraint);
    winch->usesSlide = 1;
}

// 0x825514A8
void vehicleBlockStickyBall_CreateBallSocketConstraint(VehicleBlockStickyBall_480* winch)
{
    constexpr float kRopesPart = 0.01f;
    winch->segmentLength = FirstSegmentLength(winch->rope);
    winch->constraint = Constraint_CreateBallAndSocket(FirstBody(winch), winch->vehicle->rigidBody,
                                                  Vec4{winch->segmentLength * -0.5f, 0.0f, 0.0f, 0.0f}, winch->localPosition);
    HavokConstraint_SetMassFactors(winch->constraint, 1.0f, kRopesPart);
    hkpWorld_AddConstraint(t_threadContext.world, winch->constraint);
    winch->usesSlide = 0;
}

// 0x82551670. The Xbox doesn't look whether there's one.
void vehicleBlockStickyBall_DestroyConstraint(VehicleBlockStickyBall_480* winch)
{
    if (!winch->constraint)
        return;
    if (HavokConstraint_Owner(winch->constraint))
    {
        HavokConstraint_ClearMassFactors(winch->constraint);
        int32_t result;
        hkpWorld_RemoveConstraint(&result, t_threadContext.world, winch->constraint);
    }
    HavokReferencedObject_RemoveReference(winch->constraint);
    winch->constraint = nullptr;
}

// 0x82551728. Every other segment of a rope with limits is turned a quarter about its length.
void vehicleBlockStickyBall_InitClass_callback_helper_82551728(const VehicleBlockStickyBall_480* winch)
{
    constexpr float kEighthTurn = 0.78539819f;
    const Rope* const rope = winch->rope;
    Vec4 position;
    Vec4 rotation;
    vehicleBlockStickyBall_shared_825518D8(winch, &position, &rotation, 1, winch->segmentLength * -0.5f);
    if (rope->limitsTurn && SegmentsOut(rope) % 2 == 1)
    {
        float sin;
        float cos;
        Math_SinCos(kEighthTurn, &sin, &cos);
        rotation = Quat_Multiply(rotation, Vec4{sin, 0.0f, 0.0f, cos});
    }
    Common_util_8296B108(rope->physicsRope->bodies[rope->physicsRope->firstActive - 1], &position, &rotation);
}

// 0x825518D8
void vehicleBlockStickyBall_shared_825518D8(const VehicleBlockStickyBall_480* winch, Vec4* position, Vec4* rotation,
                                            int32_t turn, float distance)
{
    constexpr float kEighthTurn = -0.78539819f;
    const Entity* const vehicle = winch->vehicle;
    const Vec4 offset = MulAdd(Quat_Rotate(winch->localRotation, kAxisZ), distance, winch->localPosition);
    *position = Add(Quat_Rotate(vehicle->rotation, offset), vehicle->position);
    Vec4 own = winch->localRotation;
    if (turn)
    {
        float sin;
        float cos;
        Math_SinCos(kEighthTurn, &sin, &cos);
        own = Quat_Multiply(own, Vec4{0.0f, sin, 0.0f, cos});
    }
    *rotation = Quat_Multiply(vehicle->rotation, own);
}

// 0x82551BD0
void vehicleBlockStickyBall_InitClass_callback_helper_82551BD0(const VehicleBlockStickyBall_480* winch, Vec4* position,
                                                               Vec4* end)
{
    Vec4 rotation;
    vehicleBlockStickyBall_shared_825518D8(winch, position, &rotation, 0, winch->segmentLength * 0.5f);
    *end = MulAdd(Quat_Rotate(rotation, kAxisZ), winch->rope->ropeLength, *position);
}

// 0x82551CF8
bool vehicleBlockStickyBall_InitClass_callback_helper_82551CF8(const VehicleBlockStickyBall_480* winch)
{
    constexpr float kOpposite = -0.9f;
    const Vec4 out = Quat_Rotate(Quat_Multiply(winch->vehicle->rotation, winch->localRotation), kAxisZ);
    const Vec4 along = Quat_Rotate(HavokRigidBody_Rotation(FirstBody(winch)), kAxisX);
    return Dot3(out, along) < kOpposite;
}

// 0x82551F00
bool vehicleBlockStickyBall_InitClass_callback_helper_82551F00(const VehicleBlockStickyBall_480* winch)
{
    constexpr float kFastestSquared = 90000.0f;
    constexpr float kGapSquared = 9.0f;
    const Rope* const rope = winch->rope;
    const float farthest = rope->segmentLength * rope->segmentLength + kGapSquared;
    const int32_t first = rope->firstActive;
    const int32_t last = std::min(rope->endActive, rope->segmentCount - 2);
    for (int32_t i = first; i < last; ++i)
    {
        const Vec4 velocity = HavokRigidBody_LinearVelocity(rope->physicsRope->bodies[i]);
        if (Dot3(velocity, velocity) > kFastestSquared)
            return true;
        if (i == first)
            continue;
        const Vec4 gap = Sub(rope->segmentPositions[i], rope->segmentPositions[i - 1]);
        if (Dot3(gap, gap) > farthest)
            return true;
    }
    return false;
}

// 0x82551FF0. All 1 while a middle segment touches something, and on another machine's vehicle.
void vehicleBlockStickyBall_InitClass_callback_helper_82551FF0(const VehicleBlockStickyBall_480* winch)
{
    constexpr uint32_t kCollisionFlag = 0x40;
    constexpr float kAngularCfmScale = 1.5f;
    const Rope* const rope = winch->rope;
    const bool stiff = (rope->collisionInfo.flags & kCollisionFlag) || rope->isMiddleTouching ||
                       !Block_IsLocal(reinterpret_cast<const Object*>(winch->vehicle));
    const float tau = stiff ? 1.0f : rope->chainTau;
    const float damping = stiff ? 1.0f : rope->chainDamping;
    const RopeChain* const chain = rope->physicsRope->chain;
    switch (chain->type)
    {
    case RopeChainType::BallSocket:
        HavokChainData_SetTauAndDamping(chain->chainData, tau, damping);
        HavokBallSocketChain_SetMaxErrorDistance(chain->chainData, stiff ? 1.0f : rope->chainMaxError);
        break;
    case RopeChainType::StiffSpring:
        HavokChainData_SetTauAndDamping(chain->chainData, tau, damping);
        HavokStiffSpringChain_SetCfm(chain->chainData, 1.0f);
        break;
    case RopeChainType::Powered:
        HavokChainData_SetTauAndDamping(chain->chainData, tau, damping);
        HavokPoweredChain_SetCfmScales(chain->chainData, kAngularCfmScale, 1.0f);
        break;
    }
}
