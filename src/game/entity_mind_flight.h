#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/entity.h"
#include "game/world_groups.h"
#include "game/worlds.h"

struct ActorGoal;

// How a mind's goals fly its entity: straight at a point, in a group, round a target, and hovering a vehicle.

// A flock asset, 48 bytes: what a group's member steers by. WorldActorGroupMember keeps a copy from 0x48 on.
struct MindFlock
{
    int32_t groupKind; // 0x00, the group's kind
    float lookAngle;   // 0x04, in degrees, how far off its way it looks for others
    float unk08;
    float avoidDistance;        // 0x0C, the gap to those it only avoids, and how hard it keeps it
    float avoidStrength;        // 0x10
    float unk14;                // 0x14
    float leaderCentreStrength; // 0x18, how hard a leader keeps to the middle
    float unk1C;
    float followStrength;   // 0x20, how hard the others follow the leader
    float unk24;
    float speedWhenFaster; // 0x28, its speed while it's faster than those close by
    float speedWhenSlower; // 0x2C, and while it isn't
};
static_assert(sizeof(MindFlock) == 0x30);

// What the three FlyTo goals share, 28 bytes of parameters.
struct MindFlyParams
{
    float minSpeed;       // 0x00, how fast it may go, picked from here
    float maxSpeed;       // 0x04, to here
    float arriveDistance; // 0x08, how near it has to come
    float slowDistance;   // 0x0C, where it starts to slow down
    int32_t allowsFloor;  // 0x10, clear, it fails on the floor
    int32_t fliesInGroup; // 0x14, set, it flies in a group
    AssetId flockAsset;   // 0x18, by this MindFlock asset
};
// And their state.
struct MindFlyState
{
    float topSpeed; // 0x00, the speed picked
    uint8_t unk04[4];
    MindFlock flock; // 0x08
};

// Pushes the pad's sticks and throttle straight at the point at the speed.
void entityMindHuman_shared_823A40B0(Entity_AC4* mind, const Vec4* point, float speed); // 0x823A40B0
int32_t entityMindHuman_Slot7_helper_823A4178(Entity_AC4* mind, const Vec4* point, float arrive, float slow,
                                              float top); // 0x823A4178, flies there: an ActorGoalResult
// The same as one of a group; sameCylinder has a leader done once its target is in another cylinder than the point.
int32_t entityMindHuman_Slot7_helper_823A42B8(Entity_AC4* mind, const Vec4* point, float arrive, float slow, float top,
                                              const MindFlock* flock, int32_t sameCylinder); // 0x823A42B8
void entityMindHuman_Slot8_helper(Entity_AC4* mind, MindFlyState* state, const MindFlyParams* params); // 0x8243BE50

// The goals' steps: 34, 44, 9, 31, 16 and 45.
int32_t entityMindHuman_Slot7_helper_82438F90(Entity_AC4* mind, ActorGoal* goal); // 0x82438F90, FlyToTarget
int32_t entityMindHuman_Slot7_helper_82438CC0(Entity_AC4* mind, ActorGoal* goal); // 0x82438CC0, GruntbotFlyEvadeTarget
int32_t entityMindHuman_Slot7_helper_82437328(Entity_AC4* mind, ActorGoal* goal); // 0x82437328, CircleTarget
int32_t entityMindHuman_Slot7_helper_82439200(Entity_AC4* mind, ActorGoal* goal); // 0x82439200, FlyAroundCourse
void entityMindHuman_Slot7_helper_824393B0(Entity_AC4* mind, ActorGoal* goal, WorldPathFollower* block); // 0x824393B0
int32_t entityMindHuman_Slot7_helper_82439518(Entity_AC4* mind, ActorGoal* goal); // 0x82439518, DiveBombAtTarget
int32_t entityMindHuman_Slot7_helper_82439B08(Entity_AC4* mind, ActorGoal* goal); // 0x82439B08, HoverAtDestination
void entityMindHuman_Slot7_helper_82439C08(Entity_AC4* mind);                     // 0x82439C08, holds it over the point
void entityMindHuman_Slot7_helper_82439DB0(Entity_AC4* mind, ActorGoal* goal);    // 0x82439DB0, bobs it up and down

// Picks a destination in the cylinders of the kind: around the entity or where it was placed, or that place itself.
int32_t entityMindHuman_shared_82438E20(Entity_AC4* mind, int32_t atSetup, int32_t aroundSetup, int32_t nearest,
                                        float radius, uint32_t kind); // 0x82438E20
int32_t entityMindHuman_Slot7_helper_82438BE8(Entity_AC4* mind, ActorGoal* goal); // 0x82438BE8, and by its target
const Element41Entry* CylinderVolume_FindNearest(const WorldCylinders* cylinders, uint32_t kind, uint32_t id,
                                                 const Vec4& point); // 0x82511BD0
int32_t CylinderVolume_RandomPoint(const Element41Entry* cylinder, Vec4* out); // 0x82511C98
int32_t entityMindHuman_shared_helper(const WorldCylinders* cylinders, uint32_t kind, const Vec4* point,
                                      float radius, uint32_t id, Vec4* out); // 0x82511D78, a point in any of them
// A random point in the part of the cylinder within the radius of the point; whether there's one.
int32_t entityMindHuman_shared_82511ED0(const Element41Entry* cylinder, const Vec4* point, float radius,
                                        Vec4* out); // 0x82511ED0

// The groups: a new one with the entity in it, one it joins, and the next flier of the kind within 35 metres.
WorldActorGroup* entityMindHuman_shared_82511360(WorldActorGroups* groups, Entity* entity,
                                                             int32_t kind, const MindFlock* flock); // 0x82511360
int entityMindHuman_shared_callback(const void* a, const void* b); // 0x825116C0, orders groups by index
void entityMindHuman_Slot7_helper_825114B0(WorldActorGroups* groups, Entity* entity, int32_t index,
                                           const MindFlock* flock); // 0x825114B0
const WorldFlier* entityMindHuman_Slot7_helper_824FA260(const WorldLevel* level,
                                                                    const Entity* entity, int32_t kind,
                                                                    const WorldFlier* after); // 0x824FA260
// Joins the group of a flier it sees within the angle, or starts its own when it sees no flier at all.
void entityMindHuman_Slot7_helper_82537F10(Entity* entity, int32_t kind, float angle,
                                           const MindFlock* flock); // 0x82537F10
// The push that keeps it the gap away from the entities its world's groups avoid.
Vec4 entityMindHuman_Slot7_helper_82538190(const Entity* entity, float gap, float weight); // 0x82538190
