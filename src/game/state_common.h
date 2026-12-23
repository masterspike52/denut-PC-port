#pragma once

#include <cmath>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/actor_parts.h"
#include "game/anim_clip.h"
#include "game/anim_layers.h"
#include "game/animation.h"
#include "game/entity.h"
#include "game/entity_states.h"
#include "game/worlds.h"

// The actorBodyFlagId_ names' flags, by their place in kActorBodyFlagNameTable plus 1; bits of an EntityAC8_118.
enum ActorBodyFlag : uint32_t
{
    kActorBodyFlagCanBeFlipped = 1,
    kActorBodyFlagCouldStartFlocking = 2,
    kActorBodyFlagDisableDamage = 3,
    kActorBodyFlagDroneAppear = 4,
    kActorBodyFlagForceStepAssist = 5,
    kActorBodyFlagForceWalkQueryStandState = 6,
    kActorBodyFlagHasBeenSuckedUp = 7,
    kActorBodyFlagHitByBootInBox = 8,
    kActorBodyFlagIgnoreAir = 9,
    kActorBodyFlagIgnorePathFinding = 10,
    kActorBodyFlagInVehicleRepairAvailable = 11,
    kActorBodyFlagIntoStand = 12,
    kActorBodyFlagIntoStandCanBreakOut = 13,
    kActorBodyFlagIntoStandTimedLoopAnim = 14,
    kActorBodyFlagIsAdjustingPositionForFloor = 15,
    kActorBodyFlagIsAirBased = 16,
    kActorBodyFlagIsAtWaterTop = 17,
    kActorBodyFlagIsAttachedToAttachAvatar = 18,
    kActorBodyFlagIsAttacking = 19,
    kActorBodyFlagIsAttackingAttachAvatar = 20,
    kActorBodyFlagIsBeingHit = 21,
    kActorBodyFlagIsBeingZapped = 22,
    kActorBodyFlagIsCarrying = 23,
    kActorBodyFlagIsCheering = 24,
    kActorBodyFlagIsChewing = 25,
    kActorBodyFlagIsCloaked = 26,
    kActorBodyFlagIsContactingStep = 27,
    kActorBodyFlagIsContactingWall = 28,
    kActorBodyFlagIsCringing = 29,
    kActorBodyFlagIsCrouching = 30,
    kActorBodyFlagIsDizzy = 31,
    kActorBodyFlagIsDriver = 32,
    kActorBodyFlagIsDropping = 33,
    kActorBodyFlagIsDying = 34,
    kActorBodyFlagIsEditingVehicle = 35,
    kActorBodyFlagIsFalling = 36,
    kActorBodyFlagIsFlockLeader = 37,
    kActorBodyFlagIsFlocking = 38,
    kActorBodyFlagIsFlying = 39,
    kActorBodyFlagIsFrightened = 40,
    kActorBodyFlagIsFrozen = 41,
    kActorBodyFlagIsGettingUp = 42,
    kActorBodyFlagIsGrabbingLedge = 43,
    kActorBodyFlagIsGruntbotExploder = 44,
    kActorBodyFlagIsGruntbotNudger = 45,
    kActorBodyFlagIsGuardingSetupPosition = 46,
    kActorBodyFlagIsGunner = 47,
    kActorBodyFlagIsHelpingOfficerInTrouble = 48,
    kActorBodyFlagIsHoldingWeapon = 49,
    kActorBodyFlagIsHoppingOnOrOffSeat = 50,
    kActorBodyFlagIsHovering = 51,
    kActorBodyFlagIsIdle = 52,
    kActorBodyFlagIsInBuggy = 53,
    kActorBodyFlagIsInContainer = 54,
    kActorBodyFlagIsInDialog = 55,
    kActorBodyFlagIsInKnockDown = 56,
    kActorBodyFlagIsInLongGrass = 57,
    kActorBodyFlagIsInVehicle = 58,
    kActorBodyFlagIsInVehicleSeat = 59,
    kActorBodyFlagIsJumping = 60,
    kActorBodyFlagIsLyingOnTheFloor = 61,
    kActorBodyFlagIsOnClimbPole = 62,
    kActorBodyFlagIsOnTheFloor = 63,
    kActorBodyFlagIsOnTightRope = 64,
    kActorBodyFlagIsPassenger = 65,
    kActorBodyFlagIsPickingUp = 66,
    kActorBodyFlagIsPolice = 67,
    kActorBodyFlagIsPoliceSergeant = 68,
    kActorBodyFlagIsPushing = 69,
    kActorBodyFlagIsReorienting = 70,
    kActorBodyFlagIsRetreating = 71,
    kActorBodyFlagIsRolling = 72,
    kActorBodyFlagIsScared = 73,
    kActorBodyFlagIsShooting = 74,
    kActorBodyFlagIsSitting = 75,
    kActorBodyFlagIsSleeping = 76,
    kActorBodyFlagIsSliding = 77,
    kActorBodyFlagIsStanding = 78,
    kActorBodyFlagIsStandingOnCharacter = 79,
    kActorBodyFlagIsStunned = 80,
    kActorBodyFlagIsSucking = 81,
    kActorBodyFlagIsSummoningVehicle = 82,
    kActorBodyFlagIsSwimming = 83,
    kActorBodyFlagIsSwimmingSurface = 84,
    kActorBodyFlagIsTakingOff = 85,
    kActorBodyFlagIsTeleportingToDestination = 86,
    kActorBodyFlagIsThrowing = 87,
    kActorBodyFlagIsTurning = 88,
    kActorBodyFlagIsWaking = 89,
    kActorBodyFlagIsWalking = 90,
    kActorBodyFlagIsWaterBased = 91,
    kActorBodyFlagLockTargetCylinder = 92,
    kActorBodyFlagNoAttackUntilLanded = 93,
    kActorBodyFlagPreventManualVehicleGetOut = 94,
    kActorBodyFlagPushAgainstContactAvatars = 95,
    kActorBodyFlagSavingBlueprint = 96,
    kActorBodyFlagSupressAlert = 97,
    kActorBodyFlagSupressAlertInOthers = 98,
    kActorBodyFlagSupressAttackReactions = 99,
    kActorBodyFlagSupressWater = 100,
    kActorBodyFlagUnderSuckUpControl = 101,
    kActorBodyFlagWrenchItActive = 102,
};

// Message types worlds.h doesn't have, named by the type table's own strings (0x821051F8).
constexpr int32_t kMsgAvatarCarryActionAdded = 7;            // objMsgId_Avatar_CarryActionAdded
constexpr int32_t kMsgAvatarCarryActionLost = 8;            // objMsgId_Avatar_CarryActionLost
constexpr int32_t kMsgAvatarFlipFindPreferredUpVector = 26;  // objMsgId_Avatar_FlipFindPreferredUpVector
constexpr int32_t kMsgAvatarFlipping = 27;                   // objMsgId_Avatar_Flipping
constexpr int32_t kMsgAvatarHitContactActor = 39;            // objMsgId_Avatar_HitContactActor
constexpr int32_t kMsgAvatarHitByActor = 40;                 // objMsgId_Avatar_HitByActor
constexpr int32_t kMsgActorDying = 78;                       // objMsgId_Actor_Dying
constexpr int32_t kMsgActorFallCrashLand = 81;               // objMsgId_Actor_FallCrashLand
constexpr int32_t kMsgActorHitConnected = 85;                // objMsgId_Actor_HitConnected
constexpr int32_t kMsgActorHitConnectedNoReact = 86;         // objMsgId_Actor_HitConnectedNoReact
constexpr int32_t kMsgActorRemoteStateExit = 98;             // objMsgId_Actor_Remote_StateExit
constexpr int32_t kMsgBanjoActorVehicleSeatChecking = 180;   // objMsgId_Banjo_Actor_VehicleSeatChecking
constexpr int32_t kMsgBanjoAvatarHitByFire = 191;            // objMsgId_Banjo_Avatar_HitByFire
constexpr int32_t kMsgBanjoAvatarGrabIsCarried = 222;       // objMsgId_Banjo_Avatar_Grab_IsCarried
constexpr int32_t kMsgBanjoAvatarRustBallAttached = 234;     // objMsgId_Banjo_Avatar_RustBallAttached
constexpr int32_t kMsgBanjoAvatarRustBallDetached = 235;     // objMsgId_Banjo_Avatar_RustBallDetached
constexpr int32_t kMsgBanjoAvatarRustBallShouldExplode = 236; // objMsgId_Banjo_Avatar_RustBallShouldExplode

// Port-only helpers for the code the states inline.
namespace actor_state
{
constexpr float kPi = 3.1415927f;
constexpr float kHalfPi = 1.5707964f;
constexpr float kStickIdleSq = 0.010000001f;

inline bool Flag(const EntityAC8* body, uint32_t flag)
{
    return reinterpret_cast<const uint8_t*>(body->flags)[flag >> 3] & (1u << (flag & 7));
}
inline void SetFlag(EntityAC8* body, uint32_t flag)
{
    reinterpret_cast<uint8_t*>(body->flags)[flag >> 3] |= static_cast<uint8_t>(1u << (flag & 7));
}
inline void ClearFlag(EntityAC8* body, uint32_t flag)
{
    reinterpret_cast<uint8_t*>(body->flags)[flag >> 3] &= static_cast<uint8_t>(~(1u << (flag & 7)));
}
// What the states write inline: the flag set or cleared by the value.
inline void PutFlag(EntityAC8* body, uint32_t flag, bool value)
{
    if (value)
        SetFlag(body, flag);
    else
        ClearFlag(body, flag);
}

int32_t StateByName(const char* name); // the state an "actorBodyStateId_" name gives, 0 when unknown
int32_t FlagByName(const char* name);  // the flag an "actorBodyFlagId_" name gives, likewise

inline const PadSample& Sample(const WorldPad* pad)
{
    return pad->state.samples[pad->state.latestIndex];
}
// The buttons pressed since the last sample that the entity doesn't have blocked.
inline uint32_t Pressed(const WorldPad* pad, const Entity* entity)
{
    return Sample(pad).pressed & ~entity->blockedButtons;
}
// Whether the left stick is ignored or at rest.
inline bool StickIdle(const WorldPad* pad, const Entity* entity)
{
    const PadSample& sample = Sample(pad);
    return entity->ignoresStick[0] || sample.leftX * sample.leftX + sample.leftY * sample.leftY < kStickIdleSq;
}

inline float Length3(const Vec4& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}
inline float LengthXZ(const Vec4& v)
{
    return std::sqrt(v.x * v.x + v.z * v.z);
}

// The product its speeds are scaled by, times carrySpeedScale: how fast it goes in mode 2.
inline float TopSpeed(const EntityAC8* body)
{
    return body->carrySpeedScale * body->speedLimitScale * body->speedScale * body->runSpeed;
}

// The states' own acceleration while they last: velocityGain scaled and maxAcceleration at 500.
void PushAcceleration(EntityAC8* body, float scale);
void PopAcceleration(EntityAC8* body);

// Puts a turn record before the body's others for each of pitch, yaw and roll, and takes it away again.
void PushTurnRecords(EntityAC8* body);
void PopTurnRecords(EntityAC8* body);

// In mode 2 its physics body takes flag 0x80, for the local player or with flag ForceStepAssist only.
void PutStepAssist(EntityAC8* body, bool anyMode = false);
void ClearStepAssist(EntityAC8* body);

// Counts a state among those that keep its isUnderwater up to date, and takes it off again.
void WatchWater(EntityAC8* body);
void UnwatchWater(EntityAC8* body);

// Whether its health has run out.
bool LifeSpent(const EntityAC8* body);

// Raises its invulnerableCounts while a state lasts; it lowers its counterHoldCount again at its end.
void HoldCounters(EntityAC8* body);

// Its centerOfMassShift, which moves its body's centre of mass while it's set.
void ClearCenterOfMassShift(Entity* entity);
void SetCenterOfMassShift(Entity* entity, const Vec4& shift);

// Has what turns its body hold the rotation, and lets it go again.
void HoldRotation(EntityAC8* body, const Vec4& rotation);
void ReleaseRotation(EntityAC8* body);

// Quiets its entity's impacts and scrapes unless something hit, caught or shook it; whether it did.
bool QuietCollisions(EntityAC8* body);
void RestoreCollisions(EntityAC8* body);

// Counts a state among those that keep its buddy from starting over, and takes it off again.
void HoldCarried(EntityAC8* body);
void ReleaseCarried(EntityAC8* body);

// The states its body's class gives for standing and for walking off.
int32_t ClassState28(EntityAC8* body);
int32_t ClassState2C(EntityAC8* body);

bool IsLocal(const Entity* entity);
float Random(); // the next random value from 0 up to 1
void Send(Entity* entity, void* message);

// The animation in the entity's first slot, or null.
const Animation* PrimaryAnimation(const Entity* entity);
// Whether that one has crossed the time in its last step.
bool PrimaryCrossed(const Entity* entity, float time);

// objMsgId_Avatar_AnimationEvent.
struct StateAnimationEventMessage
{
    int32_t type;
    float time;
    int32_t index;
    const AnimMixEvent* event;
    int32_t phase; // 0 as the event starts
};
// An event of type 1 coming or going raises or lowers a count.
int32_t CountEvent1(const void* message, int32_t count);

// Whether the message is an animation event.
inline bool IsAnimationEvent(const void* message)
{
    return static_cast<const WorldMessage*>(message)->type == kObjMsgAvatarAnimationEvent;
}
// Whether it tells that something other than the entity's own took up a carry.
bool IsOthersCarry(const EntityAC8* body, const void* message);

// Moves the entity to the point, through its parent's frame when it has one, and rebuilds its transform.
void PlaceAt(Entity* entity, const Vec4& position);

// The angle to within pi of 0.
inline float WrapAngle(float angle)
{
    const float turns = angle * 0.15915494f;
    return (turns - std::nearbyint(turns)) * 6.2831855f;
}

// How long is left once dt has gone, 0 at the least.
inline float CountDown(float left, float dt)
{
    return left - dt > 0.0f ? left - dt : 0.0f;
}

// Messages that name an entity and nothing else.
struct StateEntityMessage : WorldMessage
{
    Entity* entity; // 0x04
};
} // namespace actor_state

float Actor_GetPrimaryAnimTime(const Entity* entity); // 0x82239EF0, 0 to 1; 0 without an animation
bool Avatar_IsBaseAnimFinished(const Entity* entity); // 0x8229B110, a looping one's: it has just come round
void Common_util_823CC4F0(EntityAC8* body);           // 0x823CC4F0, puts its buddy to phase 1 and stops its animation
void Common_util_823CC480(EntityAC8* body);           // 0x823CC480, starts its buddy's again

// A state to change to on a button press while a flag is clear.
struct StateFlagButtons
{
    int32_t state;        // 0x00, the state
    int32_t blockingFlag; // 0x04, the flag, 0 for none
    uint32_t buttons;     // 0x08, the buttons
};
struct StateFlagButtonsParams
{
    char state[0x40];        // 0x00
    char blockingFlag[0x40]; // 0x40
    uint32_t buttons;        // 0x80
};
static_assert(sizeof(StateFlagButtonsParams) == 0x84);

// A state to change to on a button press.
struct StateButtons
{
    int32_t state;    // 0x00
    uint32_t buttons; // 0x04
};

// A state to change to as it goes into the water, and the callout it plays there.
struct StateCallout
{
    int32_t state;   // 0x00, the state
    int32_t callout; // 0x04, the callout
    float height;    // 0x08, how far over the water's surface it plays
};
struct StateCalloutParams
{
    char state[0x40];   // 0x00
    char callout[0x40]; // 0x40
    float height;       // 0x80
};
static_assert(sizeof(StateCalloutParams) == 0x84);

// A state to change to once it has nothing to stand on.
struct StateOffFloor
{
    int32_t state;          // 0x00
    int32_t ignoresMovable; // 0x04, set, a body it stands on with a mass counts as nothing
    int32_t ignoresTarget;  // 0x08, set, so does its mind's target
};

// The states of getting in a vehicle and of picking up and flipping things, 44 bytes.
struct StateInteractions // 0x821D3438
{
    int32_t seatState;     // 0x00, the state to sit in a seat with
    int32_t gunnerState;   // 0x04, in a seat of way 4
    int32_t grenadeState;  // 0x08, in one of way 16
    int32_t seatHoldState; // 0x0C, the state seatButtons held for half a second changes to
    float seatHoldTime;    // 0x10, how long it has been
    uint32_t seatButtons;  // 0x14, the buttons of the seat states
    uint32_t carryButtons; // 0x18, the buttons Common_util_helper_821F36B8 goes by
    int32_t flipState;     // 0x1C, the state to flip things with
    uint32_t flipButton;   // 0x20, its button
    int32_t flipTriggered; // 0x24, set once that has been held long enough or let go
    int32_t flipWasHeld;   // 0x28, set when it was held
};
struct StateInteractionsParams
{
    char seatState[0x40];     // 0x00
    char gunnerState[0x40];   // 0x40
    char seatHoldState[0x40]; // 0x80
    uint32_t seatButtons;     // 0xC0
    uint32_t carryButtons;    // 0xC4
    char flipState[0x40];     // 0xC8
    uint32_t flipButton;      // 0x108
};
static_assert(sizeof(StateInteractionsParams) == 0x10C);

// An asset's 56 bytes: how it turns and slows with the stick.
struct StickSteering // 0x82540DF0
{
    float turnAngle;       // 0x00, how far the stick turns it
    float leanAngle;       // 0x04, how far it leans
    float turnRecord[3];   // 0x08, the turn record of its yaw and roll
    float unk14;           // 0x14
    float pitchAngle;      // 0x18, how far the stick pitches it
    float pitchMinStep;    // 0x1C, the slowest step of its pitch's turn record
    float slowPitchStep;   // 0x20, the fastest at slowSpeed's speed
    float fastPitchStep;   // 0x24, and at fastSpeed's
    float slowSpeed;       // 0x28
    float fastSpeed;       // 0x2C
    float pitchGain;       // 0x30, the gain
    uint32_t boostButtons; // 0x34, the buttons that speed it up
};
static_assert(sizeof(StickSteering) == 0x38);

struct SteeredSpeed // 0x825410B0
{
    float speed;        // 0x00, the speed
    float deceleration; // 0x04, how fast it drops
};

// objMsgId_Avatar_CarryActionAdded.
struct StateCarryMessage : WorldMessage
{
    Entity* entity; // 0x04, the entity that got it
    void* body;     // 0x08, its body
};

// objMsgId_Actor_HitConnected: an attack of the entity's hit something.
struct ActorHitConnectedMessage : WorldMessage
{
    uint8_t unk04[0xC];
    int32_t hitPointId; // 0x10, the id of its model's hit point
    uint8_t unk14[0xC];
    Vec4 direction;   // 0x20, the way it was hit
    Entity* target;   // 0x30, what was hit
    void* targetBody; // 0x34, its hkpRigidBody, or null
    uint8_t material; // 0x38, the surface's sound material
    const struct Array* hits; // 0x3C, its WorldQuery_Hits, one at least
    Vec4 pushPoint; // 0x40, where the body is pushed
    int32_t reacts; // 0x50
};

// Each of these checks for one change of state, sets the state's nextState for it and says whether it did.
bool Common_util_821F2E00(ActorState* state, const WorldPad* pad, const StateFlagButtons* record); // 0x821F2E00
// A press of the buttons up to 0.15 seconds ago counts too. It takes the floor unless worksOffFloor is set, and with
// blockedBySliding set not sliding on it.
bool Common_util_821F2EC0(ActorState* state, const WorldPad* pad, const StateButtons* record, int32_t worksOffFloor,
                          int32_t blockedBySliding);                                // 0x821F2EC0
bool Common_util_821F3030(ActorState* state, const int32_t* next);                  // 0x821F3030
bool Common_util_821F3118(ActorState* state, const int32_t* next, int32_t noStick); // 0x821F3118
bool Common_util_821F31D0(ActorState* state, const StateCallout* record);           // 0x821F31D0
bool Common_util_821F3260(ActorState* state, const WorldPad* pad, const StateButtons* record,
                          int32_t* found); // 0x821F3260
bool Common_util_821F3368(Entity* entity, ActorState* state, const WorldPad* pad, StateInteractions* record); // 0x821F3368
// Whether the local player picks up what's in reach, or lets go of what it carries, by record's carryButtons.
bool Common_util_helper_821F36B8(Entity* entity, ActorState* state, const WorldPad* pad,
                                 StateInteractions* record); // 0x821F36B8
// Outlines the body in the player's reach: other is its entity, and the rest say what kind of thing it is.
void Common_util_helper_8253DAD8(Entity* entity, void* body, Entity* other, bool vehicle, bool rope,
                                 bool model); // 0x8253DAD8
bool Common_util_82540040(ActorState* state, const WorldPad* pad,
                          const StateButtons* record);                   // 0x82540040, off the water
bool Common_util_82540100(ActorState* state, const int32_t* next);       // 0x82540100, a climb pole
bool Common_util_82540248(ActorState* state, const StateOffFloor* record);                     // 0x82540248
bool Common_util_82540360(ActorState* state, const int32_t* next);                             // 0x82540360
bool Common_util_825403D8(ActorState* state, const WorldPad* pad, const StateButtons* record); // 0x825403D8
bool Common_util_825405F8(ActorState* state);                                                  // 0x825405F8, a ledge
bool Common_util_825406E0(ActorState* state, const StateInteractions* record, uint8_t held);   // 0x825406E0
// Port-only: that once record's button has been let go or held.
bool StepFlip(ActorState* state, StateInteractions* record);
bool Common_util_825407A0(const ActorState* state, int32_t countsPushes); // 0x825407A0, it runs into a wall

void Common_util_8253FE40(StateFlagButtons* record, const StateFlagButtonsParams* params);   // 0x8253FE40
void Common_util_8253FED8(StateCallout* record, const StateCalloutParams* params);           // 0x8253FED8
void Common_util_821D3438(StateInteractions* record, const StateInteractionsParams* params); // 0x821D3438

bool Common_util_82540DF0(StickSteering* out, const AssetId* asset);                          // 0x82540DF0
float Common_util_82540E68(EntityAC8* body, const float* stick, const StickSteering* params); // 0x82540E68
void Common_util_82540F98(EntityAC8* body, const float* stick, const StickSteering* params);  // 0x82540F98
void Common_util_825410B0(SteeredSpeed* out, const EntityAC8* body);                          // 0x825410B0
void Common_util_82541138(SteeredSpeed* speed, EntityAC8* body, const WorldPad* pad, uint32_t buttons); // 0x82541138

// The stick's two values, 0 while the entity ignores it.
void Common_util_82230888(const Entity* entity, const WorldPad* pad, float* out, int32_t stick); // 0x82230888
// The left stick's angle and how far it's pushed, up to 1; nothing while the body can't be steered.
void Common_util_82230748(const EntityAC8* body, const WorldPad* pad, float* angle, float* amount); // 0x82230748
void Common_util_82230808(EntityAC8* body, const WorldPad* pad, float maxAmount, int32_t slope, int32_t alongWall,
                          int32_t velocity, int32_t pitch, float facing, int32_t useFacing); // 0x82230808
// Turns the entity the way the stick points, or toward the vehicle it edits, keeping the yaw in angle; gives how far
// from that it faces. slope tilts it with the ground.
float Common_util_8222E370(EntityAC8* body, Entity* entity, const WorldPad* pad, int32_t slope,
                           float* angle); // 0x8222E370
void Common_util_8227C5C0(EntityAC8* body, float scale);              // 0x8227C5C0, scales its turn records
void Common_util_823A28E0(EntityAC8* body, const Vec4* point);        // 0x823A28E0, turns it toward the point
void Common_util_8227ACE8(EntityAC8* body); // 0x8227ACE8, lowers its noCollisionCount, with objMsgId_Actor_PushOut at 0
// Turns the entity toward the angle and has it head there at amount of its top speed. slope tilts it with the ground,
// velocity swings its velocity round at once, and useFacing goes the way it faces past the amount facing.
void entityStateJump_util(EntityAC8* body, float amount, float angle, float maxAmount, float facing, int32_t slope,
                          int32_t alongWall, int32_t velocity, int32_t pitch, int32_t useFacing); // 0x822032A0
void entityStateJump_util_helper(EntityAC8* body, float amount, float speed, float angle, Vec4* out, int32_t velocity,
                                 int32_t pitch); // 0x82203428
// The pitch and roll that lay an entity facing the angle on the normal's slope.
void entityStateTightRope_util(const Vec4& normal, float angle, float* pitch, float* roll); // 0x821F4308
void Common_util_821E3CC0(EntityAC8* body);                       // 0x821E3CC0, stands it on the ground's slope
void Common_util_822302C8(EntityAC8* body);                       // 0x822302C8, stands it upright
void Common_util_822145F8(EntityAC8* body);                       // 0x822145F8, keeps it facing as it does
void Common_util_82218850(const Entity* entity, float* out);      // 0x82218850, the 3 angles of its wantedRotation
Vec4 Common_util_821D7FF0(const EntityAC8* body, const Vec4* point); // 0x821D7FF0, facing the point, else its target
bool Common_util_822397B0(const EntityAC8* body, float height);   // 0x822397B0, it's on the floor or that near it
bool Common_util_821E8B38(const EntityAC8* body, float scale);    // 0x821E8B38, it's off the floor and over a drop
// How long its animation is to take for its root to move it at the speed; false when it has no moving root.
bool Common_util_821EACB0(const EntityAC8* body, float speed, float* out); // 0x821EACB0
bool Common_util_helper_821EADA0(const Entity* entity, Vec4* out);         // 0x821EADA0, its root's translation, scaled
int32_t entityStateKnockDown_util(EntityAC8* body); // 0x8227B9C0, sends objMsgId_Actor_Dying once
// Sets what the entity's 0xC58 and 0xC5C hold, telling both the old and the new entity.
void entityMindPlayer_util_823D0A58(Entity* entity, void* held, Entity* object); // 0x823D0A58, a body and its entity
bool Common_util_821DE6D8(const EntityAC8* body, const int32_t* flags, int32_t count); // 0x821DE6D8, any of them is set
void Common_util_823CE4F8(EntityAC8* body);   // 0x823CE4F8, its speedLimitScale and flag 77 from slideAmount
void banjoactor_util_8253D990(EntityAC8* body, int32_t atOnce); // 0x8253D990, lets go of what it carries
bool Character_util_8253FDE0(const Entity* entity, int32_t index); // 0x8253FDE0, its player has the ability's flag
// Shows the local player an indicator on the object, or at the position.
bool Common_util_823D06F8(Entity* entity, int32_t type, Object* object, const Vec4* position,
                          int32_t shown); // 0x823D06F8

// Plays the callout at the water's surface, offset up, with splashes over the entity.
void entityStateJump_util_82540AA8(EntityAC8* body, int32_t callout, float offset); // 0x82540AA8
// Whether the body was under the water a step before, for a splash as it goes in.
struct StateSplash
{
    uint8_t unk00;
    uint8_t wasUnderWater; // 0x01, it was
    uint8_t hasChecked;    // 0x02, set once wasUnderWater is
    uint8_t watchesWater;  // 0x03, set while the state watches the water
};
void entityStateJump_util_82540958(EntityAC8* body, StateSplash* splash); // 0x82540958
// The callout of its landing on what's under it, or the splash.
void Common_util_823A2BE0(EntityAC8* body); // 0x823A2BE0
// Changes to dying once its health has run out and it has that state, else to next, or back to standing without one.
void entityStateFlyback_util(ActorState* state, EntityAC8* body, int32_t next, int32_t dying); // 0x82540A10
// Takes the amount off its health, raising its counters when that runs out; gives what's left.
float entityStateDriveVehicle_util_82279988(EntityAC8* body, float amount); // 0x82279988
// Likewise while it can be hurt; gives how much it took.
float entityStateFall_util(EntityAC8* body, float amount); // 0x823CD478
// Changes to next with its fall turned upward, landing fast on a surface with flag 0x800000.
bool entityStateFall_util_82540520(ActorState* state, const int32_t* next); // 0x82540520
// Once its looping animation has come round, plays name, or its state's own.
bool Common_util_82230320(ActorState* state, const char* name); // 0x82230320
// Turns it where the two sticks point, rolled up to roll as its yaw comes round.
void entityStateDriveBuggy_util_8253E4A0(EntityAC8* body, const WorldPad* pad, float roll); // 0x8253E4A0
// Flies it the way it faces: pitched past level toward up it falls, weighs and goes as the second of each pair says;
// below, toward down, its speed goes to speedDown of its top.
void entityStateDriveBuggy_util_8253E5A8(EntityAC8* body, const WorldPad* pad, float level, float down, float up,
                                         float fall, float fallUp, float gravity, float gravityUp, float speedDown,
                                         float speedUp); // 0x8253E5A8
// Flips what's in reach in front of the entity: a sphere of radius, distance ahead and height up. test only looks.
bool entityStateFlip_util(Entity* entity, float distance, float height, float radius, int32_t test); // 0x8253DE60
void Common_util_helper_82540BA0(Entity* entity, EntityAC8* body); // 0x82540BA0, splashes as it leaves the water
// Adds between min and max small ripple decals round the entity, a large one too when asked, and wets its camera.
void entityStateJump_util_825419E0(Entity* entity, int32_t min, int32_t max, bool large); // 0x825419E0
