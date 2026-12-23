#include "game/camera_modes.h"

#include <iterator>

#include "core/frame_timer.h"
#include "core/vector_constants.h"
#include "game/actor_parts.h"
#include "game/audio.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/player_camera.h"
#include "game/profiles.h"
#include "game/worlds.h"

using namespace camera_modes;

namespace
{
constexpr float kStickPushed = 0.4f;            // flt_82100528
constexpr float kHalfPi = 1.5707964f;           // flt_82109808
constexpr float kFollowRate = 7.5f;
constexpr float kFollowMaxAcceleration = 9999.9004f;
constexpr float kPitchStep = 0.08726646f;       // flt_82DA32F0
constexpr float kPitchSpan = 0.7853982f;        // flt_82DA32F4
constexpr float kPitchHighest = 1.25f;
constexpr float kPitchLowest = -1.55f;
constexpr int32_t kPitchSteps = 18;
constexpr int kPadKindUser = 3;
constexpr uint32_t kFlagCameraYFlip = 0x3F; // Player_SetFlag's set 1; flips the camera stick's y
constexpr int kCameraDistanceCounter = 5;   // the profile's game state counter that picks the distance
constexpr uint32_t kFlagNoLook = 0x400;     // PlayerCamera::frameFlags's: the held view can't be turned
constexpr uint32_t kButtonCloseUp = 0x200;

constexpr CameraDistanceStep kSteps82D9CD20[] = {
    {8, 1, 3, 0, 0x20, 0},    {8, 1, 3, 3, 2, 0}, {0x20, 1, 3, 0, 8, 0}, {2, 0x20, 3, 0, 0x20, 0}, {2, 1, 3, 0, 8, 0},
    {2, 0x20, 3, 3, 0x20, 0}, {2, 1, 3, 3, 8, 0}, {1, 1, 3, 3, 2, 0},    {1, 1, 3, 0, 0x20, 0},
};
constexpr CameraDistanceStep kSteps82D9CDF8[] = {
    {0x10, 1, 3, 0, 0x20, 0}, {0x20, 1, 3, 0, 8, 0},    {0x10, 1, 3, 3, 2, 0},    {8, 1, 3, 0, 0x10, 0},
    {0x20, 1, 3, 3, 2, 0},    {8, 1, 3, 3, 2, 0},       {2, 8, 3, 0, 8, 0},       {2, 0x10, 3, 0, 0x10, 0},
    {2, 0x20, 3, 0, 0x20, 0}, {2, 8, 3, 3, 8, 0},       {2, 0x10, 3, 3, 0x10, 0}, {2, 0x20, 3, 3, 0x20, 0},
};

const PadSample& Latest(const WorldPad* pad)
{
    return pad->state.samples[pad->state.latestIndex];
}

// How much of a gap a rate closes over the time.
float Closed(float rate, float time)
{
    return 1.0f - Math_PowFast(1.0f - rate, time * kFrameRate);
}

float Squared(float value)
{
    return value * value * (value >= 0.0f ? 1.0f : -1.0f);
}

// The entity's speed over 100, at least 1.
float SpeedScale(const Entity* entity)
{
    return Max(Length3(entity->velocity) * 0.01f, 1.0f);
}
} // namespace

const CameraDistanceControls kStickDistanceControls = {kSteps82D9CD20, std::size(kSteps82D9CD20), 2, 1, 0x100, 0x200}; // 0x82D9CF18
const CameraDistanceControls kTwoDistanceControls = {kSteps82D9CD20, std::size(kSteps82D9CD20), 4, 1, 0x100, 0x200}; // 0x82D9CF30
const CameraDistanceControls kThreeDistanceControls = {kSteps82D9CDF8, std::size(kSteps82D9CDF8), 4, 1, 0x100, 0x200}; // 0x82D9CF48

bool camera_modes::HoldsView(const PlayerCamera* camera)
{
    return (camera->frameFlags & kFlagHoldView) || camera->distance == kNearDistance;
}

// 0x8223FB48
void cameraModeGame_SetAngle(CameraModeValue* value, float target)
{
    value->target = value->isAngle ? WrapPi(target) : target;
}

// 0x822BDD30
void cameraModeGame_shared_helper(CameraModeValue* value, float rate)
{
    value->fallRate = value->riseRate = value->isAngle ? WrapPi(rate) : rate;
}

// 0x822BDDA8
void cameraModeGame_shared_822BDDA8(CameraModeValue* value, float now, int32_t setTarget)
{
    value->current = value->isAngle ? WrapPi(now) : now;
    if (setTarget)
        value->target = value->current;
}

// 0x821DF5B8. An angle eased the shorter way towards another.
float cameraModeGame_shared_821DF5B8(float from, float to, float rate, float time)
{
    if (rate == 0.0f)
        return from;
    return WrapPi(Closed(rate, time) * WrapPi(to - from) + from);
}

// 0x8223DD20. For an angle the Xbox hands the step on as the rate and the rate as the step, as here.
float cameraModeGame_shared_8223DD20(CameraModeValue* value, float dt)
{
    const float old = value->current;
    value->fallDelay = Max(value->fallDelay - dt, 0.0f);
    value->riseDelay = Max(value->riseDelay - dt, 0.0f);
    float now;
    if (value->isAngle)
    {
        float target = value->target;
        if (value->minimum > -kPi)
            target = Clamp(target, value->minimum, value->maximum);
        if (value->fallDelay == 0.0f && value->riseDelay == 0.0f)
            value->current = cameraModeGame_shared_821DF5B8(old, target, dt, value->riseRate);
        now = Clamp(value->current, value->minimum, value->maximum);
        value->change = WrapPi(now - old);
    }
    else
    {
        const float rate = value->target < old ? value->fallRate : value->riseRate;
        const float target = Clamp(value->target, value->minimum, value->maximum);
        if ((target > old && value->riseDelay == 0.0f) || (target < old && value->fallDelay == 0.0f))
            value->current = Closed(rate, dt) * (target - old) + old;
        now = Clamp(value->current, value->minimum, value->maximum);
        value->change = now - old;
    }
    value->current = now;
    return now;
}

// 0x823664E0
float Angle_ClampToArc(float angle, float low, float high)
{
    angle = WrapTwoPi(angle);
    low = WrapTwoPi(low);
    high = WrapTwoPi(high);
    const bool outside = high < low ? angle > high && angle < low : angle < low || angle > high;
    if (!outside)
        return angle;
    return std::fabs(WrapPi(low - angle)) >= std::fabs(WrapPi(high - angle)) ? high : low;
}

// 0x82366670
float Angle_ClampBetween(float angle, float from, float to)
{
    const float span = WrapPi(from - to);
    const float offset = WrapPi(from - angle);
    if (span <= 0.0f)
    {
        if (offset > 0.0f)
            return from;
        return offset >= span ? angle : to;
    }
    if (offset < 0.0f)
        return from;
    return offset <= span ? angle : to;
}

// 0x821B4050. The right stick's y past its 0.1 dead zone, rescaled to reach 1 and flipped for the user's setting.
float Pad_GetCameraStickY(WorldPad* pad)
{
    const float y = Latest(pad).rightY;
    if (std::fabs(y) <= 0.1f)
        return 0.0f;
    float value = y;
    if (pad->kind == kPadKindUser)
    {
        const Profile* const user = pad->getProfile(pad);
        const bool flip = (user->globalFlags->data[kFlagCameraYFlip >> 3] & (1 << (kFlagCameraYFlip & 7))) != 0;
        value *= flip ? -1.0f : 1.0f;
    }
    return Math_Remap(std::fabs(value), 0.1f, 1.0f, 0.0f, 1.0f) * (value >= 0.0f ? 1.0f : -1.0f);
}

// 0x822C0F50
void PlayerCamera_GetEuler(const PlayerCamera* camera, float* out)
{
    Vec4 rotation;
    Common_util_82261F10(&camera->camera, &rotation);
    QuaternionToAngles(rotation, out);
}

// 0x822BE590. Either output may be null.
void cameraModeSpecialised_GetYawPitchFromQuat(const PlayerCameraView* view, float* yaw, float* pitch)
{
    float angles[3];
    QuaternionToAngles(view->rotation, angles);
    if (yaw)
        *yaw = angles[1];
    if (pitch)
        *pitch = angles[0];
}

// 0x822BE6D8
void cameraModeGame_util_822BE6D8(PlayerCamera* camera, const uint32_t* cue)
{
    const GameWorld* const world = camera->target->world;
    if (!world || !cue || !*cue)
        return;
    Audio_PlayCueHash(cue, world->audioWorkspace, 1.0f);
    Common_util_822617F0(nullptr, cue, nullptr, nullptr, world->audioWorkspace, false, nullptr, 1.0f);
}

// 0x82273CB8. held picks what control 3 reads: set, that the button has just been held long.
int32_t cameraModeVehicle_util(const PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad,
                               int32_t control, int32_t held)
{
    if (!pad)
        return 0;
    const PadSample& sample = Latest(pad);
    switch (control)
    {
    case 1:
        return sample.rightY > kStickPushed;
    case 2:
        return sample.rightY < -kStickPushed;
    case 3:
        return held ? camera->stick.startedLongHold : camera->stick.isHeld;
    case 4:
        return (sample.held & table->buttons) != 0;
    case 5:
        return (sample.held & (table->buttons | table->extraButtons)) != 0;
    default:
        return 0;
    }
}

// 0x82273DB8
int32_t cameraModeVehicle_util_82273DB8(const PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad,
                                        int32_t control)
{
    if (!pad)
        return 0;
    const PadSample& sample = Latest(pad);
    switch (control)
    {
    case 1:
        return sample.rightY > kStickPushed && camera->lastStickY < kStickPushed;
    case 2:
        return sample.rightY < -kStickPushed && camera->lastStickY > -kStickPushed;
    case 3:
        return camera->stick.wasTapped;
    case 4:
        return (sample.pressed & table->buttons) != 0;
    case 5:
        return (sample.pressed & (table->buttons | table->extraButtons)) != 0;
    default:
        return 0;
    }
}

namespace
{
int32_t TestControl(const PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad, int32_t control,
                    int32_t kind)
{
    switch (kind)
    {
    case 0:
        return cameraModeVehicle_util_82273DB8(camera, table, pad, control);
    case 1:
        return cameraModeVehicle_util(camera, table, pad, control, 0);
    case 3:
        return cameraModeVehicle_util(camera, table, pad, control, 1);
    default:
        return 0;
    }
}

// The distance the first step from now and previous whose control passes gives, else fallback.
int32_t StepDistance(const PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad, uint32_t now,
                     uint32_t previous, int32_t fallback)
{
    for (uint32_t i = 0; i < table->stepCount; ++i)
    {
        const CameraDistanceStep& step = table->steps[i];
        if ((step.fromDistances & (now | 1)) && (step.previousDistances & (previous | 1)) &&
            TestControl(camera, table, pad, step.control, step.trigger))
            return step.toDistance;
    }
    return fallback;
}
} // namespace

// 0x82273B60
int32_t Common_util_helper_82273B60(PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad,
                                    int32_t distance)
{
    distance = StepDistance(camera, table, pad, static_cast<uint32_t>(camera->distance),
                            static_cast<uint32_t>(camera->previousDistance), distance);
    if (!camera->allowsDistanceButton || (pad && (Latest(pad).buttons & kButtonCloseUp)))
        camera->distanceButtonDown = 0;
    else
        camera->distanceButtonDown = TestControl(camera, table, pad, table->control, table->trigger);
    return distance;
}

// 0x822BE750. The distance the near one steps to, itself when none does.
int32_t Common_util_helper_822BE750(const PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad,
                                    uint32_t previous)
{
    return StepDistance(camera, table, pad, kNearDistance, previous, kNearDistance);
}

// 0x82273838. A step plays the cue of its kind and becomes the user's setting.
int32_t Common_util_82273838(PlayerCamera* camera, const CameraDistanceControls* table, WorldPad* pad)
{
    const bool nearRefused = !camera->hasHeldView || (camera->frameFlags & kFlagKeepNear);
    int32_t distance = camera->requestedDistance;
    if ((distance == kNearDistance && nearRefused) || static_cast<uint32_t>(distance) < 2 ||
        camera->userDistance == kNearDistance)
    {
        const uint32_t setting = camera->userDistance;
        distance = static_cast<int32_t>(setting);
        if (setting < 2 || (setting == kNearDistance && nearRefused))
            distance = camera->controlKind == 3 ? 16 : 32;
    }

    const int32_t old = camera->distance;
    int32_t chosen = distance;
    int32_t next = distance;
    bool stepped = false;
    if (table && pad)
        next = Common_util_helper_82273B60(camera, table, pad, distance);
    else
        camera->distanceButtonDown = 0;
    if ((distance != camera->requestedDistance || next == kNearDistance) && next != distance)
    {
        if (static_cast<uint32_t>(next) != camera->userDistance && next >= 2)
            camera->userDistance = static_cast<uint32_t>(next);
        if (!camera->forcedDistance || next == kNearDistance || distance == kNearDistance)
        {
            stepped = true;
            chosen = next;
        }
    }
    if (chosen == old)
        return 0;

    bool jumped = old == kNearDistance;
    if (chosen == kNearDistance)
    {
        if (nearRefused)
        {
            if (table && pad)
                chosen = Common_util_helper_822BE750(camera, table, pad, kNearDistance);
            if (chosen == old || chosen == kNearDistance)
                return 0;
        }
        else
        {
            jumped = true;
        }
    }
    if (jumped)
    {
        for (float& angle : camera->modeView.extraAngles)
            angle = 0.0f;
        camera->viewJumped = 1;
        camera->modeJumped = 1;
    }

    if (stepped)
    {
        const int32_t* cue = nullptr;
        if (old == kNearDistance && chosen > kNearDistance)
            cue = &camera->leaveNearCue;
        else if (chosen == kNearDistance && old > kNearDistance)
            cue = &camera->enterNearCue;
        else if (chosen > old && old > kNearDistance)
            cue = &camera->furtherCue;
        else if (chosen < old && chosen > kNearDistance)
            cue = &camera->closerCue;
        cameraModeGame_util_822BE6D8(camera, reinterpret_cast<const uint32_t*>(cue));
        if (chosen != kNearDistance)
        {
            int32_t setting = chosen == 32 ? 2 : 1;
            if (chosen == 4 || chosen == 16)
                setting = 3;
            if (pad && pad->kind == kPadKindUser && (camera->targetIsNotBrawler || camera->targetIsBrawler))
                pad->getProfile(pad)->counters[kCameraDistanceCounter] = setting;
        }
    }

    if (!camera->changeWasRequested)
        camera->previousDistance = camera->distance;
    camera->distance = chosen;
    camera->distanceChanged = 1;
    camera->changeWasRequested = chosen == camera->requestedDistance;
    return 1;
}

// 0x82273EC0. Without a distance in use, the one before counts.
int32_t Common_util_82273EC0(const PlayerCamera* camera, int32_t nearFirst)
{
    for (const int32_t distance : {camera->distance, camera->previousDistance})
    {
        switch (distance)
        {
        case 4:
            return nearFirst ? 1 : 2;
        case 8:
            return nearFirst ? 2 : 0;
        case 16:
            return nearFirst ? 1 : 2;
        case 32:
            return nearFirst ? 0 : 1;
        default:
            break;
        }
    }
    return nearFirst ? 2 : 0;
}

// 0x822BE2D0. With ease the angles follow the stick, else it turns them; the camera then looks 3 ahead.
void Common_util_822BE2D0(PlayerCamera* camera, float* yaw, float* pitch, int32_t ease, WorldPad* pad, float dt,
                          float maxYaw, float maxPitch, float speed)
{
    const float allowed = camera->frameFlags & kFlagNoLook ? 0.0f : 1.0f;
    maxYaw *= kDegreesToRadians * allowed;
    maxPitch *= kDegreesToRadians * allowed;
    speed *= kDegreesToRadians;
    float x = 0.0f;
    float y = 0.0f;
    if (pad)
    {
        x = Math_Sin_8221C130(Latest(pad).rightX * kHalfPi);
        y = Math_Sin_8221C130(-Pad_GetCameraStickY(pad) * kHalfPi);
    }
    if (ease)
    {
        const auto follow = [](float angle, float target)
        {
            return WrapPi(WrapTwoPi(WrapPi(target - angle) * 0.1f + angle));
        };
        *pitch = follow(*pitch, -(Squared(y) * maxPitch));
        *yaw = follow(*yaw, -(Squared(x) * maxYaw));
    }
    else
    {
        *pitch -= Squared(y) * speed * dt;
        *yaw -= Squared(x) * speed * dt;
        *pitch = Angle_ClampToArc(*pitch, -maxPitch, maxPitch);
        *yaw = maxYaw <= 0.0f ? WrapPi(*yaw) : Angle_ClampToArc(*yaw, -maxYaw, maxYaw);
    }
    float angles[3];
    PlayerCamera_GetEuler(camera, angles);
    const Vec4 ahead =
        Vector3_RotateByEuler(angles, Vec4{kVecNegUnitZ.x, kVecNegUnitZ.y, kVecNegUnitZ.z, kVecNegUnitZ.w});
    camera->modeView.lookAt = Add(camera->modeView.position, Scale(ahead, 3.0f));
}

// 0x822BEF80. With pointOnly only the point itself is tested, and reach is the whole distance.
bool cameraModeGame_shared(PlayerCameraProbe* probe, float distance, float yaw, float pitch, int32_t pointOnly,
                           float* reach, const Vec4& from)
{
    const Vec4 to = cameraModeGame_util_8221EEB8(from, pitch, yaw, distance);
    if (pointOnly)
    {
        if (reach)
            *reach = distance;
        return cameraModeGame_util_822BEE50(probe, to);
    }
    Vec4 hit = to;
    const int32_t blocked = cameraModeGame_util_822BE988(probe, &to, 0, &hit, nullptr, 0, probe->radius, from);
    if (reach)
        *reach = Length3(Sub(from, hit));
    return blocked != 0;
}

// 0x822BF078. A way blocked past minimum counts as clear, and so does a point nothing touches.
int32_t cameraModeGame_Slot6_helper_822BF078(PlayerCameraProbe* probe, float distance, float yaw, float pitch,
                                             float minimum, float* reach, const Vec4& from)
{
    const Vec4 to = cameraModeGame_util_8221EEB8(from, pitch, yaw, distance);
    if (cameraModeGame_util_822BEE50(probe, to))
    {
        Vec4 hit = to;
        if (cameraModeGame_util_822BE988(probe, &to, 0, &hit, nullptr, 0, probe->radius, from))
        {
            if (!reach)
                return 1;
            *reach = Length3(Sub(from, hit));
            if (!(*reach > minimum))
                return 1;
        }
    }
    else
    {
        *reach = minimum;
    }
    return 0;
}

// 0x822BF5A8. Looks for a clear yaw to either side, in even steps or ones that double every fourth.
int32_t cameraModeGame_Slot6_helper_822BF5A8(PlayerCameraProbe* probe, float distance, float yaw, float pitch,
                                             float minimum, float* outYaw, int32_t evenSteps, const Vec4& from)
{
    if (!probe->isEnabled)
        return 0;
    float offset = 0.0f;
    for (int32_t step = 0;;)
    {
        float reach = distance;
        if (!cameraModeGame_Slot6_helper_822BF078(probe, distance, yaw - offset, pitch, minimum, &reach, from) &&
            reach >= minimum)
        {
            *outYaw = WrapPi(yaw - offset);
            return 1;
        }
        if (step < 16)
        {
            reach = distance;
            if (!cameraModeGame_Slot6_helper_822BF078(probe, distance, yaw + offset, pitch, minimum, &reach, from) &&
                reach >= minimum)
            {
                *outYaw = WrapPi(yaw + offset);
                return 1;
            }
        }
        offset += evenSteps ? 0.18479957f : static_cast<float>(1 << (step / 4 + 1)) * kDegreesToRadians;
        if (++step >= 17)
            return 0;
    }
}

// 0x822BF190. The pitches either side of the asked one that are clear, from the nearest clear one; 0 when none is.
int32_t cameraModeGame_Slot6_helper_822BF190(PlayerCameraProbe* probe, float pitch, float yaw, float distance,
                                             int32_t pointOnly, float* maxPitch, float* minPitch, int32_t* atMax,
                                             int32_t* atMin, int32_t* blocked, float* bestReach, float* bestPitch,
                                             const Vec4& from)
{
    if (!probe->isEnabled)
        return 0;
    const float oldMax = *maxPitch;
    const float oldMin = *minPitch;
    *blocked = 1;
    *atMax = 0;
    *atMin = 0;
    *bestReach = 0.0f;
    *bestPitch = pitch;
    float reach = 0.0f;
    const auto test = [&](float at)
    {
        return cameraModeGame_shared(probe, distance, yaw, at, pointOnly, &reach, from);
    };
    const auto keepBest = [&](float at)
    {
        if (reach > *bestReach)
        {
            *bestReach = reach;
            *bestPitch = at;
        }
    };

    float base = pitch;
    if (!test(pitch))
    {
        *blocked = 0;
    }
    else
    {
        bool lowDone = false;
        bool highDone = false;
        float offset = 0.0f;
        for (int32_t i = 0; i < kPitchSteps; ++i)
        {
            if (!lowDone)
            {
                float low = pitch + offset;
                if (low < kPitchLowest)
                {
                    low = kPitchLowest;
                    lowDone = true;
                }
                const bool hit = test(low);
                keepBest(low);
                if (!hit)
                {
                    base = low;
                    *blocked = 0;
                    break;
                }
            }
            if (!highDone)
            {
                float high = pitch - offset;
                if (high > kPitchHighest)
                {
                    high = kPitchHighest;
                    highDone = true;
                }
                const bool hit = test(high);
                keepBest(high);
                if (!hit)
                {
                    base = high;
                    *blocked = 0;
                    break;
                }
            }
            offset -= kPitchStep;
        }
    }
    if (*blocked)
        return 0;

    *maxPitch = base;
    float step = kPitchStep;
    for (int32_t i = 0; i < kPitchSteps && !*atMax; ++i, step += kPitchStep)
    {
        float at = base + step;
        if (at > kPitchHighest || (at > base + kPitchSpan && at > pitch + kPitchSpan))
        {
            at = Min(at, kPitchHighest);
            *atMax = 1;
        }
        bool hit = test(at);
        keepBest(at);
        if (!hit)
        {
            *maxPitch = at;
            continue;
        }
        if (oldMax > *maxPitch && oldMax < at)
        {
            hit = test(oldMax);
            keepBest(at);
            if (!hit)
                *maxPitch = oldMax;
        }
        break;
    }

    *minPitch = base;
    step = kPitchStep;
    for (int32_t i = 0; i < kPitchSteps && !*atMin; ++i, step += kPitchStep)
    {
        float at = base - step;
        if (at < kPitchLowest || (at < base - kPitchSpan && at < pitch - kPitchSpan))
        {
            at = Max(at, kPitchLowest);
            *atMin = 1;
        }
        bool hit = test(at);
        keepBest(at);
        if (!hit)
        {
            *minPitch = at;
            continue;
        }
        if (oldMin < *minPitch && oldMin > at)
        {
            hit = test(oldMin);
            keepBest(at);
            if (!hit)
                *minPitch = oldMin;
        }
        break;
    }
    if (*minPitch > *maxPitch)
        *minPitch = *maxPitch;
    return 1;
}

// 0x8225FDF8. How high the camera may go over the position: under what's above it when that can be passed, else what
// is below it.
int32_t cameraModeGame_Slot6_helper_8225FDF8(PlayerCameraProbe* probe, const Vec4* position, float height, float* out)
{
    constexpr float kRadius = 0.1f;
    if (!probe->world || !probe->isEnabled)
        return 0;
    Vec4 hit{};
    int32_t front = 0;
    Vec4 to = *position;
    to.y += height;
    if (cameraModeGame_util_822BE988(probe, &to, 0, &hit, &front, 0, kRadius, *position))
    {
        if (!front)
        {
            *out = hit.y;
            return 1;
        }
        Vec4 start = hit;
        if (cameraModeGame_util_822BE988(probe, &probe->targetPosition, 0, &hit, nullptr, 0, kRadius, start))
        {
            start.y += 0.5f;
            to = start;
            to.y += height;
            front = 0;
            if (cameraModeGame_util_822BE988(probe, &to, 0, &hit, &front, 1, kRadius, start) &&
                (!front || !cameraModeGame_util_822BE988(probe, &to, 0, nullptr, nullptr, 0, 0.0f, start)))
            {
                Vec4 above = hit;
                above.y += 2.5f;
                Vec4 reached{};
                if (!cameraModeGame_util_822BE988(probe, &probe->targetPosition, 0, &reached, nullptr, 0, kRadius, above) ||
                    Length3(Sub(reached, probe->targetPosition)) < 2.0f)
                {
                    *out = hit.y;
                    return 1;
                }
            }
        }
    }
    const float lowest = position->y - height;
    const Vec4 below{position->x, lowest, position->z, 0.0f};
    if (const int32_t found = cameraModeGame_util_822BE988(probe, &below, 1, &hit, nullptr, 0, kRadius, *position))
    {
        *out = hit.y;
        return found;
    }
    front = 0;
    const int32_t blocked =
        cameraModeGame_util_822BE988(probe, &probe->castTarget, 0, nullptr, &front, 0, kRadius, *position);
    *out = blocked && !front ? position->y : lowest;
    return 0;
}

// 0x822CEB68. The velocity closes 20 at 100 a second, more for a fast entity.
void cameraModeSpecialised_util_822CEB68(const PlayerCameraView* previous, PlayerCameraView* view,
                                         const GameWorld* world, const Entity* entity, float dt, int32_t snap)
{
    const Vec4 gap = Sub(view->position, previous->position);
    const float speed = Math_Remap(Length3(gap), 0.0f, 20.0f, 0.0f, SpeedScale(entity) * 100.0f);
    const Vec4 wanted = Scale(Vec3_Normalize(gap), speed);
    Vec4 velocity = previous->velocity;
    Common_util_82239818(&velocity, &wanted, kFollowRate, kFollowMaxAcceleration, world);
    view->velocity = velocity;
    view->position = Add(previous->position, Scale(snap ? wanted : velocity, dt));
}

// 0x822CED10. The Xbox also eases a copy of the look point's velocity and drops it.
void cameraModeString_Slot6_helper_822CED10(const PlayerCameraView* previous, PlayerCameraView* view, Vec4* offset,
                                            const GameWorld* world, const Entity* entity, float dt)
{
    const float scale = SpeedScale(entity);
    const float step = Min(dt * 12.0f, Length3(*offset));
    *offset = Sub(*offset, Scale(Vec3_Normalize(*offset), step));
    const Vec4 gap = Sub(Add(view->lookAt, *offset), previous->lookAt);
    const float speed = Math_Remap(Length3(gap), 0.0f, scale * 20.0f, 0.0f, scale * 100.0f);
    const Vec4 wanted = Scale(Vec3_Normalize(gap), speed);
    Vec4 velocity = previous->lookAtVelocity;
    Common_util_82239818(&velocity, &wanted, kFollowRate, kFollowMaxAcceleration, world);
    view->lookAtVelocity = wanted;
}

// 0x822CEF20. The Xbox turns the position and the rotation by dt times 0 more, which is left out.
void cameraModeSpecialised_util_822CEF20(const PlayerCameraView* previous, PlayerCameraView* view, float dt)
{
    const float share = Frame_ShareOver(0.3f, dt);
    float pitch = 0.0f;
    float yaw = 0.0f;
    Vector3_ToPitchYaw(&pitch, &yaw, Sub(view->lookAt, view->position));
    float old[3];
    QuaternionToAngles(previous->rotation, old);
    const float yawGap = WrapPi(yaw + kPi - old[1]);
    const float pitchGap = WrapPi(-pitch - old[0]);
    view->yawChange = (yawGap * 3.0f + view->yawChange - previous->yawChange) * share + previous->yawChange;
    view->pitchChange = (pitchGap * 5.0f + view->pitchChange - previous->pitchChange) * share + previous->pitchChange;
    view->rotation = RotationFrom(WrapTwoPi(pitchGap * share + old[0]), WrapTwoPi(yawGap * share + old[1]), 0.0f);
}

// 0x822CEAB8
void cameraModeString_Slot6_helper_822CEAB8(const PlayerCameraView* previous, PlayerCameraView* view, Vec4* offset,
                                            const GameWorld* world, const Entity* entity, float dt,
                                            int32_t snap, int32_t followLook)
{
    cameraModeSpecialised_util_822CEB68(previous, view, world, entity, dt, snap);
    if (followLook)
    {
        cameraModeString_Slot6_helper_822CED10(previous, view, offset, world, entity, dt);
        view->lookAt = Add(previous->lookAt, Scale(view->lookAtVelocity, dt));
        cameraModeString_util(&view->position, &view->lookAt, &view->rotation);
    }
    else
    {
        cameraModeSpecialised_util_822CEF20(previous, view, dt);
    }
}
