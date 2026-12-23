#pragma once

#include <cmath>
#include <cstdint>

#include "core/math.h"

struct Entity;
struct ObjectClass;
struct PlayerCamera;
struct PlayerCameraProbe;
struct PlayerCameraView;
struct GameWorld;
struct WorldPad;

// The maths the camera modes inline.
namespace camera_modes
{
constexpr float kPi = 3.14159274f;                  // flt_82109804
constexpr float kDegreesToRadians = 0.017453292f;   // flt_820FF5C0
constexpr float kFrameRate = 300.0f;                // flt_820FF2DC

constexpr uint32_t kFlagEaseView = 0x20;   // PlayerCamera::frameFlags's bits
constexpr uint32_t kFlagKeepNear = 0x40;
constexpr uint32_t kFlagHoldView = 0x100;
constexpr int32_t kNearDistance = 2;       // the distance that shows heldPosition and heldRotation

// The angle by whole turns to -pi..pi.
inline float WrapPi(float angle)
{
    const float turns = angle * 0.15915494f;
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns)));
    return static_cast<float>((static_cast<double>(turns) - whole) * 6.2831854820251465);
}

// The angle by whole turns to 0..2pi.
inline float WrapTwoPi(float angle)
{
    const float turns = angle * 0.15915494f;
    const float whole = static_cast<float>(std::nearbyint(static_cast<double>(turns) - 0.49999999));
    return static_cast<float>((static_cast<double>(turns) - whole) * 6.2831854820251465);
}

inline float Max(float a, float b)
{
    return a - b >= 0.0f ? a : b;
}

inline float Min(float a, float b)
{
    return a - b >= 0.0f ? b : a;
}

inline float Clamp(float value, float low, float high)
{
    return Min(Max(value, low), high);
}

inline Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

inline Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

inline Vec4 Scale(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

inline float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline float Length3(const Vec4& v)
{
    return std::sqrt(Dot3(v, v));
}

// The unit quaternion of a pitch, yaw and roll.
inline Vec4 RotationFrom(float pitch, float yaw, float roll)
{
    const float angles[3] = {pitch, yaw, roll};
    return Quat_Normalize(Quat_FromEuler(angles));
}

// The point through the matrix's rows.
inline Vec4 TransformPoint(const Vec4& point, const Matrix44& m)
{
    return Add(Vec3_TransformNormal(point, m), m.r[3]);
}

// Whether the view is held at heldPosition and heldRotation instead of following.
bool HoldsView(const PlayerCamera* camera);
} // namespace camera_modes

// A value eased towards a target between two bounds, 40 bytes.
struct CameraModeValue
{
    float target;    // 0x00, the target
    float current;   // 0x04, the value
    float fallRate;  // 0x08, its rate towards a lower target
    float riseRate;  // 0x0C, and towards a higher one
    float fallDelay; // 0x10, how long until it may fall
    float riseDelay; // 0x14, how long until it may rise
    float change;    // 0x18, its last change
    float minimum;   // 0x1C, min
    float maximum;   // 0x20, max
    int32_t isAngle; // 0x24, set for an angle
};
static_assert(sizeof(CameraModeValue) == 0x28);

// A step between two of a camera's distances, 24 bytes.
struct CameraDistanceStep
{
    uint32_t fromDistances;     // 0x00, the distances it steps from, 1 for any
    uint32_t previousDistances; // 0x04, the distances it had before, 1 for any
    int32_t control;            // 0x08, 1 and 2 the right stick up and down, 3 its button, 4 toDistance's, 5 both
    int32_t trigger;            // 0x0C, 0 when pressed, 1 while held, 3 once held long
    int32_t toDistance;         // 0x10, the distance it steps to
    int32_t unk14;
};

// What steps a camera's distance, and a control of its own: distanceButtonDown's.
struct CameraDistanceControls // 0x82D9CF18
{
    const CameraDistanceStep* steps; // 0x00
    uint32_t stepCount;              // 0x04, how many
    int32_t control;                 // 0x08, as CameraDistanceStep's control and trigger
    int32_t trigger;                 // 0x0C
    uint32_t buttons;                // 0x10, the pad buttons of control 4
    uint32_t extraButtons;           // 0x14, and with them those of control 5
};
extern const CameraDistanceControls kStickDistanceControls;
extern const CameraDistanceControls kTwoDistanceControls;
extern const CameraDistanceControls kThreeDistanceControls;

void cameraModeGame_SetAngle(CameraModeValue* value, float target);                       // 0x8223FB48
void cameraModeGame_shared_helper(CameraModeValue* value, float rate);                    // 0x822BDD30
void cameraModeGame_shared_822BDDA8(CameraModeValue* value, float now, int32_t setTarget); // 0x822BDDA8
float cameraModeGame_shared_821DF5B8(float from, float to, float rate, float time);       // 0x821DF5B8
float cameraModeGame_shared_8223DD20(CameraModeValue* value, float dt);                   // 0x8223DD20, the value

// The angle, or the nearer end when it's outside the arc from low up to high.
float Angle_ClampToArc(float angle, float low, float high);     // 0x823664E0
float Angle_ClampBetween(float angle, float from, float to);    // 0x82366670, the arc being the shorter way round

float Pad_GetCameraStickY(WorldPad* pad);                       // 0x821B4050
void PlayerCamera_GetEuler(const PlayerCamera* camera, float* out); // 0x822C0F50
void cameraModeSpecialised_GetYawPitchFromQuat(const PlayerCameraView* view, float* yaw, float* pitch); // 0x822BE590
void cameraModeGame_util_822BE6D8(PlayerCamera* camera, const uint32_t* cue); // 0x822BE6D8, plays the cue

// Whether the control is held, and whether it was just pressed.
int32_t cameraModeVehicle_util(const PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad,
                               int32_t control, int32_t held); // 0x82273CB8
int32_t cameraModeVehicle_util_82273DB8(const PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad,
                                        int32_t control); // 0x82273DB8
int32_t Common_util_helper_82273B60(PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad,
                                    int32_t distance); // 0x82273B60
int32_t Common_util_helper_822BE750(const PlayerCamera* camera, const CameraDistanceControls* table, const WorldPad* pad,
                                    uint32_t previous); // 0x822BE750
// Steps the camera's distance by the pad; 1 when it changed.
int32_t Common_util_82273838(PlayerCamera* camera, const CameraDistanceControls* table, WorldPad* pad); // 0x82273838
int32_t Common_util_82273EC0(const PlayerCamera* camera, int32_t nearFirst); // 0x82273EC0, the distance's index
// Turns the held view by the right stick, the angles in degrees.
void Common_util_822BE2D0(PlayerCamera* camera, float* yaw, float* pitch, int32_t ease, WorldPad* pad, float dt,
                          float maxYaw, float maxPitch, float speed); // 0x822BE2D0

// Whether the way from from to the point at the angles and distance is blocked, and how far is clear.
bool cameraModeGame_shared(PlayerCameraProbe* probe, float distance, float yaw, float pitch, int32_t pointOnly,
                           float* reach, const Vec4& from); // 0x822BEF80
int32_t cameraModeGame_Slot6_helper_822BF078(PlayerCameraProbe* probe, float distance, float yaw, float pitch,
                                             float minimum, float* reach, const Vec4& from); // 0x822BF078
int32_t cameraModeGame_Slot6_helper_822BF5A8(PlayerCameraProbe* probe, float distance, float yaw, float pitch,
                                             float minimum, float* outYaw, int32_t evenSteps,
                                             const Vec4& from); // 0x822BF5A8
int32_t cameraModeGame_Slot6_helper_822BF190(PlayerCameraProbe* probe, float pitch, float yaw, float distance,
                                             int32_t pointOnly, float* maxPitch, float* minPitch, int32_t* atMax,
                                             int32_t* atMin, int32_t* blocked, float* bestReach, float* bestPitch,
                                             const Vec4& from); // 0x822BF190
int32_t cameraModeGame_Slot6_helper_8225FDF8(PlayerCameraProbe* probe, const Vec4* position, float height,
                                             float* out); // 0x8225FDF8

// The view following the one before: its position, the point it looks at, its rotation, then all of them.
void cameraModeSpecialised_util_822CEB68(const PlayerCameraView* previous, PlayerCameraView* view,
                                         const GameWorld* world, const Entity* entity, float dt,
                                         int32_t snap); // 0x822CEB68
void cameraModeString_Slot6_helper_822CED10(const PlayerCameraView* previous, PlayerCameraView* view, Vec4* offset,
                                            const GameWorld* world, const Entity* entity,
                                            float dt); // 0x822CED10
void cameraModeSpecialised_util_822CEF20(const PlayerCameraView* previous, PlayerCameraView* view,
                                         float dt); // 0x822CEF20
void cameraModeString_Slot6_helper_822CEAB8(const PlayerCameraView* previous, PlayerCameraView* view, Vec4* offset,
                                            const GameWorld* world, const Entity* entity, float dt,
                                            int32_t snap, int32_t followLook); // 0x822CEAB8

const ObjectClass* CameraModeGame_GetClass();        // 0x8223DEC0
const ObjectClass* CameraModeEditor_GetClass();      // 0x822C1A68
const ObjectClass* CameraModeSpecialised_GetClass(); // 0x822C7EC8
const ObjectClass* CameraModeString_GetClass();      // 0x822CB8E0
const ObjectClass* CameraModeVehicle_GetClass();     // 0x822CC310
