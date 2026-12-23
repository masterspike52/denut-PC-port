#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"

struct Array;
struct Entity;
struct EntityAC8;
struct ObjectGrid;
struct ScriptCommandData;
struct GameWorld;

// A condition word: each condition type reads it as an integer or a float.
union ScriptConditionArg
{
    int32_t i;
    uint32_t u;
    float f;
};

// One condition a level script waits on; 28 bytes on the Xbox, indexed by type into g_scriptConditionTypes.
struct ScriptCondition
{
    uint32_t type;
    ScriptCommandData* nextCommand; // 0x04, the command after the one that made it; queued on the world once met
    uint32_t isRemovedOnceMet;    // 0x08, tests that return 2 when it is zero, 1 otherwise
    ScriptConditionArg firstArg;  // 0x0C
    ScriptConditionArg secondArg; // 0x10
    ScriptConditionArg thirdArg;  // 0x14
    ScriptConditionArg fourthArg; // 0x18
};

// The test returns nonzero once met, and 1 also removes the condition; the update runs each world step.
struct ScriptConditionType
{
    int32_t (*test)(void* world, ScriptCondition* condition);
    void (*update)(void* world, ScriptCondition* condition);
};

constexpr uint32_t kScriptConditionTypeCount = 22;

extern ScriptConditionType g_scriptConditionTypes[kScriptConditionTypeCount]; // 17, 19 and 21 are set by Frontend_Init

// What Common_util_8239D980 hands its grid callback; 44 bytes on the Xbox.
struct WorldEntityQuery
{
    Vec4 point;
    Entity* seeker;       // 0x10, the entity the query is for, or null
    int32_t objectType;   // 0x14, the type to match, or 0 for any
    float radiusSq;       // 0x18, the squared radius
    uint32_t filterFlags; // 0x1C, the World_util_8239DBB8 flags; 0x4000 adds a check
    int32_t (*extraFilter)(Entity* unk, Entity* entity); // 0x20, an extra filter, or null
    Entity* nearest;         // 0x24, the nearest match so far
    float nearestDistanceSq; // 0x28, its squared distance
};

int32_t ScriptCondition_TimerExpired(void* world, ScriptCondition* condition); // 0x821B5AB0
void ScriptCondition_TimerUpdate(void* world, ScriptCondition* condition);     // 0x821B27A8
int32_t ScriptCondition_Test1(void* world, ScriptCondition* condition);        // 0x823A0CB8
void ScriptCondition_Update1(void* world, ScriptCondition* condition);         // 0x823A1400
int32_t ScriptCondition_Test2(void* world, ScriptCondition* condition);        // 0x823A0D08
void ScriptCondition_Update2(void* world, ScriptCondition* condition);         // 0x823A1448
int32_t ScriptCondition_Test5(void* world, ScriptCondition* condition);        // 0x823A0DF8
int32_t ScriptCondition_Test6(void* world, ScriptCondition* condition);        // 0x823A0FF0
int32_t ScriptCondition_Test7(void* world, ScriptCondition* condition);        // 0x823A1088
int32_t ScriptCondition_Test9(void* world, ScriptCondition* condition);        // 0x823A1100
void ScriptCondition_Update9(void* world, ScriptCondition* condition);         // 0x823A14D0
int32_t ScriptCondition_Test10(void* world, ScriptCondition* condition);       // 0x823A1150
void ScriptCondition_Update10(void* world, ScriptCondition* condition);        // 0x823A1518
int32_t ScriptCondition_Test13(void* world, ScriptCondition* condition);       // 0x823A1268
int32_t ScriptCondition_Test14(void* world, ScriptCondition* condition);       // 0x823A11B8
void ScriptCondition_Update14(void* world, ScriptCondition* condition);        // 0x823A1570
int32_t ScriptCondition_Test15(void* world, ScriptCondition* condition);       // 0x823A1368
int32_t ScriptCondition_Test16(void* world, ScriptCondition* condition);       // 0x8225F588
void ScriptCondition_Update16(void* world, ScriptCondition* condition);        // 0x821E1618
int32_t ScriptCondition_Test17(void* world, ScriptCondition* condition);       // 0x82537BB0
void ScriptCondition_Update17(void* world, ScriptCondition* condition);        // 0x82537CD8
int32_t ScriptCondition_Test18(void* world, ScriptCondition* condition);       // 0x82263EC0
int32_t ScriptCondition_Test19(void* world, ScriptCondition* condition);       // 0x82537C48
int32_t ScriptCondition_Test20(void* world, ScriptCondition* condition);       // 0x823A0EF8
int32_t ScriptCondition_Test21(void* world, ScriptCondition* condition);       // 0x821C2168

// The port size of a condition of the type, from the Xbox sizes at 0x82104C50.
size_t ScriptCondition_Size(uint32_t type);
// Clears the condition's arguments and sets its type, its command and isRemovedOnceMet to 1.
void memset__wrapper_823A0BE0(ScriptCondition* condition, uint32_t type, ScriptCommandData* command); // 0x823A0BE0
// Pushes a copy of the condition, its type's size long, onto the array.
void* ScriptCommand_util_82399A78(Array** array, const ScriptCondition* condition); // 0x82399A78

// Counts a timer down by one scaled frame of the world's clock; with ignoresHolds clear, not while the clock is held.
void Script_CountDown(GameWorld* world, float* timer, int32_t ignoresHolds); // 0x823A0C38
// How many of the world's actors have kind 1 (and type id, unless id is 0) and a body that isn't out of health.
int32_t ScriptCondition_shared(const GameWorld* world, int32_t id); // 0x8239DB30
int32_t Common_util_82206CB0(const Entity* entity);                 // 0x82206CB0
uint16_t Common_util_821E1C48(const Entity* entity);                // 0x821E1C48, from the front of droneActions
void Common_util_82257258(const Entity* entity, Vec4* out);         // 0x82257258
// The nearest 0x7FC entry of the type (any for 0) within radius of the point, or of seeker's position.
Entity* Common_util_8239D8C8(const GameWorld* world, const Entity* seeker, const Vec4* point, int32_t type,
                             float radius); // 0x8239D8C8
int32_t Common_util_82230050(ObjectGrid* grid); // 0x82230050, a free query slot of the grid, or 0
// The same search through the world's object grid at 0x928.
Entity* EntityAvatarShowDownTownPoliceSpawner_util_8239D980(GameWorld* world, Entity* seeker, const Vec4* point,
                                                           int32_t type, float radius); // 0x8239D980
int32_t EntityAvatarShowDownTownPoliceSpawner_util_callback(void* entry, void* context); // 0x8239DE08
int32_t EntityAvatarShowDownTownPoliceSpawner_util_8239DD90(Entity* seeker, const Entity* entity); // 0x8239DD90
// Whether entity passes each test its flags pick, measured against seeker.
int32_t World_util_8239DBB8(Entity* seeker, Entity* entity, uint32_t flags); // 0x8239DBB8
int32_t Common_util_82217A50(Entity* entity);  // 0x82217A50, 1 or 2 by where its parent is, 0 for none
Entity* Common_util_822179F0(Entity* entity);  // 0x822179F0, its parent entity, or null
int32_t entityMindHuman_util_82279688(const EntityAC8* mind); // 0x82279688
void Common_util_82279770(EntityAC8* mind, const Vec4* position, const Vec4* rotation); // 0x82279770

struct LevelShape;
// Nothing sets it. The flags are 2, 4 or both, and the shape one to keep out of.
extern int32_t (*g_isReachableHook)(Entity* unk, const Vec4* position, int32_t flags, const LevelShape* shape);
