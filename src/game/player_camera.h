#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/camera.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/scene_control.h"
#include "game/worlds.h"

struct Entity;
struct LevelScript;
struct PlayerCamera;
struct WorldPad;

// The right stick's state PlayerCamera keeps for its modes, 36 bytes on the Xbox.
struct PlayerCameraStick
{
    int32_t isHeld;          // 0x00, set while the stick's button (0x80) is held
    int32_t wasTapped;       // 0x04, set the frame it is let go before isLongHold
    float heldTime;          // 0x08, how long it has been held
    int32_t isLongHold;      // 0x0C, set once it has been held past 0.5
    int32_t startedLongHold; // 0x10, set the frame isLongHold is
    int32_t flick;           // 0x14, the flick entityMindPlayer_util_helper saw: 1 or -1 for a side, 2 for a hold
    float pushedTime;        // 0x18, how long the stick's x has been past 0.1
    float sinceLeft;         // 0x1C, since it was last past -0.9
    float sinceRight;        // 0x20, and past 0.9
};

// A placement of the camera, 0x70 bytes on the Xbox.
struct PlayerCameraView
{
    Vec4 position;       // 0x00, the position
    Vec4 velocity;       // 0x10, the position's velocity
    Vec4 rotation;       // 0x20, the rotation, a quaternion
    Vec4 lookAt;         // 0x30, the point it looks at
    Vec4 lookAtVelocity; // 0x40, that point's velocity
    float yawChange;   // 0x50, cameraModeSpecialised_util_822CEF20 eases it to 3 times its yaw's change
    float pitchChange; // 0x54, and this to 5 times its pitch's
    float extraAngles[3]; // 0x58, angles turning rotation further
    uint8_t unk64[0xC];
};

// The collision probe the camera modes cast with; PlayerCamera's probe.
struct PlayerCameraProbe
{
    Vec4 castTarget;         // 0x00, the point probes cast to: the camera's target point
    Vec4 targetPosition;     // 0x10, the target's position
    int32_t targetIsBrawler; // 0x20, set while the target has type 385
    uint8_t unk24[0xC];
    Vec4 hitPoint;     // 0x30, the last hit's point
    Vec4 skippedPoint; // 0x40, a point a small body around it is skipped for
    Vec4 phantomLow;   // 0x50, the box phantom covers, min
    Vec4 phantomHigh;  // 0x60, and max
    int32_t isUpdatingMode; // 0x70, set during entityMindPlayer_util_822C0448's mode update
    int32_t usesPhantom;    // 0x74, phantom is only cast through while set
    int32_t isEnabled;      // 0x78, nothing is cast while clear
    float radius;           // 0x7C, the sphere's radius
    float skipDistance;     // 0x80, bodies closer than this to targetPosition are skipped without ignoresSkipDistance
    Entity* target;         // 0x84, skipped: the target
    Entity* alsoSkipped;    // 0x88, skipped too
    uint8_t unk8C[4];
    Vec4 targetVelocity; // 0x90, the target's velocity
    GameWorld* world;    // 0xA0, the target's world
    uint8_t unkA4[0xC];
    CastHit hit;                 // 0xB0, the last hit
    int32_t ignoresSkipDistance; // 0x130
    float minSmallVolume;        // 0x134, the smallest box volume of a body with property 8209 that still blocks
    float minVolume;             // 0x138, and of any other
    InlineArray hits;            // 0x13C, every hit's point and normal, 32-byte elements
    Entity* followed;            // 0x150, skipped: what the camera follows
    void* phantom;               // 0x154, an hkpAabbPhantom casts go through while they fit its box
    InlineArray skippedEntities; // 0x158, the entities skipped, filled per cast
    uint8_t unk16A[6];
};

// An entry of a PlayerCamera's mode table, 36 bytes on the Xbox.
struct PlayerCameraModeEntry
{
    char name[0x20];  // 0x00, the mode's name, from off_82D9CCB8
    AssetId paramsId; // 0x20, its params asset
};

// A camera settings asset: the mode table and the second asset's ids, then what PlayerCamera_Create copies.
struct PlayerCameraSettings
{
    AssetId modeTableId;     // 0x00, the mode table, 36-byte PlayerCameraModeEntry records
    AssetId distanceTableId; // 0x04, 16-byte PlayerCameraDistance records
    float probeRadius;       // 0x08, the camera's and the probe's radius
    uint8_t controlKind;     // 0x0C, the camera's
    uint8_t unk0D[3];
    float splitScreenScale; // 0x10, what cameraModeGame scales a distance by on a split screen
    // 0x14, from the target's size at smallTargetSize to largeTargetSize it scales one by smallTargetScale to
    // largeTargetScale
    float smallTargetSize;
    float largeTargetSize;  // 0x18
    float smallTargetScale; // 0x1C
    float largeTargetScale; // 0x20
    int32_t cues[6];        // 0x24, the camera's closerCue, furtherCue and enterNearCue to endFreeViewCue, in order
};

// How far a mode keeps the camera, an entry of PlayerCamera's distanceTable.
struct PlayerCameraDistance
{
    int32_t id;      // 0x00, its id
    float distance;  // 0x04, the distance
    float pitch;     // 0x08, the pitch the camera stands at
    float viewPitch; // 0x0C, the pitch it looks at
};
static_assert(sizeof(PlayerCameraDistance) == 0x10);

// The camera PlayerCamera_Create (0x822BFC38) makes for a player, or for a replay; 0x5A0 bytes on the Xbox.
struct PlayerCamera
{
    int32_t modeCount;                // 0x00, the entries in modeTable
    int32_t distanceCount;            // 0x04
    void* settings;                   // 0x08, its asset
    PlayerCameraModeEntry* modeTable; // 0x0C, the mode table
    void* distanceTable;              // 0x10
    uint8_t unk14[0xC];
    Camera camera;      // 0x20
    uint8_t unkEC[4];
    float probeRadius;    // 0xF0, from the asset
    int32_t isAdded;      // 0xF4, set while camera is added; WorldHook2_helper_82517BE0 removes it then
    Entity* lastTarget;   // 0xF8, the target last frame
    Entity* target;       // 0xFC, the target
    Entity* probeSkipped; // 0x100, what the probe skips besides the target, for a frame
    float modeTime;       // 0x104, the time since the mode changed
    int32_t isBlending;   // 0x108, set while the view blends from blendStart
    int32_t viewJumped;   // 0x10C, set when the view jumped: no blend, and a new segment for the world
    int32_t modeJumped;   // 0x110, likewise, for the mode
    float lastStickX;     // 0x114, the right stick last frame
    float lastStickY;     // 0x118
    PlayerCameraStick stick; // 0x11C
    int32_t distanceButtonDown;   // 0x140, set while the distance table's own button is down
    int32_t allowsDistanceButton; // 0x144, 1 from PlayerCamera_Create; clear, distanceButtonDown stays clear
    uint8_t controlKind;          // 0x148, from the asset
    uint8_t unk149[3];
    int32_t mode;               // 0x14C, the mode
    int32_t requestedMode;      // 0x150, a mode asked for this frame, 1 to 25
    Entity* standInTarget;      // 0x154, a target that stands in for this frame
    int32_t forcedDistance;     // 0x158
    int32_t lastForcedDistance; // 0x15C, forcedDistance last frame
    uint32_t userDistance;      // 0x160, from the player's setting: 8, 16 or 32
    int32_t requestedDistance;  // 0x164, 2 for the frame frameFlags has 0x100, else 1
    int32_t distance;           // 0x168, the distance in use: 8, 16 or 32, or 2, which keeps the view from blending
    int32_t previousDistance;   // 0x16C, the one before
    int32_t distanceChanged;    // 0x170, set for the frame distance changed
    int32_t changeWasRequested; // 0x174, set when that change was to requestedDistance
    Object* modeObject;         // 0x178, the mode object
    uint8_t unk17C[4];
    TargetShape targetShape; // 0x180, the target's shape
    Vec4 lookPoint;           // 0x1C0, the point the camera looks at
    Vec4 heldPosition;        // 0x1D0, the position while distance is 2
    Vec4 heldRotation;        // 0x1E0, and the rotation
    Vec4 forcedPosition;      // 0x1F0, a position set for a frame with forcesPosition
    Vec4 forcedRotation;      // 0x200, a rotation, with forcesRotation
    Vec4 forcedVelocity;      // 0x210, with forcesVelocity
    Vec4 forcedLookAt;        // 0x220, a point to look at, with forcesLookAt
    Vec4 framedLow;           // 0x230, a box min objective kind 24 grows offline
    Vec4 framedHigh;          // 0x240, its max
    uint32_t frameFlags;      // 0x250, flags for a frame; 0x100 holds the view
    int32_t usesArm;          // 0x254, set to put cameraModeSpecialised's view on an arm behind the target
    int32_t levelsArm;        // 0x258, set, as levelsArmForFlip, to level that arm
    int32_t levelsArmForFlip; // 0x25C
    int32_t forcesPosition;   // 0x260
    int32_t forcesRotation;       // 0x264
    int32_t forcesVelocity;       // 0x268
    int32_t forcesLookAt;         // 0x26C, the update leaves it set
    int32_t hasHeldView;          // 0x270
    int32_t forcedPositionBefore; // 0x274, forcesPosition last frame
    int32_t hasFramedBox;         // 0x278, set once framedLow and framedHigh hold a box
    int32_t targetIsNotBrawler;   // 0x27C, set while the target hasn't type 385
    int32_t targetIsBrawler;      // 0x280, set while it has
    int32_t hadStandIn;           // 0x284, set the frame after standInTarget stood in
    int32_t takesSeatAngles;      // 0x288, set to take the target's angles from seatAngles while targetIsBrawler is
    float seatAngles[3];          // 0x28C
    uint8_t unk298[8];
    int32_t targetOverWater;    // 0x2A0, whether the entity followed is over water
    int32_t cameraOverWater;    // 0x2A4, whether the camera is
    float targetWaterHeight;    // 0x2A8, the water's height at the entity followed
    float cameraWaterHeight;    // 0x2AC, and at the camera
    int32_t targetIsDeep;       // 0x2B0, set once the entity followed is 3 under the water, and kept down to 1 under
    int32_t cameraWaterHitKind; // 0x2B4, set when the camera's water hit reports 1
    uint8_t unk2B8[8];
    PlayerCameraView blendStart;  // 0x2C0, the view blended from
    PlayerCameraView modeView;    // 0x330, the view the mode makes
    PlayerCameraView appliedView; // 0x3A0, the view applied
    PlayerCameraProbe probe; // 0x410
    int32_t furtherCue;     // 0x580, from the asset, as are the five after it
    int32_t closerCue;      // 0x584
    int32_t enterNearCue;   // 0x588
    int32_t leaveNearCue;   // 0x58C
    int32_t freeViewCue;    // 0x590
    int32_t endFreeViewCue; // 0x594
    uint8_t unk598[8];
};

float Math_EaseInOutSine(float t);                                           // 0x82368170
float Pad_GetCameraStickX(WorldPad* pad);                                    // 0x821B42B8
int32_t entityMindPlayer_util_helper(PlayerCameraStick* stick, WorldPad* pad, float dt); // 0x821B4128
// The rotation that looks from from to to.
void cameraModeString_util(const Vec4* from, const Vec4* to, Vec4* rotation); // 0x822BDE00

// The probe's casts and its hit test. With to, a sphere of radius (the probe's own when negative) is swept from
// from to to, else tested at from; a radius of 0 casts a ray.
int32_t cameraModeGame_util_822BE988(PlayerCameraProbe* probe, const Vec4* to, int32_t blockingOnly, Vec4* hitPoint,
                                     int32_t* blocking, int32_t unk, float radius, const Vec4& from); // 0x822BE988
bool cameraModeGame_util_822BEE50(PlayerCameraProbe* probe, const Vec4& point);                  // 0x822BEE50
bool cameraModeGame_util_helper(const PlayerCameraProbe* probe, const Vec4* to, float radius,
                                const Vec4& from); // 0x822BF768
// Whether a body the probe hit blocks it.
bool hkpWorldRayCaster_util(PlayerCameraProbe* probe, Entity* userData, void* entity); // 0x821C7690
void Common_util_82216F80(void* entity, Vec4* min, Vec4* max);                       // 0x82216F80

int32_t entityMindPlayer_util_helper_822C10A8(PlayerCamera* camera, int32_t mode); // 0x822C10A8
void entityMindPlayer_util_helper_822C1240(PlayerCamera* camera, const PlayerCameraView* view); // 0x822C1240
void entityMindPlayer_util_helper_822C1798(PlayerCamera* camera);                   // 0x822C1798
void entityMindPlayer_util_helper_822C1928(PlayerCamera* camera, WorldPad* pad);    // 0x822C1928
void entityMindPlayer_util_helper_82528EA8(PlayerCamera* camera, Entity* target);   // 0x82528EA8
bool entityMindPlayer_util_helper_82265A00(GameWorld* world, const PlayerCamera* camera); // 0x82265A00
// The camera's update: its mode moves the view towards the target, which it then applies.
bool entityMindPlayer_util_822C0448(PlayerCamera* camera, WorldPad* pad, int32_t mode, GameWorld* world,
                                    Entity* target, Entity* follow, float dt); // 0x822C0448
void WorldHook7_helper_82522E48(LevelScript* script); // 0x82522E48, moves the replay camera

// Makes a camera from the settings asset at the position and angles, with a segment in the current world.
PlayerCamera* PlayerCamera_Create(const char* name, const AssetId* settings, const Vec4* position,
                                  const float* angles); // 0x822BFC38
void PlayerCamera_Destroy(PlayerCamera** camera);       // 0x822C0310, clears the pointer
// Turns the camera to the angles.
void entityMindPlayer_util_822C0A90(PlayerCamera* camera, const float* angles); // 0x822C0A90
