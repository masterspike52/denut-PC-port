#include <cmath>

#include "core/vector_constants.h"
#include "game/camera_modes.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/player_camera.h"
#include "game/scene_control.h"
#include "game/worlds.h"

using namespace camera_modes;

namespace
{
constexpr float kBlendRate = 8.0f;            // flt_820FED64
constexpr float kBlendLimit = 2.0f;           // flt_820FF0B0
constexpr float kPitchTooLow = -0.052359879f; // flt_82109B80, 3 degrees under
constexpr float kPitchTooHigh = 0.20943952f;  // flt_82109B8C, 12 over
constexpr float kPitchLowSpan = -0.10471976f; // flt_82109B84
constexpr float kPitchHighSpan = 0.31415927f; // flt_82109B90
constexpr uint32_t kFlagLookBehind = 0x200;   // PlayerCamera::frameFlags's

// A value over the target's speed: atLowSpeed at lowSpeed, atHighSpeed at highSpeed.
struct CameraModeVehicleCurve
{
    float lowSpeed;    // 0x00
    float atLowSpeed;  // 0x04
    float highSpeed;   // 0x08
    float atHighSpeed; // 0x0C

    float At(float speed) const
    {
        return Math_Remap(speed, lowSpeed, highSpeed, atLowSpeed, atHighSpeed);
    }
};

// What the mode keeps to at one of the camera's distances, 52 bytes.
struct CameraModeVehiclePreset
{
    CameraModeVehicleCurve behind; // 0x00, how far behind
    CameraModeVehicleCurve height; // 0x10, how high
    CameraModeVehicleCurve pitch;  // 0x20, the pitch past looking at the target
    float framedPitch;             // 0x30, the pitch the zoom keeps the target's top at
};
static_assert(sizeof(CameraModeVehiclePreset) == 0x34);

// The part of the params the mode copies, 220 bytes.
struct CameraModeVehicleSettings
{
    CameraModeVehiclePreset presets[3]; // 0x00
    float pitchLagInRange;   // 0x9C, what's left of the pitch's gap after a frame, with the pitch in its range
    float pitchLagOutOfRange;   // 0xA0, and out of it
    float yawLag;   // 0xA4, what's left of the yaw's gap
    float rollPerYawGap;   // 0xA8, the roll over the yaw's gap
    float maxRoll;   // 0xAC, the most roll
    float rollCloseShare;   // 0xB0, how much of the roll's gap it closes
    float leadTurnLimit;   // 0xB4, the turn a second that starts the lead
    float slidePerTurn;   // 0xB8, the slide to the side over the turn
    float maxSlide;   // 0xBC, the most slide
    float targetSizeShare;   // 0xC0, how much of the target's size it adds
    int32_t staysOverGround; // 0xC4, set to stay over the ground and level
    int32_t unkC8;
    int32_t invertsPitchLag; // 0xCC, set to take pitchLagInRange and pitchLagOutOfRange as what's closed
    float pullBackShare;     // 0xD0, how much further back it is before the lead
    float slideLag;          // 0xD4, what's left of the slide after a frame
    float leadPerTurn;       // 0xD8, the lead over the target's turn
};
static_assert(sizeof(CameraModeVehicleSettings) == 0xDC);

// A cameraModeVehicle's params, 376 bytes.
struct CameraModeVehicleParams : CameraObjParams
{
    CameraModeVehicleSettings settings; // 0x9C
};
static_assert(sizeof(CameraModeVehicleParams) == 0x178);

// What the mode works on, 396 bytes on the Xbox.
struct CameraModeVehicleState
{
    Vec4 lookAt;               // 0x00, the point it looks at
    Vec4 position;             // 0x10, the camera's position
    Vec4 lastTargetPosition;   // 0x20, the target's position last frame
    Vec4 rotation;             // 0x30, the camera's rotation
    float angles[3];           // 0x40, its angles
    float lastTargetAngles[3]; // 0x4C, the target's angles last frame
    float behind;              // 0x58, how far behind it is
    float height;              // 0x5C, how high
    float sideways;            // 0x60, how far to the side
    float unk64;               // 0x64
    float leadYaw;             // 0x68, the lead's yaw
    float stickYaw;            // 0x6C, the stick's yaw
    float leadShare;           // 0x70, the lead's share, 0 to 1
    float leadShareSpeed;      // 0x74, how fast that changes
    float unk78;               // 0x78
    float lookBehindTime;      // 0x7C, how long the camera has looked behind
    float pullAwayShare;       // 0x80
    float targetDepth;         // 0x88, the target's depth
    float targetHeight;        // 0x8C, and its height
    int32_t snapsToGoal;       // 0x90, set to jump to where it goes
    int32_t keepsTargetInView; // 0x94, set to keep the target in view
    int32_t looksFromFront;    // 0x98, set while it looks from the front
    int32_t wantsFrontView;    // 0x9C, set while the pad asks for that
    int32_t wantedFrontView;   // 0xA0, wantsFrontView last frame
    float reverseTime;         // 0xA4, how long the target has gone backwards
    int32_t returnDistance;    // 0xA8, a distance to go back to
    float time;                // 0xAC, how long the mode has run
    CameraModeVehicleSettings settings; // 0xB0
};

// A cameraModeVehicle, type 22, 464 bytes on the Xbox.
struct CameraModeVehicle : CameraObj
{
    CameraModeVehicleState state; // 0x40
};

// The target this frame, 116 bytes on the Xbox.
struct CameraModeVehicleTarget
{
    Vec4 middle;               // 0x00, its middle
    Vec4 rotation;             // 0x10, its rotation, turned half round x
    float angles[3];           // 0x20, its angles
    Vec4 velocity;             // 0x30, its velocity
    float horizontalSpeed;     // 0x40, its speed across x and z
    float unk44;               // 0x44, 0
    int32_t hasHeightLimit;    // 0x48, 0; set, heightLimit holds the height
    int32_t staysBelowLimit;   // 0x4C, 0; set, from above
    float heightLimit;         // 0x50, 0
    float turnRate;            // 0x54, how fast it turns
    int32_t unk58;             // 0x58, 0
    int32_t isSeenFromFurther; // 0x5C, 0
    float height;              // 0x60, its height
    float depth;               // 0x64, its depth
    float top;                 // 0x68, its top
    float base;                // 0x6C, its base
    Entity* body;              // 0x70, what it rides, or itself
};

// kVehicleCameraFixedSettings: fixed settings; only the fields read are kept.
struct VehicleCameraFixedSettings
{
    int32_t unk0C;        // 0x0C
    float unk30;          // 0x30, the bounds of CameraModeVehicleState::unk64
    float unk34;          // 0x34
    int32_t dropsPitch;   // 0x64, set to drop the pitch
    float closeSizeShare; // 0x88, how much of the target's height distance 8 adds
};
constexpr VehicleCameraFixedSettings kVehicleCameraFixedSettings = {0, 0.008f, 0.016f, 0, 0.0f}; // 0x82107CF0

// How much of a gap is closed when a frame at 300 a second leaves the share.
float Closed(double share, float dt)
{
    return 1.0f - static_cast<float>(std::pow(share, static_cast<double>(dt * kFrameRate)));
}

// 0x822CC2F8. The Xbox gives its own 464 bytes.
void cameraModeVehicle_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(CameraModeVehicle);
    sizes->paramsSize = sizeof(CameraModeVehicleParams);
}

// 0x822CC388
int32_t cameraModeVehicle_Init(Object* object, const ObjCreateParams* params)
{
    CameraModeVehicleState& state = static_cast<CameraModeVehicle*>(object)->state;
    state.snapsToGoal = 1;
    state.leadShare = 1.0f;
    state.leadShareSpeed = 0.0f;
    state.settings = static_cast<const CameraModeVehicleParams*>(params)->settings;
    state.returnDistance = 1;
    state.reverseTime = 0.0f;
    state.lookBehindTime = 0.0f;
    state.time = 0.0f;
    return 1;
}

int32_t ReturnZero(PlayerCamera*, Object*, const CameraObjParams*)
{
    return 0;
}

// 0x822CC498. Steps the camera's distance and takes whether the pad asks for the view from the front.
void cameraModeVehicle_Slot6_helper(CameraModeVehicleState* state, PlayerCamera* camera, WorldPad* pad)
{
    state->wantedFrontView = state->wantsFrontView;
    if (camera->requestedDistance == 1 && state->returnDistance)
    {
        camera->requestedDistance = state->returnDistance;
        state->returnDistance = 1;
    }
    const CameraDistanceControls* const table = &kStickDistanceControls;
    Common_util_82273838(camera, table, pad);
    if (HoldsView(camera))
        return;
    int32_t asked = 0;
    switch (table->trigger)
    {
    case 0:
        asked = cameraModeVehicle_util_82273DB8(camera, table, pad, table->control);
        break;
    case 1:
        asked = cameraModeVehicle_util(camera, table, pad, table->control, 0);
        break;
    case 3:
        asked = cameraModeVehicle_util(camera, table, pad, table->control, 1);
        break;
    default:
        break;
    }
    if (asked)
        state->wantsFrontView = table->trigger ? 1 : !state->wantsFrontView;
    else if (table->trigger == 1)
        state->wantsFrontView = 0;
}

// 0x822CC5A8. Starts from the view applied last.
void cameraModeVehicle_Slot6_helper_822CC5A8(const PlayerCamera* camera, CameraModeVehicleState* state)
{
    state->position = camera->appliedView.position;
    state->rotation = camera->appliedView.rotation;
    QuaternionToAngles(state->rotation, state->angles);
    state->snapsToGoal = 1;
}

// 0x822CCA18
void cameraModeVehicle_Slot6_helper_822CCA18(CameraModeVehicle* self, PlayerCamera* camera,
                                             CameraModeVehicleTarget* out, Entity* target, float dt)
{
    CameraModeVehicleState& state = self->state;
    EntityNode* const parent = target->node.parent;
    Entity* const body = parent && parent->parent ? Entity_FromNode(parent) : target;
    const float scale = body->modelScale * body->scaleZ;
    out->height = body->capsuleHeight * scale;
    out->depth = body->capsuleRadius * scale;
    out->body = body;
    Common_util_82237268(body, &camera->targetShape);

    const bool held = camera->hasHeldView && HoldsView(camera);
    if (held)
    {
        out->middle = camera->heldPosition;
    }
    else
    {
        Vec4 middle = body->capsuleBase;
        middle.y += body->capsuleHeight * 0.5f;
        out->middle = TransformPoint(middle, body->transform);
    }
    out->unk44 = 0.0f;

    float targetAngles[3];
    Common_util_82217FD0(target, targetAngles);
    if (held)
    {
        out->rotation = Quat_Normalize(camera->heldRotation);
    }
    else
    {
        const float forwards = Dot3(body->velocity, Scale(body->transform.r[2], 1.0f / scale));
        state.reverseTime = forwards < -0.5f ? state.reverseTime + dt : 0.0f;
        state.looksFromFront = state.wantsFrontView ? 1 : 0;
        float angles[3];
        Common_util_82217FD0(body, angles);
        state.lookBehindTime = camera->frameFlags & kFlagLookBehind ? state.lookBehindTime + dt : 0.0f;
        Vec4 rotation = body->rotation;
        if (state.lookBehindTime > 0.05f && !camera->viewJumped && !camera->modeJumped)
        {
            state.looksFromFront = state.wantsFrontView;
            rotation = RotationFrom(angles[0], state.lastTargetAngles[1] + kPi, angles[2]);
        }
        out->rotation = Quat_Multiply(rotation, Vec4{1.0f, 0.0f, 0.0f, 0.0f}); // unk_82105F40
    }

    QuaternionToAngles(out->rotation, out->angles);
    out->angles[0] = -targetAngles[0];
    out->angles[1] = WrapTwoPi(out->angles[1]);
    out->angles[2] = WrapTwoPi(out->angles[2]);
    if (camera->viewJumped || camera->modeJumped)
    {
        state.lastTargetPosition = out->middle;
        for (int32_t i = 0; i < 3; ++i)
            state.lastTargetAngles[i] = out->angles[i];
    }
    out->velocity = target->velocity;
    out->heightLimit = 0.0f;
    out->hasHeightLimit = 0;
    out->staysBelowLimit = 0;
    out->horizontalSpeed = std::sqrt(out->velocity.x * out->velocity.x + out->velocity.z * out->velocity.z);
    out->turnRate = WrapPi(out->angles[1] - state.lastTargetAngles[1]) * (1.0f / dt);
    out->isSeenFromFurther = 0;
    out->unk58 = 0;
    if (camera->viewJumped || camera->modeJumped || camera->lastTarget != target)
    {
        state.targetDepth = out->depth;
        state.targetHeight = out->height;
    }
    out->base = camera->targetShape.base.y;
    out->top = out->height + out->base;
}

// 0x822CD498. The stick's yaw; half a turn while the view is from the front.
float cameraModeVehicle_Slot6_helper_822CD498(const CameraModeVehicleState* state, const WorldPad* pad, float dt,
                                              float stick)
{
    const float x = pad ? pad->state.samples[pad->state.latestIndex].rightX : 0.0f;
    const float yaw = state->stickYaw;
    if (state->looksFromFront)
        return state->wantsFrontView ? kPi : WrapTwoPi(WrapPi(kPi - yaw) * 0.05f + yaw);
    if (state->wantedFrontView)
        return 0.0f;
    if (std::fabs(x) > 0.01f)
        return dt * stick * 2.0943952f + yaw;
    return WrapTwoPi(WrapPi(-yaw) * 0.05f + yaw);
}

// 0x822CD648. The camera's height, kept from the target's base up. The Xbox also takes four sines it drops when the
// settings' unk0C is set, and never has unk78 over 0 where it reads it.
void cameraModeVehicle_Slot6_helper_822CD648(CameraModeVehicleState* state, const VehicleCameraFixedSettings* settings,
                                             const CameraModeVehicleTarget* target, float height, float dt)
{
    const float share = Clamp(target->horizontalSpeed * 0.033333335f, 0.0f, 1.0f);
    if (target->unk44 > 4.0f && !target->hasHeightLimit)
    {
        state->pullAwayShare = 0.0f;
        state->unk78 = 0.0f;
    }
    else if (state->unk78 != 0.0f)
    {
        state->unk78 = 0.0f;
    }
    else if (state->pullAwayShare > 0.0f)
    {
        state->pullAwayShare = Max(state->pullAwayShare - Min(share, 0.25f) * dt * 4.0f, 0.0f);
    }

    const float lowest = target->base + 1.0f;
    const float highest = Max(height * 10.0f + target->top, lowest);
    const float step = state->position.y >= lowest + 1.0f ? -(dt * 0.2f) : dt * 0.2f;
    state->unk64 = Clamp(state->unk64 + step, settings->unk30, settings->unk34);
    float y = Min(Max(state->height + target->top, lowest), highest);
    if (state->pullAwayShare != 0.0f)
        y = Max(y, state->pullAwayShare * 12.0f + target->middle.y + state->height);
    if (target->hasHeightLimit)
        y = target->staysBelowLimit ? Min(y, target->heightLimit - 1.0f) : Max(y, target->heightLimit + 1.0f);
    state->position.y = Max(y, lowest);
}

// 0x822CD8D0. How far behind, how high and the pitch, by the target's speed.
void cameraModeVehicle_Slot6_helper_822CD8D0(const CameraModeVehicleState* state,
                                             const CameraModeVehiclePreset* preset, int32_t distance,
                                             const CameraModeVehicleTarget* target, const VehicleCameraFixedSettings* settings,
                                             float* behind, float* height, float* pitch)
{
    *behind = preset->behind.At(target->horizontalSpeed);
    *height = preset->height.At(target->horizontalSpeed);
    *pitch = preset->pitch.At(target->horizontalSpeed);
    const float sizeShare = distance == 8 ? settings->closeSizeShare : 1.0f;
    if (settings->dropsPitch)
        *pitch = 0.0f;
    if (state->pullAwayShare > 0.0f)
        *behind = Max(*behind, state->pullAwayShare * 24.0f);
    if (target->isSeenFromFurther)
    {
        *behind *= 1.5f;
        *height *= 1.25f;
    }
    const CameraModeVehicleSettings& own = state->settings;
    *height += target->height * own.targetSizeShare * sizeShare;
    *behind = (own.pullBackShare + 1.0f - state->leadShare * own.pullBackShare) * *behind + state->targetDepth * own.targetSizeShare;
}

// 0x822CDA10. Eases a pitch and roll; share is what's left of the pitch's gap at 300 frames a second.
void cameraModeVehicle_Slot6_helper_822CDA10(float* angles, float roll, float pitch, float share, float rollShare,
                                             float maxRoll, float dt)
{
    const float wanted = Clamp(roll, -maxRoll, maxRoll);
    angles[0] = WrapTwoPi(WrapPi(pitch - angles[0]) * Closed(share, dt) + angles[0]);
    angles[2] = WrapTwoPi(WrapPi(wanted - angles[2]) * rollShare + angles[2]);
}

// 0x822CDB40. The rotation from the angles, the yaw turned by the stick and the lead.
void cameraModeVehicle_Slot6_helper_822CDB40(CameraModeVehicleState* state, const float* angles)
{
    state->rotation = RotationFrom(WrapTwoPi(angles[0]), WrapTwoPi(state->stickYaw + state->leadYaw + angles[1]),
                                WrapTwoPi(angles[2]));
}

// 0x822CE058. The held view, with the mode set to start again from it.
void cameraModeVehicle_Slot6_helper_822CE058(PlayerCamera* camera, CameraModeVehicleState* state,
                                             const CameraModeVehicleTarget* target, WorldPad* pad, int32_t ease,
                                             float dt, float* yaw, float* pitch)
{
    state->position = target->middle;
    state->rotation = target->rotation;
    QuaternionToAngles(target->rotation, state->angles);
    state->lookAt = target->middle;
    Common_util_822BE2D0(camera, yaw, pitch, ease, pad, dt, 75.0f, 60.0f, 160.0f);
    camera->modeView.rotation = camera->heldRotation;
    state->behind = 0.1f;
    state->height = target->unk44;
    state->sideways = 0.0f;
    state->leadYaw = 0.0f;
    state->stickYaw = 0.0f;
    state->leadShare = 1.0f;
    state->leadShareSpeed = 0.0f;
    state->unk78 = 0.0f;
    state->pullAwayShare = 0.0f;
}

// How much of the pitch's gap is left: pitchLagInRange with it in range, and pitchLagOutOfRange well out of it.
float PitchShare(const CameraModeVehicleSettings& settings, float gap)
{
    const float spread = settings.pitchLagOutOfRange - settings.pitchLagInRange;
    if (gap < kPitchTooLow)
    {
        const float past = gap - kPitchTooLow;
        return past <= kPitchLowSpan ? settings.pitchLagOutOfRange : spread * (past * -9.5492964f) + settings.pitchLagInRange;
    }
    if (gap <= kPitchTooHigh)
        return settings.pitchLagInRange;
    const float past = gap - kPitchTooHigh;
    return past >= kPitchHighSpan ? settings.pitchLagOutOfRange : spread * (past * 3.1830988f) + settings.pitchLagInRange;
}

// 0x822CE238
void cameraModeVehicle_Slot6_helper_822CE238(const CameraModeVehiclePreset* preset, int32_t distance,
                                             CameraModeVehicleState* state, const CameraModeVehicleTarget* target,
                                             const WorldPad* pad, float stick, float dt)
{
    const CameraModeVehicleSettings& settings = state->settings;
    float wantedYaw = target->angles[1];
    const float oldPitch = state->angles[0];
    const float oldYaw = state->angles[1];
    float behind;
    float height;
    float extraPitch;
    cameraModeVehicle_Slot6_helper_822CD8D0(state, preset, distance, target, &kVehicleCameraFixedSettings, &behind, &height,
                                            &extraPitch);
    if (state->snapsToGoal)
    {
        state->behind = behind;
        state->height = height;
        state->sideways = 0.0f;
    }
    else
    {
        const float closed = Closed(0.9947999999858439, dt);
        state->behind += closed * (behind - state->behind);
        state->sideways *= settings.slideLag;
        state->height += closed * (height - state->height);
    }
    if (target->unk58)
    {
        const float yaw = Math_Atan2(target->middle.x - state->position.x, state->position.z + target->middle.z);
        wantedYaw = WrapTwoPi(WrapPi(yaw - wantedYaw) * (1.0f - state->leadShare) + wantedYaw);
    }

    const float gap = WrapPi(wantedYaw - oldYaw);
    const float roll = gap * settings.rollPerYawGap;
    const float turn = Clamp(Closed(settings.yawLag, dt) * gap, -(dt * kPi), dt * kPi);
    const float yaw = WrapTwoPi(oldYaw + turn);
    if (std::fabs(turn) > settings.leadTurnLimit * dt || target->unk58)
        state->leadShareSpeed -= dt * kBlendRate;
    else
        state->leadShareSpeed += dt * kBlendRate;
    state->leadShareSpeed = Clamp(state->leadShareSpeed, -kBlendLimit, kBlendLimit);
    state->leadShare = Clamp(state->leadShareSpeed * dt + state->leadShare, 0.0f, 1.0f);

    float lead = Clamp(target->turnRate, -2.0f, 2.0f) * (settings.leadPerTurn * state->leadShare);
    if (target->unk58)
        lead *= state->leadShare;
    if (!state->snapsToGoal)
        lead = WrapTwoPi(Closed(0.9979199767112732, dt) * WrapPi(lead - state->leadYaw) + state->leadYaw);
    state->leadYaw = lead;
    state->stickYaw = cameraModeVehicle_Slot6_helper_822CD498(state, pad, dt, stick);
    const float slide =
        Clamp((1.0f - state->leadShare) * turn * (settings.slidePerTurn / dt), -settings.maxSlide, settings.maxSlide);
    state->sideways += Closed(0.9919999996200204, dt) * (slide - state->sideways);

    const float around[3] = {settings.staysOverGround ? 0.0f : oldPitch, state->stickYaw + yaw, 0.0f};
    const Vec4 offset = Common_util_82234CA8(around, Vec4{state->sideways, state->height, state->behind, 0.0f});
    state->position.x = target->middle.x + offset.x;
    state->position.z = target->middle.z + offset.z;
    if (settings.staysOverGround && !target->hasHeightLimit && !target->staysBelowLimit)
        cameraModeVehicle_Slot6_helper_822CD648(state, &kVehicleCameraFixedSettings, target, height, dt);
    else
        state->position.y = target->middle.y + offset.y;

    const Vec4 top = Common_util_82234CA8(around, Vec4{0.0f, state->height, state->targetDepth, 0.0f});
    const float down = state->position.y - (target->middle.y + top.y);
    const float pitch = Math_Atan2(-down, state->behind) + extraPitch;
    state->lookAt = target->middle;
    float share = PitchShare(settings, WrapPi(pitch - oldPitch));
    if (settings.invertsPitchLag)
        share = 1.0f - share;
    float angles[3] = {oldPitch, yaw, state->angles[2]};
    if (state->snapsToGoal)
    {
        angles[0] = pitch;
        angles[2] = 0.0f;
    }
    else
    {
        cameraModeVehicle_Slot6_helper_822CDA10(angles, roll, pitch, share, settings.rollCloseShare, settings.maxRoll, dt);
    }
    cameraModeVehicle_Slot6_helper_822CDB40(state, angles);
    for (int32_t i = 0; i < 3; ++i)
        state->angles[i] = angles[i];
}

// 0x822CE850. Scales the preset's distances until the target's near and far edges fit the view.
void cameraModeVehicle_Slot6_helper_822CE850(const PlayerCamera* camera, CameraModeVehicleState* state)
{
    CameraModeVehiclePreset& preset = state->settings.presets[static_cast<uint8_t>(Common_util_82273EC0(camera, 1))];
    const Vec4& base = camera->targetShape.base;
    Vec4 direction = Vec3_Normalize(Sub(base, state->position));
    direction.y = 0.0f;
    const Vec4 across = Scale(direction, camera->targetShape.radius);
    float nearPitch = 0.0f;
    float farPitch = 0.0f;
    Vector3_PitchAngle(&nearPitch, Sub(Sub(base, across), state->position));
    Vec4 farTop = Add(base, across);
    farTop.y += state->targetHeight;
    Vector3_PitchAngle(&farPitch, Sub(farTop, state->position));

    const float pitch = state->angles[0];
    const float tall = std::fabs(WrapPi(nearPitch - farPitch));
    const float past = WrapPi(WrapPi(nearPitch + pitch) - preset.framedPitch);
    const float grow = Math_Remap(WrapPi(pitch + 1.0f), 0.1f, 0.0f, 0.0f, 1.0f) * 0.01f;
    float scale = 1.0f;
    if (grow == 0.0f || past > 0.0f)
        scale = past * 0.1f + 1.0f;
    else if (preset.behind.atLowSpeed >= 2.0f && preset.behind.atLowSpeed < 50.0f)
        scale = grow + 1.0f;
    if (tall >= 1.0f && scale < 1.0f)
        scale = Math_Remap(tall, 1.0f, 1.1f, 1.0f, 1.1f);
    preset.behind.atLowSpeed *= scale;
    preset.behind.atHighSpeed *= scale;
}

// 0x822CC710
void cameraModeVehicle_Slot6(Object* object, PlayerCamera* camera, WorldPad* pad, float dt, GameWorld*,
                             Entity* target)
{
    auto* const self = static_cast<CameraModeVehicle*>(object);
    CameraModeVehicleState& state = self->state;
    PlayerCameraView& view = camera->modeView;
    const float stick = pad ? Pad_GetCameraStickX(pad) : 0.0f;
    state.time += dt;
    state.keepsTargetInView = 1;
    if (camera->modeJumped)
        cameraModeVehicle_Slot6_helper_822CC5A8(camera, &state);
    if (pad)
    {
        if (HoldsView(camera))
            state.snapsToGoal = 1;
        cameraModeVehicle_Slot6_helper(&state, camera, pad);
    }
    CameraModeVehicleTarget now;
    cameraModeVehicle_Slot6_helper_822CCA18(self, camera, &now, target, dt);
    if (camera->viewJumped)
    {
        state.snapsToGoal = 1;
        view.rotation = now.rotation;
        state.rotation = now.rotation;
        QuaternionToAngles(now.rotation, state.angles);
    }
    if (HoldsView(camera))
    {
        cameraModeVehicle_Slot6_helper_822CE058(camera, &state, &now, pad,
                                                static_cast<int32_t>(camera->frameFlags & kFlagEaseView), dt,
                                                &view.extraAngles[1], &view.extraAngles[0]);
    }
    else
    {
        const int32_t index = static_cast<uint8_t>(Common_util_82273EC0(camera, 1));
        cameraModeVehicle_Slot6_helper_822CE238(&state.settings.presets[index], camera->distance, &state, &now, pad, stick,
                                                dt);
        if (state.keepsTargetInView)
            cameraModeVehicle_Slot6_helper_822CE850(camera, &state);
    }
    state.lastTargetPosition = now.middle;
    for (int32_t i = 0; i < 3; ++i)
        state.lastTargetAngles[i] = now.angles[i];
    view.position = state.position;
    view.rotation = state.rotation;
    view.lookAt = state.lookAt;
    view.velocity = now.velocity;
    state.snapsToGoal = 0;
}
} // namespace

// 0x822CC310
const ObjectClass* CameraModeVehicle_GetClass()
{
    static const CameraObjClass objectClass = {
        {cameraModeVehicle_GetSize, cameraModeVehicle_Init, ObjectClass_DoNothing, ObjectClass_DoNothing, nullptr},
        ReturnZero,
        cameraModeVehicle_Slot6,
        ObjectClass_DoNothing};
    return &objectClass;
}
