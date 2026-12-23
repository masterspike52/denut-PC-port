#include "game/state_drive.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

#include "core/asset_id.h"
#include "core/caff.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/string_util.h"
#include "game/actor_body.h"
#include "game/actor_body_reach.h"
#include "game/actor_drone.h"
#include "game/actor_mind.h"
#include "game/actor_net_object.h"
#include "game/actor_net_states.h"
#include "game/avatar_callouts.h"
#include "game/avatar_messages.h"
#include "game/body_actions.h"
#include "game/entity_math.h"
#include "game/entity_states.h"
#include "game/entity_strategy.h"
#include "game/ingame_view.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/multiplayer.h"
#include "game/object_grid.h"
#include "game/player_camera.h"
#include "game/script_conditions.h"
#include "game/state_attack.h"
#include "game/state_common.h"
#include "game/state_ground.h"
#include "game/state_util.h"
#include "game/ui.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_class.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_block_messages.h"
#include "game/vehicle_block_net_object.h"
#include "game/vehicle_flight.h"
#include "game/vehicle_messages.h"
#include "game/vehicle_placement.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_query.h"
#include "game/worlds.h"

using namespace actor_state;

namespace
{
constexpr uint32_t kFloorCounters = 63;
constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // kDefaultAngles
constexpr float kStickMoved = 0.1f;
constexpr int32_t kBlockKinds = 45;
constexpr uint32_t kReachButton = 0x200;
constexpr uint32_t kProperty2017 = 0x2017; // on the vehicle's body while it goes faster than fastSpeedMph
constexpr float kSlowSq = 225.0f;          // the speed squared up to which it counts as stopped

// Bits of a vehicle's vehicleState, a block's flags and a vehicle's vehicleFlags.
constexpr uint32_t kVehicle1 = 0x1;
constexpr uint32_t kVehicle8 = 0x8;
constexpr uint32_t kVehicle20 = 0x20;
constexpr uint32_t kVehicle400 = 0x400;
constexpr uint32_t kVehicle2000 = 0x2000;
constexpr uint32_t kVehicle8000 = 0x8000;
constexpr uint32_t kVehicle2000000 = 0x2000000;
constexpr uint32_t kVehicle8000000 = 0x8000000;
constexpr uint32_t kSeat1 = 0x1;
constexpr uint32_t kSeat20 = 0x20;
constexpr uint32_t kSeat40 = 0x40;
constexpr uint32_t kSeat80 = 0x80;
constexpr uint32_t kSeatTaken = 0x100;    // by one that isn't the driver
constexpr uint32_t kVehicleDriven = 0x800;

enum DriveVehiclePhase : int32_t
{
    kDriveNone = 0,
    kDriveWaits = 1, // for the seat to be its own
    kDriveGetsIn = 2,
    kDriveSits = 3,
    kDriveGetsOut = 4,
};
// What it plays while it sits.
enum DriveVehicleMode : int32_t
{
    kSitNone = 0,
    kSitSteers = 1,
    kSitReverses = 2, // reverseStage is how far through its three animations that is
    kSitReacts = 3,
    kSitIdles = 4,
    kSitLeans = 5, // from a hard change of speed
    kSitPlaysOnce = 6,
};

// An entry of its reachBeams: the beam to a body in reach, 12 bytes on the Xbox.
struct ReachBeam
{
    GravityGunBeam* beam; // 0x00
    Entity* target;       // 0x04
    int32_t inReach;      // 0x08, set while it's still in reach
};

// What its entity's driveRulesId names: when it's put out of the vehicle, a time of 0 for never.
struct DriveVehicleRules
{
    int32_t outcome;       // 0x00, 1 puts it out, 2 only marks the driver's isDriveOffPath
    float singleBlockTime; // 0x04, the time with a single block left
    float lostDriveTime;   // 0x08, and with less drive than it started with
    uint8_t impactsHurt;   // 0x0C, set, impacts hurt it
    uint8_t unk0D[3];
    float underWaterTime;    // 0x10, the time under water
    float tippedTime;        // 0x14, and tipped over
    float tippedLimit;       // 0x18, by this much
    int32_t tipsAtAnySpeed;  // 0x1C, set, at any speed
    float stillTime;         // 0x20, the time with the vehicle's flag 0x8000
    float knockOutImpact;    // 0x24, how hard an impact does
    float missingBlocksTime; // 0x28, the time with fewer than minBlockCounts's blocks
    uint8_t minBlockCounts[kBlockKinds]; // 0x2C, per kind
};

struct EntityStateDriveVehicle : ActorState
{
    int32_t phase;             // 0x60, a DriveVehiclePhase
    int32_t mode;              // 0x64, a DriveVehicleMode
    int32_t reverseStage;      // 0x68, 1 to 3 as it goes into reversing, does and comes out of it
    float phaseTimeLeft;       // 0x6C, the time left of getting in, out or leaning
    float noSteerTime;         // 0x70, how long it hasn't steered
    float idleDelay;           // 0x74, how long until it idles
    float reactDelay;          // 0x78, how long it plays none of the reactions for
    uint8_t wantsFlip;         // 0x7C, set to flip the vehicle
    uint8_t dialsShown;        // 0x7D, set while its player's crosshair and dials show
    uint8_t cursorShown;       // 0x7E, set while the crosshair's cursor does
    uint8_t landCalloutPlayed; // 0x7F, set once callout 161 has played
    float underWaterTime;      // 0x80, how long it has been under water
    uint8_t playsGestures;     // 0x84, set, it plays its buddy's animations at times
    uint8_t isGesturing;       // 0x85, set while it does
    float gestureTimer;        // 0x88, how long until that changes
    float minGestureDelay;     // 0x8C, the least and most between them
    float maxGestureDelay;     // 0x90
    float minGestureTime;      // 0x94, and that they last
    float maxGestureTime;      // 0x98
    const EntityAnimEntry* getInAnimation;        // 0x9C, getting in
    const EntityAnimEntry* steerAnimation;        // 0xA0, steering, from left to right
    float steerPosition;                          // 0xA4, where in that it is
    const EntityAnimEntry* reverseAnimation;      // 0xA8, reversing, then into and out of it
    const EntityAnimEntry* intoReverseAnimation;  // 0xAC
    const EntityAnimEntry* outOfReverseAnimation; // 0xB0
    float reverseSpeed;                           // 0xB4, how fast it reverses from
    const EntityAnimEntry* getOutAnimation;       // 0xB8, getting out
    const EntityAnimEntry* putOutAnimation;       // 0xBC, and being put out
    float putOutHeight;                           // 0xC0, how high that throws it
    float putOutTime;                             // 0xC4, and how long
    int32_t isPutOut;                             // 0xC8, set once it is
    const EntityAnimEntry* leanAnimations[4]; // 0xCC, leaning, by leanWay
    const EntityAnimEntry* unkDC;              // 0xDC
    const EntityAnimEntry* afterLeanAnimation; // 0xE0, after leaning
    char nearMissAnimation[0x40];              // 0xE4, about to run into something
    char moodAnimations[3][0x40];              // 0x124, its moods
    int32_t moodFollowsHit;                    // 0x1E4, set for the first of those to follow what it plays
    float getInSpeed;                          // 0x1E8, how fast it gets in and out, 0 for a set time
    float getOutTime;                          // 0x1EC, how long getting out takes
    float getInTime;                           // 0x1F0, and getting in
    float getInHeight;                         // 0x1F4, how high it goes there
    char hitAnimationPrefix[0x40];             // 0x1F8, what the animations of being hit start with
    char idleAnimation[0x40];                  // 0x238, its idle animation
    float fastSpeedMph;                        // 0x278, the speed in mph past which its body takes the property 0x2017
    int32_t moodFollowsLean;                   // 0x27C, set, its second mood may follow leaning
    float afterLeanChance;                     // 0x280, how likely that is
    Entity* vehicle;                           // 0x284, the vehicle
    Entity* nextVehicle;                       // 0x288, the one its seat went over to
    Entity_C40* seat;                          // 0x28C, the seat
    uint32_t seatPlace;                        // 0x290, and its place there
    uint8_t unk294[0xC];
    Vec4 seatPosition;   // 0x2A0, where that is on the vehicle
    float seatAngles[3]; // 0x2B0, and the angles there
    VehicleRiderEntry riderEntry; // 0x2BC
    int32_t isListed;             // 0x2D4, set while that is on the vehicle's list
    uint8_t unk2D8[8];
    Vec4 moveFrom;           // 0x2E0, where it gets in or out from
    float moveFromAngles[3]; // 0x2F0
    uint8_t unk2FC[4];
    Vec4 getOutDirection;       // 0x300, the way the stick points as it gets out
    Vec4 getOutTo;              // 0x310, and where it gets out to
    float getOutToAngles[3];    // 0x320
    uint8_t needsGetOutPlace;   // 0x32C, set until that has been found
    uint8_t hitWaterOnWay;      // 0x32D, set once it touches water on the way
    uint8_t hasGetOutDirection; // 0x32E, set while getOutDirection is there
    uint8_t wasOutOfWater;      // 0x32F, set once it has been out of the water
    int32_t afterState;         // 0x330, the state after
    uint32_t getOutButtons;     // 0x334, the buttons to get out
    int32_t waterAfterState;    // 0x338, the state after in the water
    int32_t unk33C;             // 0x33C
    // What the body's cameraMode is: driving, in a seat with a point, with flag 0x400, flying, on water, hovering,
    // getting out and with flag 0x2000000; then what it was before.
    int32_t drivingCameraMode;    // 0x340
    int32_t gunnerCameraMode;     // 0x344
    int32_t flyingCameraMode;     // 0x348
    int32_t helicopterCameraMode; // 0x34C
    int32_t boatCameraMode;       // 0x350
    int32_t hoverCameraMode;      // 0x354
    int32_t getOutCameraMode;     // 0x358
    int32_t springCameraMode;     // 0x35C
    int32_t cameraModeBefore;     // 0x360
    uint8_t skipsCollision;       // 0x364, set while it has raised its body's noCollisionCount
    uint8_t skipsGettingIn;       // 0x365, set, it doesn't get in but is there at once
    uint8_t hasAskedForSeat;      // 0x366, set once it has asked for the seat
    uint8_t raisedGridBox;        // 0x367, set while it has raised its grid box's removedCount
    uint8_t unk368[8];
    Vec4 vehicleVelocityBefore; // 0x370, the vehicle's velocity a step ago
    int32_t hasVelocityBefore;  // 0x380, set once that is there
    int32_t leanWay;            // 0x384, the way it leans
    float accelerations[4];     // 0x388, the acceleration each way
    uint8_t unk398[8];
    DriveVehicleRules* rules; // 0x3A0, an asset
    float singleBlockTimer;   // 0x3A4, how long each has gone on, up to rules' singleBlockTime and so on
    float lostDriveTimer;     // 0x3A8
    float underWaterTimer;    // 0x3AC
    float tippedTimer;        // 0x3B0
    float stillTimer;         // 0x3B4
    float missingBlocksTimer; // 0x3B8
    float lastImpact;         // 0x3BC, how hard the last impact was
    float startDrive;         // 0x3C0, how much drive the vehicle started with
    int32_t watchesWater;     // 0x3C4, set while it watches the water
    int32_t tippedIndicator;  // 0x3C8, the indicator on it while it's tipped over
    float flipHoldTime;       // 0x3CC, how long the button to flip it has been held
    int32_t isReaching;       // 0x3D0, set while it reaches for what's by the vehicle
    int32_t isAdding;         // 0x3D4, set while it has raised the vehicle's addingCount for that
    float noGetOutTime;       // 0x3D8, how long after that it can't get out
    float nextJoinDelay;      // 0x3DC, how long until it can take the next one
    InlineArray reachBeams; // 0x3E0, ReachBeam entries
    int32_t reachIndicator; // 0x3F4, the indicator on what's in reach
    int32_t isTippedOver;   // 0x3F8, set in a step it's tipped over
};
struct EntityStateDriveVehicleParams : ActorStateParams
{
    char getInAnimation[0x40];    // 0xA8
    char steerAnimation[0x40];    // 0xE8
    char reverseAnimation[0x40];  // 0x128
    float reverseSpeed;           // 0x168
    char getOutAnimation[0x40];   // 0x16C
    char putOutAnimation[0x40];   // 0x1AC
    float putOutHeight;           // 0x1EC
    float putOutTime;             // 0x1F0
    char nearMissAnimation[0x40]; // 0x1F4
    char unk234[0x40];
    int32_t playsGestures;          // 0x274
    float minGestureDelay;          // 0x278
    float maxGestureDelay;          // 0x27C
    float minGestureTime;           // 0x280
    float maxGestureTime;           // 0x284
    float getInSpeed;               // 0x288
    float getOutTime;               // 0x28C
    float getInTime;                // 0x290
    float getInHeight;              // 0x294
    float fastSpeedMph;             // 0x298
    char hitAnimationPrefix[0x40];  // 0x29C
    char leanMinusXAnimation[0x40]; // 0x2DC
    char leanPlusXAnimation[0x40];  // 0x31C
    char leanUpAnimation[0x40];     // 0x35C
    char leanDownAnimation[0x40];   // 0x39C
    char moodAnimations[3][0x40];   // 0x3DC
    char afterLeanAnimation[0x40];  // 0x49C
    char idleAnimation[0x40];       // 0x4DC
    float idleDelay;                // 0x51C
    int32_t moodFollowsLean;        // 0x520
    float afterLeanChance;          // 0x524
    char afterState[0x40];          // 0x528
    uint32_t getOutButtons;         // 0x568
    char waterAfterState[0x40];     // 0x56C
    int32_t unk5AC;
    uint8_t cameraModes[8];     // 0x5B0
    char reachIndicator[0x40];  // 0x5B8
    char tippedIndicator[0x40]; // 0x5F8
};
static_assert(sizeof(EntityStateDriveVehicleParams) == 0x638);

struct MoodReactionMessage : WorldMessage // objMsgId_Actor_MoodReaction, 12 bytes on the Xbox
{
    int32_t mood;       // 0x04, which, 1 to 3
    int32_t interrupts; // 0x08, set, it stops another reaction for it
};
struct CustomStateAnimationMessage : WorldMessage // objMsgId_Actor_PlayCustomStateAnimation, 16 bytes on the Xbox
{
    const EntityAnimEntry* entry; // 0x04, one of its own
    AssetId animation;            // 0x08, else an animation
    AssetId events;               // 0x0C, with its events
};

// A way out of the vehicle, 32 bytes on the Xbox.
struct WayOut
{
    Vec4 position;    // 0x00, where
    float yaw;        // 0x10, facing this way
    float stickMatch; // 0x14, how near it is to the way the stick points
    int32_t isClear;  // 0x18, clear, the vehicle is heading there
};

// A block with buttons of its own and its name, 12 bytes on the Xbox.
struct NamedBlock
{
    const char16_t* unk00;
    VehicleBlock* block; // 0x04
    AssetId asset;       // 0x08
};

// A query entry of the world's, given back at the end.
class Query
{
public:
    explicit Query(GameWorld* world) : entry(Common_util_8223A330(world->queries)) {}
    ~Query()
    {
        entry->ignored.count = 0;
        entry->ignored.end = entry->ignored.data;
        entry->world->objectGrid.slotsInUse[entry->slot] = 0;
    }
    Query(const Query&) = delete;
    Query& operator=(const Query&) = delete;
    void Skip(void* object) { *static_cast<void**>(InlineArray_Push(&entry->ignored)) = object; }

    WorldQuery* entry;
};

const char* Suffix(const EntityAC8* body)
{
    return body->hasAnimationSuffix ? body->animationSuffix : nullptr;
}

Vec4 Mix(const Vec4& from, const Vec4& to, float t)
{
    return Add(from, Times(Minus(to, from), t));
}

float Between(float from, float to)
{
    return (to - from) * Random() + from;
}

bool OutOfWater(const EntityAC8* body)
{
    return !body->isUnderwater || Flag(body, kActorBodyFlagSupressWater);
}

float Drive(const Entity* vehicle)
{
    return std::max(vehicle->driveSummary.topSpeed, vehicle->driveSummary.wingTopSpeed);
}

const EntityAudioPoint10* SeatPoint(const Entity_C40* seat, uint32_t place)
{
    const EntityAudioPoint10* const points[] = {seat->firstPoint, seat->secondPoint, seat->thirdPoint};
    return points[place];
}

bool SeatIsFree(const Entity_C40* seat, uint32_t place)
{
    const Entity* const riders[] = {seat->firstRider, seat->secondRider, seat->thirdRider};
    const int32_t claims[] = {seat->firstClaims, seat->secondClaims, seat->thirdClaims};
    return SeatPoint(seat, place) && !riders[place] && !claims[place];
}

// Whether the entity is in any of the vehicle's seats.
bool Rides(const Entity* vehicle, const Entity* entity)
{
    return std::any_of(vehicle->parts, vehicle->partsEnd,
                       [&](const Entity_1220& part)
                       {
                           const Entity_C40* const seat = part.block;
                           return seat->firstRider == entity || seat->secondRider == entity || seat->thirdRider == entity;
                       });
}

void PlaceInSeat(EntityStateDriveVehicle* self, Entity* entity)
{
    entityStateDriveVehicle_util(self->seat, SeatPoint(self->seat, self->seatPlace), &self->seatPosition, self->seatAngles);
    entityStateDriveVehicle_util_8223CB18(entity, &self->seatPosition, self->seatAngles);
}

void LeaveList(EntityStateDriveVehicle* self)
{
    if (!self->isListed)
        return;
    entityStateDriveVehicle_shared_825EE1C0(self->vehicle, &self->riderEntry);
    self->isListed = 0;
}

void HideDials(EntityStateDriveVehicle* self, Entity* entity)
{
    if (self->dialsShown)
    {
        IngameView_SetCrossHairVisible(entity->player, 0, 0);
        IngameView_HideVehicleDials(entity->player);
        self->dialsShown = 0;
    }
    if (self->cursorShown)
    {
        entityStateDriveBuggy_util_8255A648(entity, 0);
        IngameView_HideVehicleDials(entity->player);
        self->cursorShown = 0;
    }
}

void SetBodyCameraMode(EntityAC8* body, int32_t value)
{
    body->previousCameraMode = body->cameraMode;
    body->cameraMode = value;
}

// Has the seat's own animation go as fast as the one of who's in it.
void MatchSeatSpeed(const Entity_C40* seat, const Entity* entity)
{
    const float speed = GetF32_8_wrapper_wrapper(entity, 0);
    if (seat->animation)
        AnimClipNode_SetSignedSpeed(seat->animation, speed);
}

// Moves its steering toward the target, 0 to 1.
void Steer(EntityStateDriveVehicle* self, const Entity* entity, float target)
{
    constexpr float kGain = 10.0f;
    const float fastest = Common_util_82206CB0(entity) ? 2.0f : 1.2f;
    const float gap = target - self->steerPosition;
    const float step = std::min(std::min(std::fabs(gap * kGain), fastest) * entity->frameTime, std::fabs(gap));
    self->steerPosition += gap >= 0.0f ? step : -step;
}

void SteerSeat(const EntityStateDriveVehicle* self)
{
    if (self->seat->animation)
        AnimClipNode_SetTime(self->seat->animation, self->steerPosition, false);
}

bool Blocks(const VehicleBlock* block, const Entity_C40* seat)
{
    return block && !(block->flags & kSeat40) && block != seat;
}

// Counts the time up; whether it has reached the limit, where it starts over.
bool RunsOut(float* time, float dt, float limit)
{
    *time += dt;
    if (*time < limit)
        return false;
    *time = 0.0f;
    return true;
}

// The first kind the vehicle has fewer blocks of than the rules ask for, or -1.
int32_t MissingKind(const DriveVehicleRules* rules, const Entity* vehicle)
{
    for (int32_t kind = 0; kind < kBlockKinds; ++kind)
    {
        if (!rules->minBlockCounts[kind])
            continue;
        const auto count =
            std::count_if(vehicle->blocks, vehicle->blocksEnd, [&](const Entity_1498& entry)
                          { return static_cast<int16_t>(entry.block->kind) == kind; });
        if (count < rules->minBlockCounts[kind])
            return kind;
    }
    return -1;
}

void KeepWeldarsBreathHit(Entity* vehicle)
{
    vehicle->everHitByWeldarsBreath = vehicle->everHitByWeldarsBreath || vehicle->hitByWeldarsBreath;
    vehicle->hitByWeldarsBreath = 0;
}

void AddNamedBlocks(InlineArray* list, const Entity* vehicle)
{
    const Entity_1498* const end = vehicle->blocksEnd;
    for (const Entity_1498* entry = vehicle->blocks; entry < end; ++entry)
    {
        if (entry->block->hasButton)
            *static_cast<NamedBlock*>(InlineArray_Push(list)) = {entry->block->name, entry->block,
                                                                 entry->block->asset};
    }
}
} // namespace

void entityStateDriveVehicle_SetPhase(EntityStateDriveVehicle* self, int32_t phase);

// 0x82256C88. Whether it can reach for what's by the vehicle.
bool entityStateDriveVehicle_shared(const EntityStateDriveVehicle* self, const Entity* entity)
{
    if (g_isOnline)
        return false;
    const EntityAC8* const body = entity->body;
    if (body->noInputThisStep || body->noInputCount || body->noInputTime > 0.0f || self->isTippedOver)
        return false;
    return (!self->vehicle || !self->vehicle->unk36C) && entity->reachableBodies.count != 0;
}

// 0x8245D3D8. Whether the vehicle goes backward faster than reverseSpeed.
bool entityStateDriveVehicle_shared_8245D3D8(const EntityStateDriveVehicle* self, const Entity* entity)
{
    return Dot(self->vehicle->velocity, Vec3_Normalize(entity->transform.r[2])) < -self->reverseSpeed;
}

// 0x821C93B8
void entityStateDriveVehicle_shared_821C93B8(EntityStateDriveVehicle* self, EntityAC8* body, int32_t mode)
{
    constexpr int32_t kSteerState = 2;
    constexpr float kLeanTime = 0.5f;
    Entity* const entity = body->entity;
    self->mode = mode;
    switch (mode)
    {
    case kSitSteers:
    {
        if (self->skipsGettingIn)
        {
            entity->animWeight = 0.0f;
            entity->hasAnimWeight = 1;
        }
        Common_util_821C5848(entity, self->steerAnimation);
        Entity_C40* const seat = self->seat;
        if (seat->isDriverSeat)
        {
            self->steerPosition = 0.5f;
            Common_util_822084C8(entity, 0, 0.5f);
        }
        if (!Block_StateLocked(seat))
            Block_StartState(seat, kSteerState);
        MatchSeatSpeed(seat, entity);
        self->skipsGettingIn = 0;
        break;
    }
    case kSitReverses:
        Common_util_821C5848(entity, self->intoReverseAnimation);
        self->reverseStage = 1;
        break;
    case kSitIdles:
        entityStateDriveVehicle_util_82265BD0(entity, self->idleAnimation, Suffix(body));
        break;
    case kSitLeans:
        self->phaseTimeLeft = kLeanTime;
        if (self->leanAnimations[self->leanWay])
            Common_util_821C5848(entity, self->leanAnimations[self->leanWay]);
        break;
    default:
        break;
    }
}

// 0x8245B970. Where its seat is now.
void entityStateDriveVehicle_shared_8245B970(const EntityStateDriveVehicle* self, Vec4* position, float* angles)
{
    const Entity* const vehicle = self->vehicle;
    *position = Add(Vec3_TransformNormal(self->seatPosition, vehicle->transform), vehicle->transform.r[3]);
    QuaternionToAngles(Quat_Multiply(vehicle->rotation, kBlockTurns[self->seat->turn]), angles);
}

// 0x8245BB70. What its body's cameraMode is to be; the camera's flag 8 goes with it.
int32_t entityStateDriveVehicle_Slot5_helper_8245BB70(const EntityStateDriveVehicle* self, Entity* entity,
                                                      const Entity* vehicle)
{
    constexpr uint32_t kCameraFlag = 8;
    constexpr int32_t kVehicle8000000Value = 25;
    constexpr float kOnWater = 0.5f;
    PlayerCamera* const camera = entity->camera;
    if (camera)
        camera->camera.flags &= ~kCameraFlag;
    if (self->phase == kDriveGetsOut)
        return self->getOutCameraMode;
    if (self->seat->firstPoint && (self->seat->flags & kSeat1))
        return self->gunnerCameraMode;
    const Entity_1060* const boat = vehicle->controllers[2];
    if (boat && boat->activity >= kOnWater)
        return self->boatCameraMode;
    const uint32_t flags = vehicle->vehicleState;
    if (flags & kVehicle2000)
    {
        const auto* const flight = static_cast<const VehicleFlight1064*>(vehicle->controllers[1]);
        return flight && flight->mode && flight->mode->vf23() ? self->hoverCameraMode : self->helicopterCameraMode;
    }
    if (flags & kVehicle400)
    {
        if (camera)
            camera->camera.flags |= kCameraFlag;
        return self->flyingCameraMode;
    }
    if (flags & kVehicle2000000)
        return self->springCameraMode;
    if (flags & kVehicle8000000)
        return kVehicle8000000Value;
    if (camera)
        camera->camera.flags |= kCameraFlag;
    return self->drivingCameraMode;
}

// 0x8245D050. Goes over to the state after, falling off it or in the water when it can.
void entityStateDriveVehicle_shared_8245D050(EntityStateDriveVehicle* self, EntityAC8* body)
{
    constexpr int32_t kStateFall = 43;
    constexpr int32_t kStateLand = 85;
    constexpr int32_t kLandCallout = 161;
    constexpr float kWaterSpeed = 0.30000001f;
    constexpr int32_t kSteps = 3;
    Entity* const entity = body->entity;
    int32_t next = self->afterState;
    const CastHit& ground = body->contacts[0];
    const CastHit& water = body->contacts[2];
    if (((water.isHit && (!ground.isHit || water.position.y > ground.position.y)) || Common_util_821E8B38(body, 1.0f)) &&
        body->states.states && Common_util_821C5540(&body->states, kStateFall))
        next = kStateFall;
    float scale = 1.0f;
    if (!OutOfWater(body) && !self->wasOutOfWater && self->waterAfterState)
    {
        next = self->waterAfterState;
        scale = kWaterSpeed;
    }
    if (next == kStateLand && !self->landCalloutPlayed)
    {
        Common_util_823A2BE0(body);
        Common_util_82223698(entity, kLandCallout, nullptr);
        self->landCalloutPlayed = 1;
    }
    const Vec4 velocity = Times(Common_util_8227C4F0(&body->velocityHistory, kSteps), scale);
    Actor_SetVelocity(body, &velocity, false);
    SetTarget(body, velocity);
    if (IsLocal(entity) || !entity->netObject)
        self->nextState = next;
    else
        static_cast<ActorNetObj*>(entity->netObject)->nextState = next;
}

// 0x8245BF28. Takes the seat when it's free; it goes over to the state after when it isn't.
int32_t entityStateDriveVehicle_shared_helper(EntityStateDriveVehicle* self)
{
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    Entity_C40* const seat = self->seat;
    if (!SeatIsFree(seat, self->seatPlace))
    {
        entityStateDriveVehicle_shared_8245D050(self, body);
        return 0;
    }
    if (!self->skipsGettingIn)
    {
        if (!seat->arrivingRider)
            seat->arrivingRider = entity;
        else if (seat->arrivingRider != entity)
            return 0;
    }
    if (!IsLocal(entity) || self->hasAskedForSeat)
    {
        entity->unkCAA_actor = 0;
        entity->boardingSeat = seat;
        entity->boardingPlace = static_cast<uint16_t>(self->seatPlace);
        entity->boardingVehicle = self->vehicle;
        entity->boardingSeatPosition = seat->transform.r[3];
        entityStateDriveVehicle_util(seat, SeatPoint(seat, self->seatPlace), &entity->boardingPosition,
                                     entity->boardingAngles);
    }
    self->seatPosition = entity->boardingPosition;
    std::copy_n(entity->boardingAngles, 3, self->seatAngles);
    switch (Common_util_82617388(seat))
    {
    case 2:
        SetFlag(body, kActorBodyFlagIsDriver);
        break;
    case 4:
    case 16:
        SetFlag(body, kActorBodyFlagIsGunner);
        break;
    case 8:
        SetFlag(body, kActorBodyFlagIsPassenger);
        break;
    default:
        break;
    }
    Entity* const vehicle = self->vehicle;
    if (vehicle->targetBox)
        vehicle->targetBox->allegiance = entity->targetKind;
    vehicle->targetKind = entity->targetKind;
    return 1;
}

// 0x8245C120. A driver needs the vehicle to be this machine's and the others their block; it's asked for until it is.
int32_t entityStateDriveVehicle_shared_8245C120(EntityStateDriveVehicle* self)
{
    enum Ownership : int32_t
    {
        kNotOwned = 0,
        kOwned = 1,
        kAsked = 2,
        kRefused = 3,
    };
    const auto takeSeat = [&](const Entity* entity)
    {
        self->vehicle = entity->boardingVehicle;
        self->seat = entity->boardingSeat;
        self->seatPlace = entity->boardingPlace;
    };
    const Entity* const entity = self->body->entity;
    if (!IsLocal(entity))
    {
        takeSeat(entity);
        if (!self->vehicle || !self->seat)
            return 1;
        if (!entityStateDriveVehicle_shared_helper(self))
            return 0;
        entityStateDriveVehicle_SetPhase(self, self->skipsGettingIn ? kDriveSits : kDriveGetsIn);
        return 1;
    }

    if (!self->vehicle)
        takeSeat(entity);
    Entity* const vehicle = self->vehicle;
    if (!vehicle)
        return 1;
    Entity_C40* const seat = self->seat;
    const bool drives = seat->isDriverSeat != 0;
    auto* const net = static_cast<VehicleBlockNetObject*>(seat->netObject);
    if (drives ? IsLocal(vehicle) : !net || net->vf28())
    {
        if (!entityStateDriveVehicle_shared_helper(self))
            return 0;
        if (drives)
            vehicle->vehicleFlags |= kVehicleDriven;
        else
            seat->flags |= kSeatTaken;
        entityStateDriveVehicle_SetPhase(self, self->skipsGettingIn ? kDriveSits : kDriveGetsIn);
        return 1;
    }

    int32_t owned = kNotOwned;
    if (!drives)
    {
        owned = net ? net->vf29() : kNotOwned;
    }
    else if (!vehicle->netObject || vehicle->netObject->ownership == 1)
    {
        owned = kOwned;
    }
    else if (vehicle->netObject->ownership == 2 || vehicle->netObject->ownership == 4)
    {
        owned = kAsked;
    }
    else if (vehicle->netObject->ownership == 3)
    {
        owned = kRefused;
    }

    if (!self->hasAskedForSeat || !owned)
    {
        if (!drives)
        {
            if (net)
                net->vf27();
        }
        else if (vehicle->netObject)
        {
            Common_util_8267F188(vehicle->netObject);
        }
        self->hasAskedForSeat = 1;
        return 1;
    }
    if (owned == kRefused)
    {
        self->nextState = self->afterState;
        entityStateDriveVehicle_SetPhase(self, kDriveNone);
    }
    return 1;
}

// 0x8245E0E0. Stops reaching for things.
void entityStateDriveVehicle_shared_8245E0E0(EntityStateDriveVehicle* self, Entity* entity)
{
    constexpr int32_t kCallout = 69;
    constexpr float kDelay = 1.0f;
    if (self->isReaching)
    {
        if (EntityAC8_800* const held = entity->body->buddy)
        {
            held->wantedSet = 0;
            --held->holdCount;
        }
        Common_util_82223698(entity, kCallout, nullptr);
        self->isReaching = 0;
        if (entity->targetBox)
            entity->targetBox->flags ^= 0x40;
    }
    if (self->isAdding)
    {
        if (self->vehicle)
            --self->vehicle->addingCount;
        self->isAdding = 0;
        self->noGetOutTime = kDelay;
    }
    auto* const end = InlineArray_End<ReachBeam>(self->reachBeams);
    for (auto* beam = InlineArray_Begin<ReachBeam>(self->reachBeams); beam < end; ++beam)
    {
        if (beam->beam)
        {
            GravityGunBeam_Stop(beam->beam);
            beam->beam = nullptr;
        }
    }
    self->reachBeams.count = 0;
    self->reachBeams.end = self->reachBeams.data;
}

// 0x8245B270
void entityStateDriveVehicle_SetPhase(EntityStateDriveVehicle* self, int32_t phase)
{
    constexpr float kSitHeight = -0.4f; // flt_82DA32DC
    constexpr int32_t kPutOutCallout = 75;
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    switch (self->phase)
    {
    case kDriveGetsIn:
        if (self->seat->arrivingRider == entity)
            self->seat->arrivingRider = nullptr;
        break;
    case kDriveSits:
        if (self->vehicle)
        {
            LeaveList(self);
            Common_util_8229C0B8(entity, 1);
            entityStateDriveVehicle_util_823D0AF0(entity, nullptr, nullptr);
            if (Rides(self->vehicle, entity))
                entityStateDriveVehicle_shared_825F6B40(self->vehicle, self->seat, self->seatPlace, entity);
        }
        entityStateDriveVehicle_shared_8245E0E0(self, entity);
        ClearFlag(body, kActorBodyFlagIsInVehicleSeat);
        SetBodyCameraMode(body, self->cameraModeBefore);
        Common_util_8227B060(body, kFloorCounters);
        if (body->capsule)
            body->capsule->targetOffset = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        if (self->playsGestures && self->isGesturing)
        {
            if (body->buddy)
                --body->buddy->holdCount;
            self->isGesturing = 0;
        }
        self->mode = kSitNone;
        if (self->raisedGridBox && entity->targetBox)
        {
            --entity->targetBox->removedCount;
            self->raisedGridBox = 0;
        }
        break;
    case kDriveGetsOut:
        body->isUnpushed = 0;
        body->ignoresContactHits = 0;
        break;
    default:
        break;
    }

    self->phase = phase;
    Entity* const vehicle = self->vehicle;
    Entity_C40* const seat = self->seat;
    switch (phase)
    {
    case kDriveGetsIn:
        self->moveFrom = entity->position;
        Common_util_82217FD0(entity, self->moveFromAngles);
        Common_util_821C5848(entity, self->getInAnimation);
        self->phaseTimeLeft = self->getInTime;
        if (self->getInSpeed > 0.0f)
        {
            Vec4 position;
            float angles[3];
            entityStateDriveVehicle_shared_8245B970(self, &position, angles);
            self->getInTime = std::max(self->getInTime, Length3(Minus(entity->position, position)) / self->getInSpeed);
            self->phaseTimeLeft = self->getInTime;
            Actor_SetAnimSlotSpeed(entity, 0, self->getInTime);
        }
        entityStateDriveVehicle_util_823D0AF0(entity, vehicle, seat);
        if (seat)
        {
            WorldMessage message{};
            WorldMessage_Init(&message, kBlockMsgPreDriverEntering);
            seat->objectClass->handleMessage(seat, &message);
        }
        break;
    case kDriveSits:
        entityStateDriveVehicle_util_8229C048(entity, vehicle);
        entityStateDriveVehicle_util_8223CB18(entity, &self->seatPosition, self->seatAngles);
        self->startDrive = Drive(vehicle);
        SetFlag(body, kActorBodyFlagIsInVehicleSeat);
        entityStateDriveVehicle_util_823D0AF0(entity, vehicle, seat);
        Common_util_8227B178(body, kFloorCounters);
        if (body->capsule)
            body->capsule->targetOffset =
                Vec4{0.0f, entity->modelScale * entity->scaleY * body->height * kSitHeight, 0.0f, 0.0f};
        entityStateDriveVehicle_shared_825F6988(vehicle, seat, self->seatPlace, entity);
        self->riderEntry.isDriver = seat->isDriverSeat;
        entityStateDriveVehicle_shared_825EE120(vehicle, seat, &self->riderEntry);
        self->isListed = 1;
        if (Common_util_82206CB0(entity) && seat->firstPoint && (seat->flags & kSeat1))
        {
            const bool ammo = vehicle->ammoBlockCount != 0;
            IngameView_ShowVehicleDials(entity->player);
            if (seat->flags & kSeat80)
            {
                entityStateDriveBuggy_util_8255A648(entity, 1);
                self->cursorShown = 1;
            }
            else
            {
                IngameView_SetCrossHairVisible(entity->player, 1, ammo);
                entityStateDriveVehicle_shared_helper_82552CB8(vehicle, entity);
                self->dialsShown = 1;
            }
        }
        entityStateDriveVehicle_shared_821C93B8(self, body, kSitSteers);
        break;
    case kDriveGetsOut:
        entityStateDriveVehicle_util_8252FDE0(entity, false);
        self->moveFrom = entity->position;
        Common_util_82217FD0(entity, self->moveFromAngles);
        if (self->isPutOut)
        {
            self->moveFromAngles[0] = 0.0f;
            self->moveFromAngles[2] = 0.0f;
            self->getOutTo = entity->position;
            self->getOutTo.y += self->putOutHeight;
            self->getOutTime = self->putOutTime;
            self->phaseTimeLeft = self->putOutTime;
            Common_util_821C5848(entity, self->putOutAnimation);
            Common_util_82223698(entity, kPutOutCallout, nullptr);
        }
        else
        {
            self->needsGetOutPlace = 1;
            const WorldPad* const pad = Common_util_82206CB0(entity) ? Common_util_8227D588(entity) : nullptr;
            if (pad && !StickIdle(pad, entity))
            {
                float stick[2] = {Sample(pad).leftX, Sample(pad).leftY};
                WorldMessageTranslateInputs message{};
                WorldMessage_Init(&message, kObjMsgActorTranslateInputsToCamRelative);
                message.inputs = stick;
                Send(entity, &message);
                self->hasGetOutDirection = 1;
                self->getOutDirection = Vec3_Normalize(Vec4{stick[1], 0.0f, stick[0], 0.0f});
            }
            self->getOutToAngles[0] = 0.0f;
            self->getOutToAngles[1] = self->moveFromAngles[1];
            self->getOutToAngles[2] = 0.0f;
            Common_util_821C5848(entity, self->getOutAnimation);
        }
        body->isUnpushed = 1;
        body->ignoresContactHits = 1;
        seat->ejectsRider = 0;
        HideDials(self, entity);
        SetBodyCameraMode(body, self->getOutCameraMode);
        if (self->skipsCollision)
        {
            entity->rejectedBody = Caff_Address(vehicle);
            Common_util_8227ACE8(body);
            self->skipsCollision = 0;
        }
        break;
    default:
        break;
    }
}

// 0x82459898. The Xbox gives its own 1024 bytes.
void entityStateDriveVehicle_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntityStateDriveVehicle);
    sizes->paramsSize = sizeof(EntityStateDriveVehicleParams);
}

// 0x824598B0
int32_t entityStateDriveVehicle_Init(Object* object, const ObjCreateParams* params)
{
    constexpr float kRadiusScale = 1.75f;
    auto* const self = static_cast<EntityStateDriveVehicle*>(object);
    const auto* const own = static_cast<const EntityStateDriveVehicleParams*>(params);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    InlineArray_Init(&self->reachBeams, sizeof(ReachBeam), 0, 0);
    self->getInAnimation = FindAnimation(body, own->getInAnimation);
    self->steerAnimation = FindAnimation(body, own->steerAnimation);
    self->reverseAnimation = FindAnimation(body, own->reverseAnimation);
    self->reverseSpeed = own->reverseSpeed;
    if (self->reverseAnimation)
    {
        self->intoReverseAnimation = Common_util_8229BE40(entity, own->reverseAnimation, "into");
        self->outOfReverseAnimation = Common_util_8229BE40(entity, own->reverseAnimation, "outof");
    }
    self->getOutAnimation = FindAnimation(body, own->getOutAnimation);
    self->putOutAnimation = FindAnimation(body, own->putOutAnimation);
    self->putOutHeight = own->putOutHeight;
    self->putOutTime = own->putOutTime;
    self->leanAnimations[1] = FindAnimation(body, own->leanMinusXAnimation);
    self->leanAnimations[0] = FindAnimation(body, own->leanPlusXAnimation);
    self->leanAnimations[2] = FindAnimation(body, own->leanUpAnimation);
    self->leanAnimations[3] = FindAnimation(body, own->leanDownAnimation);
    self->unkDC = FindAnimation(body, own->unk234);
    self->afterLeanAnimation = FindAnimation(body, own->afterLeanAnimation);
    String_CopyTruncated(self->nearMissAnimation, sizeof(self->nearMissAnimation), own->nearMissAnimation);
    for (int i = 0; i < 3; ++i)
        String_CopyTruncated(self->moodAnimations[i], sizeof(self->moodAnimations[i]), own->moodAnimations[i]);
    self->moodFollowsHit = 0;
    self->playsGestures = static_cast<uint8_t>(own->playsGestures);
    self->minGestureDelay = own->minGestureDelay;
    self->maxGestureDelay = own->maxGestureDelay;
    self->minGestureTime = own->minGestureTime;
    self->maxGestureTime = own->maxGestureTime;
    self->gestureTimer = Between(self->minGestureDelay, self->maxGestureDelay);
    self->getInSpeed = own->getInSpeed;
    self->getOutTime = own->getOutTime;
    self->getInTime = own->getInTime;
    self->getInHeight = own->getInHeight;
    self->fastSpeedMph = own->fastSpeedMph;
    String_CopyTruncated(self->hitAnimationPrefix, sizeof(self->hitAnimationPrefix), own->hitAnimationPrefix);
    String_CopyTruncated(self->idleAnimation, sizeof(self->idleAnimation), own->idleAnimation);
    self->idleDelay = own->idleDelay;
    self->moodFollowsLean = own->moodFollowsLean;
    self->afterLeanChance = own->afterLeanChance;
    self->getOutButtons = own->getOutButtons;
    self->afterState = StateByName(own->afterState);
    self->unk33C = own->unk5AC;
    self->waterAfterState = StateByName(own->waterAfterState);

    SetFlag(body, kActorBodyFlagIsInVehicle);
    body->rightStickByCamera = 0;
    body->leftStickByCamera = 0;
    self->nextVehicle = nullptr;
    if (entity->driveRulesId)
    {
        self->rules =
            static_cast<DriveVehicleRules*>(Asset_Get(reinterpret_cast<const AssetId*>(&entity->driveRulesId), 0));
        if (self->rules && self->rules->underWaterTime > 0.0f)
        {
            WatchWater(body);
            self->watchesWater = 1;
        }
    }
    if (self->rules)
        entity->warpRemakesVehicle = self->rules->outcome != 1;
    ++body->noCollisionCount;
    self->skipsCollision = 1;
    body->turnsByRecords = 0;
    body->slideAmount = 0.0f;
    body->slideRestarted = 1;
    Common_util_823CE4F8(body);
    self->drivingCameraMode = own->cameraModes[0];
    self->gunnerCameraMode = own->cameraModes[1];
    self->flyingCameraMode = own->cameraModes[2];
    self->helicopterCameraMode = own->cameraModes[3];
    self->boatCameraMode = own->cameraModes[5];
    self->hoverCameraMode = own->cameraModes[4];
    self->getOutCameraMode = own->cameraModes[6];
    self->springCameraMode = own->cameraModes[7];
    self->cameraModeBefore = body->cameraMode;
    self->reachIndicator = WorldChallenges_FindSortedName_wrapper(own->reachIndicator);
    self->tippedIndicator = WorldChallenges_FindSortedName_wrapper(own->tippedIndicator);
    self->riderEntry.pad = reinterpret_cast<Entity_18E8_08*>(entity->pad);
    self->riderEntry.isCounted = 0;
    self->riderEntry.rider = entity;
    self->skipsGettingIn = entity->boardsAtOnce || entity->age == 0.0f;
    entity->boardedAtOnce = self->skipsGettingIn;
    self->hasAskedForSeat = 0;
    if (entity->camera && self->skipsGettingIn)
    {
        entity->camera->viewJumped = 1;
        entity->camera->modeJumped = 1;
    }
    entityStateDriveVehicle_SetPhase(self, kDriveWaits);
    self->vehicle = entity->boardingVehicle;
    self->seat = entity->boardingSeat;
    self->seatPlace = entity->boardingPlace;
    entityStateDriveVehicle_shared_8245C120(self);
    entity->radiusScale *= kRadiusScale;
    return 1;
}

// 0x82459F28
void entityStateDriveVehicle_Destroy(Object* object)
{
    constexpr float kRadiusScale = 0.5714286f;
    constexpr uint32_t kCameraFlag = 8;
    constexpr uint32_t kFadeFlag = 0x20;
    auto* const self = static_cast<EntityStateDriveVehicle*>(object);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    if (self->rules)
    {
        Asset_Release(self->rules);
        self->rules = nullptr;
    }
    if (self->watchesWater)
    {
        UnwatchWater(body);
        self->watchesWater = 0;
    }
    entityStateDriveVehicle_SetPhase(self, kDriveNone);
    if (Entity* const vehicle = self->vehicle)
    {
        if (Entity_C40* const seat = self->seat)
        {
            if (seat->isDriverSeat)
                vehicle->vehicleFlags &= ~kVehicleDriven;
            else
                seat->flags &= ~kSeatTaken;
            if (Rides(vehicle, entity))
                entityStateDriveVehicle_shared_825F6B40(vehicle, seat, self->seatPlace, entity);
            self->seat = nullptr;
        }
        LeaveList(self);
        Common_util_8229C0B8(entity, 1);
        self->vehicle = nullptr;
        entityStateDriveVehicle_util_823D0AF0(entity, nullptr, nullptr);
    }
    if (self->skipsCollision)
    {
        Common_util_8227ACE8(body);
        self->skipsCollision = 0;
    }
    entity->rejectedBody = 0;
    body->turnsByRecords = 1;
    SetBodyCameraMode(body, self->cameraModeBefore);
    if (PlayerCamera* const camera = entity->camera)
    {
        camera->allowsDistanceButton = 1;
        camera->camera.flags &= ~kCameraFlag;
    }
    HideDials(self, entity);
    for (const uint32_t flag :
         {kActorBodyFlagInVehicleRepairAvailable, kActorBodyFlagIsDriver, kActorBodyFlagIsGunner,
          kActorBodyFlagIsInVehicle, kActorBodyFlagIsPassenger, kActorBodyFlagPreventManualVehicleGetOut})
        ClearFlag(body, flag);
    InlineArray_Free(&self->reachBeams);
    entity->warpRemakesVehicle = 0;
    entity->radiusScale *= kRadiusScale;
    entity->colour.w = 1.0f;
    entity->colourWeight = 1.0f;
    entity->drawFlags &= ~kFadeFlag;
}

// 0x8245CDE8. Leans it when a change of speed is hard enough.
int32_t entityStateDriveVehicle_shared_8245CDE8(EntityStateDriveVehicle* self, EntityAC8* body)
{
    constexpr float kLeanTime = 0.5f;
    if (self->vehicle->age <= 1.0f)
        return 0;
    for (int32_t i = 0; i < 4; ++i)
    {
        if (!self->leanAnimations[i] || self->accelerations[i] > (i < 2 ? -30.0f : -20.0f))
            continue;
        self->leanWay = i;
        self->mode = kSitLeans;
        self->phaseTimeLeft = kLeanTime;
        Common_util_821C5848(body->entity, self->leanAnimations[i]);
        return 1;
    }
    return 0;
}

// 0x8245CB20. Steers by the stick, or to the middle; own is set when it plays its own animation of that too.
void entityStateDriveVehicle_Slot5_helper_8245CB20(EntityStateDriveVehicle* self, EntityAC8* body, Entity* entity,
                                                   const WorldPad* pad, int32_t own, int32_t centre)
{
    if (own && entityStateDriveVehicle_shared_8245CDE8(self, body))
        return;
    if (!self->seat->isDriverSeat)
        return;
    float stick[2];
    Common_util_82230888(body->entity, pad, stick, 0);
    Steer(self, entity, centre ? 0.5f : (stick[0] + 1.0f) * 0.5f);
    if (own)
        Common_util_822084C8(entity, 0, self->steerPosition);
    SteerSeat(self);
}

// 0x8245CC58. Goes into reversing, does it and comes out of it.
void entityStateDriveVehicle_Slot5_helper_8245CC58(EntityStateDriveVehicle* self, EntityAC8* body, Entity* entity)
{
    if (self->seat->isDriverSeat)
    {
        Steer(self, entity, 0.5f);
        SteerSeat(self);
    }
    switch (self->reverseStage)
    {
    case 1:
        if (AnimationDone(entity))
        {
            Common_util_821C5848(body->entity, self->reverseAnimation);
            self->reverseStage = 2;
        }
        break;
    case 2:
        if (!entityStateDriveVehicle_shared_8245D3D8(self, entity))
        {
            Common_util_821C5848(body->entity, self->outOfReverseAnimation);
            self->reverseStage = 3;
        }
        break;
    case 3:
        if (AnimationDone(entity))
            entityStateDriveVehicle_shared_821C93B8(self, body, kSitSteers);
        break;
    default:
        break;
    }
}

// 0x8245CA50. Idles once it hasn't steered for long enough.
void entityStateDriveVehicle_Slot5_helper_8245CA50(EntityStateDriveVehicle* self, EntityAC8* body, Entity* entity,
                                                   const WorldPad* pad)
{
    if (!self->idleAnimation[0] || self->mode == kSitIdles)
        return;
    if (self->mode != kSitSteers)
    {
        self->noSteerTime = 0.0f;
        return;
    }
    float stick[2];
    Common_util_82230888(entity, pad, stick, 0);
    if (std::fabs(stick[0]) >= kStickMoved)
    {
        self->noSteerTime = 0.0f;
        return;
    }
    self->noSteerTime += entity->frameTime;
    if (self->noSteerTime >= self->idleDelay)
    {
        self->mode = kSitIdles;
        entityStateDriveVehicle_util_82265BD0(body->entity, self->idleAnimation, Suffix(body));
    }
}

// 0x8245D210. How hard the vehicle speeds up along the entity's x and y, each way.
void entityStateDriveVehicle_Slot5_helper_8245D210(EntityStateDriveVehicle* self, const Entity* entity)
{
    const Entity* const vehicle = self->vehicle;
    if (self->hasVelocityBefore)
    {
        const Vec4 change = Times(Minus(vehicle->velocity, self->vehicleVelocityBefore), 1.0f / vehicle->frameTime);
        const float along = Dot(change, Vec3_Normalize(entity->transform.r[0]));
        const float up = Dot(change, Vec3_Normalize(entity->transform.r[1]));
        self->accelerations[0] = -along;
        self->accelerations[1] = along;
        self->accelerations[2] = -up;
        self->accelerations[3] = up;
    }
    self->vehicleVelocityBefore = vehicle->velocity;
    self->hasVelocityBefore = 1;
}

// 0x8245E2D8. Whether the cells over and before its seat are empty.
int32_t entityStateDriveVehicle_Slot5_helper_8245E2D8(EntityStateDriveVehicle* self)
{
    const Entity_C40* const seat = self->seat;
    VehicleBlockGrid* const grid = &self->vehicle->blockGrid;
    const Vec4& z = kBlockTurnZAxes[seat->turn];
    const Vec4& y = kBlockTurnYAxes[seat->turn];
    uint32_t cell = seat->cell;
    PackedGridPos_AddVector(&cell, &z, 1);
    PackedGridPos_AddVector(&cell, &y, 0);
    if (Blocks(VehicleBlockGrid_GetCell(grid, &cell), seat))
        return 0;
    PackedGridPos_AddVector(&cell, &y, 0);
    if (Blocks(VehicleBlockGrid_GetCell(grid, &cell), seat))
        return 0;
    PackedGridPos_AddVector(&cell, &z, 0);
    return !Blocks(VehicleBlockGrid_GetCell(grid, &cell), seat);
}

// 0x8245D4C8. Has its buddy play an animation at times, while it doesn't reach for things.
void entityStateDriveVehicle_Slot5_helper_8245D4C8(EntityStateDriveVehicle* self, Entity* entity)
{
    if (!self->playsGestures)
        return;
    EntityAC8* const body = entity->body;
    if (entityStateDriveVehicle_shared(self, entity))
    {
        if (!self->isGesturing)
            return;
    }
    else
    {
        if (self->gestureTimer == 0.0f)
            return;
        self->gestureTimer = CountDown(self->gestureTimer, entity->frameTime);
        if (self->gestureTimer != 0.0f)
            return;
        if (!self->isGesturing)
        {
            if (!entityStateDriveVehicle_Slot5_helper_8245E2D8(self))
            {
                self->gestureTimer = Between(self->minGestureDelay, self->maxGestureDelay);
                return;
            }
            if (EntityAC8_800* const held = body->buddy)
            {
                held->usualIndex = static_cast<uint16_t>(static_cast<int32_t>(Random() * held->usualCount));
                if (!held->holdCount)
                {
                    held->hidesForCarry = 0;
                    held->fadesAfterStart = 0;
                }
                ++held->holdCount;
            }
            self->isGesturing = 1;
            self->gestureTimer = Between(self->minGestureTime, self->maxGestureTime);
            return;
        }
    }
    if (body->buddy)
        --body->buddy->holdCount;
    self->isGesturing = 0;
    self->gestureTimer = Between(self->minGestureDelay, self->maxGestureDelay);
}

// 0x8245D8D8
int WStrPtr_QsortCompare(const void* a, const void* b)
{
    const int order =
        WString_Compare(*static_cast<const char16_t* const*>(a), *static_cast<const char16_t* const*>(b));
    return order < 0 ? -1 : 1;
}

// 0x8245D6A8. Gives the vehicle's button to the next of its blocks that have any, by their names.
void entityStateDriveVehicle_Slot5_helper_8245D6A8(Entity* entity, Entity* vehicle, uint32_t button)
{
    constexpr uint32_t kHasButtons = 4;
    constexpr uint32_t kCapacity = 32;
    if (std::none_of(vehicle->blocks, vehicle->blocksEnd,
                     [](const Entity_1498& entry) { return (entry.flags & kHasButtons) != 0; }))
        return;
    Audio_PlayCueFromTable(g_frontendSounds, 0);
    AssetId asset = 0;
    uint32_t current = 0;
    if (entityStateDriveVehicle_util_8223F950(vehicle, button, &asset, &current))
        entityStateDriveVehicle_util_825D8230(vehicle, &asset, button, current);

    InlineArray list;
    InlineArray_Init(&list, sizeof(NamedBlock), kCapacity, 0);
    AddNamedBlocks(&list, vehicle);
    Entity** const attachedEnd = vehicle->attachedEnd;
    for (Entity** attached = vehicle->attached; attached < attachedEnd; ++attached)
        AddNamedBlocks(&list, *attached);
    if (list.end > list.data)
        std::qsort(list.data, list.count, list.elementSize, WStrPtr_QsortCompare);

    bool take = asset == 0;
    bool previous = false;
    bool done = false;
    const auto* const end = InlineArray_End<NamedBlock>(list);
    for (const auto* item = InlineArray_Begin<NamedBlock>(list); item < end && !done; ++item)
    {
        const bool same = Movie_SameAsset(&item->asset, &asset);
        if (!take)
        {
            take = previous && !same;
            previous = same;
        }
        for (uint32_t i = 0; i < item->block->buttonEntryCount; ++i)
        {
            if (take || (same && i > current))
            {
                entityStateDriveVehicle_util_825D8088(vehicle, &item->asset, button, i, 0);
                done = true;
                break;
            }
        }
    }
    InlineArray_Free(&list);
    entityStateDriveVehicle_util_82552D70(entity);
}

// 0x8245E028. Starts reaching for things.
void entityStateDriveVehicle_Slot5_helper_8245E028(EntityStateDriveVehicle* self, Entity* entity)
{
    constexpr int32_t kReaches = 3; // what its buddy is to play
    constexpr int32_t kCallout = 68;
    constexpr float kDelay = 0.5f;
    if (self->isReaching)
        return;
    if (EntityAC8_800* const held = entity->body->buddy)
    {
        held->wantedSet = kReaches;
        if (!held->holdCount)
        {
            held->hidesForCarry = 1;
            held->fadesAfterStart = 0;
        }
        ++held->holdCount;
    }
    self->isReaching = 1;
    self->nextJoinDelay = kDelay;
    Common_util_82223698(entity, kCallout, nullptr);
    if (entity->targetBox)
        entity->targetBox->flags |= 0x40;
}

// 0x82256B80
void entityStateDriveVehicle_Slot5_helper(EntityStateDriveVehicle* self, const WorldPad* pad, Entity* entity)
{
    const bool can = entityStateDriveVehicle_shared(self, entity);
    const bool held = (Sample(pad).buttons & kReachButton) != 0;
    if (self->isReaching)
    {
        if (self->nextJoinDelay != 0.0f)
            self->nextJoinDelay = CountDown(self->nextJoinDelay, entity->frameTime);
        if (!can || !held)
            entityStateDriveVehicle_shared_8245E0E0(self, entity);
    }
    else if (can && held)
    {
        entityStateDriveVehicle_Slot5_helper_8245E028(self, entity);
    }
    PutFlag(entity->body, kActorBodyFlagInVehicleRepairAvailable, can);
}

// 0x8245CEC8. Tells what the vehicle is about to run into, and has it react.
void entityStateDriveVehicle_Slot5_helper_8245CEC8(EntityStateDriveVehicle* self, EntityAC8* body, Entity* entity)
{
    constexpr float kReactDelay = 5.0f;
    Entity* const vehicle = self->vehicle;
    const Vec4 velocity = vehicle->velocity;
    if (Dot(velocity, velocity) < 4.0f)
        return;
    const float size = vehicle->modelScale * vehicle->capsuleRadius * vehicle->scaleZ;
    const float radius = std::max(size * 3.0f, 5.0f);
    const Vec4 point = Add(Times(Vec3_Normalize(velocity), radius + size), vehicle->position);
    WorldMessageVehicleProximity message{};
    WorldMessage_Init(&message, kMsgBanjoActorVehicleProximity);
    message.driver = entity;
    message.vehicle = vehicle;
    message.velocity = velocity;
    Common_util_82395158(entity->world, radius, &message, &point, 1);
    if (message.threatenedCount && self->nearMissAnimation[0] && self->mode == kSitSteers && self->reactDelay == 0.0f)
    {
        entityStateDriveVehicle_util_82265BD0(body->entity, self->nearMissAnimation, Suffix(body));
        self->reactDelay = kReactDelay;
        self->mode = kSitPlaysOnce;
    }
}

// 0x8245E1D0. Whether the vehicle rests on something with its up's y at most limit; out gets whether it rests.
int32_t entityStateDriveVehicle_shared_8245E1D0(const EntityStateDriveVehicle* self, float limit, int32_t anySpeed,
                                                int32_t* out)
{
    const Entity* const vehicle = self->vehicle;
    if (out)
        *out = 0;
    if (vehicle->vehicleState & kVehicle400)
        return 0;
    if (!(vehicle->vehicleState & (kVehicle8 | kVehicle20 | kVehicle1)))
        return 0;
    if (Dot(vehicle->velocity, vehicle->velocity) > kSlowSq && !anySpeed)
        return 0;
    if (out)
        *out = 1;
    Vec4 up;
    Common_util_82257258(vehicle, &up);
    return Vec3_Normalize(up).y <= limit;
}

// 0x8245E778. Whether the vehicle has fewer blocks of any kind than its rules ask for.
int32_t entityStateDriveVehicle_Slot5_helper_8245E778(const EntityStateDriveVehicle* self)
{
    return self->rules && MissingKind(self->rules, self->vehicle) >= 0;
}

// 0x8245E430. Gives the rules' outcome once one of them puts it out, else 0.
int32_t entityStateDriveVehicle_Slot5_helper_8245E430(EntityStateDriveVehicle* self, Entity* entity,
                                                      const DriveVehicleRules* rules)
{
    constexpr int32_t kPutOut = 1;
    constexpr int32_t kMarked = 2;
    Entity* const vehicle = self->vehicle;
    if (!Common_util_822012A8(entity) || (rules->outcome == kMarked && entity != Common_util_8254B988(vehicle)))
        return 0;
    const auto lost = [&]
    {
        if (entityStateDriveVehicle_Slot5_helper_8245E778(self))
            KeepWeldarsBreathHit(vehicle);
        return rules->outcome;
    };

    if (rules->knockOutImpact > 0.0f && self->lastImpact >= rules->knockOutImpact)
    {
        self->lastImpact = 0.0f;
        if (rules->outcome == kPutOut)
        {
            WorldMessage message{};
            WorldMessage_Init(&message, kMsgBanjoActorKnockedOutOfVehicle);
            Send(entity, &message);
        }
        return rules->outcome;
    }
    const float dt = entity->frameTime;
    if (rules->singleBlockTime > 0.0f)
    {
        if (vehicle->blockCount != 1)
            self->singleBlockTimer = 0.0f;
        else if (RunsOut(&self->singleBlockTimer, dt, rules->singleBlockTime))
            return lost();
    }
    if (rules->lostDriveTime > 0.0f)
    {
        if (Drive(vehicle) >= self->startDrive)
            self->lostDriveTimer = 0.0f;
        else if (RunsOut(&self->lostDriveTimer, dt, rules->lostDriveTime))
            return lost();
    }
    if (rules->underWaterTime > 0.0f)
    {
        if (OutOfWater(entity->body))
            self->underWaterTimer = 0.0f;
        else if (RunsOut(&self->underWaterTimer, dt, rules->underWaterTime))
            return rules->outcome;
    }
    if (rules->tippedTime > 0.0f)
    {
        if (!entityStateDriveVehicle_shared_8245E1D0(self, Math_Acos(rules->tippedLimit), rules->tipsAtAnySpeed, nullptr))
            self->tippedTimer = 0.0f;
        else if (RunsOut(&self->tippedTimer, dt, rules->tippedTime))
            return rules->outcome;
    }
    if (rules->stillTime > 0.0f)
    {
        if (!(vehicle->vehicleState & kVehicle8000))
            self->stillTimer = 0.0f;
        else if (RunsOut(&self->stillTimer, dt, rules->stillTime))
            return lost();
    }
    if (rules->missingBlocksTime > 0.0f)
    {
        if (MissingKind(rules, vehicle) < 0)
        {
            self->missingBlocksTimer = 0.0f;
        }
        else if (RunsOut(&self->missingBlocksTimer, dt, rules->missingBlocksTime))
        {
            KeepWeldarsBreathHit(vehicle);
            return rules->outcome;
        }
    }
    return 0;
}

// 0x8245C408. Whether it's put out of the vehicle; its button held flips a tipped one.
int32_t entityStateDriveVehicle_Slot5_helper_8245C408(EntityStateDriveVehicle* self, Entity* entity,
                                                      const WorldPad* pad, int32_t mine)
{
    constexpr float kTippedOver = 0.30000001f;
    constexpr float kTipped = 0.94999999f;
    constexpr float kHoldTime = 1.0f;
    if (self->isAdding || self->noGetOutTime > 0.0f)
        return 0;
    Entity* const vehicle = self->vehicle;
    if (IsLocal(entity) && vehicle->editorCount > 0)
        return 1;
    if (Common_util_82206CB0(entity) && mine && IsLocal(entity))
    {
        bool held = !vehicle->unk36C && (Sample(pad).buttons & kReachButton);
        if (held && g_isOnline && vehicle->healthShare == 0.0f)
            held = false;
        const uint32_t flags = vehicle->vehicleState;
        const bool rests = !(flags & kVehicle400) && (flags & (kVehicle8 | kVehicle20 | kVehicle1)) &&
                           Dot(vehicle->velocity, vehicle->velocity) <= kSlowSq;
        bool over = false;
        if (rests)
        {
            Vec4 up;
            Common_util_82257258(vehicle, &up);
            over = Vec3_Normalize(up).y <= kTippedOver;
        }
        bool waits = false;
        if (held && !over && rests && entityStateDriveVehicle_shared_8245E1D0(self, kTipped, 1, nullptr))
        {
            self->flipHoldTime += entity->frameTime;
            if (self->flipHoldTime >= kHoldTime)
                self->wantsFlip = 1;
            else
                waits = true;
        }
        if (!waits)
        {
            self->flipHoldTime = 0.0f;
            if (over)
            {
                if (self->tippedIndicator)
                {
                    Vec4 point = entity->position;
                    point.y += entity->modelScale * entity->body->height * entity->scaleY * 2.0f;
                    Common_util_823D06F8(entity, self->tippedIndicator, nullptr, &point, 0);
                }
                self->isTippedOver = 1;
                if (held)
                    self->wantsFlip = 1;
            }
        }
    }
    const int32_t ruling =
        self->rules ? entityStateDriveVehicle_Slot5_helper_8245E430(self, entity, self->rules) : 0;
    if (ruling == 1)
        return 1;
    if (ruling == 2)
        entity->isDriveOffPath = 1;
    return 0;
}

namespace
{
// Getting in: it moves to the seat in an arc.
void StepGettingIn(EntityStateDriveVehicle* self, Entity* entity)
{
    Vec4 position;
    float seat[3];
    entityStateDriveVehicle_shared_8245B970(self, &position, seat);
    bool done = false;
    if (self->phaseTimeLeft != 0.0f)
    {
        self->phaseTimeLeft = CountDown(self->phaseTimeLeft, entity->frameTime);
        done = self->phaseTimeLeft == 0.0f;
    }
    const float t = 1.0f - self->phaseTimeLeft / self->getInTime;
    position = Mix(self->moveFrom, position, t);
    float angles[3];
    EulerAngles_LerpWrapped(self->moveFromAngles, seat, t, angles);
    position.y += Math_Sin_8221C130(t * kPi) * self->getInHeight;
    Common_util_821CD310(entity, &position, angles);
    if (done)
        entityStateDriveVehicle_SetPhase(self, kDriveSits);
}

// And out again.
void StepGettingOut(EntityStateDriveVehicle* self, EntityAC8* body, Entity* entity)
{
    constexpr float kAbilityDelay = 0.30000001f;
    if (self->needsGetOutPlace)
        return;
    if (self->isPutOut)
        Vector3_Store(body->fallStartPosition, entity->position);
    if (OutOfWater(body))
        self->wasOutOfWater = 1;
    bool done = false;
    if (self->phaseTimeLeft != 0.0f)
    {
        self->phaseTimeLeft = CountDown(self->phaseTimeLeft, entity->frameTime);
        done = self->phaseTimeLeft == 0.0f;
    }
    const float t = 1.0f - self->phaseTimeLeft / self->getOutTime;
    Vec4 position = Mix(self->moveFrom, self->getOutTo, t);
    position.y += Math_Sin_8221C130(t * kPi) * self->getInHeight;
    entity->wantedPosition = position;
    if (self->isPutOut)
    {
        Common_util_822302C8(body);
        Common_util_82224670(entity, self->moveFromAngles, 0);
    }
    else
    {
        float angles[3];
        EulerAngles_LerpWrapped(self->moveFromAngles, self->getOutToAngles, t, angles);
        Common_util_82224670(entity, angles, 0);
    }
    SetBodyCameraMode(body, self->vehicle ? entityStateDriveVehicle_Slot5_helper_8245BB70(self, entity, self->vehicle)
                                          : self->drivingCameraMode);
    if (done || self->hitWaterOnWay)
    {
        body->timersRun = 1;
        body->abilityDelays[1] = kAbilityDelay;
        entityStateDriveVehicle_shared_8245D050(self, body);
    }
}

// Goes into reversing when the vehicle does.
bool StartsReversing(EntityStateDriveVehicle* self, EntityAC8* body, const Entity* entity)
{
    if (!self->reverseAnimation || !entityStateDriveVehicle_shared_8245D3D8(self, entity))
        return false;
    entityStateDriveVehicle_shared_821C93B8(self, body, kSitReverses);
    return true;
}

void StepLeaning(EntityStateDriveVehicle* self, EntityAC8* body, Entity* entity)
{
    if (self->phaseTimeLeft != 0.0f)
        self->phaseTimeLeft = CountDown(self->phaseTimeLeft, entity->frameTime);
    if (self->phaseTimeLeft != 0.0f)
        return;
    const int32_t way = self->leanWay;
    if (self->accelerations[way] <= (way == 2 || way == 3 ? -20.0f : -30.0f))
        return;
    int32_t next = kSitSteers;
    if (Random() <= self->afterLeanChance)
    {
        if (self->moodFollowsLean && self->moodAnimations[1][0])
        {
            entityStateDriveVehicle_util_82265BD0(body->entity, self->moodAnimations[1], Suffix(body));
            next = kSitPlaysOnce;
        }
        else if (self->afterLeanAnimation)
        {
            Common_util_821C5848(body->entity, self->afterLeanAnimation);
            next = kSitPlaysOnce;
        }
    }
    entityStateDriveVehicle_shared_821C93B8(self, body, next);
}

void StepMode(EntityStateDriveVehicle* self, EntityAC8* body, Entity* entity, const WorldPad* pad)
{
    constexpr float kReactDelay = 5.0f;
    switch (self->mode)
    {
    case kSitSteers:
        if (!StartsReversing(self, body, entity))
            entityStateDriveVehicle_Slot5_helper_8245CB20(self, body, entity, pad, 1, 0);
        break;
    case kSitReverses:
        entityStateDriveVehicle_Slot5_helper_8245CC58(self, body, entity);
        break;
    case kSitReacts:
        if (!AnimationDone(entity))
            break;
        entityStateDriveVehicle_shared_821C93B8(self, body, kSitSteers);
        if (self->moodFollowsHit)
        {
            if (self->phase == kDriveSits && self->mode != kSitReacts && self->moodAnimations[0][0])
            {
                entityStateDriveVehicle_util_82265BD0(entity, self->moodAnimations[0], Suffix(body));
                self->mode = kSitReacts;
            }
            self->moodFollowsHit = 0;
            self->reactDelay = kReactDelay;
        }
        break;
    case kSitIdles:
    {
        if (StartsReversing(self, body, entity))
            break;
        entityStateDriveVehicle_Slot5_helper_8245CB20(self, body, entity, pad, 0, 1);
        float stick[2];
        Common_util_82230888(entity, pad, stick, 0);
        const Animation* const animation = PrimaryAnimation(entity);
        if (std::fabs(stick[0]) >= kStickMoved)
        {
            entityStateDriveVehicle_shared_821C93B8(self, body, kSitSteers);
        }
        else if (animation && XuiAssetProtocol_GetTotalSize_thunk(&animation->clip) == 1 &&
                 Animation_IsFinished(animation))
        {
            self->mode = kSitIdles;
            entityStateDriveVehicle_util_82265BD0(entity, self->idleAnimation, Suffix(body));
        }
        break;
    }
    case kSitLeans:
        entityStateDriveVehicle_Slot5_helper_8245CB20(self, body, entity, pad, 0, 1);
        StepLeaning(self, body, entity);
        break;
    case kSitPlaysOnce:
        entityStateDriveVehicle_Slot5_helper_8245CB20(self, body, entity, pad, 0, 0);
        if (!entityStateDriveVehicle_shared_8245CDE8(self, body) && AnimationDone(entity))
            entityStateDriveVehicle_shared_821C93B8(self, body, kSitSteers);
        break;
    default:
        break;
    }
}

// Takes on the vehicle's fade and, with healthShare at 0, keeps its grid box from being found.
void FollowFade(EntityStateDriveVehicle* self, Entity* entity)
{
    constexpr uint32_t kFadeFlag = 0x20;
    const Entity* const vehicle = self->vehicle;
    if (self->raisedGridBox)
    {
        if (vehicle->healthShare > 0.0f && entity->targetBox)
        {
            --entity->targetBox->removedCount;
            self->raisedGridBox = 0;
        }
    }
    else if (vehicle->healthShare == 0.0f && entity->targetBox)
    {
        Common_util_823A0B18(entity->targetBox);
        self->raisedGridBox = 1;
    }
    entity->colour.w = vehicle->colour.w;
    entity->colourWeight = 1.0f;
    if (vehicle->colour.w >= 1.0f)
        entity->drawFlags &= ~kFadeFlag;
    else
        entity->drawFlags |= kFadeFlag;
}
} // namespace

// 0x8245A1F8
void entityStateDriveVehicle_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld*, WorldPad* pad)
{
    constexpr int32_t kUnderWaterCallout = 240;
    constexpr float kUnderWaterTime = 2.0f;
    auto* const self = static_cast<EntityStateDriveVehicle*>(object);
    self->runTime += entity->frameTime;
    Common_util_822276F0(entity, kNoAngles);
    self->isTippedOver = 0;
    switch (self->phase)
    {
    case kDriveWaits:
        entityStateDriveVehicle_shared_8245C120(self);
        return;
    case kDriveGetsIn:
        StepGettingIn(self, entity);
        return;
    case kDriveSits:
        break;
    case kDriveGetsOut:
        StepGettingOut(self, body, entity);
        return;
    default:
        return;
    }

    if (self->reactDelay != 0.0f)
        self->reactDelay = CountDown(self->reactDelay, entity->frameTime);
    if (self->vehicle && Common_util_82206CB0(entity))
    {
        const uint32_t pressed = Sample(pad).pressed;
        if (pressed & 4)
            entityStateDriveVehicle_Slot5_helper_8245D6A8(entity, self->vehicle, 0x4000);
        if (pressed & 2)
            entityStateDriveVehicle_Slot5_helper_8245D6A8(entity, self->vehicle, 0x1000);
        else if (pressed & 8)
            entityStateDriveVehicle_Slot5_helper_8245D6A8(entity, self->vehicle, 0x2000);
    }
    entityStateDriveVehicle_Slot5_helper_8245D4C8(self, entity);
    entityStateDriveVehicle_Slot5_helper_8245D210(self, entity);
    entityStateDriveVehicle_Slot5_helper_8245CA50(self, body, entity, pad);
    StepMode(self, body, entity, pad);

    Entity* const vehicle = self->vehicle;
    if (!vehicle)
        return;
    Entity_C40* const seat = self->seat;
    if (!(seat->flags & kSeat20))
    {
        if (OutOfWater(body))
        {
            if (self->underWaterTime > kUnderWaterTime)
                Common_util_82223698(entity, kUnderWaterCallout, nullptr);
            self->underWaterTime = 0.0f;
        }
        else
        {
            self->underWaterTime += entity->frameTime;
        }
    }
    if (const EntityAudioPoint10* const point = SeatPoint(seat, self->seatPlace))
    {
        Vec4 position;
        float angles[3];
        entityStateDriveVehicle_util(seat, point, &position, angles);
        entityStateDriveVehicle_util_8223CB18(entity, &position, angles);
    }
    SetBodyCameraMode(body, entityStateDriveVehicle_Slot5_helper_8245BB70(self, entity, vehicle));
    FollowFade(self, entity);

    const bool mine = pad == reinterpret_cast<const WorldPad*>(Common_util_82201350(vehicle, false));
    if (mine)
    {
        entityStateDriveVehicle_Slot5_helper(self, pad, entity);
        entityStateDriveVehicle_Slot5_helper_8245CEC8(self, body, entity);
    }
    if (!entityStateDriveVehicle_Slot5_helper_8245C408(self, entity, pad, mine))
    {
        if (seat->ejectsRider && self->putOutAnimation)
            self->isPutOut = 1;
        else if (!(Pressed(pad, entity) & self->getOutButtons) || Flag(body, kActorBodyFlagPreventManualVehicleGetOut) ||
                 entity->screenCorruption)
            return;
    }
    entityStateDriveVehicle_SetPhase(self, kDriveGetsOut);
}

// 0x82256D08. While it reaches it draws bodies to the vehicle, then has the vehicle join the first that gets there.
void entityStateDriveVehicle_Slot6_helper(EntityStateDriveVehicle* self, Entity* entity, Entity* vehicle)
{
    constexpr float kPull = 50.0f;
    constexpr float kHold = 0.5f;
    constexpr int32_t kAnswer1 = 1; // with kAnswer2, it can join; without that one, it's only drawn in
    constexpr int32_t kAnswer2 = 2;
    if (entityStateDriveVehicle_shared(self, entity) && self->phase == kDriveSits)
    {
        Entity* other = nullptr;
        bool refused = false;
        uint32_t cell = 0;
        Vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
        for (auto* beam = InlineArray_Begin<ReachBeam>(self->reachBeams); beam < InlineArray_End<ReachBeam>(self->reachBeams);
             ++beam)
            beam->inReach = 0;
        Vec4 min;
        Vec4 max;
        Common_util_82216F80(vehicle->rigidBody, &min, &max);
        const auto* const recordEnd = InlineArray_End<ActorReachRecord>(entity->reachableBodies);
        for (const auto* record = InlineArray_Begin<ActorReachRecord>(entity->reachableBodies); record < recordEnd;
             ++record)
        {
            if (record->entity == vehicle)
                continue;
            Vec4 otherMin;
            Vec4 otherMax;
            Common_util_82216F80(record->body, &otherMin, &otherMax);
            if (self->reachIndicator)
            {
                Vec4 top = Mix(otherMin, otherMax, 0.5f);
                top.y = otherMax.y;
                Common_util_823D06F8(entity, self->reachIndicator, nullptr, &top, 0);
            }
            if (!self->isReaching)
                continue;

            if (!Aabb_Overlaps(&otherMin, &otherMax, &min, &max))
            {
                const Vec4 point = HavokEntity_Position(record->body);
                Vec4 place;
                Vehicle_GridPosToWorld(vehicle, &record->reattachCell, &place);
                const float mass = hkpRigidBody_getMass(HavokEntity_Motion(record->body));
                const Vec4 force = Times(Vec3_Normalize(Minus(place, point)), mass * kPull);
                Common_util_8234ADF0(record->body, &point, &force, entity->frameTime);
                vehicle->controlsOffTime = kHold;
            }
            else if (!other && self->nextJoinDelay == 0.0f)
            {
                const bool joins = (record->reattachAnswer & kAnswer1) && (record->reattachAnswer & kAnswer2);
                if (joins)
                {
                    other = record->entity;
                    cell = record->reattachCell;
                    rotation = record->reattachRotation;
                }
                if (!(record->reattachAnswer & kAnswer2) && !self->isAdding)
                {
                    refused = true;
                    ++vehicle->addingCount;
                    self->isAdding = 1;
                }
                if (joins)
                    continue;
            }

            auto* const beamEnd = InlineArray_End<ReachBeam>(self->reachBeams);
            auto* const beam = std::find_if(InlineArray_Begin<ReachBeam>(self->reachBeams), beamEnd,
                                            [&](const ReachBeam& entry) { return entry.target == record->entity; });
            if (beam != beamEnd)
            {
                beam->inReach = 1;
                continue;
            }
            *static_cast<ReachBeam*>(InlineArray_Push(&self->reachBeams)) = {
                new GravityGunBeam(entity->world, entity, record->entity, 1, 1, 0, true, nullptr, false), record->entity,
                1};
        }

        auto* beam = InlineArray_Begin<ReachBeam>(self->reachBeams);
        while (beam < InlineArray_End<ReachBeam>(self->reachBeams))
        {
            if (beam->inReach)
            {
                ++beam;
                continue;
            }
            if (beam->beam)
                GravityGunBeam_Stop(beam->beam);
            beam->beam = nullptr;
            InlineArray_Remove_822ED9F0(&self->reachBeams, beam);
        }
        if (other && !refused && entityStateDriveVehicle_util_8254BCF0(vehicle, other, &cell, &rotation))
            self->nextJoinDelay = kHold;
    }
    if (!self->isAdding && self->noGetOutTime != 0.0f)
        self->noGetOutTime = CountDown(self->noGetOutTime, entity->frameTime);
}

// 0x8245DD90. The place of the last block from the cell on, stepping to the grid's edge; out stays when there's none.
void entityStateDriveVehicle_Slot6_helper_8245DD90(Entity* vehicle, VehicleBlockGrid* grid, const uint32_t* cell,
                                                   const Vec4* step, int32_t subtract, Vec4* out)
{
    uint32_t position = *cell;
    for (;;)
    {
        PackedGridPos_AddVector(&position, step, subtract);
        if (!VehicleBlockGrid_IsPosInBounds(grid, &position))
            return;
        if (VehicleBlockGrid_GetCell(grid, &position))
            Vehicle_GridPosToWorld(vehicle, &position, out);
    }
}

// 0x8245DE10. Whether there's ground or water before the point and nothing on the way there, into out.
int32_t entityStateDriveVehicle_Slot6_helper_8245DE10(Entity* entity, Entity* vehicle, const Vec4* point,
                                                      float vehicleBottom, float yaw, float radius, Vec4* out)
{
    constexpr float kAway = 2.5f;
    constexpr float kReach = 3.0f;
    constexpr uint32_t kMask = 4;
    GameWorld* const world = entity->world;
    Vec4 from = Common_util_82208AE8(*point, yaw, kAway);
    Vec4 to = from;
    from.y = std::max(to.y, vehicleBottom) + kReach;
    to.y = std::min(to.y, vehicleBottom) - kReach;
    int32_t hit;
    {
        const Query query(world);
        hit = Common_util_82394E98(query.entry, &from, &to, radius, kMask, 0, 1, 0);
    }
    if (hit != 1)
    {
        float height;
        if (!world->water || !Common_util_8221D328(world->water, &from.x, &height, nullptr, 0) || height < to.y ||
            height > from.y)
            return 0;
        to.y = height;
    }
    Vec4 spot = to;
    spot.y -= radius;
    from = entity->position;
    from.y += radius;
    to.y += radius * 2.0f;
    Query query(world);
    query.Skip(vehicle);
    if (Common_util_82394E98(query.entry, &from, &to, radius, kMask, 0, 1, 0))
        return 0;
    *out = spot;
    return 1;
}

// 0x8245E008
int entityStateDriveVehicle_QsortCompareDesc(const void* a, const void* b)
{
    return static_cast<const WayOut*>(a)->stickMatch >= static_cast<const WayOut*>(b)->stickMatch ? -1 : 1;
}

// 0x8245D910. Where it gets out to: the side nearest the direction that has room, not the way the vehicle goes, else on
// top.
int32_t entityStateDriveVehicle_Slot6_helper_8245D910(Entity* entity, Entity* vehicle, const Entity_C40* seat,
                                                      const Vec4* direction, Vec4* out, float* yaw)
{
    constexpr float kFast = 5.0f;
    const int32_t turn = entityStateDriveVehicle_util_82367D30(vehicle->rotation);
    const Vec4 up = kBlockTurnYAxes[turn];
    Vec4 axis{0.0f, 0.0f, 1.0f, 0.0f};
    if (turn == 9 || turn == 13 || turn == 17 || turn == 21)
        axis = Vec4{0.0f, -1.0f, 0.0f, 0.0f};
    else if (turn == 11 || turn == 15 || turn == 19 || turn == 23)
        axis = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
    const Vec4 side = Vec3_Cross(axis, up);

    Vec4 top = seat->transform.r[3];
    WayOut ways[4];
    for (WayOut& way : ways)
        way = WayOut{top, 0.0f, 0.0f, 1};
    const uint32_t cell = seat->cell;
    float angles[3];
    Common_util_82217FD0(vehicle, angles);
    VehicleBlockGrid* const grid = &vehicle->blockGrid;
    entityStateDriveVehicle_Slot6_helper_8245DD90(vehicle, grid, &cell, &side, 0, &ways[0].position);
    ways[0].yaw = angles[1] - kHalfPi;
    entityStateDriveVehicle_Slot6_helper_8245DD90(vehicle, grid, &cell, &side, 1, &ways[1].position);
    ways[1].yaw = angles[1] + kHalfPi;
    entityStateDriveVehicle_Slot6_helper_8245DD90(vehicle, grid, &cell, &axis, 0, &ways[2].position);
    ways[2].yaw = angles[1];
    entityStateDriveVehicle_Slot6_helper_8245DD90(vehicle, grid, &cell, &axis, 1, &ways[3].position);
    ways[3].yaw = angles[1] + kPi;
    entityStateDriveVehicle_Slot6_helper_8245DD90(vehicle, grid, &cell, &up, 0, &top);

    float heading;
    if (LengthXZ(vehicle->velocity) > kFast && Vector3_ToYaw(&heading, vehicle->velocity))
    {
        const auto off = [&](const WayOut& way) { return std::fabs(WrapAngle(way.yaw - heading)); };
        std::min_element(std::begin(ways), std::end(ways),
                         [&](const WayOut& a, const WayOut& b) { return off(a) < off(b); })
            ->isClear = 0;
    }
    if (direction)
    {
        for (WayOut& way : ways)
            way.stickMatch = Dot(
                Vec3_Normalize(Minus(Common_util_82208AE8(way.position, way.yaw, 1.0f), entity->position)), *direction);
        std::qsort(ways, std::size(ways), sizeof(ways[0]), entityStateDriveVehicle_QsortCompareDesc);
    }

    const float radius = entity->modelScale * entity->body->radius * entity->scaleZ;
    Vec4 min;
    Vec4 max;
    Common_util_82216F80(vehicle->rigidBody, &min, &max);
    for (const WayOut& way : ways)
    {
        if (way.isClear && entityStateDriveVehicle_Slot6_helper_8245DE10(entity, vehicle, &way.position, min.y, way.yaw,
                                                                       radius, out))
        {
            Vector3_ToYaw(yaw, Minus(*out, entity->position));
            return 1;
        }
    }
    *out = top;
    out->y += radius * 2.0f;
    return 1;
}

// 0x8245AC38
void entityStateDriveVehicle_Slot6(Object* object, EntityAC8* body, Entity* entity, GameWorld*)
{
    constexpr float kOverSpot = 0.2f;
    constexpr uint32_t kBodyPlaced = 4;
    auto* const self = static_cast<EntityStateDriveVehicle*>(object);
    if (self->seat)
    {
        entityStateDriveVehicle_Slot6_helper(self, entity, self->vehicle);
        if (self->needsGetOutPlace && entityStateDriveVehicle_Slot6_helper_8245D910(
                                entity, self->vehicle, self->seat, self->hasGetOutDirection ? &self->getOutDirection : nullptr,
                                &self->getOutTo, &self->getOutToAngles[1]))
        {
            self->getOutTo.y += kOverSpot;
            if (self->getInSpeed > 0.0f)
            {
                self->getOutTime =
                    std::max(self->getOutTime, Length3(Minus(entity->position, self->getOutTo)) / self->getInSpeed);
                self->phaseTimeLeft = self->getOutTime;
                Actor_SetAnimSlotSpeed(entity, 0, self->getOutTime);
            }
            self->needsGetOutPlace = 0;
        }
    }
    if (self->phase == kDriveGetsOut && !self->hitWaterOnWay)
    {
        const CastHit& hit = body->contacts[3];
        if (hit.isHit && hit.body)
        {
            const uint8_t motion = HavokEntity_MotionType(hit.body);
            if (motion == 7 || motion == 6)
                self->hitWaterOnWay = 1;
        }
    }
    Entity* const vehicle = self->vehicle;
    if (self->wantsFlip)
    {
        if (!vehicle->unk36C && !(vehicle->bodyFlags & kBodyPlaced))
        {
            WorldMessageFlip message{};
            WorldMessage_Init(&message, kObjMsgAvatarFlip);
            message.unk0C = 1;
            message.flipper = nullptr;
            Send(vehicle, &message);
        }
        self->wantsFlip = 0;
    }
    if (!vehicle)
        return;
    void* const havok = vehicle->rigidBody;
    const bool fast = self->phase == kDriveSits && Vehicle_GetSpeedMph(vehicle) > self->fastSpeedMph;
    if (HavokEntity_PropertyValue(havok, kProperty2017))
    {
        if (!fast)
        {
            uint64_t old;
            hkpWorldObject_RemoveProperty(&old, havok, kProperty2017);
        }
    }
    else if (fast)
    {
        hkpWorldObject_AddProperty(havok, kProperty2017, 1);
    }
}

// 0x8245BCE8. Its vehicle broke in two, or merged: its seat may have gone over to the other.
void entityStateDriveVehicle_HandleMessage_helper(EntityStateDriveVehicle* self, const Entity* vehicle,
                                                  const Entity* other)
{
    constexpr float kDelay = 1.0f;
    if (self->vehicle == vehicle && self->isAdding)
    {
        --self->vehicle->addingCount;
        self->isAdding = 0;
        self->noGetOutTime = kDelay;
    }
    if ((self->vehicle != other && self->vehicle != vehicle) || !self->seat)
        return;
    Entity* const entity = self->body->entity;
    if (self->vehicle == self->seat->vehicle)
    {
        if (self->phase == kDriveSits)
            PlaceInSeat(self, entity);
        return;
    }
    self->nextVehicle = self->seat->vehicle;
    entityStateDriveVehicle_util_823D0AF0(entity, nullptr, nullptr);
}

// 0x8245BDC8. Goes over to the vehicle its seat went to, once that is in the world.
void entityStateDriveVehicle_HandleMessage_helper_8245BDC8(EntityStateDriveVehicle* self)
{
    Entity* const entity = self->body->entity;
    LeaveList(self);
    Common_util_8229C0B8(entity, 1);
    if (self->vehicle && Rides(self->vehicle, entity))
        entityStateDriveVehicle_shared_825F6B40(self->vehicle, self->seat, self->seatPlace, entity);
    Entity* const vehicle = self->nextVehicle;
    self->vehicle = vehicle;
    self->startDrive = Drive(vehicle);
    entityStateDriveVehicle_util_8229C048(entity, vehicle);
    if (self->phase == kDriveSits)
    {
        entityStateDriveVehicle_shared_825F6988(vehicle, self->seat, self->seatPlace, entity);
        entityStateDriveVehicle_shared_825EE120(vehicle, self->seat, &self->riderEntry);
        self->isListed = 1;
    }
    PlaceInSeat(self, entity);
    entityStateDriveVehicle_util_823D0AF0(entity, vehicle, self->seat);
    self->nextVehicle = nullptr;
}

// 0x8245C820. Plays the animations of being hit on a side, its own and the seat's.
int32_t entityStateDriveVehicle_HandleMessage_helper_8245C820(EntityStateDriveVehicle* self, EntityAC8* body,
                                                              int32_t side)
{
    // off_8212466C; side 1 is "left" for a buggy's driver.
    static constexpr struct
    {
        const char* name;
        int32_t state; // the seat's
    } kSides[] = {{"front", 4}, {"right", 6}, {"left", 5}, {"rear", 7}};
    if (!self->hitAnimationPrefix[0])
        return 0;
    char name[64];
    String_Printf(name, sizeof(name), "%s%s", self->hitAnimationPrefix, kSides[side].name);
    if (!entityStateDriveVehicle_util_82265BD0(body->entity, name, Suffix(body)))
        return 0;
    self->mode = kSitReacts;
    Entity_C40* const seat = self->seat;
    if (!Block_StateLocked(seat))
        Block_StartState(seat, kSides[side].state);
    MatchSeatSpeed(seat, body->entity);
    return 1;
}

// 0x8245C710
void entityStateDriveVehicle_HandleMessage_helper_8245C710(EntityStateDriveVehicle* self,
                                                           const VehicleMessageImpact* message)
{
    constexpr float kHurt = 0.5f;
    constexpr float kMostHurt = 50.0f;
    EntityAC8* const body = self->body;
    const float strength = Length3(message->impact);
    if (self->rules && self->rules->impactsHurt)
        entityStateDriveVehicle_util_82279988(body, std::min(strength * kHurt, kMostHurt));
    self->lastImpact = strength;
    if (self->phase == kDriveSits && self->mode != kSitReacts)
        entityStateDriveVehicle_HandleMessage_helper_8245C820(self, body, message->side);
}

namespace
{
void OnImpact(EntityStateDriveVehicle* self, Entity* entity, const VehicleMessageImpact* message)
{
    constexpr int32_t kPleased = 2; // the mood its mind's target being hit gives it
    const bool own = message->hitEntity->targetKind & 1;
    if (message->vehicle == entity->ride)
    {
        if (!own && self->reactDelay == 0.0f)
            self->moodFollowsHit = 1;
        entityStateDriveVehicle_HandleMessage_helper_8245C710(self, message);
        return;
    }
    const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
    const Entity* const ride = target ? Common_util_822179F0(target->entity) : nullptr;
    if (message->vehicle == ride && !own)
    {
        MoodReactionMessage mood{};
        WorldMessage_Init(&mood, kMsgActorMoodReaction);
        mood.mood = kPleased;
        Send(entity, &mood);
    }
}

void OnRemoved(EntityStateDriveVehicle* self, const void* object)
{
    if (object == self->vehicle)
        self->vehicle = nullptr;
    auto* beam = InlineArray_Begin<ReachBeam>(self->reachBeams);
    while (beam < InlineArray_End<ReachBeam>(self->reachBeams))
    {
        if (beam->target != object)
        {
            ++beam;
            continue;
        }
        if (beam->beam)
            GravityGunBeam_Stop(beam->beam);
        beam->beam = nullptr;
        InlineArray_Remove_822ED9F0(&self->reachBeams, beam);
    }
}

void PlayCustomAnimation(EntityStateDriveVehicle* self, Entity* entity, const CustomStateAnimationMessage* message)
{
    if (message->entry)
    {
        Common_util_821C5848(entity, message->entry);
    }
    else if (message->animation)
    {
        AnimMixParams params;
        params.blendType = 32;
        params.layerFade = 0.2f;
        params.wrapMode = 1;
        params.endMode = 64;
        params.playFade = 0.2f;
        params.eventsId = message->events;
        avatar_PlayAnimInSlot(entity, 0, &params, &message->animation);
    }
    self->mode = kSitReacts;
}
} // namespace

// 0x8245AE88
void entityStateDriveVehicle_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntityStateDriveVehicle*>(object);
    EntityAC8* const body = self->body;
    Entity* const entity = body->entity;
    switch (static_cast<const WorldMessage*>(message)->type)
    {
    case kMsgActorMoodReaction:
    {
        const auto* const mood = static_cast<const MoodReactionMessage*>(message);
        if (self->phase != kDriveSits || (self->mode == kSitReacts && !mood->interrupts) || mood->mood < 1 ||
            mood->mood > 3 || !self->moodAnimations[mood->mood - 1][0])
            break;
        entityStateDriveVehicle_util_82265BD0(entity, self->moodAnimations[mood->mood - 1], Suffix(body));
        self->mode = kSitReacts;
        break;
    }
    case kObjMsgActorPlayCustomStateAnimation:
        if (self->phase == kDriveSits)
            PlayCustomAnimation(self, entity, static_cast<const CustomStateAnimationMessage*>(message));
        break;
    case kMsgActorRemoteStateExit:
        if (self->phase > kDriveNone && self->phase <= kDriveSits)
            entityStateDriveVehicle_SetPhase(self, kDriveGetsOut);
        break;
    case kObjMsgActorStateCreateNetSyncData:
        static_cast<WorldMessageStateNetSync*>(message)->syncData = BanjoactorNetObjVDTStateDriveVehicle_Create();
        return;
    case kObjMsgSceneAvatarInserted:
        if (static_cast<const WorldMessageAvatarInserted*>(message)->object == self->nextVehicle)
            entityStateDriveVehicle_HandleMessage_helper_8245BDC8(self);
        break;
    case kObjMsgSceneAvatarRemoved:
        OnRemoved(self, static_cast<const WorldMessageAvatarInserted*>(message)->object);
        break;
    case kObjMsgBanjoActorOccupiedBlockDetaching:
        entityStateDriveVehicle_shared_825F6B40(self->vehicle, self->seat, self->seatPlace, entity);
        break;
    case kMsgBanjoActorReorientDrivenVehicle:
        self->wantsFlip = 1;
        break;
    case kMsgBanjoActorVehicleImpact:
        OnImpact(self, entity, static_cast<const VehicleMessageImpact*>(message));
        break;
    case kObjMsgBanjoSceneVehicleBreakUp:
    {
        const auto* const broken = static_cast<const VehicleMessageBreakUp*>(message);
        entityStateDriveVehicle_HandleMessage_helper(self, broken->vehicle, broken->newVehicle);
        break;
    }
    default:
        break;
    }
    actorState_HandleMessage(object, message);
}

// 0x82205278
const ObjectClass* EntityStateDriveVehicle_GetClass()
{
    static const ActorPartClass objectClass = {{entityStateDriveVehicle_GetSize, entityStateDriveVehicle_Init,
                                                entityStateDriveVehicle_Destroy, entityStateDriveVehicle_HandleMessage,
                                                nullptr},
                                               entityStateDriveVehicle_Slot5,
                                               entityStateDriveVehicle_Slot6};
    return &objectClass;
}
