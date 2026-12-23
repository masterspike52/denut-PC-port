#include <cmath>

#include "game/camera_modes.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/hud_indicators.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/player_camera.h"
#include "game/scene_control.h"
#include "game/worlds.h"

using namespace camera_modes;

namespace
{
constexpr float kPitches[3] = {0.0f, -0.6981317f, -1.5533431f};        // flt_82107F9C
constexpr float kQuarters[4] = {0.0f, 1.5707964f, 3.1415927f, -1.5707964f}; // flt_82107FA8
constexpr float kDistances[3] = {6.0f, 10.0f, 20.0f};                  // flt_82107FB8
constexpr float kStickPushed = 0.4f;
constexpr float kNearest = 2.0f;
constexpr float kCastRadius = 0.1f;
constexpr float kMinTurn = 0.06981317f;
constexpr float kMaxTurn = 12.566371f;
constexpr float kTurnGain = 8.0f;
constexpr uint32_t kFlagKeepLook = 0x80; // PlayerCamera::frameFlags's: look at modeView's lookAt, not the target
constexpr uint32_t kButtonStick = 0x80;

// A cameraModeEditor, type 20, 88 bytes on the Xbox: round the target in quarter turns, three pitches and distances.
struct CameraModeEditor : CameraObj
{
    float pitch;           // 0x34, the pitch
    float yaw;             // 0x38, the yaw
    float distance;        // 0x3C, the distance
    int32_t quarterIndex;  // 0x40, kQuarters' entry
    int32_t pitchIndex;    // 0x44, kPitches'
    int32_t distanceIndex; // 0x48, kDistances'
    int32_t upAxis;        // 0x4C, the target's axis that points up most, which the quarters are taken from
    float lastStickX;      // 0x50, the right stick last frame
    float lastStickY;      // 0x54
};

// 0x822C1A50. The Xbox gives its own 88 bytes.
void cameraModeEditor_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(CameraModeEditor);
    sizes->paramsSize = sizeof(CameraObjParams);
}

// 0x822C1AE0
int32_t cameraModeEditor_Init(Object* object, const ObjCreateParams*)
{
    static_cast<CameraModeEditor*>(object)->upAxis = -1;
    return 1;
}

int32_t ReturnZero(PlayerCamera*, Object*, const CameraObjParams*)
{
    return 0;
}

// 0x822C2878. The quarter from the yaw nearest the camera's.
int32_t cameraModeEditor_Slot6_helper(const PlayerCamera* camera, float yaw)
{
    const float current = Common_util_82233DE8(camera);
    int32_t nearest = 0;
    float least = std::fabs(WrapPi(kQuarters[0] + yaw - current));
    for (int32_t i = 1; i < 4; ++i)
    {
        const float gap = std::fabs(WrapPi(kQuarters[i] + yaw - current));
        if (gap < least)
        {
            least = gap;
            nearest = i;
        }
    }
    return nearest;
}

// 0x822C1AF8
void cameraModeEditor_Slot6(Object* object, PlayerCamera* camera, WorldPad* pad, float dt, GameWorld*,
                            Entity* target)
{
    if (!target)
        return;
    auto* const self = static_cast<CameraModeEditor*>(object);
    PlayerCameraProbe* const probe = &camera->probe;
    Vec4 look = camera->camera.lookAt;
    const Vec4 eye = camera->camera.position;
    Common_util_82273838(camera, nullptr, nullptr);

    Vec4 goal = camera->modeView.lookAt;
    if (!(camera->frameFlags & kFlagKeepLook))
    {
        Vec4 middle = target->capsuleBase;
        middle.y += target->capsuleHeight * 0.5f;
        goal = TransformPoint(middle, target->transform);
    }

    Vec4 axes[6];
    for (int32_t i = 0; i < 3; ++i)
    {
        axes[i] = Vec3_Normalize(target->transform.r[2 - i]);
        axes[i + 3] = Scale(axes[i], -1.0f);
    }
    int32_t axis = 0;
    for (int32_t i = 1; i < 6; ++i)
    {
        if (std::fabs(axes[i].y) < std::fabs(axes[axis].y) + 0.01f)
            axis = i;
    }
    float yaw = 0.0f;
    Vector3_ToYaw(&yaw, axes[axis]);
    yaw = WrapPi(yaw);
    if (!camera->modeJumped && axis != self->upAxis)
        self->quarterIndex = cameraModeEditor_Slot6_helper(camera, yaw);
    self->upAxis = axis;

    if (camera->modeJumped)
    {
        self->quarterIndex = cameraModeEditor_Slot6_helper(camera, yaw);
        self->pitchIndex = 1;
        self->distanceIndex = 1;
        if (camera->viewJumped)
        {
            self->pitch = kPitches[1];
            self->yaw = kQuarters[self->quarterIndex] + yaw;
            self->distance = Length3(Sub(goal, eye));
            camera->modeView.lookAt = goal;
        }
        else
        {
            Vector3_ToPitchYaw(&self->pitch, &self->yaw, Sub(eye, look));
            self->distance = Length3(Sub(look, eye));
        }
    }

    float x = 0.0f;
    float y = 0.0f;
    if (pad)
    {
        const PadSample& sample = pad->state.samples[pad->state.latestIndex];
        x = sample.rightX;
        y = sample.rightY;
        if (y < -kStickPushed && self->lastStickY > -kStickPushed && self->pitchIndex > 0)
            --self->pitchIndex;
        if (y > kStickPushed && self->lastStickY < kStickPushed && self->pitchIndex < 2)
            ++self->pitchIndex;
        if (x < -kStickPushed && self->lastStickX > -kStickPushed)
            self->quarterIndex = self->quarterIndex > 0 ? self->quarterIndex - 1 : 3;
        if (x > kStickPushed && self->lastStickX < kStickPushed)
            self->quarterIndex = self->quarterIndex < 3 ? self->quarterIndex + 1 : 0;
    }
    self->lastStickX = x;
    self->lastStickY = y;
    if (pad && (pad->state.samples[pad->state.latestIndex].pressed & kButtonStick))
    {
        self->distanceIndex = self->distanceIndex < 2 ? self->distanceIndex + 1 : 0;
        const int32_t* const cue = self->distanceIndex ? &camera->furtherCue : &camera->closerCue;
        cameraModeGame_util_822BE6D8(camera, reinterpret_cast<const uint32_t*>(cue));
    }

    const float oldPitch = self->pitch;
    self->pitch =
        WrapPi(Common_util_82210520(oldPitch, kPitches[self->pitchIndex], kMinTurn, kMaxTurn, kTurnGain, dt));
    self->yaw =
        WrapPi(Common_util_82210520(self->yaw, kQuarters[self->quarterIndex] + yaw, kMinTurn, kMaxTurn, kTurnGain, dt));
    self->distance += Clamp(kDistances[self->distanceIndex] - self->distance, -(dt * 20.0f), dt * 20.0f);

    const Vec4 gap = Sub(goal, look);
    const float length = Length3(gap);
    const float move = std::fmax(length * 5.0f, 0.0f) * dt;
    look = Add(look, Scale(Vec3_Normalize(gap), move > length ? length : move));

    // Under 2 of room at the pitch it's turning to, it goes back to the middle one.
    Vec4 position = cameraModeGame_util_8221EEB8(look, kPitches[self->pitchIndex], self->yaw, self->distance);
    Vec4 hit = position;
    float room = Length3(Sub(position, look));
    if (room >= kNearest)
    {
        cameraModeGame_util_822BE988(probe, &position, 0, &hit, nullptr, 0, kCastRadius, look);
        room = Length3(Sub(hit, look));
    }
    if (room < kNearest)
    {
        self->pitchIndex = 1;
        self->pitch = Common_util_82210520(oldPitch, kPitches[1], kMinTurn, kMaxTurn, kTurnGain, dt);
    }

    position = cameraModeGame_util_8221EEB8(look, self->pitch, self->yaw, self->distance);
    hit = position;
    cameraModeGame_util_822BE988(probe, &position, 0, &hit, nullptr, 0, kCastRadius, look);
    camera->modeView.lookAt = look;
    camera->modeView.position = hit;
    cameraModeString_util(&camera->modeView.position, &camera->modeView.lookAt, &camera->modeView.rotation);
}
} // namespace

// 0x822C1A68
const ObjectClass* CameraModeEditor_GetClass()
{
    static const CameraObjClass objectClass = {
        {cameraModeEditor_GetSize, cameraModeEditor_Init, ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
        ReturnZero,
        cameraModeEditor_Slot6,
        ObjectClass_DoNothing};
    return &objectClass;
}
