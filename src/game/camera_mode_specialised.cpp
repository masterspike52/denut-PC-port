#include <cmath>
#include <cstdint>

#include "game/camera_modes.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/player_camera.h"
#include "game/scene_control.h"
#include "game/vehicle_block_grid.h"
#include "game/worlds.h"

using namespace camera_modes;

namespace
{
constexpr float kHalfPi = 1.5707964f;           // flt_82109808
constexpr float kCloseEnough = 0.017453292f;    // a degree
constexpr float kStickBehind = -0.4f;           // flt_82DA32DC
constexpr int32_t kEntityVehicle = 385;
constexpr int32_t kPartSeat = 2;                // the kind of vehicle part the seated view is placed at
constexpr float kArmLength = 30.0f;
constexpr float kArmPivot = 20.0f;
constexpr Vec4 kUnitX{1.0f, 0.0f, 0.0f, 0.0f};  // v73
constexpr Vec4 kUnitY{0.0f, 1.0f, 0.0f, 0.0f};  // v72
constexpr Vec4 kUnitZ{0.0f, 0.0f, 1.0f, 0.0f};  // v71

// Where the mode keeps to at one of the camera's distances.
struct CameraModeSpecialisedDistance
{
    float height;   // 0x00, the height added
    float distance; // 0x04, the distance past the target's radius
};

// A cameraModeSpecialised's params, 252 bytes.
struct CameraModeSpecialisedParams : CameraObjParams
{
    float movingTurnShare;                      // 0x9C
    float standingTurnShare;                    // 0xA0
    float unkA4;                                // 0xA4
    int32_t tiltsWithTarget;                    // 0xA8
    int32_t staysBehind;                        // 0xAC
    float lookHeightShare;                      // 0xB0
    CameraModeSpecialisedDistance distances[3]; // 0xB4
    int32_t usesHeldView;                       // 0xCC
    float heldViewOffset[3];                    // 0xD0
    float restPitch;                            // 0xDC
    float seatViewOffset[3];                    // 0xE0
    float seatPitch;                            // 0xEC
    float pitchCloseShare;                      // 0xF0
    float yawCloseShare;                        // 0xF4
    float stickTurnSpeed;                       // 0xF8
};
static_assert(sizeof(CameraModeSpecialisedParams) == 0xFC);

// A cameraModeSpecialised, type 24, 400 bytes on the Xbox.
struct CameraModeSpecialised : CameraObj
{
    float movingTurnShare;                      // 0x34, how much it turns behind a moving target
    float standingTurnShare;                    // 0x38, and behind one that stands still
    float unk3C;                                // 0x3C
    int32_t takesYaw;                           // 0x40, set to take the yaw as turnedYaw
    int32_t isTurning;                          // 0x44, set while it turns to turnTargetYaw
    float turnSpeed;                            // 0x48, how fast, in degrees a second
    float turnedYaw;                            // 0x50, the yaw it has turned to
    float turnTargetYaw;                        // 0x54, the yaw it turns to
    float distance;                             // 0x58, the distance
    float turnTimeLeft;                         // 0x5C, how long it may turn, 0 for no end
    int32_t distanceIndex;                      // 0x74, the index into distances
    int32_t unk78;                              // 0x78
    CameraModeSpecialisedDistance distances[3]; // 0x7C
    int32_t tiltsWithTarget;                    // 0x94, set to look at the target's front and tilt with it
    int32_t staysBehind;                        // 0x98, set to stay behind the target
    float lookHeightShare;                      // 0x9C, how much higher it looks, of the target's half size
    Vec4 followRotation;                        // 0xA0, the rotation that follows the target's
    float armAngle;                             // 0xB0, the arm's angle
    float armAngleSpeed;                        // 0xB4, how fast that changes
    float viewYawOffset;                        // 0xB8, a yaw added to the view
    float lookAngles[3];                        // 0xBC, the angles of the way it looks
    float lastTargetAngles[3];                  // 0xC8, the target's angles last frame
    float rollHoldTime;                         // 0xD4, how long until the roll may level
    float blendsBack;                           // 0xD8, 1 while it blends back to lookAngles
    float blendTime;                            // 0xDC, for how long
    int32_t looksOtherWay;                      // 0xE0, set while the stick is held down: looks the other way
    int32_t usesHeldView;                       // 0xF0, set for the held view of 822CA2C8
    Vec4 heldViewOffset;                        // 0x100, the held view's place, right, up and ahead
    float heldPitch;                            // 0x110, its pitch
    float heldYaw;                              // 0x114, its yaw
    float restPitch;                            // 0x118, the pitch it returns to
    Vec4 seatViewOffset;                        // 0x120, its place in a vehicle
    float seatPitch;                            // 0x130, its pitch there
    float stickAngles[3];                       // 0x134, the stick's angles, in degrees
    float swayAngles[3];                        // 0x140, the sway's
    float swaySpeed[3];                         // 0x150, the sway's speed
    float sway[3];                              // 0x160, the sway
    Vec4 lastTargetVelocity;                    // 0x170, the target's velocity last frame
    float pitchCloseShare;                      // 0x180, how much of the pitch's gap it closes
    float yawCloseShare;                        // 0x184, and of the yaw's
    float stickTurnSpeed;                       // 0x188, how fast the stick turns it, in degrees a second
};

// 0x822C7EB0. The Xbox gives its own 400 bytes.
void cameraModeSpecialised_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(CameraModeSpecialised);
    sizes->paramsSize = sizeof(CameraModeSpecialisedParams);
}

// 0x822C7F90
int32_t cameraModeSpecialised_Slot5(PlayerCamera*, Object* object, const CameraObjParams* params)
{
    auto* const self = static_cast<CameraModeSpecialised*>(object);
    const auto* const own = static_cast<const CameraModeSpecialisedParams*>(params);
    self->movingTurnShare = own->movingTurnShare;
    self->standingTurnShare = own->standingTurnShare;
    self->unk3C = own->unkA4;
    self->tiltsWithTarget = own->tiltsWithTarget;
    self->staysBehind = own->staysBehind;
    self->lookHeightShare = own->lookHeightShare;
    for (int32_t i = 0; i < 3; ++i)
        self->distances[i] = own->distances[i];
    self->usesHeldView = own->usesHeldView;
    self->heldViewOffset = Vec4{own->heldViewOffset[0], own->heldViewOffset[1], own->heldViewOffset[2], 0.0f};
    self->restPitch = own->restPitch;
    self->seatViewOffset = Vec4{own->seatViewOffset[0], own->seatViewOffset[1], own->seatViewOffset[2], 0.0f};
    self->seatPitch = own->seatPitch;
    self->pitchCloseShare = own->pitchCloseShare;
    self->yawCloseShare = own->yawCloseShare;
    self->stickTurnSpeed = own->stickTurnSpeed;
    return 1;
}

// 0x822C7F40
int32_t cameraModeSpecialised_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<CameraModeSpecialised*>(object);
    cameraModeSpecialised_Slot5(self->camera, self, static_cast<const CameraObjParams*>(params));
    if (!self->unk78)
        self->unk78 = 1;
    return 1;
}

// 0x822C83D8. The pitch from from, half way to the entity's own, or its velocity's as it nears 50.
float cameraModeSpecialised_Slot6_helper_822C83D8(Entity* entity, float from)
{
    float angles[3];
    Common_util_82217FD0(entity, angles);
    float pitch = 0.0f;
    Vector3_PitchAngle(&pitch, entity->velocity);
    const float share = Math_Remap(Length3(entity->velocity), 0.0f, 50.0f, 0.0f, 1.0f);
    const float wanted = WrapTwoPi(share * WrapPi(pitch - angles[0]) + (angles[0] + 0.4f));
    return WrapPi(WrapTwoPi(WrapPi(wanted - from) * 0.5f + from));
}

// 0x822C8570. How far to turn: by the right stick, or without it behind a target faster than 2.4 by moving, and
// behind one slower than 1 by standing.
float cameraModeSpecialised_shared(const PlayerCamera* camera, WorldPad* pad, Entity* entity, float yaw, float moving,
                                   float standing)
{
    const Vec4 velocity = entity->velocity;
    float angles[3];
    Common_util_82217FD0(entity, angles);
    const float stick = pad ? Pad_GetCameraStickX(pad) : 0.0f;
    const float behind = WrapPi(angles[1] + kPi - yaw);
    float turn = stick * 0.7853982f;
    if (stick == 0.0f && moving > 0.0f)
    {
        float velocityYaw = 0.0f;
        Vector3_ToYaw(&velocityYaw, velocity);
        float share = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z) * 0.125f;
        if (share > 1.0f)
            share = 1.0f;
        share = share >= 0.3f ? (share - 0.3f) * 1.4285715f : 0.0f;
        float viewYaw = 0.0f;
        cameraModeSpecialised_GetYawPitchFromQuat(&camera->appliedView, &viewYaw, nullptr);
        float gap = WrapPi(velocityYaw - viewYaw);
        if (gap > kHalfPi)
            gap = kPi - gap;
        else if (gap < -kHalfPi)
            gap = -kPi - gap;
        turn = -(gap * share * moving - turn);
    }
    if (std::fabs(turn) < 0.01f)
        turn += Clamp(1.0f - std::fabs(Length3(velocity)), 0.0f, 1.0f) * behind * standing;
    return turn;
}

// 0x822C8788. The Xbox ends with a call through dword_82E0B5BC, which nothing sets.
void cameraModeSpecialised_Slot6_helper(CameraModeSpecialised* self, PlayerCamera* camera, WorldPad* pad, float dt,
                                        const Vec4* previous, Vec4* position, Vec4* look, Entity* entity,
                                        float* distance, float* yaw)
{
    float oldYaw = 0.0f;
    float oldPitch = 0.0f;
    cameraModeSpecialised_GetYawPitchFromQuat(&camera->appliedView, &oldYaw, &oldPitch);
    *look = entity->position;
    *yaw = oldYaw;
    self->distanceIndex = static_cast<uint8_t>(Common_util_82273EC0(camera, 1));
    const float half = camera->targetShape.axis.y * 0.5f;
    const float length = self->distances[self->distanceIndex].distance;
    if (self->tiltsWithTarget)
    {
        const float scale = entity->scaleZ;
        const Vec4 front{0.0f, entity->capsuleHeight * scale * entity->modelScale, entity->capsuleRadius * scale * entity->modelScale, 0.0f};
        float angles[3];
        Common_util_82217FD0(entity, angles);
        angles[0] = 0.0f;
        angles[2] = 0.0f;
        *look = Add(camera->targetShape.base, Common_util_82234CA8(angles, front));
    }
    else
    {
        *distance = camera->targetShape.radius + length;
        *look = camera->targetShape.base;
        look->y += half;
    }

    const Vec4 behind = Sub(*previous, *look);
    if (!Vector3_ToYaw(yaw, behind))
        *yaw = oldYaw;
    const float gap = Length3(behind);
    if (self->takesYaw)
    {
        self->takesYaw = 0;
        self->turnedYaw = *yaw;
    }
    if (camera->previousDistance == kNearDistance && camera->distanceChanged)
        *yaw = oldYaw;
    *yaw += cameraModeSpecialised_shared(camera, pad, entity, oldYaw, self->movingTurnShare, self->standingTurnShare);
    const float tilt = cameraModeSpecialised_Slot6_helper_822C83D8(entity, -oldPitch);
    if (self->isTurning)
    {
        const float turned = *yaw;
        self->turnedYaw = Common_util_823665E0(turned, self->turnTargetYaw, self->turnSpeed * kDegreesToRadians, dt);
        bool done = std::fabs(WrapPi(self->turnTargetYaw - turned)) < kCloseEnough;
        if (!done && self->turnTimeLeft != 0.0f)
        {
            self->turnTimeLeft = Max(self->turnTimeLeft - dt, 0.0f);
            done = self->turnTimeLeft == 0.0f;
        }
        if (done)
        {
            self->isTurning = 0;
            self->takesYaw = 1;
        }
        *yaw = Angle_ClampBetween(turned, self->turnTargetYaw, self->turnedYaw);
    }

    self->distance = *distance;
    *position = *look;
    if (self->tiltsWithTarget)
    {
        *distance = Math_Cos_8221C298(tilt) * length + camera->targetShape.radius;
        position->y += Math_Sin_8221C130(tilt) * length;
    }
    look->y += self->lookHeightShare * Length3(camera->targetShape.axis) * 0.5f;
    if (self->staysBehind)
    {
        float angles[3];
        Common_util_82217FD0(entity, angles);
        *yaw = WrapPi(angles[1] + kPi);
    }
    *position = Common_util_82208AE8(*position, self->staysBehind ? *yaw : oldYaw, *distance);
    if (!camera->targetIsDeep && !self->tiltsWithTarget)
        position->y += self->distances[self->distanceIndex].height;
    if (camera->cameraOverWater)
    {
        // Kept off the water's surface, on the side the target is.
        const float over = camera->appliedView.position.y - camera->cameraWaterHeight;
        if ((over < 0.0f && camera->targetIsDeep) || (over > 0.0f && !camera->targetIsDeep))
        {
            const float side = over >= 0.0f ? 1.0f : -1.0f;
            const float reach = Max(side * over, 0.5f);
            const float push = 1.0f / (reach * reach);
            if (push > 0.2f)
                position->y += push * side;
        }
    }
    const float top = look->y + half;
    if (gap < 2.0f && position->y - top < 0.5f)
        position->y = top + 0.5f;
}

// 0x822C8CC8. Turns the view about the point it looks at, by its yaw's change and an eighth of the turn.
void cameraModeSpecialised_Slot6_helper_822C8CC8(const PlayerCameraView* previous, PlayerCameraView* view, float turn)
{
    float before[3];
    QuaternionToAngles(previous->rotation, before);
    float now[3];
    QuaternionToAngles(view->rotation, now);
    const float yaw = turn * 0.125f + WrapPi(before[1] - now[1]);
    const float angles[3] = {0.0f, yaw, 0.0f};
    view->position = Add(Common_util_82234CA8(angles, Sub(view->position, view->lookAt)), view->lookAt);
    view->rotation = RotationFrom(now[0], now[1] + yaw, now[2]);
}

// The arm's end about the target, before its rotation.
Vec4 ArmEnd(const CameraModeSpecialised* self)
{
    const float ahead = -(Math_Cos_8221C298(self->armAngle) * kArmLength - kArmPivot);
    return Vec4{0.0f, Math_Sin_8221C130(self->armAngle) * kArmLength, ahead, 0.0f};
}

// The value moved towards the target by no more than the step.
float Approach(float value, float target, float step)
{
    return value + Clamp(target - value, -step, step);
}

// 0x822C93A0. The view on an arm behind the target or what carries it, following its rotation.
void cameraModeSpecialised_Slot6_helper_822C93A0(PlayerCamera* camera, CameraModeSpecialised* self, Entity* target,
                                                 float dt)
{
    PlayerCameraView& view = camera->modeView;
    EntityNode* const parent = target->node.parent;
    Entity* const carrier = parent && parent->parent ? Entity_FromNode(parent) : target;
    if (camera->modeJumped || (camera->distanceChanged && camera->previousDistance == kNearDistance))
    {
        self->rollHoldTime = 0.0f;
        self->blendsBack = 0.0f;
        self->blendTime = 0.0f;
        self->armAngleSpeed = 4.0f;
        self->armAngle = 0.1f;
        Common_util_82217FD0(carrier, self->lookAngles);
        Common_util_82217FD0(carrier, self->lastTargetAngles);
        view.lookAt = carrier->position;
        self->followRotation = carrier->rotation;
        view.position = ArmEnd(self);
    }
    const bool level = camera->levelsArm || camera->levelsArmForFlip;
    const Vec4 rotation = carrier->rotation;
    const Vec4 position = carrier->position;
    float angles[3];
    Common_util_82217FD0(carrier, angles);

    const Vec4 look = Add(Quat_Rotate(rotation, Vec4{0.0f, 0.0f, 20.0f, 0.0f}), position);
    view.lookAt.x = look.x;
    view.lookAt.z = look.z;
    view.lookAt.y = Approach(view.lookAt.y, look.y, std::fabs(view.lookAt.y - look.y) * dt * 5.0f);

    self->armAngleSpeed = Approach(self->armAngleSpeed, level ? 0.2f : 4.0f, dt);
    self->armAngle = Approach(self->armAngle, level ? 0.0f : 0.1f, self->armAngleSpeed * dt);
    const Vec4 end = Add(Quat_Rotate(self->followRotation, ArmEnd(self)), position);
    view.position.x = Approach(view.position.x, end.x, std::fabs(view.position.x - end.x) * dt * 7.0f);
    view.position.y = Approach(view.position.y, end.y, std::fabs(view.position.y - end.y) * dt * 7.0f);
    view.position.z = Approach(view.position.z, end.z, std::fabs(view.position.z - end.z) * dt * 7.0f);

    const Vec4 up = Quat_Rotate(rotation, kUnitY);
    const Vec4 right = Quat_Rotate(rotation, kUnitX);
    const Vec4 followed = Quat_Slerp(self->followRotation, rotation, dt * 2.0f);
    Vec4 facing;
    if (up.y >= 0.3f || std::fabs(right.y) >= 0.1f || level)
    {
        Vector3_ToPitchYaw(&self->lookAngles[0], &self->lookAngles[1], Sub(view.lookAt, view.position));
        const float roll = angles[2];
        if (Math_AngleDiffWithin(0.0f, roll, 0.1f) || std::fabs(WrapPi(self->lookAngles[2] - roll)) > kHalfPi ||
            !Math_AngleDiffWithin(self->lastTargetAngles[2], roll, 0.02f) || Math_AngleDiffWithin(roll, self->lookAngles[2], 0.1f))
            self->rollHoldTime = 0.0f;
        else if (self->rollHoldTime != 0.0f)
            self->rollHoldTime = Max(self->rollHoldTime - carrier->frameTime, 0.0f);
        Common_util_82217FD0(carrier, self->lastTargetAngles);
        if (self->rollHoldTime <= 0.0f)
        {
            self->rollHoldTime = 0.0f;
            float gap[3];
            EulerAngles_Difference(gap, angles, self->lookAngles);
            float rate = std::fabs(gap[2]) * (std::fabs(roll) >= 0.1f ? 0.42f : 0.8f);
            if (rate > 1.2f)
                rate = 1.2f;
            self->lookAngles[2] = Common_util_823665E0(self->lookAngles[2], 0.0f, rate, dt);
        }
        const bool blending = self->blendsBack != 0.0f;
        if (blending)
            self->lookAngles[2] = 0.0f;
        facing = RotationFrom(self->lookAngles[0], self->lookAngles[1], self->lookAngles[2]);
        if (blending)
        {
            const float share = self->blendTime * 0.5f;
            self->blendTime += dt;
            if (self->blendTime <= 2.0f)
                facing = Quat_Slerp(followed, facing, share);
            else
                self->blendsBack = 0.0f;
        }
    }
    else
    {
        self->blendTime = 0.0f;
        self->blendsBack = 1.0f;
        for (int32_t i = 0; i < 3; ++i)
            self->lookAngles[i] = angles[i];
        facing = followed;
    }
    self->followRotation = facing;
    if (!self->looksOtherWay)
    {
        float sine = 0.0f;
        float cosine = 0.0f;
        Math_SinCos((self->viewYawOffset + kPi) * 0.5f, &sine, &cosine);
        facing = Quat_Multiply(facing, Vec4{0.0f, sine, 0.0f, cosine});
    }
    view.rotation = facing;
}

// How far aside the seated view goes: none between two blocks beside the seat, else shift away from the only one or
// from the near side.
float SeatShift(Entity* vehicle, const VehicleBlock* seat, float shift)
{
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    const int32_t width = VehicleBlockGrid_GetSize(grid, 0);
    Vec4 cell = Common_util_82366DC0(&seat->cell);
    const int32_t column = static_cast<int32_t>(cell.x);
    uint32_t packed = 0;
    const auto blockAt = [&](float x)
    {
        cell.x = x;
        PackedGridPos_SetFromFloats(&packed, cell);
        return VehicleBlockGrid_GetCell(grid, &packed) != nullptr;
    };
    const float right = cell.x + 1.0f;
    const float left = right - 2.0f;
    cell.y += 1.0f;
    bool onRight = blockAt(right);
    bool onLeft = blockAt(left);
    cell.z += 1.0f;
    onLeft = onLeft || blockAt(left);
    onRight = onRight || blockAt(right);
    if (onLeft)
        return onRight ? 0.0f : -shift;
    if (onRight || static_cast<float>(column) >= static_cast<float>(width) * 0.5f)
        return shift;
    return -shift;
}

// The sway's step along the axis: pushed by the velocity's change, pulled back and damped.
void StepSway(float* speed, float* sway, const Vec4& axis, const Vec4& now, const Vec4& before, float dt)
{
    const float length = Dot3(axis, axis);
    const float change = Dot3(axis, now) / length - Dot3(axis, before) / length;
    *speed += (change * 9.0f + (*sway * -150.0f - *speed * 3.0f)) * dt;
    *sway += *speed * dt;
}

// 0x822CA2C8. The held view at the target, or at a vehicle's seat, turned by the stick.
void cameraModeSpecialised_Slot6_helper_822CA2C8(PlayerCamera* camera, CameraModeSpecialised* self, Entity* target,
                                                 WorldPad* pad, float dt)
{
    if (!camera->hasHeldView)
        return;
    PlayerCameraView& view = camera->modeView;
    const Vec4 held = camera->heldRotation;
    Vec4 ahead = Quat_Rotate(held, kUnitZ);
    Vec4 up = Quat_Rotate(held, kUnitY);
    Vec4 right = Quat_Rotate(held, kUnitX);
    if (camera->modeJumped)
    {
        float angles[3];
        Common_util_82217FD0(target, angles);
        self->heldYaw = angles[1] + kPi;
    }
    if (target->tag != kEntityVehicle)
    {
        const Vec4 velocity = target->velocity;
        float velocityYaw = 0.0f;
        Vector3_ToYaw(&velocityYaw, velocity);
        const float share = std::fabs(WrapPi(velocityYaw - self->heldYaw)) * 0.31830987f *
                            Math_Remap(Length3(velocity), 1.0f, 5.0f, 0.0f, 1.0f);
        const float stickX = pad ? Pad_GetCameraStickX(pad) : 0.0f;
        const float stickY = pad ? Pad_GetCameraStickY(pad) : 0.0f;
        const float stickRate = self->stickTurnSpeed * kDegreesToRadians;
        const float yawGap = WrapPi(WrapPi(velocityYaw + kPi - self->heldYaw) * self->yawCloseShare);
        self->heldYaw += stickRate * stickX * dt + WrapTwoPi(yawGap * (1.0f - std::fabs(stickX)) * share);
        float angles[3];
        Common_util_82217FD0(target, angles);
        const float pitchGap = WrapPi(WrapPi(self->restPitch - angles[0]) - self->heldPitch);
        self->heldPitch += pitchGap * self->pitchCloseShare + stickRate * stickY * dt;
        view.rotation = RotationFrom(self->heldPitch, self->heldYaw, 0.0f);
        ahead = Quat_Rotate(view.rotation, kUnitZ);
        up = Quat_Rotate(view.rotation, kUnitY);
        right = Quat_Rotate(view.rotation, kUnitX);
        view.position = Add(Add(Scale(ahead, self->heldViewOffset.z), camera->heldPosition),
                         Add(Scale(up, self->heldViewOffset.y), Scale(right, self->heldViewOffset.x)));
        Common_util_822BE2D0(camera, &self->stickAngles[1], &self->stickAngles[0], 1, pad, dt, 55.0f, 45.0f, 160.0f);
        for (float& angle : self->stickAngles)
            angle = 0.0f;
    }
    else
    {
        const Entity_1220* part = target->parts;
        while (part < target->partsEnd && part->kind != kPartSeat)
            ++part;
        const Entity_C40* const seat = part < target->partsEnd ? part->block : nullptr;
        float pitch = 0.0f;
        if (seat)
        {
            const auto* const block = reinterpret_cast<const VehicleBlock*>(seat);
            const float shift = SeatShift(target, block, self->seatViewOffset.x);
            view.position = Add(Add(Scale(ahead, self->seatViewOffset.z), camera->heldPosition),
                             Add(Scale(up, self->seatViewOffset.y), Scale(right, shift)));
            pitch = self->seatPitch;
        }
        view.rotation = Quat_Multiply(held, RotationFrom(pitch, 0.0f, 0.0f));
        Common_util_822BE2D0(camera, &self->stickAngles[1], &self->stickAngles[0], 1, pad, dt, 55.0f, 45.0f, 160.0f);
    }

    // The sway is kept, but its angles are remapped to the range -0 to 0, so the view never shows it.
    const Vec4 velocity = target->velocity;
    StepSway(&self->swaySpeed[1], &self->sway[1], Add(up, ahead), velocity, self->lastTargetVelocity, dt);
    self->swayAngles[0] = Math_Remap(self->sway[1], -1.0f, 1.0f, -0.0f, 0.0f);
    StepSway(&self->swaySpeed[0], &self->sway[0], right, velocity, self->lastTargetVelocity, dt);
    self->swayAngles[1] = Math_Remap(self->sway[0], -1.0f, 1.0f, -0.0f, 0.0f);
    self->lastTargetVelocity = velocity;
    for (int32_t i = 0; i < 3; ++i)
        view.extraAngles[i] = self->stickAngles[i] + self->swayAngles[i];
}

// 0x822C8070
void cameraModeSpecialised_Slot6(Object* object, PlayerCamera* camera, WorldPad* pad, float dt,
                                 GameWorld* world, Entity* target)
{
    auto* const self = static_cast<CameraModeSpecialised*>(object);
    PlayerCameraView& view = camera->modeView;
    Common_util_82273838(camera, &kStickDistanceControls, pad);
    Common_util_82237268(target, &camera->targetShape);
    const bool onArm = camera->usesArm && self->movingTurnShare == 1.0f;
    if (!self->usesHeldView && !onArm)
    {
        float distance = 0.0f;
        float yaw = 0.0f;
        cameraModeSpecialised_Slot6_helper(self, camera, pad, dt, &camera->appliedView.position, &view.position, &view.lookAt,
                                           target, &distance, &yaw);
    }
    if (camera->viewJumped && !self->usesHeldView)
    {
        view.velocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        view.lookAtVelocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        cameraModeString_util(&view.position, &view.lookAt, &view.rotation);
    }
    else if (HoldsView(camera))
    {
        const int32_t ease = static_cast<int32_t>(camera->frameFlags & kFlagEaseView);
        view.position = camera->heldPosition;
        Common_util_822BE2D0(camera, &view.extraAngles[1], &view.extraAngles[0], ease, pad, dt, ease ? 55.0f : 0.0f, 45.0f,
                             160.0f);
        view.rotation = camera->heldRotation;
    }
    else if (self->usesHeldView)
    {
        cameraModeSpecialised_Slot6_helper_822CA2C8(camera, self, target, pad, dt);
    }
    else if (onArm)
    {
        self->looksOtherWay = pad && pad->state.samples[pad->state.latestIndex].rightY < kStickBehind;
        cameraModeSpecialised_Slot6_helper_822C93A0(camera, self, target, dt);
    }
    else
    {
        cameraModeSpecialised_util_822CEB68(&camera->appliedView, &view, world, target, dt, 0);
        cameraModeSpecialised_util_822CEF20(&camera->appliedView, &view, dt);
        if (!self->staysBehind)
        {
            // The Xbox stores a register nothing here sets over the turned position; the one before it is kept.
            const Vec4 position = view.position;
            float angles[3];
            QuaternionToAngles(view.rotation, angles);
            const float turn = cameraModeSpecialised_shared(camera, pad, target, angles[1], self->movingTurnShare, self->standingTurnShare);
            cameraModeSpecialised_Slot6_helper_822C8CC8(&camera->appliedView, &view, turn);
            view.position = position;
        }
    }
}
} // namespace

// 0x822C7EC8
const ObjectClass* CameraModeSpecialised_GetClass()
{
    static const CameraObjClass objectClass = {{cameraModeSpecialised_GetSize, cameraModeSpecialised_Init,
                                                ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
                                               cameraModeSpecialised_Slot5,
                                               cameraModeSpecialised_Slot6,
                                               ObjectClass_DoNothing};
    return &objectClass;
}
