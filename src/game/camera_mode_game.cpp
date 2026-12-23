#include <cmath>
#include <initializer_list>
#include <new>

#include "game/actor_parts.h"
#include "game/camera.h"
#include "game/camera_modes.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/player_camera.h"
#include "game/scene_control.h"
#include "game/water_query.h"
#include "game/worlds.h"
#include "libraries/havok.h"

using namespace camera_modes;

namespace
{
constexpr int32_t kBrawlObjectType = 385;      // as player_camera names it
constexpr int32_t kCameraModeReplay = 20;      // likewise
constexpr float kDone = 0.99f;                 // flt_821071A0, a blend taken as over
constexpr float kHalfPi = 1.5707964f;          // flt_82109808
constexpr float kStickMoved = 0.1f;            // flt_820FF3BC
constexpr float kMoving = 1.5f;                // flt_821080B4, a speed
constexpr uint32_t kSampleCount = 12;          // rows of three
constexpr Vec4 kUnitX{1.0f, 0.0f, 0.0f, 0.0f};     // v73
constexpr Vec4 kNegUnitZ{0.0f, 0.0f, -1.0f, 0.0f}; // v68
constexpr CameraModeValue kDefaultValue = {0.0f, 0.0f, 0.01f, 0.01f, 0.0f, 0.0f, 0.0f, -1000000.0f, 1000000.0f, 0};

// Where the mode stands, 80 bytes on the Xbox.
struct CameraModeGamePose
{
    Vec4 velocity;       // 0x00, the velocity of lookAt
    Vec4 wantedVelocity; // 0x10, the one it goes for
    Vec4 lookAt;         // 0x20, the point it looks from the camera to
    float pitch;         // 0x30, the pitch, yaw and distance the camera stands at from there
    float yaw;           // 0x34
    float distance;      // 0x38
    float viewPitch;     // 0x3C, the pitch and yaw of its view
    float viewYaw;       // 0x40
};

// The part of the params the mode copies, 212 bytes.
struct CameraModeGameSettings
{
    int32_t distanceIds[3];  // 0x00, the id of each distance
    uint8_t keepsBoxInView;  // 0x0C, set to keep the camera's framed box in view
    uint8_t allowsFrontView; // 0x0D, set to let the button look from the front
    uint8_t allowsFreeView;  // 0x0E, set to let the button free the view
    uint8_t unk0F;
    float lookHeightShare; // 0x10, how far up the target's half height it looks
    int32_t looksAtBody;   // 0x14, set to look at the target's body
    uint8_t followMode;    // 0x18, 0 to follow with maxSpeed to maxAcceleration, 1 to keep to the target
    uint8_t unk19[3];
    float maxSpeed;           // 0x1C, the most speed
    float fullSpeedDistance;  // 0x20, the distance it's reached at
    float followRate;         // 0x24
    float maxAcceleration;    // 0x28
    float verticalDamping;    // 0x2C, how little it follows the target upwards
    float turnRate;           // 0x30
    float wideGapTurnShare;   // 0x34, the yaw's share at a gap of wideGap
    float wideGap;            // 0x38
    float followYawRate;      // 0x3C, the yaw's rate towards movePitchSpeedLow
    float viewYawRate;        // 0x40, the view's yaw's rate
    float viewYawTargetRate;  // 0x44
    float stickYawSpeed;      // 0x48, the stick's yaw a second
    float maxTurnRate;        // 0x4C
    float faceTargetRate;     // 0x50
    float turnSpeedLow;       // 0x54, between these speeds the yaw's share goes from turnShareLow to turnShareHigh
    float turnSpeedHigh;      // 0x58
    float turnShareLow;       // 0x5C
    float turnShareHigh;      // 0x60
    float minBehindGap;       // 0x64
    uint8_t followsEitherEnd; // 0x68, set to take either end of the target's yaw
    uint8_t alwaysFollowsYaw; // 0x69, set to always follow movePitchSpeedLow
    uint8_t unk6A;
    uint8_t turnsToStickAngle; // 0x6B, set to turn by the angle the stick points at
    float movePitchSpeedLow;   // 0x6C, likewise for the share of the target's pitch
    float movePitchSpeedHigh;  // 0x70
    float movePitchShareLow;   // 0x74
    float movePitchShareHigh;  // 0x78
    float pitchShareSpeedLow;  // 0x7C, for how much of the pitch it takes
    float pitchShareSpeedHigh; // 0x80
    float pitchShareLow;       // 0x84
    float pitchShareHigh;      // 0x88
    float pitchRateSpeedLow;   // 0x8C, and for the pitch's rate
    float pitchRateSpeedHigh;  // 0x90
    float pitchRateLow;        // 0x94
    float pitchRateHigh;       // 0x98
    float targetPitchShare;    // 0x9C
    float pitchHoldRate;       // 0xA0
    float upPitchShare;        // 0xA4, how much of a pitch upwards it takes
    float minViewPitchRate;    // 0xA8, the view's pitch's least rate
    float groundSlopeShare;    // 0xAC, how much of the ground's slope it takes; 0 samples none
    int32_t addsStickPitch;    // 0xB0, set to add the stick's y
    float heldViewAhead;       // 0xB4
    float oncomingViewShare;   // 0xB8
    float oncomingPitch;       // 0xBC
    float unkC0;
    float oncomingDistance; // 0xC4, how much further back values[10] puts it
    float turnDuration;     // 0xC8, how long the turn to turnYaw takes
    int32_t startsTurn;     // 0xCC, set to start that turn
    float turnYaw;          // 0xD0
};
static_assert(sizeof(CameraModeGameSettings) == 0xD4);

// A cameraModeGame's params, 368 bytes.
struct CameraModeGameParams : CameraObjParams
{
    CameraModeGameSettings settings; // 0x9C
};
static_assert(sizeof(CameraModeGameParams) == 0x170);

// The target in a frame, 224 bytes on the Xbox.
struct CameraModeGameTarget
{
    Vec4 lookAt;           // 0x00, the point to look at
    Vec4 velocity;         // 0x10, its velocity
    float angles[3];       // 0x20, its angles, the pitch's sign flipped and the yaw half a turn on
    Vec4 turnRate;         // 0x30, its turn rate
    Vec4 unraisedLookAt;   // 0x40, lookAt before lookAtRise raised it
    Vec4 middle;           // 0x50, its position, half its height up
    float lookAtRise;      // 0x60, how far lookAt is raised
    float radius;          // 0x64, its radius
    float height;          // 0x68, its height
    float followYaw;       // 0x6C, the yaw the camera follows
    float moveAngles[3];   // 0x70, the angles it moves along
    float speed;           // 0x7C, its speed
    float horizontalSpeed; // 0x80, and across x and z
    Vec4 aheadPoint;       // 0x90, a point ahead of the held view
    float minDistance;     // 0xA0, the least distance to it
    Vec4 framedPoint;      // 0xB0, lookAt, or the middle of the box to keep in view
    Vec4 groundEdge;       // 0xC0, the ground at its edge towards the camera
    float overWaterPitch;  // 0xD4, the pitch that keeps the camera over water
    Entity* entity;        // 0xD8
};

// A sample of the ground ahead, 48 bytes on the Xbox.
struct CameraModeGameSample
{
    int32_t hasGround; // 0x00, whether there's ground
    float height;      // 0x04, its height
    float pitch;       // 0x08, its pitch from the point looked at
    Vec4 position;     // 0x10, where it's taken from
    float depth;       // 0x20, how far down it goes
};

// What limits the pitch, 784 bytes on the Xbox.
struct CameraModeGameLimits
{
    CameraModeValue maxPitch;  // 0x00, the most pitch
    CameraModeValue minPitch;  // 0x28, the least
    int32_t lookAtBlocked;     // 0x50, set while something is at the point looked at
    int32_t allPitchesBlocked; // 0x54, set while no pitch is clear
    float bestReach;           // 0x58, the furthest reach then, and its pitch
    float bestPitch;           // 0x5C
    CameraModeGameSample samples[kSampleCount]; // 0x70
    uint32_t nextSample;        // 0x2B0, the sample taken next
    CameraModeValue slopePitch; // 0x2B4, the slope's pitch
    int32_t hasAllSamples;      // 0x2DC, set once every sample was taken
    float lastLookHeight;       // 0x2E0, the height looked at last time
    float lastSampleHeight;     // 0x2E4, the height of the samples before
    float rowSpacing;           // 0x2E8, how far apart the rows are
    Vec4 samplesMiddle;         // 0x2F0, the samples' middle
    int32_t atMaxPitch;         // 0x300, set when maxPitch is the furthest tried
    int32_t atMinPitch;         // 0x304, and when minPitch is
};

// What happened this frame.
struct CameraModeGameFlags
{
    int32_t distanceChanged;  // 0x00, the distance changed
    int32_t modeChanged;      // 0x04, the camera's mode did
    int32_t targetChanged;    // 0x08, the target did
    int32_t frontViewChanged; // 0x0C, the view from the front was turned on or off
    int32_t frontViewEnded;   // 0x10, it was turned off
    int32_t wasReset;         // 0x14, set for the frame after a reset
    int32_t wasHeld;          // 0x18, the view was held last frame
    int32_t isResetting;      // 0x1C, set from a reset to the frame's end
    int32_t looksBehind;      // 0x20, frameFlags's 0x200
    int32_t keepsFollowYaw;   // 0x24, and its 0x800
};

// The rest of what the mode keeps between frames, 136 bytes.
struct CameraModeGameMisc
{
    float boxViewShare;         // 0x00, how far the view has gone to the camera's framed box
    int32_t blendsFromStandIn;  // 0x04, set until the blend from a stand-in target is over
    int32_t isObstructed;       // 0x08, set while something is in the way
    float targetHeightAtHold;   // 0x0C, the target's height when holdsHeight was set
    int32_t holdsHeight;        // 0x10
    float lastStickX;           // 0x14, the stick last frame
    float lastStickY;           // 0x18
    float stickYaw;             // 0x1C, the yaw the stick added
    float viewYawTarget;        // 0x20
    int32_t snapsViewYawTarget; // 0x24
    int32_t unk28;
    float stickAngleLeft;      // 0x2C, the turn left to the angle the stick points at
    float tracksStickAngle;    // 0x30, 0 to start stickAngleLeft over
    float turnRate;            // 0x34
    float uprightTime;         // 0x38, how long the target has gone straight up or down
    float standInPitch;        // 0x3C, a pitch to stand at in place of the distance's
    float limitedYaw;          // 0x40, the yaw while the most pitch was under the wanted one
    float timeSinceShortened;  // 0x44, how long since the distance was shortened for a blocked view
    int32_t hadForcedDistance; // 0x48, camera's forcedDistance was set
    float turnTimeLeft;        // 0x4C, what's left of the turn to turnYaw
    float turnDuration;        // 0x50, and how long it takes
    float turnStartYaw;        // 0x54, the yaw it starts from
    int32_t isFreeView;        // 0x58, set while the stick has the view freed
    int32_t isFrontView;       // 0x5C, set while it's from the front
    int32_t buttonWasDown;     // 0x60, the button last frame
    float freeYaw;             // 0x64, the freed view's yaw from the target's
    float freePitch;           // 0x68, and its pitch
    int32_t pressIsHandled;    // 0x6C, set while the press that changed isFreeView lasts
    float timeSinceFreeChange; // 0x70, how long since
    int32_t unk74;
    float shortestHoldTime; // 0x78, how long the distance stays at its shortest
    float stickXAtShortest; // 0x7C, the stick when it was made so
    float settingsBlend;    // 0x80, how far the settings have blended
    int32_t followState;    // 0x84, 1 while the target is kept to, -1 while the view goes there
};
static_assert(sizeof(CameraModeGameMisc) == 0x88);

// What the mode's steps share.
struct CameraModeGameContext
{
    CameraModeGameTarget* target;             // 0x00
    CameraModeGamePose* pose;                 // 0x04
    PlayerCameraDistance* wantedDistance;     // 0x08, the distance to go to
    PlayerCameraDistance* distance;           // 0x0C, the one in use
    CameraModeGameTarget* lastTarget;         // 0x10, the target last frame
    CameraModeGamePose* lastPose;             // 0x14, the pose last frame
    PlayerCameraDistance* previousDistance;   // 0x18, the distance before
    PlayerCameraDistance* blendFromDistance;  // 0x1C, the one blended from
    CameraModeGameSettings* settings;         // 0x20, the settings in use
    CameraModeGameSettings* wantedSettings;   // 0x24, the ones asked for
    CameraModeGameSettings* previousSettings; // 0x28, and the ones before
    CameraModeGamePose* blendFromPose;        // 0x2C, the pose blended from
    CameraModeValue* values;                  // 0x30, the values
    CameraModeGameLimits* limits;             // 0x34
    CameraModeGamePose* lastPoseToo;          // 0x38, lastPose again
    CameraModeGameFlags* flags;               // 0x3C
    CameraModeGameMisc* state;                // 0x40
    float cameraRadius;                       // 0x44, the camera's radius
    PlayerCameraProbe* probe;                 // 0x48
};

// A cameraModeGame, type 23, 3472 bytes on the Xbox.
struct CameraModeGame : CameraObj
{
    CameraModeGamePose lastPose;      // 0x40, last frame
    CameraModeGamePose blendFromPose; // 0x90, blended from
    CameraModeGamePose pose;          // 0xE0, now
    CameraModeGameSettings previousSettings; // 0x130, before
    CameraModeGameSettings wantedSettings;   // 0x204, asked for
    CameraModeGameSettings settings;         // 0x2D8, blended
    CameraModeGameTarget blendFromTarget;    // 0x3B0, when the mode changed
    CameraModeGameTarget lastTarget;         // 0x490, last frame
    CameraModeGameTarget target;             // 0x570, now
    PlayerCameraDistance previousDistance;   // 0x650, before
    PlayerCameraDistance blendFromDistance;  // 0x660, blended from
    uint8_t lastDistanceIndex;               // 0x670, the distance's index last frame
    int32_t lastCameraMode;                  // 0x674, the camera's mode last frame
    int32_t wantedDistanceId;                // 0x678, wantedDistance's id
    PlayerCameraDistance wantedDistance;     // 0x67C, to go to
    PlayerCameraDistance distance;           // 0x68C, in use
    uint8_t distanceIndex;                   // 0x69C, the distance's index
    int32_t cameraMode;                      // 0x6A0, the camera's mode
    CameraModeGameLimits limits;             // 0x6B0
    CameraModeValue values[18];              // 0x9C0
    CameraModeGameContext context;           // 0xC90
    CameraModeGameFlags flags;               // 0xCDC
    CameraModeGameMisc state;                // 0xD04
};

void SetTarget(CameraModeValue& value, float target)
{
    cameraModeGame_SetAngle(&value, target);
}

void SetNow(CameraModeValue& value, float now, int32_t setTarget)
{
    cameraModeGame_shared_822BDDA8(&value, now, setTarget);
}

float Step(CameraModeValue& value, float dt)
{
    return cameraModeGame_shared_8223DD20(&value, dt);
}

float EaseAngle(float from, float to, float rate, float time)
{
    return cameraModeGame_shared_821DF5B8(from, to, rate, time);
}

// Where the camera stands.
Vec4 CameraPosition(const CameraModeGamePose& pose)
{
    return cameraModeGame_util_8221EEB8(pose.lookAt, pose.pitch, pose.yaw, pose.distance);
}

// The Xbox's id not found reads address 0, so null here.
const PlayerCameraDistance* FindDistance(const PlayerCamera* camera, int32_t id)
{
    const auto* const entries = static_cast<const PlayerCameraDistance*>(camera->distanceTable);
    for (int32_t i = 0; i < camera->distanceCount; ++i)
    {
        if (entries[i].id == id)
            return &entries[i];
    }
    return nullptr;
}

// 0x822C2958. The Xbox gives its own 3472 bytes.
void cameraModeGame_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(CameraModeGame);
    sizes->paramsSize = sizeof(CameraModeGameParams);
}

// 0x822C37D8. Starts the mode over from the target.
void cameraModeGame_shared_822C37D8(PlayerCamera* camera, CameraModeGame* self)
{
    CameraModeValue* const values = self->values;
    CameraModeGameLimits& limits = self->limits;
    CameraModeGamePose& pose = self->pose;
    self->flags.isResetting = 1;
    self->state.settingsBlend = 1.0f;

    values[0] = kDefaultValue;
    SetNow(values[0], 1.0f, 1);
    values[1] = kDefaultValue;
    SetNow(values[1], 1.0f, 1);
    cameraModeGame_shared_helper(&values[1], 0.02f);
    values[2] = kDefaultValue;
    SetNow(values[2], 1.0f, 1);
    values[3] = kDefaultValue;
    values[4] = kDefaultValue;
    values[4].isAngle = 1;
    SetNow(values[4], self->wantedDistance.pitch, 1);
    values[6] = kDefaultValue;
    values[6].isAngle = 1;
    values[6].minimum = -1.0f;
    values[6].maximum = 1.0f;
    SetNow(values[6], self->wantedDistance.pitch, 1);
    values[5] = kDefaultValue;
    values[5].fallRate = 0.005f;
    values[5].riseRate = 1.0f;
    values[5].minimum = 0.0f;
    values[5].maximum = 1.0f;
    values[9] = kDefaultValue;
    values[11] = kDefaultValue;
    SetNow(values[11], self->wantedSettings.minViewPitchRate, 1);
    values[11].fallRate = 1.0f;
    values[12] = kDefaultValue;
    SetNow(values[12], self->wantedSettings.followYawRate, 1);
    values[12].fallRate = 0.01f;
    values[12].riseRate = 1.0f;
    values[8] = kDefaultValue;
    cameraModeGame_shared_helper(&values[8], 0.002f);
    values[7] = kDefaultValue;
    values[7].fallRate = 1.0f;
    values[13] = kDefaultValue;
    cameraModeGame_shared_helper(&values[13], 1.0f);
    values[13].fallRate = 0.1f;
    values[15] = kDefaultValue;
    cameraModeGame_shared_helper(&values[15], 0.015f);
    values[14] = kDefaultValue;
    values[10] = kDefaultValue;
    values[10].minimum = 0.0f;
    values[10].maximum = 1.0f;
    cameraModeGame_shared_helper(&values[10], 0.002f);
    limits.maxPitch = kDefaultValue;
    limits.maxPitch.riseRate = 0.03f;
    SetNow(limits.maxPitch, kHalfPi, 1);
    limits.maxPitch.isAngle = 1;
    limits.minPitch = kDefaultValue;
    SetNow(limits.minPitch, -kHalfPi, 1);
    limits.minPitch.isAngle = 1;
    values[16] = kDefaultValue;
    values[17] = kDefaultValue;
    values[17].fallRate = 0.01f;
    values[17].riseRate = 0.002f;
    limits.slopePitch = kDefaultValue;
    limits.slopePitch.isAngle = 1;
    limits.nextSample = 0;
    limits.hasAllSamples = 0;

    pose = CameraModeGamePose{};
    const Entity* const target = camera->target;
    pose.lookAt = TransformPoint(Add(Scale(Sub(target->localBoxMax, target->localBoxMin), 0.5f), target->localBoxMin), target->transform);
    if (camera->isBlending)
    {
        float yaw;
        Vector3_ToYaw(&yaw, Sub(camera->camera.position, camera->camera.lookAt));
        pose.yaw = yaw;
        pose.viewYaw = yaw;
    }
    self->distanceIndex = static_cast<uint8_t>(Common_util_82273EC0(camera, 0));
    int32_t id = (camera->viewJumped ? self->wantedSettings : self->settings).distanceIds[self->distanceIndex];
    if (camera->forcedDistance)
        id = camera->forcedDistance;
    if (const PlayerCameraDistance* const distance = FindDistance(camera, id))
    {
        pose.pitch = distance->pitch;
        pose.viewPitch = distance->viewPitch;
    }
    self->lastPose = pose;
    self->flags.wasReset = 1;
    self->state = CameraModeGameMisc{};
    self->state.turnStartYaw = pose.yaw;
}

// 0x822C29C8. Takes the params' settings, to blend to from the ones in use.
int32_t cameraModeGame_Slot5(PlayerCamera*, Object* object, const CameraObjParams* params)
{
    auto* const self = static_cast<CameraModeGame*>(object);
    CameraModeGameSettings& asked = self->wantedSettings;
    CameraModeGameMisc& misc = self->state;
    self->previousSettings = self->settings;
    asked = static_cast<const CameraModeGameParams*>(params)->settings;
    misc.settingsBlend = 0.0f;
    if (self->target.lookAt.y - self->pose.lookAt.y > 2.0f)
        asked.verticalDamping = 0.0f;
    misc.standInPitch = 0.0f;
    asked.verticalDamping = Math_Remap(self->pose.velocity.y, 8.0f, 10.0f, asked.verticalDamping, 0.0f);
    if (asked.verticalDamping > 0.0f && misc.holdsHeight == 0)
    {
        misc.targetHeightAtHold = self->target.lookAt.y;
        SetNow(self->values[17], 1.0f - asked.verticalDamping, 1);
    }
    misc.holdsHeight = static_cast<int32_t>(asked.verticalDamping);
    if (asked.startsTurn || asked.turnDuration > misc.turnTimeLeft)
    {
        misc.turnDuration = asked.turnDuration;
        misc.turnTimeLeft = asked.turnDuration;
    }
    SetTarget(self->values[11], asked.minViewPitchRate);
    SetTarget(self->values[12], asked.followYawRate);
    return 1;
}

// 0x822C2970
int32_t cameraModeGame_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<CameraModeGame*>(object);
    const auto* const own = static_cast<const CameraModeGameParams*>(params);
    self->settings = own->settings;
    self->wantedDistanceId = 21;
    cameraModeGame_Slot5(self->camera, self, own);
    cameraModeGame_shared_822C37D8(self->camera, self);
    return 1;
}

// 0x822C3630. The button's two uses: to free the view with the stick, and to look from the front.
void cameraModeGame_Slot6_helper(PlayerCamera* camera, CameraModeGame* self, float stickX, float stickY, float dt)
{
    CameraModeGameMisc& misc = self->state;
    if (camera->mode == kCameraModeReplay)
    {
        misc.isFreeView = 1;
        misc.timeSinceFreeChange = 10.0f;
        return;
    }
    const int32_t held = camera->distanceButtonDown;
    const int32_t was = misc.isFrontView;
    misc.timeSinceFreeChange += dt;
    misc.pressIsHandled &= held;
    const auto pressed = [&](int32_t freed, const int32_t& cue)
    {
        misc.isFreeView = freed;
        misc.pressIsHandled = 1;
        misc.timeSinceFreeChange = 0.0f;
        cameraModeGame_util_822BE6D8(camera, reinterpret_cast<const uint32_t*>(&cue));
    };
    if (misc.isFreeView)
    {
        if (held && !misc.buttonWasDown)
            pressed(0, camera->endFreeViewCue);
    }
    else if (!held)
    {
        misc.isFrontView = 0;
    }
    else if (!self->wantedSettings.allowsFreeView || was || (std::fabs(stickX) <= 0.2f && std::fabs(stickY) <= 0.2f))
    {
        if (self->wantedSettings.allowsFrontView && !misc.pressIsHandled)
            misc.isFrontView = 1;
    }
    else
    {
        pressed(1, camera->freeViewCue);
    }
    if (!self->wantedSettings.allowsFreeView)
        misc.isFreeView = 0;
    const int32_t now = misc.isFrontView;
    misc.buttonWasDown = held;
    self->flags.frontViewEnded = !now && was;
    self->flags.frontViewChanged = now != was && !(camera->frameFlags & kFlagHoldView) && camera->distance != kNearDistance;
    misc.isFrontView = now && self->settings.allowsFrontView;
}

// 0x822C3FE0. The distance of an id, for the screen and the target's size.
void cameraModeGame_Slot6_helper_822C3FE0(const PlayerCamera* camera, const CameraModeGame* self, int32_t id,
                                          PlayerCameraDistance* out)
{
    const auto* const asset = static_cast<const PlayerCameraSettings*>(camera->settings);
    const PlayerCameraDistance* const distance = FindDistance(camera, id);
    if (!distance)
        return;
    *out = *distance;
    if (CameraSystem_IsSplitScreen())
        out->distance *= asset->splitScreenScale;
    out->distance *= Math_Remap(Max(self->target.minDistance, 1.0f), asset->smallTargetSize, asset->largeTargetSize, asset->smallTargetScale, asset->largeTargetScale);
}

// 0x822C40A8. The settings blended, and the distances and what to blend from after a change.
void cameraModeGame_Slot6_helper_822C40A8(const PlayerCamera* camera, CameraModeGame* self, float dt)
{
    CameraModeGameSettings& blended = self->settings;
    CameraModeGameMisc& misc = self->state;
    CameraModeGameFlags& flags = self->flags;
    blended = self->wantedSettings;
    blended.minViewPitchRate = Step(self->values[11], dt);
    blended.followYawRate = Step(self->values[12], dt);
    if (self->wantedSettings.turnRate > self->previousSettings.turnRate)
        blended.turnRate = (self->wantedSettings.turnRate - self->previousSettings.turnRate) * misc.settingsBlend + self->previousSettings.turnRate;

    const auto smaller = [](uint8_t index) -> uint8_t { return index < 2 ? index : 2; };
    if (self->lastCameraMode != self->cameraMode)
    {
        cameraModeGame_Slot6_helper_822C3FE0(camera, self, self->previousSettings.distanceIds[self->lastDistanceIndex], &self->previousDistance);
        self->blendFromDistance = self->distance;
        self->blendFromPose = self->pose;
        self->blendFromTarget = self->target;
    }
    else if (self->lastDistanceIndex != self->distanceIndex)
    {
        self->lastDistanceIndex = smaller(self->lastDistanceIndex);
        cameraModeGame_Slot6_helper_822C3FE0(camera, self, self->wantedSettings.distanceIds[self->lastDistanceIndex], &self->previousDistance);
        self->blendFromDistance = self->distance;
        self->blendFromPose = self->pose;
    }
    if (flags.targetChanged)
    {
        self->blendFromDistance = self->distance;
        self->blendFromPose = self->pose;
    }
    if (flags.wasReset)
    {
        self->distanceIndex = smaller(self->distanceIndex);
        cameraModeGame_Slot6_helper_822C3FE0(camera, self, self->wantedSettings.distanceIds[self->distanceIndex], &self->previousDistance);
        self->blendFromDistance = self->distance;
        self->blendFromPose = self->pose;
        self->blendFromTarget = self->target;
    }
    self->distanceIndex = smaller(self->distanceIndex);
    const int32_t own = self->wantedSettings.distanceIds[self->distanceIndex];
    const int32_t id = camera->forcedDistance ? camera->forcedDistance : own;
    if (id != self->wantedDistanceId)
    {
        cameraModeGame_Slot6_helper_822C3FE0(camera, self, id, &self->wantedDistance);
        self->wantedDistanceId = id;
        if (camera->forcedDistance || misc.hadForcedDistance)
        {
            cameraModeGame_Slot6_helper_822C3FE0(camera, self, own, &self->previousDistance);
            self->blendFromDistance = self->distance;
        }
        misc.hadForcedDistance = camera->forcedDistance != 0;
    }
    if (flags.isResetting)
    {
        self->blendFromDistance = self->wantedDistance;
        SetNow(self->values[4], self->wantedDistance.pitch, 1);
        SetNow(self->values[6], self->wantedDistance.pitch, 1);
    }
}

// 0x822C4CC0
void cameraModeGame_Slot6_helper_822C4CC0(PlayerCamera* camera, CameraModeGame* self)
{
    CameraModeGameContext& context = self->context;
    context.target = &self->target;
    context.pose = &self->pose;
    context.wantedDistance = &self->wantedDistance;
    context.distance = &self->distance;
    context.lastTarget = &self->lastTarget;
    context.lastPose = &self->lastPose;
    context.previousDistance = &self->previousDistance;
    context.blendFromDistance = &self->blendFromDistance;
    context.settings = camera->viewJumped ? &self->wantedSettings : &self->settings;
    context.wantedSettings = &self->wantedSettings;
    context.previousSettings = &self->previousSettings;
    context.blendFromPose = &self->blendFromPose;
    context.values = self->values;
    context.limits = &self->limits;
    context.lastPoseToo = &self->lastPose;
    context.flags = &self->flags;
    context.state = &self->state;
    context.cameraRadius = camera->probeRadius;
    context.probe = &camera->probe;
}

// 0x822C6770. The least distance to the target: past its size and what of it is nearer than the point looked at.
float cameraModeGame_Slot6_helper_822C6770(CameraModeGameContext* context)
{
    const CameraModeGameTarget& target = *context->target;
    const CameraModeGamePose& pose = *context->pose;
    const Vec4 back = Vec3_Normalize(Sub(CameraPosition(pose), pose.lookAt));
    const float nearer = Dot3(Sub(target.lookAt, pose.lookAt), back);
    CameraModeValue& value = context->values[9];
    SetTarget(value, Max((1.0f - context->settings->verticalDamping) * nearer, 0.0f));
    const float size = std::sqrt(target.height * target.height + target.radius * target.radius);
    const float distance = Min(size + value.current, 40.0f);
    context->probe->skipDistance = distance;
    return distance;
}

// 0x822C4390. Takes the target's state for the frame; moved is clear on a reset's.
void cameraModeGame_Slot6_helper_822C4390(PlayerCamera* camera, const CameraModeGameSettings* settings,
                                          CameraModeGameContext* context, Entity* entity,
                                          CameraModeGameTarget* target, CameraModeGameTarget* previous, float dt,
                                          int32_t moved)
{
    CameraModeGameMisc& misc = *context->state;
    CameraModeGamePose& pose = *context->pose;
    CameraModeValue* const values = context->values;
    *previous = *target;
    target->entity = entity;
    if (camera->targetIsBrawler && camera->takesSeatAngles)
    {
        target->angles[0] = camera->seatAngles[0];
        target->angles[1] = camera->seatAngles[1];
        target->angles[2] = camera->seatAngles[2];
    }
    else
    {
        Common_util_82217FD0(entity, target->angles);
    }
    target->angles[0] = -target->angles[0];
    target->angles[1] += kPi;

    TargetShape shape;
    Common_util_82237268(entity, &shape);
    const float height = Length3(shape.axis);
    target->radius = shape.radius;
    target->height = height;
    target->middle = entity->position;
    target->middle.y += height * 0.5f;
    target->lookAt =
        TransformPoint(Add(Scale(Sub(entity->localBoxMax, entity->localBoxMin), 0.5f), entity->localBoxMin), entity->transform);
    if (settings->looksAtBody && entity->rigidBody)
        target->lookAt = HavokEntity_Position(entity->rigidBody);
    target->lookAtRise = settings->lookHeightShare * height * 0.5f;
    target->lookAt.y += target->lookAtRise;

    if (camera->hasFramedBox && settings->keepsBoxInView)
    {
        const Vec4 size = Sub(camera->framedLow, camera->framedHigh);
        const Vec4 away = Sub(Scale(Add(camera->framedLow, camera->framedHigh), 0.5f), target->lookAt);
        const float radius = std::sqrt(size.x * size.x + size.z * size.z) * 0.5f +
                             std::sqrt(away.x * away.x + away.z * away.z);
        target->radius = Max(shape.radius, radius);
        Vec4 low;
        Vec4 high;
        avatar_GetWorldAabb(entity, &low, &high);
        target->height = std::fmax(high.y, camera->framedHigh.y) - std::fmin(low.y, camera->framedLow.y);
        misc.boxViewShare = Min(misc.boxViewShare + dt * 0.5f, 1.0f);
        const Vec4 boxLow{std::fmin(camera->framedLow.x, low.x), std::fmin(camera->framedLow.y, low.y),
                          std::fmin(camera->framedLow.z, low.z), std::fmin(camera->framedLow.w, low.w)};
        const Vec4 boxHigh{std::fmax(camera->framedHigh.x, high.x), std::fmax(camera->framedHigh.y, high.y),
                           std::fmax(camera->framedHigh.z, high.z), std::fmax(camera->framedHigh.w, high.w)};
        const Vec4 middle = Add(Scale(Sub(boxHigh, boxLow), 0.5f), boxLow);
        const float ease = Math_EaseInOutSine(misc.boxViewShare);
        target->framedPoint = Add(Scale(Sub(middle, target->framedPoint), ease), target->framedPoint);
    }
    else
    {
        misc.boxViewShare = Max(misc.boxViewShare - dt * 0.5f, 0.0f);
        const float ease = Math_EaseInOutSine(misc.boxViewShare);
        target->framedPoint = Add(Scale(Sub(target->framedPoint, target->lookAt), ease), target->lookAt);
    }

    if (context->flags->isResetting)
    {
        previous->radius = target->radius;
        previous->height = target->height;
    }
    const float closed = 1.0f - Math_PowFast(0.995f, dt * kFrameRate);
    target->radius = (target->radius - previous->radius) * closed + previous->radius;
    target->height = (target->height - previous->height) * closed + previous->height;
    target->minDistance = cameraModeGame_Slot6_helper_822C6770(context);

    const PlayerCameraDistance& distance = *context->distance;
    const float rise = target->framedPoint.y - target->lookAt.y;
    const float sign = rise >= 0.0f ? 1.0f : -1.0f;
    const float slope = WrapPi(distance.pitch - distance.viewPitch) * misc.boxViewShare * sign + rise / target->minDistance;
    const float level =
        Math_Remap(std::fabs(WrapPi(distance.viewPitch)), 0.39269909f, 0.78539819f, 1.0f, 0.0f); // flt_820FEC58, _82DA32F4
    const float share = level * Math_Remap(std::fabs(rise), 0.0f, 4.0f, 0.0f, 1.0f);
    SetTarget(values[8], share * (Math_AtanFast(slope) * sign + distance.viewPitch * misc.boxViewShare));

    const float base = target->lookAt.y - target->lookAtRise - target->height * 0.5f;
    Vec4 toCamera = Sub(CameraPosition(pose), target->lookAt);
    toCamera.y = 0.0f;
    const Vec4 ground{target->lookAt.x, base, target->lookAt.z, target->lookAt.w};
    target->groundEdge = Add(Scale(Vec3_Normalize(toCamera), target->radius), ground);

    if (camera->targetOverWater)
    {
        SetTarget(values[16], Math_Remap(camera->targetWaterHeight, base, target->height + base, 0.0f, 1.0f));
        Step(values[16], dt);
        const float up = (camera->targetWaterHeight - target->lookAt.y - 1.0f) / (distance.distance + target->minDistance);
        target->overWaterPitch = -Math_Asin(Clamp(up, -1.0f, 1.0f));
    }
    else
    {
        SetTarget(values[16], 0.0f);
        Step(values[16], dt);
    }

    if (moved)
    {
        if (camera->mode == kCameraModeReplay && entity->tag != kBrawlObjectType)
            target->velocity = Scale(Sub(target->lookAt, previous->lookAt), 1.0f / Max(0.01f, dt));
        else
            target->velocity = entity->velocity;
        target->turnRate = entity->angularVelocity;
    }
    const Vec4& velocity = target->velocity;
    target->horizontalSpeed = std::sqrt(velocity.x * velocity.x + velocity.z * velocity.z);
    target->speed = Length3(velocity);
    float pitch = 0.0f;
    float yaw = 0.0f;
    Vector3_ToPitchYaw(&pitch, &yaw, velocity);
    if (target->horizontalSpeed > 0.1f)
    {
        target->moveAngles[1] = WrapPi(yaw + kPi);
    }
    else
    {
        for (int32_t i = 0; i < 3; ++i)
            target->moveAngles[i] = moved ? previous->moveAngles[i] : 0.0f;
    }
    target->moveAngles[0] = WrapPi(-pitch);

    if (settings->heldViewAhead != 0.0f && camera->hasHeldView)
    {
        float angles[3];
        QuaternionToAngles(camera->heldRotation, angles);
        target->aheadPoint = Add(Scale(Vector3_RotateByEuler(angles, kNegUnitZ), settings->heldViewAhead), camera->heldPosition);
    }
    if (context->flags->isResetting)
        pose.lookAt = target->lookAt;
    target->unraisedLookAt = target->lookAt;
    target->unraisedLookAt.y -= target->lookAtRise;
}

// 0x822C4D70. The view of the pose, and its velocity.
void cameraModeGame_Slot6_helper_822C4D70(PlayerCamera* camera, CameraModeGame* self, const Vec4* position,
                                          const Vec4* look, const Vec4* rotation, const CameraModeGamePose* pose,
                                          float dt)
{
    PlayerCameraView& view = camera->modeView;
    const CameraModeGameFlags& flags = self->flags;
    view.position = *position;
    view.lookAt = *look;
    view.rotation = *rotation;
    const bool holds = HoldsView(camera);
    if (flags.wasReset || flags.frontViewChanged || (flags.wasHeld != 0) != holds)
        view.velocity = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    else if (holds)
        view.velocity = camera->target->velocity;
    else
        view.velocity = Scale(Sub(view.position, CameraPosition(self->lastPose)), 1.0f / dt);
    self->lastPose = *pose;
}

// 0x822C4EC8. How far the point looked at follows upwards.
void cameraModeGame_shared_822C4EC8(CameraModeGameContext* context, float dt)
{
    CameraModeGameSettings& settings = *context->settings;
    const CameraModeGameTarget& target = *context->target;
    CameraModeGamePose& pose = *context->pose;
    CameraModeValue& value = context->values[17];
    if (settings.verticalDamping > 0.0f || value.current < 0.999f)
    {
        if (target.lookAt.y - target.lookAtRise < context->state->targetHeightAtHold - 0.1f)
            settings.verticalDamping = 0.0f;
        float pitch;
        Vector3_PitchAngle(&pitch, Sub(CameraPosition(pose), target.lookAt));
        const float share =
            Math_Remap(std::fabs(WrapPi(pose.viewPitch - pitch)), 0.3f, 0.5f, 1.0f - settings.verticalDamping, 1.0f);
        pose.velocity.y *= share;
        SetTarget(value, share);
    }
    Step(value, dt);
}

// 0x822C5238. Moves the point looked at after the target.
void cameraModeGame_Slot6_helper_822C5238(CameraModeGameContext* context, const GameWorld* world, float dt)
{
    const CameraModeGameSettings& settings = *context->settings;
    const CameraModeGameTarget& target = *context->target;
    CameraModeGamePose& pose = *context->pose;
    const Vec4 gap = Sub(target.lookAt, pose.lookAt);
    const float top = Max(Length3(target.velocity) / settings.maxSpeed, 1.0f) * settings.maxSpeed;
    pose.wantedVelocity = Scale(Vec3_Normalize(gap), Math_Remap(Length3(gap), 0.0f, settings.fullSpeedDistance, 0.0f, top));
    Common_util_82239818(&pose.velocity, &pose.wantedVelocity, settings.followRate, settings.maxAcceleration, world);
    cameraModeGame_shared_822C4EC8(context, dt);
    pose.velocity.y *= context->values[17].current;
    pose.lookAt = Add(pose.lookAt, Scale(pose.velocity, dt));
}

// 0x822C6888. Whether something is in the way of the point looked at; one kept to the target is put before the hit.
void cameraModeGame_Slot6_helper_822C6888(PlayerCamera* camera, CameraModeGameContext* context)
{
    PlayerCameraProbe* const probe = &camera->probe;
    CameraModeGamePose& pose = *context->pose;
    CameraModeGameLimits& limits = *context->limits;
    CameraModeGameMisc& misc = *context->state;
    limits.lookAtBlocked = cameraModeGame_util_822BEE50(probe, pose.lookAt);
    if (context->values[17].current < kDone || misc.isObstructed || misc.followState == -1 || misc.blendsFromStandIn)
    {
        const int32_t fromCamera = cameraModeGame_util_822BE988(probe, &pose.lookAt, 0, nullptr, nullptr, 0, 0.0f,
                                                                CameraPosition(pose));
        const int32_t fromPoint =
            cameraModeGame_util_822BE988(probe, &pose.lookAt, 0, nullptr, nullptr, 0, -1.0f, camera->lookPoint);
        misc.isObstructed = limits.lookAtBlocked || (fromCamera && (context->settings->verticalDamping != 0.0f || fromPoint));
        return;
    }
    if (!limits.lookAtBlocked)
        return;
    Vec4 hit{};
    int32_t frontHit = 0;
    if (!cameraModeGame_util_822BE988(probe, &pose.lookAt, 0, &hit, &frontHit, 0, -1.0f, camera->lookPoint))
        return;
    pose.lookAt = Add(Scale(Vec3_Normalize(Sub(camera->lookPoint, pose.lookAt)), 0.0001f), hit); // flt_82100058
    limits.lookAtBlocked = cameraModeGame_util_822BEE50(probe, pose.lookAt);
}

// 0x822C5028. Moves the point looked at, by the settings' way of following.
void cameraModeGame_Slot6_helper_822C5028(PlayerCamera* camera, CameraModeGameContext* context,
                                          const GameWorld* world, float dt)
{
    CameraModeGamePose& pose = *context->pose;
    const CameraModeGameTarget& target = *context->target;
    CameraModeGameMisc& misc = *context->state;
    CameraModeValue* const values = context->values;
    const uint8_t mode = context->settings->followMode;
    if (values[2].current < kDone && mode == 1)
    {
        CameraModeGamePose& from = *context->blendFromPose;
        const float ease = Math_EaseInOutSine(values[2].current);
        from.lookAt = Add(from.lookAt, Scale(pose.velocity, dt));
        cameraModeGame_shared_822C4EC8(context, dt);
        const float y = pose.lookAt.y;
        pose.lookAt = Add(Scale(Sub(target.lookAt, from.lookAt), ease), from.lookAt);
        pose.lookAt.y = (pose.lookAt.y - y) * values[17].current + y;
        misc.followState = -1;
        cameraModeGame_Slot6_helper_822C6888(camera, context);
    }
    else if (mode == 0)
    {
        cameraModeGame_Slot6_helper_822C5238(context, world, dt);
        cameraModeGame_Slot6_helper_822C6888(camera, context);
        misc.followState = 0;
    }
    else if (mode == 1)
    {
        cameraModeGame_shared_822C4EC8(context, dt);
        const Vec4 gap = Sub(target.lookAt, pose.lookAt);
        pose.velocity = Scale(gap, 1.0f / dt);
        const float up = values[17].current;
        pose.lookAt = Add(pose.lookAt, Vec4{gap.x, gap.y * up, gap.z, gap.w});
        cameraModeGame_Slot6_helper_822C6888(camera, context);
        misc.followState = 1;
    }
    context->probe->skippedPoint = pose.lookAt;
}

// 0x822C53F8. Sets the yaw to follow; 1 when the stick turns the camera round that yaw instead of its own.
int32_t cameraModeGame_Slot6_helper_822C53F8(CameraModeGameContext* context, float stickX, float dt)
{
    CameraModeGameTarget& target = *context->target;
    CameraModeGameMisc& misc = *context->state;
    if (context->flags->keepsFollowYaw)
        return 1;
    const float speed = std::sqrt(target.velocity.x * target.velocity.x + target.velocity.z * target.velocity.z);
    const bool upright = Math_AngleDiffWithin(std::fabs(target.angles[0]), kHalfPi, 0.15f);
    misc.turnTimeLeft = Max(misc.turnTimeLeft - dt, 0.0f);
    if (target.speed > kMoving || std::fabs(stickX) > kStickMoved)
        misc.turnTimeLeft = 0.0f;
    const int32_t follows = context->settings->alwaysFollowsYaw || misc.turnTimeLeft > 0.0f;

    float yaw = target.followYaw;
    misc.uprightTime = upright ? misc.uprightTime + dt : 0.0f;
    if (misc.uprightTime > 3.0f && speed > kMoving)
        yaw = target.moveAngles[1];
    const bool goesOtherWay = Math_AngleDiffWithin(target.followYaw, target.moveAngles[1], kHalfPi) &&
                              !Math_AngleDiffWithin(target.angles[1], target.followYaw, kHalfPi) && speed > kMoving;
    if (!upright && !goesOtherWay)
        yaw = target.angles[1];
    else if (!follows)
        yaw = target.horizontalSpeed > 2.0f ? target.moveAngles[1] : context->pose->yaw;
    target.followYaw = WrapPi(yaw);
    return follows;
}

// 0x822C55F0. The yaw the stick adds this frame, 0 for the first half second the view is freed.
float cameraModeGame_Slot6_helper_822C55F0(CameraModeGameContext* context, float turn, float yaw, float stickX)
{
    const CameraModeGameTarget& target = *context->target;
    const CameraModeGamePose& pose = *context->pose;
    const CameraModeGameSettings& settings = *context->settings;
    CameraModeGameMisc& misc = *context->state;
    if (misc.isFreeView && misc.timeSinceFreeChange < 0.5f)
        return 0.0f;
    if (settings.allowsFreeView && misc.isFreeView)
    {
        if (std::fabs(stickX) < kStickMoved && std::fabs(misc.lastStickX) >= kStickMoved)
            misc.freeYaw = WrapPi(pose.yaw - target.angles[1]);
        else
            misc.freeYaw += turn;
    }
    else
    {
        misc.freeYaw = WrapPi(pose.yaw - target.angles[1]);
        misc.freePitch = pose.pitch;
    }
    float left = stickX * kPi - WrapPi(pose.yaw - yaw);
    if (misc.tracksStickAngle == 0.0f)
        misc.stickAngleLeft = left;
    if (std::fabs(left - misc.stickAngleLeft) > 6.0f && std::fabs(stickX - misc.lastStickX) < 0.5f)
        left += left < 0.0f ? 6.2831855f : -6.2831855f;
    misc.stickAngleLeft = left;
    misc.tracksStickAngle = 1.0f;
    if (settings.turnsToStickAngle)
        turn = left * 0.05f;
    misc.stickYaw = turn;
    return turn;
}

// 0x822C57D8. The camera's yaw and its view's.
void cameraModeGame_Slot6_helper_822C57D8(CameraModeGameContext* context, float stickX, float dt)
{
    CameraModeGameTarget& target = *context->target;
    CameraModeGamePose& pose = *context->pose;
    CameraModeGameMisc& misc = *context->state;
    CameraModeValue* const values = context->values;
    const CameraModeGameSettings& settings = *context->settings;
    float yaw = target.moveAngles[1];
    const float speed = std::sqrt(target.velocity.x * target.velocity.x + target.velocity.z * target.velocity.z);
    const int32_t follows = cameraModeGame_Slot6_helper_822C53F8(context, stickX, dt);
    SetTarget(values[15], stickX);
    const float stick = Step(values[15], dt);
    if (follows)
    {
        yaw = target.followYaw;
        if (misc.isFreeView)
            yaw += misc.freeYaw;
    }

    const float offMove = std::fabs(WrapPi(pose.yaw - target.moveAngles[1]));
    if (speed > kMoving && offMove >= kHalfPi && misc.boxViewShare == 0.0f)
    {
        const float level =
            Math_Remap(std::fabs(WrapPi(context->distance->viewPitch)), 0.39269909f, 0.78539819f, 1.0f, 0.0f);
        const float fast = Math_Remap(speed, kMoving, 5.0f, 0.0f, 1.0f);
        SetTarget(values[10], level * (fast * (std::fabs(offMove - kHalfPi) * 0.63661977f))); // flt_82109F64, 2 / pi
    }
    else if (values[10].target > 0.0f && (speed < kMoving || offMove < kHalfPi))
    {
        SetTarget(values[10], 0.0f);
    }

    const float idle = 1.0f - std::fabs(stick);
    const float gap = WrapPi(yaw - pose.yaw);
    float share = Math_Remap(speed, settings.turnSpeedLow, settings.turnSpeedHigh, settings.turnShareLow, settings.turnShareHigh);
    if (misc.turnTimeLeft > 0.0f)
        share = Max(0.4f, share);
    else if (follows)
        share = Math_Remap(target.speed, 0.5f, 2.0f, 0.0f, share);
    SetTarget(values[14], settings.turnRate);
    Step(values[14], dt);
    const float behind = Max(std::fabs(WrapPi(yaw - kPi - pose.yaw)), settings.minBehindGap);
    const float rate = Min(settings.maxTurnRate, Max(behind * values[14].current * share * dt * 30.0f, 0.0f));
    const float ease = Math_Remap(std::fabs(gap), 0.0f, settings.wideGap, 1.0f, settings.wideGapTurnShare);
    float turn = ease * WrapPi(rate * gap) * idle;
    float stickTurn = settings.stickYawSpeed * stick * dt;
    if (follows)
    {
        const float limit = dt * 2.0f;
        const float limited = Min(Max(turn, -limit), limit);
        const float spin = Max(std::fabs(target.turnRate.y), std::fabs(target.turnRate.z));
        turn = Math_Remap(std::fabs(spin), 6.5f, 8.0f, 1.0f, 0.0f) * limited;
        misc.turnRate = turn / dt;
        stickTurn = cameraModeGame_Slot6_helper_822C55F0(context, stickTurn, yaw, stick);
    }
    else
    {
        misc.tracksStickAngle = 0.0f;
    }
    if (misc.turnTimeLeft > 0.0f || context->wantedSettings->turnYaw != 0.0f)
    {
        const float turned = Math_EaseInOutSine(1.0f - misc.turnTimeLeft / misc.turnDuration);
        const float toward = WrapPi(context->wantedSettings->turnYaw + yaw - misc.turnStartYaw) * turned + misc.turnStartYaw;
        turn = WrapPi(WrapTwoPi(toward) - pose.yaw);
    }
    pose.yaw += turn;
    pose.viewYaw += turn;
    pose.yaw += stickTurn;
    pose.viewYaw += stickTurn;
    misc.stickYaw = stickTurn;

    float followed = target.followYaw;
    if (settings.followsEitherEnd || (context->previousSettings->followsEitherEnd && context->wantedSettings->followYawRate == 0.0f))
    {
        if (std::fabs(WrapPi(pose.yaw - followed)) > std::fabs(WrapPi(pose.yaw - (followed + kPi))))
            followed = target.angles[1] + kPi;
        if (!Math_AngleDiffWithin(target.angles[1], context->lastTarget->angles[1], dt * 2.0f))
            followed = pose.yaw;
    }
    const float closer = WrapPi(EaseAngle(pose.yaw, followed, settings.followYawRate * idle, dt) - pose.yaw);
    pose.yaw += closer;
    pose.viewYaw += closer;

    float viewYaw = pose.viewYaw;
    float pitchFrom = 0.0f;
    float yawFrom = 0.0f;
    Vector3_ToPitchYaw(&pitchFrom, &yawFrom, Sub(CameraPosition(pose), target.lookAt));
    pitchFrom = WrapPi(pitchFrom);
    if (pitchFrom >= -1.4707963f && pitchFrom <= 1.4707963f) // flt_82109E64, flt_82109C8C
        viewYaw = yawFrom;

    const float fast = Math_Remap(speed, 1.0f, 10.0f, 0.0f, 1.0f);
    const float ahead = (kPi - std::fabs(WrapPi(yaw - pose.yaw))) * 0.15915494f;
    float viewRate = ahead * fast * settings.viewYawRate * idle * idle * idle;
    CameraModeValue& turning = values[13];
    // Its isAngle, which picks other rates, is never set.
    turning.riseRate = settings.viewYawTargetRate == 0.0f ? 0.01f : 0.001f;
    if (std::fabs(stick) > kStickMoved || misc.isFreeView)
    {
        turning.fallDelay = 0.0f;
        turning.riseDelay = 0.0f; // flt_82E294B8, which nothing sets
        viewRate = 0.0f;
    }
    SetTarget(turning, viewRate);
    const float turningRate = Step(turning, dt);
    float wanted = yaw;
    if (settings.viewYawTargetRate != 0.0f)
    {
        const float off = WrapPi(pose.yaw - yaw);
        if (std::fabs(off) > kHalfPi)
            wanted = WrapPi((off > 0.0f ? off - kHalfPi : off + kHalfPi) * 2.0f + yaw);
        misc.snapsViewYawTarget = turningRate < 0.00001f;
        misc.viewYawTarget = misc.snapsViewYawTarget ? wanted : EaseAngle(misc.viewYawTarget, wanted, settings.viewYawTargetRate, dt);
        wanted = misc.viewYawTarget;
    }
    pose.viewYaw = EaseAngle(pose.viewYaw, wanted, turningRate, dt);
    if (!context->flags->isResetting)
        pose.viewYaw = EaseAngle(pose.viewYaw, viewYaw, settings.faceTargetRate, dt);
    pose.yaw = WrapPi(pose.yaw);
    if (!settings.allowsFrontView)
        return;
    if (misc.isFrontView)
    {
        pose.yaw = target.angles[1] + kPi;
        pose.viewYaw = pose.yaw;
    }
    else if (context->flags->frontViewEnded)
    {
        pose.yaw = target.angles[1];
        pose.viewYaw = pose.yaw;
    }
}

// 0x822C6138. The camera's pitch and its view's; not taken while every pitch is blocked.
void cameraModeGame_Slot6_helper_822C6138(CameraModeGameContext* context, float stickY, float dt)
{
    const CameraModeGameTarget& target = *context->target;
    CameraModeGamePose& pose = *context->pose;
    const CameraModeGameSettings& settings = *context->settings;
    const CameraModeGameLimits& limits = *context->limits;
    const CameraModeGameFlags& flags = *context->flags;
    const CameraModeGameMisc& misc = *context->state;
    CameraModeValue* const values = context->values;
    if (misc.isFreeView && misc.timeSinceFreeChange < 0.5f)
        stickY = 0.0f;

    const PlayerCameraDistance& to = *context->wantedDistance;
    const PlayerCameraDistance& from = *context->blendFromDistance;
    PlayerCameraDistance& distance = *context->distance;
    float standing = to.pitch;
    float lower = 0.0f;
    if (misc.standInPitch != 0.0f)
    {
        lower = WrapPi(standing - misc.standInPitch);
        standing = misc.standInPitch;
    }
    const float blend = values[0].current;
    distance.pitch = WrapPi(WrapPi(standing - from.pitch) * blend + from.pitch);
    distance.viewPitch = WrapPi(WrapPi(to.viewPitch + lower - from.viewPitch) * blend + from.viewPitch);

    const float speed = target.speed;
    const float moveShare = Math_Remap(speed, settings.movePitchSpeedLow, settings.movePitchSpeedHigh, settings.movePitchShareLow, settings.movePitchShareHigh);
    const float rate = Math_Remap(speed, settings.pitchRateSpeedLow, settings.pitchRateSpeedHigh, settings.pitchRateLow, settings.pitchRateHigh);
    SetTarget(values[7], Math_Remap(speed, settings.pitchShareSpeedLow, settings.pitchShareSpeedHigh, settings.pitchShareLow, settings.pitchShareHigh));
    const float taken = Step(values[7], dt);
    const float movePitch = misc.isFrontView ? -target.moveAngles[0] : target.moveAngles[0];
    const float own = WrapPi(WrapPi(target.angles[0]) * settings.targetPitchShare);
    float added = WrapPi(WrapPi(WrapPi(movePitch - own) * moveShare + own) * taken);
    if (added < 0.0f)
        added *= settings.upPitchShare;
    if (values[17].current < kDone)
        added *= Math_Remap(misc.targetHeightAtHold - target.lookAt.y, 3.0f, 8.0f, 0.0f, 1.0f);
    float pitch = WrapPi(settings.groundSlopeShare * limits.slopePitch.current + values[4].current + added);

    float now;
    Vector3_PitchAngle(&now, Sub(CameraPosition(pose), target.unraisedLookAt));
    const float kept = settings.allowsFreeView && misc.isFreeView ? 0.5f : settings.pitchHoldRate;
    pitch = EaseAngle(pitch, now, dt, kept);
    pose.pitch = flags.frontViewChanged ? pitch : EaseAngle(pose.pitch, pitch, dt, rate);
    const float wanted = settings.addsStickPitch ? WrapPi(pitch + stickY) : pitch;
    if (flags.frontViewChanged)
        SetNow(values[6], wanted, 1);
    else
        SetTarget(values[6], wanted);
    values[6].minimum = limits.minPitch.current;
    values[6].maximum = limits.maxPitch.current;
    pose.pitch = Step(values[6], dt);
    pose.viewPitch += pose.pitch - context->lastPoseToo->pitch;

    Vector3_PitchAngle(&now, Sub(CameraPosition(pose), target.unraisedLookAt));
    const float level = 1.0f - values[10].current * settings.oncomingViewShare;
    const float view = WrapPi(WrapPi(values[8].current + distance.viewPitch - level * distance.pitch) + now);
    const float steep = Math_Remap(std::fabs(now), 0.4f, 0.7f, 0.0f, 0.02f);
    pose.viewPitch = flags.isResetting ? view : EaseAngle(pose.viewPitch, view, Max(steep, settings.minViewPitchRate), dt);
}

// 0x822C6AA0. Where the next sample of the ground ahead is taken, further out the faster the target goes.
void cameraModeGame_Slot6_helper_822C6AA0(CameraModeGameContext* context)
{
    CameraModeGameLimits& limits = *context->limits;
    if (context->settings->groundSlopeShare == 0.0f)
    {
        limits.hasAllSamples = 0;
        limits.nextSample = 0;
        return;
    }
    const CameraModeGamePose& pose = *context->pose;
    const float fast = Math_Remap(context->target->horizontalSpeed, 5.0f, 20.0f, 0.0f, 1.0f);
    const float apart = Math_Remap(fast, 0.0f, 1.0f, 2.0f, 8.0f);
    const float depth = Math_Remap(fast, 0.0f, 1.0f, 10.0f, 20.0f);
    const Vec4 side = Scale(WorldHook7_util(kUnitX, pose.viewYaw), Math_Remap(fast, 0.0f, 1.0f, 1.0f, 3.0f));
    const Vec4 ahead = Scale(WorldHook7_util(kNegUnitZ, pose.viewYaw), apart);
    Vec4 corner = Sub(pose.lookAt, side);

    const uint32_t row = limits.nextSample / 3;
    const uint32_t column = limits.nextSample % 3;
    float height;
    if (row != 0)
    {
        float sum = 0.0f;
        for (uint32_t i = 0; i < 3; ++i)
            sum += limits.samples[(row - 1) * 3 + i].height;
        height = sum * 0.33333334f;
        corner.y = height + 0.1f;
    }
    else
    {
        height = corner.y + 0.1f;
    }
    CameraModeGameSample& sample = limits.samples[limits.nextSample];
    sample.position = Add(corner, Add(Scale(side, static_cast<float>(column)), Scale(ahead, static_cast<float>(row))));
    limits.lastSampleHeight = height;
    sample.depth = depth;
    limits.rowSpacing = apart;
    limits.samplesMiddle = Add(corner, Add(Scale(ahead, 1.5f), side));
}

// 0x822C6D38. Takes that sample, from the ground or water, and once all are the slope's pitch.
void cameraModeGame_Slot6_helper_822C6D38(CameraModeGameContext* context, PlayerCameraProbe* probe, float dt)
{
    CameraModeGameLimits& limits = *context->limits;
    if (context->settings->groundSlopeShare == 0.0f)
    {
        limits.hasAllSamples = 0;
        limits.nextSample = 0;
        return;
    }
    const CameraModeGameTarget& target = *context->target;
    const Vec4 look = context->pose->lookAt;
    const uint32_t index = limits.nextSample;
    CameraModeGameSample& sample = limits.samples[index];
    float ground = look.y;
    const float fast = Math_Remap(target.horizontalSpeed, 20.0f, 50.0f, 0.0f, 1.0f);
    sample.hasGround = cameraModeGame_Slot6_helper_8225FDF8(probe, &sample.position, sample.depth, &ground);
    float height = index < 3 ? Max(ground, look.y - target.height) : ground;
    if ((height - limits.lastSampleHeight) / limits.rowSpacing > 1.3f)
        height = look.y;
    float surface = 0.0f;
    LevelWater* const water = target.entity->world->water;
    if (water && Common_util_8221D328(water, &sample.position.x, &surface, nullptr, 0) && surface > height &&
        surface < look.y + 2.0f)
        height = surface;
    sample.height = height;
    const float x = look.x - sample.position.x;
    const float z = look.z - sample.position.z;
    const float away = std::sqrt(x * x + z * z);
    sample.pitch = away > 0.1f ? Math_AtanFast((height - look.y) / away) : 0.0f;
    if (limits.nextSample == kSampleCount - 1)
        limits.hasAllSamples = 1;
    limits.nextSample = (limits.nextSample + 1) % kSampleCount;
    const float risen = look.y - limits.lastLookHeight;
    limits.lastLookHeight = look.y;
    if (!limits.hasAllSamples)
        return;

    float sum = 0.0f;
    for (CameraModeGameSample& each : limits.samples)
    {
        each.height += risen;
        sum += each.height;
    }
    limits.samplesMiddle.y = sum * 0.083333336f; // flt_82109F40
    float pitch = 0.0f;
    Vector3_PitchAngle(&pitch, Sub(Vec4{look.x, limits.samples[1].height, look.z, look.w}, limits.samplesMiddle));
    pitch -= Math_Remap(pitch, 0.0f, -kHalfPi, 0.0f, context->distance->pitch);
    SetTarget(limits.slopePitch, (1.0f - fast) * pitch + target.moveAngles[0] * fast);
    Step(limits.slopePitch, dt);
}

// 0x822C7090. The pitches the camera can stand at, and from them the one it goes for.
int32_t cameraModeGame_Slot6_helper_822C7090(PlayerCamera* camera, CameraModeGameContext* context, float dt)
{
    PlayerCameraProbe* const probe = &camera->probe;
    CameraModeGameLimits& limits = *context->limits;
    CameraModeGameMisc& misc = *context->state;
    CameraModeValue* const values = context->values;
    const CameraModeGameTarget& target = *context->target;
    const CameraModeGamePose& pose = *context->pose;
    const PlayerCameraDistance& distance = *context->distance;
    float wanted = 0.0f;
    float most = limits.maxPitch.current;
    float least = limits.minPitch.current;
    const int32_t pointOnly = limits.lookAtBlocked || misc.isObstructed;
    if (probe->world)
        cameraModeGame_Slot6_helper_822BF190(probe, pose.pitch, pose.yaw, pose.distance, pointOnly, &most, &least,
                                             &limits.atMaxPitch, &limits.atMinPitch, &limits.allPitchesBlocked, &limits.bestReach,
                                             &limits.bestPitch, pose.lookAt);
    if (!limits.allPitchesBlocked)
    {
        // Jumps a limit to its new pitch when the way there is blocked close by.
        const auto jump = [&](CameraModeValue& limit, float pitch)
        {
            float reach = pose.distance;
            cameraModeGame_shared(probe, pose.distance, pose.yaw, limit.current, pointOnly, &reach, pose.lookAt);
            const bool touches = cameraModeGame_util_822BEE50(
                probe, cameraModeGame_util_8221EEB8(pose.lookAt, limit.current, pose.yaw, pose.distance));
            const Vec4 from = CameraPosition(*context->lastPoseToo);
            const Vec4 to = cameraModeGame_util_8221EEB8(pose.lookAt, pitch, pose.yaw, pose.distance);
            if ((cameraModeGame_util_822BE988(probe, &to, 0, nullptr, nullptr, 0, 0.0f, from) || touches) &&
                reach < target.minDistance + camera->probeRadius)
                SetNow(limit, pitch, 0);
        };
        SetTarget(limits.maxPitch, most);
        Step(limits.maxPitch, dt);
        SetTarget(limits.minPitch, least);
        Step(limits.minPitch, dt);
        if (pose.pitch > limits.maxPitch.target)
            jump(limits.maxPitch, most);
        else if (pose.pitch < limits.minPitch.target)
            jump(limits.minPitch, least);
        if (pointOnly)
        {
            SetNow(limits.maxPitch, most, 0);
            SetNow(limits.minPitch, least, 0);
        }
        if (limits.minPitch.current > limits.maxPitch.current)
            SetNow(limits.minPitch, limits.maxPitch.current, 0);
        wanted = limits.atMaxPitch ? -0.1f : Max(most - 0.1f, -kHalfPi);
        if (wanted <= values[4].current)
            misc.limitedYaw = pose.yaw;
    }

    float standing = misc.standInPitch != 0.0f ? misc.standInPitch : distance.pitch;
    if (wanted > WrapPi(standing))
    {
        if (values[16].current > 0.98f && target.overWaterPitch > distance.pitch)
            standing = target.overWaterPitch;
        wanted = standing + context->settings->oncomingPitch * values[10].current;
        if (!limits.atMinPitch && wanted < least + 0.1f)
            wanted = limits.atMaxPitch ? least + 0.1f : (least + most) * 0.5f;
    }
    // Under it the Xbox sets the same target twice once the target stands or the yaw has left limitedYaw.
    SetTarget(values[4], wanted);
    return 1;
}

// 0x822C75A8. Turns to a clear yaw at the least distance, level when the pitch has none.
int32_t cameraModeGame_Slot6_helper_822C75A8(CameraModeGameContext* context, PlayerCameraProbe* probe)
{
    const CameraModeGameTarget& target = *context->target;
    CameraModeGamePose& pose = *context->pose;
    const float pitch = pose.pitch;
    float yaw = pose.yaw;
    pose.distance = target.minDistance;
    int32_t found = 0;
    if (probe->world)
        found = cameraModeGame_Slot6_helper_822BF5A8(probe, pose.distance, pose.yaw, pitch, target.minDistance, &yaw, 0,
                                                     pose.lookAt);
    if (found)
    {
        pose.viewYaw += yaw - pose.yaw;
        pose.yaw = yaw;
        return found;
    }
    if (probe->world)
        found = cameraModeGame_Slot6_helper_822BF5A8(probe, pose.distance, pose.yaw, 0.0f, target.minDistance, &yaw, 1,
                                                     pose.lookAt);
    if (found)
    {
        pose.viewYaw += yaw - pose.yaw;
        pose.yaw = yaw;
        pose.viewPitch -= pitch;
        pose.pitch = 0.0f;
    }
    return found;
}

// 0x822C7C50. Fits the probe's phantom round all the mode may cast at this frame.
void cameraModeGame_Slot6_helper_822C7C50(PlayerCamera* camera, CameraModeGame* self, CameraModeGameContext* context)
{
    const auto lower = [](const Vec4& a, const Vec4& b)
    {
        return Vec4{std::fmin(a.x, b.x), std::fmin(a.y, b.y), std::fmin(a.z, b.z), std::fmin(a.w, b.w)};
    };
    const auto upper = [](const Vec4& a, const Vec4& b)
    {
        return Vec4{std::fmax(a.x, b.x), std::fmax(a.y, b.y), std::fmax(a.z, b.z), std::fmax(a.w, b.w)};
    };
    const Vec4 look = context->pose->lookAt;
    const CameraModeGameLimits& limits = *context->limits;
    PlayerCameraProbe& probe = camera->probe;
    const float reach = context->distance->distance + context->target->minDistance;
    const float extra = camera->probeRadius * 2.0f + 1.0f;
    const Vec4 margin{extra, extra, extra, extra};
    const Vec4 position = cameraModeGame_util_8221EEB8(self->pose.lookAt, 0.0f, self->pose.yaw, reach);
    Vec4 low = Sub(lower(look, position), margin);
    Vec4 high = Add(upper(look, position), margin);
    low.y = look.y - (reach + extra);
    high.y = look.y + (reach + extra);
    if (context->settings->groundSlopeShare != 0.0f)
    {
        const uint32_t count = limits.hasAllSamples ? kSampleCount : limits.nextSample;
        for (uint32_t i = 0; i < count; ++i)
        {
            const Vec4 half{extra, extra + limits.samples[i].depth, extra, extra};
            low = lower(low, Sub(limits.samples[i].position, half));
            high = upper(high, Add(limits.samples[i].position, half));
        }
    }
    GameWorld* const world = probe.world;
    Vec4 targetLow;
    Vec4 targetHigh;
    avatar_GetWorldAabb(probe.target, &targetLow, &targetHigh);
    probe.phantomLow = lower(low, targetLow);
    probe.phantomHigh = upper(high, targetHigh);
    const Vec4 aabb[2] = {probe.phantomLow, probe.phantomHigh};
    if (probe.phantom)
    {
        hkpAabbPhantom_SetAabb(static_cast<HavokAabbPhantom*>(probe.phantom), aabb);
        return;
    }
    constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 208 on the Xbox
    constexpr int32_t kPhantomMemoryClass = 49;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
    auto* const phantom = new (memory) HavokAabbPhantom(aabb, 0);
    phantom->memSizeAndFlags = kPhantomSize;
    probe.phantom = phantom;
    HavokWorldObject_SetUserData(phantom, probe.target);
    hkpWorld_AddPhantom(world->physics.havokWorld, probe.phantom);
}

// 0x822C7708. Keeps the camera's pitch in its limits and shortens the distance when the view is blocked.
void cameraModeGame_Slot6_helper_822C7708(PlayerCamera* camera, CameraModeGame* self, CameraModeGameContext* context,
                                          float stickX, float dt)
{
    PlayerCameraProbe* const probe = &camera->probe;
    CameraModeGamePose& pose = self->pose;
    CameraModeGameLimits& limits = self->limits;
    CameraModeGameMisc& misc = self->state;
    CameraModeValue& shorter = self->values[5];
    const CameraModeValue& pitch = self->values[6];
    const CameraModeGameTarget& target = *context->target;
    const PlayerCameraDistance& distance = *context->distance;
    const Vec4 look = pose.lookAt;
    misc.shortestHoldTime = Max(misc.shortestHoldTime - dt, 0.0f);
    if (!(misc.shortestHoldTime > 0.0f) && (std::fabs(stickX) < kStickMoved || !(misc.stickXAtShortest * stickX > 0.0f)))
    {
        shorter.minimum = 0.0f;
        shorter.maximum = 1.0f;
    }
    const float whole = target.minDistance + distance.distance;
    cameraModeGame_Slot6_helper_822C6AA0(context);
    cameraModeGame_Slot6_helper_822C7C50(camera, self, context);
    cameraModeGame_Slot6_helper_822C6D38(context, probe, dt);
    cameraModeGame_Slot6_helper_822C7090(camera, context, dt);

    const float least = limits.minPitch.current;
    const float most = limits.maxPitch.current < least ? least : limits.maxPitch.current;
    const float limited = WrapPi(Min(Max(pose.pitch, least), most));
    pose.viewPitch += limited - pose.pitch;
    pose.pitch = limited;
    if (limits.allPitchesBlocked && !limits.lookAtBlocked && !misc.isObstructed)
    {
        pose.viewYaw -= misc.stickYaw;
        pose.yaw -= misc.stickYaw;
        SetTarget(shorter, Min(std::fabs(stickX) * 0.1f + shorter.current, 1.0f));
    }

    const Vec4 furthest = cameraModeGame_util_8221EEB8(pose.lookAt, pose.pitch, pose.yaw, whole);
    Step(shorter, dt);
    Vec4 hit{0.0f, 0.0f, 0.0f, 0.0f};
    const int32_t blocked =
        cameraModeGame_util_822BE988(probe, &furthest, 1, &hit, nullptr, 0, camera->probeRadius, look);
    misc.timeSinceShortened += dt;
    const float reach = Length3(Sub(hit, look)) - 0.1f;
    bool pastLimit = false;
    if (pitch.target > pitch.maximum && !limits.atMaxPitch)
    {
        SetTarget(shorter, Min(WrapPi(pitch.target - pitch.maximum) * 0.125f + shorter.current, 1.0f));
        pastLimit = true;
    }
    const auto shorten = [&]
    {
        pose.distance = (1.0f - shorter.current) * distance.distance + target.minDistance;
    };
    shorten();
    if (!blocked || limits.lookAtBlocked)
    {
        if (misc.timeSinceShortened > 0.5f && !pastLimit)
        {
            SetTarget(shorter, 0.0f);
            misc.timeSinceShortened = 0.0f;
        }
        return;
    }

    const Vec4 position = CameraPosition(pose);
    const Vec4 before = CameraPosition(self->lastPose);
    const int32_t toTarget =
        cameraModeGame_util_822BE988(probe, &target.lookAt, 0, nullptr, nullptr, 0, -1.0f, position);
    const int32_t onTheWay = cameraModeGame_util_822BE988(probe, &position, 0, nullptr, nullptr, 0, 0.0f, before);
    const bool touches = cameraModeGame_util_822BEE50(probe, position);
    const float left = reach - target.minDistance;
    if (!(toTarget && (onTheWay || limits.allPitchesBlocked)) && !touches)
        return;
    const float needed = Min(1.0f - Clamp(left / distance.distance, 0.0f, 1.0f), 1.0f);
    if (touches && left < 0.0f && cameraModeGame_Slot6_helper_822C75A8(context, probe))
    {
        shorter.minimum = 1.0f;
        shorter.maximum = 1.0f;
        SetNow(shorter, 1.0f, 1);
        misc.shortestHoldTime = 2.0f;
        misc.stickXAtShortest = stickX;
    }
    SetNow(shorter, Max(needed, shorter.current), 1);
    shorten();
}

// The distance in use blended, and the pose's brought to it; nothing of the gap is left after a frame.
void StepDistance(CameraModeGameContext* context, float dt)
{
    const CameraModeValue* const values = context->values;
    const float from = context->blendFromDistance->distance;
    const float to = context->settings->oncomingDistance * values[10].current + context->wantedDistance->distance;
    context->distance->distance = (to - from) * values[0].current + from;
    CameraModeGamePose& pose = *context->pose;
    const float wanted = (1.0f - values[5].current) * context->distance->distance + context->target->minDistance;
    pose.distance += (1.0f - Math_PowFast(0.0f, dt * kFrameRate)) * (wanted - pose.distance);
}

// 0x822C2B30
void cameraModeGame_Slot6(Object* object, PlayerCamera* camera, WorldPad* pad, float dt, GameWorld* world,
                          Entity* target)
{
    auto* const self = static_cast<CameraModeGame*>(object);
    CameraModeGameFlags& flags = self->flags;
    CameraModeGameMisc& misc = self->state;
    CameraModeValue* const values = self->values;
    CameraModeGamePose& pose = self->pose;
    const float stickX = pad ? Pad_GetCameraStickX(pad) : 0.0f;
    const float stickY = pad ? Pad_GetCameraStickY(pad) : 0.0f;
    Common_util_82273838(camera, camera->controlKind == 2 ? &kTwoDistanceControls : &kThreeDistanceControls, pad);
    self->cameraMode = camera->mode;
    cameraModeGame_Slot6_helper(camera, self, stickX, stickY, dt);
    self->distanceIndex = static_cast<uint8_t>(Common_util_82273EC0(camera, 0));
    flags.distanceChanged = self->lastDistanceIndex != self->distanceIndex || camera->lastForcedDistance != camera->forcedDistance;
    flags.modeChanged = self->lastCameraMode != self->cameraMode;
    flags.targetChanged = self->target.entity != target;
    flags.looksBehind = (camera->frameFlags >> 9) & 1;
    flags.keepsFollowYaw = static_cast<int32_t>(camera->frameFlags & 0x800);
    cameraModeGame_Slot6_helper_822C40A8(camera, self, dt);

    const auto restart = [](CameraModeValue& value)
    {
        SetNow(value, 0.0f, 0);
        SetTarget(value, 1.0f);
    };
    if (flags.distanceChanged || flags.modeChanged || flags.targetChanged)
    {
        // Its isAngle is never set either.
        values[0].riseRate = camera->lastForcedDistance == camera->forcedDistance ? 0.01f : 0.003f;
        restart(values[0]);
        if (flags.modeChanged || flags.targetChanged)
        {
            restart(values[1]);
            if (!misc.followState || flags.targetChanged)
                restart(values[2]);
        }
    }
    if (flags.targetChanged && camera->standInTarget)
        misc.blendsFromStandIn = 1;
    else if (values[2].current >= kDone)
        misc.blendsFromStandIn = 0;
    camera->probe.ignoresSkipDistance = camera->targetIsBrawler == 0;
    if (misc.blendsFromStandIn)
        camera->probe.minSmallVolume = 10.0f;
    if (camera->viewJumped || (flags.wasHeld && !HoldsView(camera)))
        cameraModeGame_shared_822C37D8(camera, self);
    for (const int32_t i : {1, 2, 0, 4, 9, 8, 10})
        Step(values[i], dt);

    if (HoldsView(camera))
    {
        PlayerCameraView& view = camera->modeView;
        const int32_t ease = static_cast<int32_t>(camera->frameFlags & kFlagEaseView);
        view.position = camera->heldPosition;
        Common_util_822BE2D0(camera, &view.extraAngles[1], &view.extraAngles[0], ease, pad, dt, ease ? 55.0f : 0.0f, 45.0f,
                             160.0f);
        view.rotation = camera->heldRotation;
        cameraModeGame_Slot6_helper_822C4D70(camera, self, &view.position, &view.lookAt, &view.rotation, &pose, dt);
    }
    else
    {
        CameraModeGameContext* const context = &self->context;
        cameraModeGame_Slot6_helper_822C4CC0(camera, self);
        cameraModeGame_Slot6_helper_822C4390(camera, context->settings, context, target, &self->target, &self->lastTarget, dt,
                                             flags.wasReset == 0);
        if (camera->viewJumped)
        {
            pose.viewYaw = self->target.angles[1];
            pose.yaw = self->target.angles[1];
            pose.distance = self->wantedDistance.distance;
            pose.lookAt = self->target.lookAt;
            StepDistance(context, dt);
        }
        cameraModeGame_Slot6_helper_822C5028(camera, context, world, dt);
        cameraModeGame_Slot6_helper_822C57D8(context, stickX, dt);
        if (!self->limits.allPitchesBlocked)
            cameraModeGame_Slot6_helper_822C6138(context, stickY, dt);
        StepDistance(context, dt);
        cameraModeGame_Slot6_helper_822C7708(camera, self, context, stickX, dt);
        const Vec4 position = CameraPosition(pose);
        const Vec4 rotation = RotationFrom(pose.viewPitch, pose.viewYaw, 0.0f);
        cameraModeGame_Slot6_helper_822C4D70(camera, self, &position, &pose.lookAt, &rotation, &pose, dt);
    }

    misc.settingsBlend = Min(misc.settingsBlend + dt, 1.0f);
    misc.lastStickX = stickX;
    misc.lastStickY = stickY;
    if (misc.turnTimeLeft == 0.0f)
        misc.turnStartYaw = pose.yaw;
    flags.wasReset = 0;
    flags.frontViewChanged = 0;
    self->lastDistanceIndex = self->distanceIndex;
    self->lastCameraMode = self->cameraMode;
    flags.wasHeld = HoldsView(camera);
    flags.isResetting = 0;
}
} // namespace

// 0x8223DEC0
const ObjectClass* CameraModeGame_GetClass()
{
    static const CameraObjClass objectClass = {{cameraModeGame_GetSize, cameraModeGame_Init, ObjectClass_DoNothing,
                                                ObjectClass_DoNothing, nullptr},
                                               cameraModeGame_Slot5,
                                               cameraModeGame_Slot6,
                                               ObjectClass_DoNothing};
    return &objectClass;
}
