#include <cmath>

#include "core/frame_timer.h"
#include "game/camera_modes.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/scene_control.h"
#include "game/worlds.h"

using namespace camera_modes;

namespace
{
constexpr float kHalfPi = 1.5707964f;
constexpr float kHighestPitch = 1.25f;
constexpr float kCloseEnough = 0.017453292f; // a degree
constexpr int kPadKindUser = 3;
constexpr uint32_t kFlagCameraYFlip = 0x3F;  // Player_SetFlag's set 1; flips the camera stick's y

// What the mode keeps to at one of the camera's distances, 12 bytes.
struct CameraModeStringSettings
{
    float distance;        // 0x00, the distance past the target's radius
    float pitch;           // 0x04, the pitch
    float lookHeightShare; // 0x08, how high it looks, of the target's height
};

// A cameraModeString's params, 204 bytes.
struct CameraModeStringParams : CameraObjParams
{
    float movingTurnShare;                 // 0x9C
    CameraModeStringSettings distances[3]; // 0xA0
    float pitchCloseShare;                 // 0xC4
    int32_t stickTilts;                    // 0xC8
};
static_assert(sizeof(CameraModeStringParams) == 0xCC);

// A cameraModeString, type 21, 176 bytes on the Xbox: pulled along behind the target.
struct CameraModeString : CameraObj
{
    float movingTurnShare;                 // 0x34, how much it turns behind a moving target
    CameraModeStringSettings distances[3]; // 0x38
    int32_t takesYaw;                      // 0x5C, set to take the yaw as turnedYaw
    int32_t isTurning;                     // 0x60, set while it turns to turnTargetYaw
    float turnSpeed;                       // 0x64, how fast, in degrees a second
    float turnedYaw;                       // 0x6C, the yaw it has turned to
    float turnTargetYaw;                   // 0x70, the yaw it turns to
    float distance;                        // 0x74, the distance
    float turnTimeLeft;                    // 0x78, how long it may turn, 0 for no end
    float pitchCloseShare;                 // 0x94, how much of the pitch's gap it closes
    int32_t stickTilts;                    // 0x98, set when the right stick tilts it
    float lookHeightShare;                 // 0x9C, the settings', eased
    float stickTilt;                       // 0xA0, the stick's tilt, eased
    int32_t unkA4;                         // 0xA4
};

// 0x822CB8C8. The Xbox gives its own 176 bytes.
void cameraModeString_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(CameraModeString);
    sizes->paramsSize = sizeof(CameraModeStringParams);
}

// 0x822CB9C0
int32_t cameraModeString_Slot5(PlayerCamera*, Object* object, const CameraObjParams* params)
{
    auto* const self = static_cast<CameraModeString*>(object);
    const auto* const own = static_cast<const CameraModeStringParams*>(params);
    for (int32_t i = 0; i < 3; ++i)
        self->distances[i] = own->distances[i];
    self->pitchCloseShare = own->pitchCloseShare;
    self->stickTilts = own->stickTilts;
    self->movingTurnShare = own->movingTurnShare;
    return 1;
}

// 0x822CB958
int32_t cameraModeString_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<CameraModeString*>(object);
    cameraModeString_Slot5(self->camera, self, static_cast<const CameraObjParams*>(params));
    self->stickTilt = 0.0f;
    self->lookHeightShare = self->distances[0].lookHeightShare;
    if (!self->unkA4)
        self->unkA4 = 1;
    return 1;
}

// 0x822CBC28. How far to turn: by the right stick, or without it behind a target moving faster than 2.4.
float cameraModeString_Slot6_helper_822CBC28(const PlayerCamera* camera, WorldPad* pad, const Entity* entity,
                                             float amount)
{
    const float stick = pad ? Pad_GetCameraStickX(pad) : 0.0f;
    const float turn = stick * 0.7853982f;
    if (stick != 0.0f || !(amount > 0.0f))
        return turn;
    float yaw = 0.0f;
    const Vec4& velocity = entity->velocity;
    Vector3_ToYaw(&yaw, velocity);
    float share = Min(std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z) * 0.125f, 1.0f);
    share = share >= 0.3f ? (share - 0.3f) * 1.4285715f : 0.0f;
    float viewYaw = 0.0f;
    cameraModeSpecialised_GetYawPitchFromQuat(&camera->appliedView, &viewYaw, nullptr);
    float gap = WrapPi(yaw - viewYaw);
    if (gap > kHalfPi)
        gap = kPi - gap;
    else if (gap < -kHalfPi)
        gap = -kPi - gap;
    return -(gap * share * amount - turn);
}

// The right stick's y, down positive, flipped for the user's setting.
float StickDown(WorldPad* pad)
{
    if (!pad)
        return 0.0f;
    float y = -pad->state.samples[pad->state.latestIndex].rightY;
    if (pad->kind == kPadKindUser)
    {
        const Profile* const user = pad->getProfile(pad);
        if (user->globalFlags->data[kFlagCameraYFlip >> 3] & (1 << (kFlagCameraYFlip & 7)))
            y = -y;
    }
    return y;
}

// 0x822CBD98. The Xbox ends with a call through dword_82E0B5BC, which nothing sets.
void cameraModeString_Slot6_helper(CameraModeString* self, PlayerCamera* camera, WorldPad* pad, float dt,
                                   const Vec4* previous, Vec4* position, Vec4* look, const Entity* entity,
                                   float* distance, float* yaw)
{
    float oldYaw = 0.0f;
    cameraModeSpecialised_GetYawPitchFromQuat(&camera->appliedView, &oldYaw, nullptr);
    *yaw = oldYaw;
    int32_t index = Common_util_82273EC0(camera, 1);
    if (index > 2)
        index = 2;
    const CameraModeStringSettings& settings = self->distances[index];
    float pitch = settings.pitch;
    float tilt = 0.0f;
    float stick = 0.0f;
    if (self->stickTilts)
    {
        stick = StickDown(pad);
        tilt = stick < 0.0f ? Math_Remap(stick, 0.0f, -1.0f, 0.0f, 0.6f) : Math_Remap(stick, 0.0f, 1.0f, 0.0f, -0.9f);
    }
    *distance = camera->targetShape.radius + settings.distance;
    const float height = camera->targetShape.axis.y * self->lookHeightShare;
    self->lookHeightShare +=
        (Math_Remap(stick, 0.0f, -0.6f, settings.lookHeightShare, Max(settings.lookHeightShare, 1.25f)) - self->lookHeightShare) *
        Frame_ShareOver(0.2f, dt);
    *look = camera->targetShape.base;
    look->y += height;

    const Vec4 behind = Sub(*previous, *look);
    if (!Vector3_ToYaw(yaw, behind))
        *yaw = oldYaw;
    const float length = Length3(behind);
    if (self->takesYaw)
    {
        self->takesYaw = 0;
        self->turnedYaw = *yaw;
    }
    if (camera->previousDistance == kNearDistance && camera->distanceChanged)
        *yaw = oldYaw;
    const float turned = cameraModeString_Slot6_helper_822CBC28(camera, pad, entity, self->movingTurnShare) + *yaw;
    *yaw = turned;
    if (self->isTurning)
    {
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

    float current = 0.0f;
    Vector3_PitchAngle(&current, behind);
    current = Angle_ClampBetween(current, -kHighestPitch, kHighestPitch);
    if (!(camera->distanceChanged && camera->previousDistance == kNearDistance && !camera->modeJumped))
    {
        const float share = Math_Remap(std::fabs(entity->velocity.y), 100.0f, 150.0f, self->pitchCloseShare, 0.0f);
        pitch = WrapTwoPi(share * WrapPi(pitch - current) + current);
    }
    self->stickTilt = WrapTwoPi(WrapPi(tilt - self->stickTilt) * 0.2f + self->stickTilt);
    pitch = Angle_ClampBetween(WrapPi(pitch + self->stickTilt), -kHighestPitch, kHighestPitch);
    *position = cameraModeGame_util_8221EEB8(*look, pitch, *yaw, *distance);
    const float top = look->y + height;
    if (length < 0.1f && position->y - top < 0.5f)
        position->y = top + 0.5f;
}

// 0x822CBA28
void cameraModeString_Slot6(Object* object, PlayerCamera* camera, WorldPad* pad, float dt,
                            GameWorld* world, Entity* target)
{
    auto* const self = static_cast<CameraModeString*>(object);
    PlayerCameraView& view = camera->modeView;
    Common_util_82273838(camera, &kStickDistanceControls, pad);
    Common_util_82237268(target, &camera->targetShape);
    if (pad && Pad_GetCameraStickX(pad) != 0.0f && self->isTurning)
    {
        self->isTurning = 0;
        self->takesYaw = 1;
    }
    float distance = 0.0f;
    float yaw = 0.0f;
    cameraModeString_Slot6_helper(self, camera, pad, dt, &camera->appliedView.position, &view.position, &view.lookAt, target,
                                  &distance, &yaw);
    if (camera->viewJumped || (HoldsView(camera) && camera->distanceChanged))
    {
        view.velocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        view.lookAtVelocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        cameraModeString_util(&view.position, &view.lookAt, &view.rotation);
    }
    else
    {
        Vec4 offset{0.0f, 0.0f, 0.0f, 0.0f};
        cameraModeString_Slot6_helper_822CEAB8(&camera->appliedView, &view, &offset, world, target, dt, 0, 1);
    }
    if (HoldsView(camera) && camera->hasHeldView && !(camera->frameFlags & kFlagKeepNear))
    {
        const int32_t ease = static_cast<int32_t>(camera->frameFlags & kFlagEaseView);
        view.position = camera->heldPosition;
        Common_util_822BE2D0(camera, &view.extraAngles[1], &view.extraAngles[0], ease, pad, dt, ease ? 75.0f : 0.0f, 60.0f,
                             160.0f);
        view.rotation = camera->heldRotation;
    }
}
} // namespace

// 0x822CB8E0
const ObjectClass* CameraModeString_GetClass()
{
    static const CameraObjClass objectClass = {
        {cameraModeString_GetSize, cameraModeString_Init, ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
        cameraModeString_Slot5,
        cameraModeString_Slot6,
        ObjectClass_DoNothing};
    return &objectClass;
}
