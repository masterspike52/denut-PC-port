#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/actor_mind.h"
#include "game/entity.h"
#include "game/objects.h"
#include "game/worlds.h"

struct MindDrive;

// entityMindHuman, type 134: the actorMind of everyone who walks, drives and flies.

struct EntityMindHuman : Entity_AC4
{
    float unk1A0; // 0x1A0
    float unk1A4; // 0x1A4
};
struct EntityMindHumanParams : ActorMindParams
{
    float unkA8; // 0xA8, unk1A0
    float unkAC; // 0xAC, and unk1A4
    uint8_t unkB0[4];
};
static_assert(sizeof(EntityMindHumanParams) == 0xB4);

// The JumpTo goals' parameters and state.
struct MindJumpParams
{
    float boxSize[3];    // 0x00, the size of the box round the point it has to come into
    float stayTime;      // 0x0C, how long it has to stay in it
    int32_t countsInAir; // 0x10, set, it may do that off the floor
    int32_t mayLeaveBox; // 0x14, set, it may leave the box from where it started to the point
    char endFlagName[0x40];  // 0x18, the flag that ends it
    char keptFlagName[0x40]; // 0x58, and one it keeps set
};
static_assert(sizeof(MindJumpParams) == 0x98);
struct MindJumpState
{
    float boxMin[4];      // 0x00, that box, its low corner
    float boxMax[4];      // 0x10, and high
    int32_t jumpCount;    // 0x20, how many times it jumped
    int32_t buttonFrames; // 0x24, the frames it still holds the button for
    float timeInBox;      // 0x28, how long it has been there
    uint32_t endFlag;     // 0x2C, its params' two flags
    uint32_t keptFlag;    // 0x30
};
static_assert(sizeof(MindJumpState) == 0x34);

void entityMindHuman_GetSize(ObjectSizes* sizes);                            // 0x8243BD98
int32_t entityMindHuman_Init(Object* object, const ObjCreateParams* params); // 0x8243C128
void entityMindHuman_HandleMessage(Object* object, void* message);           // 0x82226320
void entityMindHuman_Slot5(Object* object, EntityAC8* body, Entity* entity, GameWorld* world,
                           WorldPad* pad); // 0x82220980
int32_t entityMindHuman_Slot7(Object* object, ActorGoal* goal, EntityAC8* body, Entity* entity, WorldPad* pad,
                              GameWorld* world); // 0x82203B88
int32_t entityMindHuman_Slot8(Object* object, ActorGoal* goal, EntityAC8* body, Entity* entity,
                              GameWorld* world); // 0x82275BA8
const ObjectClass* EntityMindHuman_GetClass();   // 0x8243BDB0
void entityMindHuman_Slot8_helper_8243BFD0(MindJumpState* state, const MindJumpParams* params, const Entity* entity,
                                           const Vec4* point); // 0x8243BFD0
int32_t entityMindHuman_util_8227E5F8(Entity_AC4* mind, const char* name); // 0x8227E5F8, a named action's goals first

// The goals' steps on foot.
int32_t entityMindHuman_Slot7_helper(Entity_AC4* mind, ActorGoal* goal);          // 0x821BA7B8, 89 WalkToTarget
int32_t entityMindHuman_Slot7_helper_82273038(Entity_AC4* mind, ActorGoal* goal); // 0x82273038, 85 WalkAroundCourse
void entityMindHuman_Slot7_helper_8243B5E8(const Entity_AC4* mind, ActorGoal* goal,
                                           WorldPathFollower* block); // 0x8243B5E8, sways it across the course
// Its body too long off the path: plays the action by the name, or puts it back on it after the goal's own time.
void UsesStr_warptodestwarpiffailed(Entity_AC4* mind, ActorGoal* goal, WorldPathFollower* block); // 0x8243B430
int32_t entityMindHuman_Slot7_helper_8243B750(Entity_AC4* mind, ActorGoal* goal); // 0x8243B750, 86 WalkToCourse
int32_t entityMindHuman_Slot7_helper_8243B1B0(Entity_AC4* mind, ActorGoal* goal); // 0x8243B1B0, 90 WalkToVehicle
int32_t entityMindHuman_Slot7_helper_8243AC88(Entity_AC4* mind, ActorGoal* goal); // 0x8243AC88, 73 StepInDirection
int32_t entityMindHuman_Slot7_helper_8243AE80(const Entity_AC4* mind, ActorGoal* goal); // 0x8243AE80, 75
int32_t entityMindHuman_Slot7_helper_8243B8F8(Entity* entity, Entity* other, float gap, float near,
                                              int32_t toShape); // 0x8243B8F8, 43 GetInFrontOfTarget
int32_t entityMindHuman_Slot7_helper_82439F50(Entity_AC4* mind, const Vec4* point, const MindJumpParams* params,
                                              MindJumpState* state); // 0x82439F50, 47 and 48 JumpTo
bool entityMindHuman_Slot7_helper_8243A230(const MindJumpParams* params, const Vec4* point, const Vec4* position,
                                           int32_t onFloor);   // 0x8243A230, whether it's in the box
float entityMindHuman_Slot7_helper_82541258(const Entity* entity); // 0x82541258, how high it can get, -1 for not at all
int32_t entityMindHuman_Slot7_helper_82438548(Entity_AC4* mind, ActorGoal* goal); // 0x82438548, 25 Evade
int32_t entityMindHuman_Slot7_helper_82438780(Entity_AC4* mind, ActorGoal* goal); // 0x82438780, 26 EvadeFly
int32_t entityMindHuman_Slot7_helper_82438930(Entity_AC4* mind, ActorGoal* goal); // 0x82438930, 27 EvadeVehicle
void entityMindHuman_Slot7_helper_823A3AE8(const Entity* entity, const TargetBox* box, const Vec4* point,
                                           float* yaw); // 0x823A3AE8, turns from the way to the point off the box
void entityMindHuman_Slot7_helper_823A3C00(const Entity* entity, const Entity* other, const Vec4* point,
                                           float* yaw); // 0x823A3C00, off the entity
int32_t entityMindHuman_Slot7_helper_823A3FA0(Entity_AC4* mind, WorldPad* pad, const Vec4* point); // 0x823A3FA0

// The goals that pick something.
int32_t entityMindHuman_Slot7_helper_82437158(Entity_AC4* mind, ActorGoal* goal); // 0x82437158, 29 FindTarget
int32_t entityMindHuman_Slot7_helper_8243AA10(Entity_AC4* mind, ActorGoal* goal); // 0x8243AA10, 37 a random destination
int32_t entityMindHuman_Slot7_helper_8243A850(Entity_AC4* mind, ActorGoal* goal); // 0x8243A850, 51 one from the markers
// A marker of kind 0 between the distances from the origin, at random, or null.
const LevelTownsfolkSpot* entityMindHuman_Slot7_helper_82514F98(const TownsfolkSpots* markers,
                                                                            float least, float most,
                                                                            const Vec4& origin); // 0x82514F98
int32_t entityMindHuman_Slot7_callback(void* entry, void* context);               // 0x82515348
int32_t entityMindHuman_Slot7_helper_8243AFE0(Entity_AC4* mind, ActorGoal* goal); // 0x8243AFE0, 42 a vehicle
// A free vehicle of the level's within the radius, the nearest or the first.
Entity* entityMindHuman_Slot7_helper_824FC028(const WorldLevel* level, const Vec4* origin, float radius,
                                              int32_t kind, int32_t placeKind, int32_t nearest, int32_t needsAmmo,
                                              int32_t needsFuel); // 0x824FC028

// The goals at the wheel.
int32_t entityMindHuman_Slot7_helper_824375B8(Entity_AC4* mind, ActorGoal* goal); // 0x824375B8, 17 DriveAtTarget
void entityMindHuman_Slot7_helper_82437E18(const Entity_AC4* mind, ActorGoal* goal,
                                           WorldPathFollower* block); // 0x82437E18, sways it across the course
int32_t entityMindHuman_Slot7_helper_82437B80(Entity_AC4* mind, ActorGoal* goal); // 0x82437B80, 20 DriveBuggyToCourse
int32_t entityMindHuman_Slot7_helper_82437AD8(Entity_AC4* mind, ActorGoal* goal); // 0x82437AD8, 21, to its destination
int32_t entityMindHuman_Slot7_helper_82437C38(Entity_AC4* mind, ActorGoal* goal); // 0x82437C38, 19 DriveBuggyFaceTarget
int32_t entityMindHuman_Slot7_helper_82437F80(Entity_AC4* mind, ActorGoal* goal); // 0x82437F80, 22 DriveToDestination
// Drives there by a path it finds and makes a course of, finding another as it's stuck or nears its end.
int32_t entityMindHuman_Slot7_helper_82438038(Entity_AC4* mind, ActorGoal* goal, const Vec4* point,
                                              MindDrive* drive);          // 0x82438038
WorldPath* entityMindHuman_Slot7_helper_824384A0(const Entity_AC4* mind); // 0x824384A0, that course
int32_t UsesStr_enterdriverseat(Entity_AC4* mind, ActorGoal* goal);               // 0x821DA128, 49 NavigateCourse
int32_t UsesStr_enterdriverseat_helper(Entity_AC4* mind, ActorGoal* goal);        // 0x8243A2E8, on the course's rails
void EulerAngles_Wrap(float* angles);                                             // 0x82368B30, each to 0 to 2 pi
int32_t entityMindHuman_Slot7_helper_82246510(Entity_AC4* mind, ActorGoal* goal); // 0x82246510, 54 ReverseBuggy
int32_t entityMindHuman_Slot7_helper_8243B098(Entity_AC4* mind, ActorGoal* goal); // 0x8243B098, 24 EnterVehicle
int32_t entityMindHuman_Slot7_helper_825FA288(Entity* vehicle, Entity* entity, int32_t way,
                                              int32_t unk); // 0x825FA288, offers it the vehicle's seats
int32_t entityMindHuman_Slot7_helper_8243B2C0(Entity_AC4* mind, ActorGoal* goal); // 0x8243B2C0, 30 FireWeapon

// The gunner's: goal 1, and turning the weapon toward the box, true once it points there.
int32_t entityMindHuman_Slot7_helper_82437230(Entity_AC4* mind, ActorGoal* goal); // 0x82437230, 1 AimAtTarget
bool entityMindHuman_Slot7_helper_8254FCE0(VehicleBlock* seat, const TargetBox* box); // 0x8254FCE0
void entityMindHuman_Slot7_helper_82550260(const TargetBox* box, const VehicleBlock* seat,
                                           Vec4* out); // 0x82550260, where the box will be as a shot gets there
float entityMindHuman_Slot7_helper_82550380(const Vec4* aim, const Vec4* muzzle, const Vec4* axis, const Vec4* up,
                                            VehicleBlock* seat); // 0x82550380, the pitch that hits it
