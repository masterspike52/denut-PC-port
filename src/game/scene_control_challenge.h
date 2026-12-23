#pragma once

#include <cstdint>

#include "core/asset_id.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/scene_control.h"
#include "game/scene_control_common.h"

struct Entity;
struct ModelInstanceAttachment;
struct WorldMessage;

// The scene controls of the challenges and of Showdown Town's police.

// Type 251: makes a course's objects as its checkpoints are passed. 160 bytes on the Xbox.
struct EntitySceneControlBanjoXCourseController : SceneControlObj
{
    // An object that comes and goes with the checkpoints, 12 bytes of a 16 byte block on the Xbox.
    struct Record
    {
        Entity* entity;          // 0x00
        uint32_t checkpointBits; // 0x04, its element's, matched with a checkpoint's avatarBits
        int32_t shouldShow;      // 0x08, set while it should be there
    };
    InlineArray propElements; // 0x70, the type 46 elements, as LevelElement pointers
    InlineArray records;      // 0x84, Record pointers, one for each type 48 element with checkpointBits
    AssetId spawnDialog;      // 0x98, a dialog an object can start
    float spawnDialogChance;  // 0x9C, the chance of that
};
struct EntitySceneControlBanjoXCourseControllerParams : SceneControlObjParams
{
    float spawnDialogChance; // 0xA4
    AssetId spawnDialog;     // 0xA8
};
static_assert(sizeof(EntitySceneControlBanjoXCourseControllerParams) == 0xAC);

void EntitySceneControlBanjoXCourseController_GetSize(ObjectSizes* sizes);                            // 0x82443D80
int32_t EntitySceneControlBanjoXCourseController_Init(Object* object, const ObjCreateParams* params); // 0x82443E28
void EntitySceneControlBanjoXCourseController_Destroy(Object* object);                                // 0x82443E90
void EntitySceneControlBanjoXCourseController_Slot6(Object* object, GameWorld* world);                // 0x82443EE0
void EntitySceneControlBanjoXCourseController_HandleMessage(Object* object, void* message);           // 0x824440B0
// Makes the type 48 elements' objects, hidden.
void EntitySceneControlBanjoXCourseController_GetClass_callback_helper(
    EntitySceneControlBanjoXCourseController* self); // 0x824441F8
// Makes, shows and hides what goes with the checkpoint passed.
void EntitySceneControlBanjoXCourseController_GetClass_callback_helper_82444340(
    EntitySceneControlBanjoXCourseController* self, const void* message); // 0x82444340
const ObjectClass* EntitySceneControlBanjoXCourseController_GetClass();   // 0x82443D98

// Type 253: moves a gate's bodies between where they were and an offset from there. 272 bytes on the Xbox.
struct EntitySceneControlBanjoXGateController : SceneControlObj
{
    // A body, 48 bytes on the Xbox.
    struct Entry
    {
        struct Entity_758_D4* body; // 0x00
        Vec4 position;              // 0x10, where it was
        Vec4 rotation;              // 0x20, and its rotation
    };
    float moveTime;     // 0x70, how long a move takes
    float moveTimeLeft; // 0x74, what's left of it
    InlineArray bodies; // 0x78, Entry list
    uint8_t unk8C[4];
    Vec4 moveOffset;          // 0x90, the offset, turned by each body's rotation
    Vec4 unkA0;               // 0xA0, a rotation from the params' angles
    uint32_t challengeGroups; // 0xB0, the level groups whose challenges it works for
    uint32_t bodyId;          // 0xB4, the property 0x2012 of the bodies it moves, while findsBodiesById is set
    char bodyName[0x40];      // 0xB8, else their name
    int32_t gateState;        // 0xF8, its state: 0 moving back, 1 moving out, 2 out, 3 back, 4 to be broken loose
    int32_t unkFC;            // 0xFC
    int32_t findsBodiesById;  // 0x100
    int32_t changesDirection; // 0x104, set to have it change direction
    int32_t hasFoundBodies;   // 0x108, set once it has looked for its bodies
    uint8_t unk10C[4];
};
struct EntitySceneControlBanjoXGateControllerParams : SceneControlObjParams
{
    float moveTime;           // 0xA4
    float moveOffset[3];      // 0xA8
    float unkB4[3];           // 0xB4
    uint32_t challengeGroups; // 0xC0
    int32_t unkC4;            // 0xC4
    int32_t findsBodiesById;  // 0xC8
    uint32_t bodyId;          // 0xCC
    char bodyName[0x40]; // 0xD0
};
static_assert(sizeof(EntitySceneControlBanjoXGateControllerParams) == 0x110);

void EntitySceneControlBanjoXGateController_GetSize(ObjectSizes* sizes);                            // 0x82445AA8
int32_t EntitySceneControlBanjoXGateController_Init(Object* object, const ObjCreateParams* params); // 0x82445B48
void InlineArray_Free_thunk_82446090(Object* object);                                               // 0x82446090
void EntitySceneControlBanjoXGateController_Slot6(Object* object, GameWorld* world);                // 0x82446098
void EntitySceneControlBanjoXGateController_HandleMessage(Object* object, void* message);           // 0x82446500
// Finds the bodies in the world's avatar and has them keyframed.
void EntitySceneControlBanjoXGateController_GetClass_callback_helper(
    EntitySceneControlBanjoXGateController* self); // 0x82446560
void EntitySceneControlBanjoXGateController_GetClass_callback_helper_82446838(
    EntitySceneControlBanjoXGateController* self);                    // 0x82446838, starts the move the other way
const ObjectClass* EntitySceneControlBanjoXGateController_GetClass(); // 0x82445AB8

// Type 259: Showdown Town's police: what they chase, for how long, and their alarm. 288 bytes on the Xbox.
struct EntitySceneControlBanjoXPolice : SceneControlObj
{
    InlineArray spawners; // 0x70, the police spawners, as Entity pointers
    uint8_t unk84[4];
    float chaseTimeLeft;      // 0x88, how much longer they're after the player
    float speedLimit;         // 0x8C, the speed limit
    AssetId crimeDialogs[8];  // 0x90, the dialogs of the first times flags 0x6CD to 0x6D4 are set
    AssetId mostPoliceDialog; // 0xB0, the dialog when more police are out than ever before
    int32_t officerCount;     // 0xB4, the officers out
    uint8_t unkB8[4];
    int32_t isAlarmOn;      // 0xBC, set while the alarm runs
    AssetId alarmModel;     // 0xC0, the alarm's model
    AssetId alarmPartModel; // 0xC4, and its parts'
    const ModelInstanceAttachment* alarm;         // 0xC8, the alarm in the world's avatar
    const ModelInstanceAttachment* alarmParts[4]; // 0xCC, its parts
    float alarmStopTime;      // 0xDC, how long the alarm takes to wind down
    float alarmStopTimeLeft;  // 0xE0, what's left of that
    float alarmPartSpeeds[4]; // 0xE4, the parts' speeds
    float minAlarmPartSpeed;  // 0xF4, the least of those
    float maxAlarmPartSpeed;  // 0xF8, and the most
    float alarmRestSpeed;     // 0xFC, the alarm's speed at rest
    float alarmRunSpeed;      // 0x100, and while it runs
    float bribeTimes[3][2]; // 0x104, the least and the most time each of the three bribes lasts
    float bribeTimeLeft;      // 0x11C, how much longer they stay bribed
};
struct EntitySceneControlBanjoXPoliceParams : SceneControlObjParams
{
    float speedLimit;         // 0xA4
    AssetId crimeDialogs[8];  // 0xA8
    AssetId mostPoliceDialog; // 0xC8
    AssetId alarmModel;       // 0xCC
    AssetId alarmPartModel;   // 0xD0
    float alarmStopTime;      // 0xD4
    float minAlarmPartSpeed;  // 0xD8
    float maxAlarmPartSpeed;  // 0xDC
    float alarmRestSpeed;     // 0xE0
    float alarmRunSpeed;      // 0xE4
    float bribeTimes[3][2];   // 0xE8
};
static_assert(sizeof(EntitySceneControlBanjoXPoliceParams) == 0x100);

void EntitySceneControlBanjoXPolice_GetSize(ObjectSizes* sizes);                            // 0x8244DBC8
int32_t EntitySceneControlBanjoXPolice_Init(Object* object, const ObjCreateParams* params); // 0x8244DBE0
void InlineArray_Free_thunk_8244DCE0(Object* object);                                       // 0x8244DCE0
void EntitySceneControlBanjoXPolice_Slot5(Object* object, GameWorld* world, float frameTime); // 0x8244DCE8
void EntitySceneControlBanjoXPolice_HandleMessage(Object* object, void* message);           // 0x8244DFE8
void EntitySceneControlBanjoXPolice_SetFlagAndPlayDialog(EntitySceneControlBanjoXPolice* self, uint32_t flag,
                                                         GameWorld* world); // 0x8244E410
// Finds the alarm and its parts; 0 when it isn't there.
int32_t EntitySceneControlBanjoXPolice_GetClass_callback_helper_8244E500(EntitySceneControlBanjoXPolice* self,
                                                                         GameWorld* world); // 0x8244E500
void EntitySceneControlBanjoXPolice_GetClass_callback_helper_8244E5E8(
    EntitySceneControlBanjoXPolice* self); // 0x8244E5E8, steps the alarm
void EntitySceneControlBanjoXPolice_GetClass_callback_helper_8244E830(EntitySceneControlBanjoXPolice* self,
                                                                      void* message); // 0x8244E830, a bribe
const ObjectClass* EntitySceneControlBanjoXPolice_GetClass();                         // 0x82243280

// Type 260: starts a script with a challenge and another at its end. 120 bytes on the Xbox.
struct EntitySceneControlBanjoXScriptLauncher : SceneControlObj
{
    AssetId startScript;  // 0x70
    AssetId finishScript; // 0x74
};
struct EntitySceneControlBanjoXScriptLauncherParams : SceneControlObjParams
{
    AssetId startScript;  // 0xA4
    AssetId finishScript; // 0xA8
};
static_assert(sizeof(EntitySceneControlBanjoXScriptLauncherParams) == 0xAC);

void EntitySceneControlBanjoXScriptLauncher_GetSize(ObjectSizes* sizes);                            // 0x8244E948
int32_t EntitySceneControlBanjoXScriptLauncher_Init(Object* object, const ObjCreateParams* params); // 0x8244E9E8
void EntitySceneControlBanjoXScriptLauncher_HandleMessage(Object* object, void* message);           // 0x8244EA08
const ObjectClass* EntitySceneControlBanjoXScriptLauncher_GetClass();                               // 0x8244E960

// Type 264: moves a body of water for the challenges of some groups. 140 bytes on the Xbox.
struct EntitySceneControlBanjoXWater : SceneControlObj
{
    float restLevel;          // 0x70, what its layer goes back to; at a nonzero one it starts there
    float challengeLevel;     // 0x74, and to in a challenge
    int32_t waterEntry;       // 0x78, the entry its body is found by
    int32_t waterBody;        // 0x7C, the body
    float changeRate;         // 0x80
    uint32_t challengeGroups; // 0x84, the level groups
    int32_t movesSecondLayer; // 0x88, set for the second layer
};
struct EntitySceneControlBanjoXWaterParams : SceneControlObjParams
{
    int32_t waterEntry;       // 0xA4
    int32_t movesSecondLayer; // 0xA8
    float restLevel;          // 0xAC
    float challengeLevel;     // 0xB0
    float changeRate;         // 0xB4
    uint32_t challengeGroups; // 0xB8
};
static_assert(sizeof(EntitySceneControlBanjoXWaterParams) == 0xBC);

void EntitySceneControlBanjoXWater_GetSize(ObjectSizes* sizes);                            // 0x824505D8
int32_t EntitySceneControlBanjoXWater_Init(Object* object, const ObjCreateParams* params); // 0x82450678
void EntitySceneControlBanjoXWater_HandleMessage(Object* object, void* message);           // 0x824506B8
const ObjectClass* EntitySceneControlBanjoXWater_GetClass();                               // 0x824505F0
