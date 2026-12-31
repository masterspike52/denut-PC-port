#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/entity.h"
#include "game/world_path.h"
#include "game/worlds.h"

// How a mind's driving goals steer what they drive: along a path, or straight at a point.

// What a step of driving works from, 0xA0 bytes on the Xbox.
struct MindSteer
{
    Vec4 position{};   // 0x00, where it is
    Vec4 aimPoint{};   // 0x10, the point it heads for
    Vec4 toAimPoint{}; // 0x20, the way there
    Vec4 pathPoint{};  // 0x30, the point ahead on its path
    Vec4 stepMove{};   // 0x40, how far it goes in the step
    Entity* vehicle = nullptr; // 0x50, the vehicle
    Entity* buggy = nullptr;   // 0x54, the buggy
    int32_t vehicleKind = 0;   // 0x58, the vehicle's kind: 0 on wheels, 1 flying, 2 a boat
    float speed = 0.0f;        // 0x5C, its speed in miles an hour, negative backward
    float aimYaw = 0.0f;       // 0x60, the yaw of toAimPoint
    float aimPitch = 0.0f;     // 0x64, its pitch
    float movingYaw = 0.0f;    // 0x68, the yaw of stepMove
    float facingYaw = 0.0f;    // 0x6C, the yaw it faces
    float yawError = 0.0f;     // 0x70, how far it is off aimYaw
    float wantedHeight = 0.0f; // 0x74, the height it wants
    float nextYaw = 0.0f;      // 0x78, the yaw it has to have once it's turnDistance on
    float turnDistance = 0.0f; // 0x7C
    float timeStep = 0.0f;     // 0x80, the world's step
    uint8_t unk84[4]{};
    float pathSpeedLimit = 0.0f; // 0x88, the fastest its path lets it go, 0 for any speed
    float speedScale = 0.0f;     // 0x8C, a scale on its speed
    float gravity = 0.0f;        // 0x90, the world's gravity
    int32_t isOnPath = 0;        // 0x94, set while it's on its path
};

// What driving keeps among a goal's parameters, 0x88 bytes: controllers in the form of a gain, a rate and a sum.
struct MindDrive
{
    int32_t vehicleKind; // 0x00, the vehicle's kind at the last step
    uint8_t unk04[4];
    float turnSpeedLimit;       // 0x08, the speed its turn allows
    float speedError;           // 0x0C, the last speed error
    float speedErrorSum;        // 0x10, those added up
    float wantedSpeed;          // 0x14, the speed it goes for
    float throttle;             // 0x18, the throttle, negative to brake
    float previousAimYaw;       // 0x1C, the last yaw it headed for
    float movingYawError;       // 0x20, how far off that it went
    float facingYawError;       // 0x24, how far off previousAimYaw it faces
    float previousAimPitch;     // 0x28, the last pitch it headed for
    float pitchError;           // 0x2C, and how far off that it went
    float previousWantedHeight; // 0x30, the last height it wanted
    float heightError;          // 0x34, how far below it was
    float heightErrorSum;       // 0x38, those added up
    int32_t unk3C;
    int32_t unk40;
    float throttleGainPart;   // 0x44, throttle's parts from the error and from its rate
    float throttleRatePart;   // 0x48
    float helicopterPitch;    // 0x4C, a helicopter's pitch, and its parts likewise
    float helicopterGainPart; // 0x50
    float helicopterRatePart; // 0x54
    float stuckTime;          // 0x58, how long it has been stuck
    float flippedTime;        // 0x5C, how long it has lain on its back
    float wheelsOffTime;      // 0x60, how long it has had wheels off the ground
    float offPathTime;        // 0x64, how long it has been off its path
    float reverseTime;        // 0x68, how long it has reversed
    float jumpDelay;          // 0x6C, the time until it may jump again
    float obstacleDelay;      // 0x70, the time until it takes obstacles on again after firing at one
    float wantsOvertakeTime;  // 0x74, how long it has wanted to overtake
    float overtakeDelay;      // 0x78, the time until it may
    float overtakingTime;     // 0x7C, how long it has been overtaking or overtaken
    int32_t isBraking;   // 0x80, set while a buggy brakes to get unstuck
    int32_t isReversing; // 0x84, set while a vehicle reverses
};
static_assert(sizeof(MindDrive) == 0x88);

// Steers the pad along the block's path or at the point, no faster than limit unless that's 0. Each gives an
// ActorGoalResult: Failed without what it drives, Done at the path's end.
int32_t entityMindHuman_DriveBuggyOnPath(ActorMind* mind, WorldPathFollower* block, MindDrive* drive, float limit); // 0x82203850
int32_t entityMindHuman_DriveBuggyToPoint(ActorMind* mind, const Vec4* point, MindDrive* drive, float limit,
                                        int32_t unstick);                                              // 0x82539340
int32_t entityMindHuman_SteerItselfToPoint(ActorMind* mind, const Vec4* point, MindDrive* drive,
                                              float limit);                                            // 0x82539640
int32_t entityMindHuman_DriveVehicleToPoint(ActorMind* mind, const Vec4* point, MindDrive* drive,
                                        float limit);                                                  // 0x82539D90
// offPath is how long it may be off the path, 0 for ever; dest a point it reverses to when it's right behind.
int32_t entityMindHuman_DriveVehicleOnPath(ActorMind* mind, WorldPath* path, WorldPathFollower* block,
                                      MindDrive* drive, float limit, float offPath,
                                      const Vec4* dest); // 0x822384D8

int32_t Vehicle_GetTravelKind(const Entity* vehicle); // 0x821DF078, which of its controllers moves it most
// Whether it should reverse: the point is behind it, or near and well to a side.
int32_t MindSteer_ShouldReverse(const MindSteer* steer, const Vec4* dest); // 0x821C2568
void entityMindHuman_CheckStuckBuggy(ActorMind* mind, MindDrive* drive); // 0x822011B0, a stuck buggy
void entityMindHuman_CheckStuckVehicle(ActorMind* mind, WorldPathFollower* block, MindDrive* drive, const MindSteer* steer,
                                   float limit, float offPath); // 0x82238C58, a stuck, flipped or lost vehicle
// The yaw of the path's next turn, looking ahead, and in out how far off it is.
float WorldPathFollower_GetNextTurnYaw(const WorldPathFollower* block, float yaw, float look, float least,
                                    float* out); // 0x82259960
// The furthest point on the path in a straight line from the position.
void WorldPathFollower_GetStraightPoint(const WorldPathFollower* block, Vec4* out, const Vec4& position); // 0x821E3D60
// Whether the line stays between the sides of the segments; hit gets the one it leaves.
int32_t WorldPathSegments_ContainLine(WorldPathSegment* first, const WorldPathSegment* last, WorldPathSegment** hit,
                                        const Vec4& from, const Vec4& to); // 0x821E0498

// Around another on the path, or an obstacle: each moves what steer heads for, and says whether it did.
int32_t MindSteer_OvertakeOnPath(WorldPath* path, WorldPathFollower* block, MindDrive* drive,
                                             MindSteer* steer, float limit, float* speed); // 0x82538308
int32_t entityMindHuman_AvoidObstacles(ActorMind* mind, WorldPath* path, WorldPathFollower* block,
                                             MindDrive* drive, MindSteer* steer, float look); // 0x8224D778
WorldPathFollower* WorldPath_GetFollowerAhead(const WorldPath* path,
                                                     const WorldPathFollower* block); // 0x822D04D8, the one ahead
// Moves the point back inside the segment when it's nearer than 4 to a side.
int32_t WorldPathSegment_KeepInside(const WorldPathSegment* segment, Vec4* point); // 0x822D0D08
// Whether going to aim passes around less sharply than where steer heads for now, or on its other side.
bool MindSteer_IsBetterAim(const MindSteer* steer, const WorldPathSegment* segment, const Vec4& toAim,
                                     const Vec4& position, const Vec4& around, const Vec4& aim); // 0x82539100
WorldPathSegment* WorldPath_FindSegmentAt(const WorldPath* path, WorldPathSegment* segment,
                                                    const Vec4& position); // 0x82235ED8
// Where the line from a to b goes into the upright cylinder and out of it.
int32_t Cylinder_IntersectSegment(const Vec4& a, const Vec4& b, const Vec4& centre, float radius,
                                             float height, Vec4* first, Vec4* second); // 0x8224E018
// Merges the obstacles there's no room between into best; sameSide takes only those on its side of the path.
int32_t MindSteer_MergeObstacles(const MindSteer* steer, InlineArray* list, DriveObstacle* best,
                                             int32_t sameSide); // 0x82538DA8

// The pad's values that turn the drive to its steer: a buggy's (0x825398F8), then a vehicle's by its kind.
void MindDrive_SteerBuggy(MindDrive* drive, const MindSteer* steer, WorldPad* pad, float speed);
void MindDrive_SteerPlaneBuggy(MindDrive* drive, const MindSteer* steer, float* out);     // 0x82539B50
void MindDrive_SteerBoatBuggy(MindDrive* drive, const MindSteer* steer, float* out);     // 0x82539CB8
void MindDrive_SteerVehicle(MindDrive* drive, const MindSteer* steer, WorldPad* pad, float limit); // 0x8253A160
void MindDrive_SteerWheeled(MindDrive* drive, const MindSteer* steer, float* stick);     // 0x8253A478
void MindDrive_ThrottleWheeled(MindDrive* drive, const MindSteer* steer, float* throttle, float* brake,
                                          float limit);                                                // 0x8253A5C0
void MindDrive_SteerPlane(MindDrive* drive, const MindSteer* steer, float* stick);     // 0x8253A8A8
void MindDrive_ThrottlePlane(MindDrive* drive, const MindSteer* steer, float* throttle, float* brake,
                                          float limit);                                                // 0x8253AA38
// 0x8253AC00
void MindDrive_SteerHelicopter(MindDrive* drive, const MindSteer* steer, float* stick, float limit);
void MindDrive_ThrottleHelicopter(MindDrive* drive, const MindSteer* steer, float* throttle,
                                          float* brake);                                               // 0x8253ADC8
void MindDrive_SteerBoat(MindDrive* drive, const MindSteer* steer, float* stick);     // 0x8253AF10
void MindDrive_ThrottleBoat(MindDrive* drive, const MindSteer* steer, float* throttle, float* brake,
                                          float limit);                                                // 0x8253B050
void MindDrive_ThrottleSpecospy(MindDrive* drive, const MindSteer* steer, float* throttle,
                                          float limit); // 0x8253B228, a hovering vehicle's
