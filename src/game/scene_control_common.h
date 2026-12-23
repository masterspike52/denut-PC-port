#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/math.h"
#include "game/camera.h"
#include "game/engine.h"
#include "game/scene_control.h"
#include "game/worlds.h"

struct Entity;
struct LevelElement;
struct ModelInstance;
struct Profile;
struct WorldPad;

// Port-only helpers for the code the scene controls inline.
namespace scene_control
{
// The next random value from 0 up to 1.
inline float Random()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

// The world's frame time, 0 while its clock is stopped.
inline float WorldStep(const GameWorld* world)
{
    return world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;
}

// Whether nothing holds the counter group of the world's 0x60 block.
inline bool GroupIdle(const GameWorld* world, int32_t group)
{
    return !world->holds.holdCounts[group] && world->holds.releaseTimers[group] <= 0.0f;
}

inline float RandomBetween(float low, float high)
{
    return low + (high - low) * Random();
}

inline Vec4 ElementPosition(const float* v)
{
    return Vec4{v[0], v[1], v[2], 0.0f};
}

// Queues the dialog for the first player on the level's queue, giving its id; with an object, it's told of the end.
int32_t QueueDialog(GameWorld* world, const AssetId* dialog, Object* object = nullptr);
// Whether the player's progress flag is set.
bool HasFlag(const Profile* player, uint32_t flag);
// Plays the cue at full volume, and in the world's replay.
void PlayCue(GameWorld* world, const uint32_t* cue);
// Hands the message to each of the world's 0x89C entries with the id.
void SendToTagged(const GameWorld* world, int32_t tag, void* message);

// Message types worlds.h doesn't have, named by the type table's own strings (0x821051F8).
constexpr int32_t kObjMsgSceneActorInserted = 115;              // objMsgId_Scene_ActorInserted
constexpr int32_t kObjMsgBanjoChallengeStart = 247;             // objMsgId_Banjo_Challenge_Start
constexpr int32_t kObjMsgBanjoChallengeNotifyFinish = 250;      // objMsgId_Banjo_Challenge_NotifyFinish
constexpr int32_t kObjMsgBanjoChallengeCheckpointPassed = 258;  // objMsgId_Banjo_Challenge_CheckpointPassed

inline int32_t MessageType(const void* message)
{
    return static_cast<const WorldMessage*>(message)->type;
}

// The entity a message with one after its type is about.
inline Entity* MessageEntity(const void* message)
{
    return static_cast<Entity*>(static_cast<const WorldMessageObject*>(message)->object);
}
} // namespace scene_control

// Type 29: holds back the actors of five types and lets them attack in waves. 204 bytes on the Xbox.
struct EntitySceneControlBaddieAttack : SceneControlObj
{
    int32_t baddieTypes[5];    // 0x70, the actors' types, 0 for none
    int32_t waitsForGroupIdle; // 0x84, set, the waves wait for the world's counter group 0
    int32_t firstWaveCount;    // 0x88, how many the first wave adds
    int32_t maxWaveCount;      // 0x8C, the most a wave adds
    int32_t waveCountStep;     // 0x90, how many more each wave adds
    float releaseThreshold;    // 0x94, an actor is only let go while its age is above it
    float waveInterval;        // 0x98, the time between waves
    float startWaveInterval;   // 0x9C, that at the start
    float minWaveInterval;     // 0xA0, the least waveInterval comes down to
    float waveIntervalStep;    // 0xA4, how much each wave takes off it
    float unkA8;               // 0xA8
    InlineArray heldBaddies; // 0xAC, Entity pointers: the actors held back
    float nextWaveDelay;  // 0xC0, the time to the next wave
    int32_t waveCount;    // 0xC4, the waves so far
    int32_t releaseCount; // 0xC8, how many may still be let go
};
struct EntitySceneControlBaddieAttackParams : SceneControlObjParams
{
    char baddieTypeNames[5][0x40]; // 0xA4, the types' names
    int32_t waitsForGroupIdle;     // 0x1E4
    int32_t firstWaveCount;        // 0x1E8
    int32_t waveCountStep;         // 0x1EC
    int32_t maxWaveCount;          // 0x1F0
    float firstWaveDelay;          // 0x1F4, the time to the first wave
    float waveInterval;            // 0x1F8
    float minWaveInterval;         // 0x1FC
    float waveIntervalStep;        // 0x200
    float unk204;                  // 0x204
    float releaseThreshold;        // 0x208
};
static_assert(sizeof(EntitySceneControlBaddieAttackParams) == 0x20C);

void EntitySceneControlBaddieAttack_GetSize(ObjectSizes* sizes);                             // 0x822F04D8
int32_t EntitySceneControlBaddieAttack_Init(Object* object, const ObjCreateParams* params);  // 0x822F0578
void InlineArray_Free_thunk_822F0630(Object* object);                                        // 0x822F0630
void EntitySceneControlBaddieAttack_Slot5(Object* object, GameWorld* world, float frameTime); // 0x822F0638
void EntitySceneControlBaddieAttack_HandleMessage(Object* object, void* message);            // 0x822F07E8
// Holds back the actors already in the world.
void EntitySceneControlBaddieAttack_GetClass_callback_helper(EntitySceneControlBaddieAttack* self); // 0x822F0900
void EntitySceneControlBaddieAttack_GetClass_callback_helper_822F09B8(
    EntitySceneControlBaddieAttack* self);                                                   // 0x822F09B8, a wave
const ObjectClass* EntitySceneControlBaddieAttack_GetClass();                                // 0x822F04F0

// Type 33: runs the demo levels once the pads have been left alone. 188 bytes on the Xbox.
struct EntitySceneControlE3Demo : SceneControlObj
{
    uint32_t unk70; // 0x70
    uint32_t unk74; // 0x74
    uint8_t unk78[4];
    int32_t demoState;       // 0x7C, 1 and 3 hold its pad until something is pressed, 2 waits
    uint8_t hasHeldPadAgain; // 0x80, set once state 3 has been entered
    uint8_t unk81[3];
    float idleTime;      // 0x84, how long the pads have been left alone
    int32_t nextLevel;   // 0x88, the next level of levels
    AssetId levels[10];  // 0x8C
    int32_t levelCount;  // 0xB4, how many it has
    WorldPad* mergedPad; // 0xB8, its merged pad
};
struct EntitySceneControlE3DemoParams : SceneControlObjParams
{
    uint32_t unkA4;     // 0xA4
    uint32_t unkA8;     // 0xA8
    AssetId levels[10]; // 0xAC, a zero ends them
};
static_assert(sizeof(EntitySceneControlE3DemoParams) == 0xD4);

void EntitySceneControlE3Demo_GetSize(ObjectSizes* sizes);                            // 0x822F0A98
int32_t EntitySceneControlE3Demo_Init(Object* object, const ObjCreateParams* params); // 0x822F0B38
void EntitySceneControlE3Demo_Destroy(Object* object);                                // 0x822F0C08
void EntitySceneControlE3Demo_HandleMessage(Object* object, void* message);           // 0x822F0C20
void EntitySceneControlE3Demo_Slot5(Object* object, GameWorld* world, float frameTime); // 0x822F0CA8
void UsesStr_E3Demo_helper(EntitySceneControlE3Demo* self); // 0x822F0E20, loads the next level after a minute
const ObjectClass* EntitySceneControlE3Demo_GetClass();                               // 0x822F0AB0

// Type 34: plays up to eight emitters round a point, each on and off for random times. 576 bytes on the Xbox.
struct EntitySceneControlFx : SceneControlObj
{
    // One of them, 48 bytes on the Xbox.
    struct Entry
    {
        Vec4 position;         // 0x00, its position
        float angles[3];       // 0x10, its angles
        int32_t isPlaying;     // 0x1C, set while it plays
        float changeDelay;     // 0x20, the time to its next change
        int32_t emitterHandle; // 0x24, its emitter's handle, or -1
        uint8_t unk28[8];
    };
    float emitterScale;    // 0x70, the emitters' scale
    float spreadRadius;    // 0x74, how far from the point they can be
    int32_t emitterCount;  // 0x78, how many
    AssetId particleAsset; // 0x7C, the particle effect
    float minPlayTime;     // 0x80, the least time one plays
    float maxPlayTime;     // 0x84, and the most
    float minRestTime;     // 0x88, the least time one rests
    float maxRestTime;     // 0x8C, and the most
    float minSpawnRate;    // 0x90, the least rate one spawns at
    float maxSpawnRate;    // 0x94, and the most
    float runAheadTime;    // 0x98, how long one runs ahead as the scene begins
    uint8_t unk9C[4];
    Entry emitters[8]; // 0xA0
    Vec4 centre;       // 0x220, the point
    float angles[3];   // 0x230, its angles
    uint8_t unk23C[4];
};
struct EntitySceneControlFxParams : SceneControlObjParams
{
    float centre[3];       // 0xA4
    float angles[3];       // 0xB0
    float emitterScale;    // 0xBC
    float spreadRadius;    // 0xC0
    int32_t emitterCount;  // 0xC4
    AssetId particleAsset; // 0xC8
    float minPlayTime;     // 0xCC
    float maxPlayTime;     // 0xD0
    float minRestTime;     // 0xD4
    float maxRestTime;     // 0xD8
    float minSpawnRate;    // 0xDC
    float maxSpawnRate;    // 0xE0
    float runAheadTime;    // 0xE4
};
static_assert(sizeof(EntitySceneControlFxParams) == 0xE8);

void EntitySceneControlFx_GetSize(ObjectSizes* sizes);                            // 0x822F1030
void EntitySceneControlFx_shared(EntitySceneControlFx* self, EntitySceneControlFx::Entry* entry); // 0x822F10D0, off
void EntitySceneControlFx_shared_822F1180(EntitySceneControlFx* self, EntitySceneControlFx::Entry* entry,
                                          int32_t runAhead);                      // 0x822F1180, on
int32_t EntitySceneControlFx_Init(Object* object, const ObjCreateParams* params); // 0x822F1398
void EntitySceneControlFx_GetClass_callback_helper(EntitySceneControlFx* self);   // 0x822F1440
void EntitySceneControlFx_HandleMessage(Object* object, void* message);           // 0x822F15E0
void EntitySceneControlFx_Slot5(Object* object, GameWorld* world, float frameTime); // 0x822F1630
const ObjectClass* EntitySceneControlFx_GetClass();                               // 0x822F1048

// Type 30: throws objects out of entities of a type, or at type 46 elements. 272 bytes on the Xbox.
struct EntitySceneControlPropGenerator : SceneControlObj
{
    // An object it made, 48 bytes on the Xbox.
    struct Entry
    {
        Entity* entity;      // 0x00
        Vec4 throwDirection; // 0x10, the direction it was thrown in
        float age;           // 0x20, the time since it joined the world, -1 before
    };
    int32_t waitsForGroupIdle;  // 0x70, set, it waits for the world's counter group 1
    int32_t isRunning;          // 0x74, set while the game's groups run
    int32_t remainingCount;     // 0x78, how many it can still make
    uint32_t maxPropsOut;       // 0x7C, the most out at once
    float throwInterval;        // 0x80, the time between two
    float throwDelay;           // 0x84, the time to the next
    float minThrowSpeed;        // 0x88, the least speed they're thrown at
    float maxThrowSpeed;        // 0x8C, and the most
    float minSpread;            // 0x90, the least spread, in degrees as the pitch past 90
    float maxSpread;            // 0x94, and the most
    int32_t throwCallout;       // 0x98, the callout an object runs as it's thrown
    int32_t propAssetCount;     // 0x9C, how many objects propAssets lists
    AssetId* propAssets;        // 0xA0, the asset listing the objects
    uint32_t challengeGroups;   // 0xA4, the groups it runs in
    InlineArray props;          // 0xA8, its Entry list
    int32_t sourceType;         // 0xBC, the type of the entities it throws from
    InlineArray sourceEntities; // 0xC0, those entities
    InlineArray sourceElements; // 0xD4, the LevelElement pointers it uses in their place
    int32_t removesOldProps;    // 0xE8, set, objects are taken away after propLifetime
    int32_t throwsNearPlayer;   // 0xEC, set to throw from what's nearest ahead of the player
    float propLifetime;         // 0xF0
    float unkF4;                // 0xF4
    int32_t showsAppearing;     // 0xF8, set to show them appearing
    int32_t usesElements;       // 0xFC, set to use the elements
    AssetId throwScript;        // 0x100, a script it can start with one
    float minScriptInterval;    // 0x104, the least time between two of those
    float maxScriptInterval;    // 0x108, and the most
    float scriptDelay;          // 0x10C, the time to the next
};
struct EntitySceneControlPropGeneratorParams : SceneControlObjParams
{
    char sourceTypeName[0x40]; // 0xA4
    AssetId propAssetList;     // 0xE4
    uint32_t challengeGroups;  // 0xE8
    int32_t waitsForGroupIdle; // 0xEC
    int32_t propCount;         // 0xF0
    uint32_t maxPropsOut;      // 0xF4
    float throwInterval;       // 0xF8
    float minThrowSpeed;       // 0xFC
    float maxThrowSpeed;       // 0x100
    float minSpread;           // 0x104
    float maxSpread;           // 0x108
    int32_t throwsNearPlayer;  // 0x10C
    int32_t removesOldProps;   // 0x110
    float propLifetime;        // 0x114
    int32_t showsAppearing;    // 0x118
    int32_t usesElements;      // 0x11C
    float unk120;              // 0x120
    AssetId throwScript;       // 0x124
    float minScriptInterval;   // 0x128
    float maxScriptInterval;   // 0x12C
    char throwCalloutName[0x40]; // 0x130, the callout's name
};
static_assert(sizeof(EntitySceneControlPropGeneratorParams) == 0x170);

void EntitySceneControlPropGenerator_GetSize(ObjectSizes* sizes);                            // 0x822F16D8
int32_t EntitySceneControlPropGenerator_Init(Object* object, const ObjCreateParams* params); // 0x822F1778
void EntitySceneControlPropGenerator_Destroy(Object* object);                                // 0x822F1908
void EntitySceneControlPropGenerator_Slot5(Object* object, GameWorld* world, float frameTime); // 0x822F1960
void EntitySceneControlPropGenerator_HandleMessage(Object* object, void* message);           // 0x822F2028
const ObjectClass* EntitySceneControlPropGenerator_GetClass();                               // 0x822F16F0

// Type 31: puts a new object at an element for each one taken or removed. 272 bytes on the Xbox.
struct EntitySceneControlPropRespawner : SceneControlObj
{
    int32_t propType;          // 0x70, the objects' type
    int32_t respawnCount;      // 0x74, how many it still has to make
    int32_t usesSecondPlace;   // 0x78, set, the next goes at the second element: the last was collected
    int32_t collectedCount;    // 0x7C, how many collectedProps holds
    Entity* collectedProps[8]; // 0x80, those collected but not removed yet
    int32_t waitsForGroupIdle; // 0xA0, set, it waits for the world's counter group 1
    float respawnInterval;     // 0xA4, the time between two
    float respawnDelay;        // 0xA8, the time to the next
    uint32_t firstElementId;   // 0xAC, the first element's id
    uint32_t secondElementId;  // 0xB0, the second's
    uint8_t unkB4[0xC];
    Vec4 firstPosition;    // 0xC0, the first element's position
    float firstAngles[3];  // 0xD0, and angles
    Vec4 secondPosition;   // 0xE0, the second's
    float secondAngles[3]; // 0xF0
    AssetId propAsset;     // 0xFC, the object
    int32_t challengeBits; // 0x100, the gameRef of those it counts
    int32_t unk104;        // 0x104, a callout's id
    uint8_t unk108[8];
};
struct EntitySceneControlPropRespawnerParams : SceneControlObjParams
{
    uint32_t firstElementId;   // 0xA4
    uint32_t secondElementId;  // 0xA8
    char propTypeName[0x40];   // 0xAC
    AssetId propAsset;         // 0xEC
    int32_t challengeBits;     // 0xF0
    char calloutName[0x40];    // 0xF4, the callout's name
    int32_t waitsForGroupIdle; // 0x134
    float respawnInterval;     // 0x138
};
static_assert(sizeof(EntitySceneControlPropRespawnerParams) == 0x13C);

void EntitySceneControlPropRespawner_GetSize(ObjectSizes* sizes);                            // 0x822F23F8
int32_t EntitySceneControlPropRespawner_Init(Object* object, const ObjCreateParams* params); // 0x822F2498
void EntitySceneControlPropRespawner_Slot5(Object* object, GameWorld* world, float frameTime); // 0x822F2518
void EntitySceneControlPropRespawner_HandleMessage(Object* object, void* message);           // 0x822F2668
// Takes the two elements' positions and angles.
void EntitySceneControlPropRespawner_GetClass_callback_helper(EntitySceneControlPropRespawner* self); // 0x822F27D0
const ObjectClass* EntitySceneControlPropRespawner_GetClass();                               // 0x822F2410

// Type 32: lights the region the player is in, and turns the hands of a clock model. 132 bytes on the Xbox.
struct EntitySceneControlRegionalLightsAnims : SceneControlObj
{
    int32_t firstRegionId;     // 0x70, the regions' first shape id
    int32_t lastRegionId;      // 0x74, and last
    int32_t litRegionId;       // 0x78, the one lit
    AssetId clockModelAsset;   // 0x7C, the clock's model
    ModelInstance* clockModel; // 0x80, its instance in the avatar's
};
struct EntitySceneControlRegionalLightsAnimsParams : SceneControlObjParams
{
    int32_t firstRegionId;   // 0xA4
    int32_t lastRegionId;    // 0xA8
    AssetId clockModelAsset; // 0xAC
};
static_assert(sizeof(EntitySceneControlRegionalLightsAnimsParams) == 0xB0);

// Turns the animated attachments standing in the shapes with the id on or off.
void EntitySceneControlRegionalLightsAnims_GetClass_callback_helper(ModelInstance* model, GameWorld* world,
                                                                    int32_t id, int32_t on); // 0x822E7D98
void EntitySceneControlRegionalLightsAnims_GetSize(ObjectSizes* sizes);                            // 0x822F28B8
int32_t EntitySceneControlRegionalLightsAnims_Init(Object* object, const ObjCreateParams* params); // 0x822F2958
void EntitySceneControlRegionalLightsAnims_Slot5(Object* object, GameWorld* world,
                                                 float frameTime);                                 // 0x822F2980
void EntitySceneControlRegionalLightsAnims_HandleMessage(Object* object, void* message);           // 0x822F2BF8
ModelInstance* ModelAttachments_FindByModelId(ModelInstance* model, const AssetId* id);            // 0x822F2CB8
const ObjectClass* EntitySceneControlRegionalLightsAnims_GetClass();                               // 0x822F28D0

// Type 35: loads XUI packages and opens scenes an asset lists. 336 bytes on the Xbox.
struct EntitySceneControlUI : SceneControlObj
{
    Camera uiCamera;       // 0x70, its "UI Cam"
    int32_t isCameraAdded; // 0x140, set while that is in its viewport's list
    uint32_t blocksPause; // 0x144, from its params: set, it's counted in g_pauseBlockCount
    int32_t hasCamera;      // 0x148, set to have the camera
    int32_t opensForPlayer; // 0x14C, set to open the scenes for g_firstPlayerPad's slot, not 255
};
struct EntitySceneControlUIParams : SceneControlObjParams
{
    AssetId uiListAsset;    // 0xA4
    int32_t hasCamera;      // 0xA8
    int32_t opensForPlayer; // 0xAC
};
static_assert(sizeof(EntitySceneControlUIParams) == 0xB0);

int32_t StringArray_IndexOf(int32_t count, const char* const* strings, const char* name); // 0x82333AE0, -1 for none
void EntitySceneControlUI_GetSize(ObjectSizes* sizes);                            // 0x822F2D30
int32_t EntitySceneControlUI_Init(Object* object, const ObjCreateParams* params); // 0x822F2DD0
void EntitySceneControlUI_Destroy(Object* object);                                // 0x822F2F60
void EntitySceneControlUI_HandleMessage(Object* object, void* message);           // 0x822F2FD0
const ObjectClass* EntitySceneControlUI_GetClass();                               // 0x822F2D48

extern const char* const kXuiPackageNames[19]; // the XUI packages' names, by XuiPackage_Load's index
extern const char* const kXuiSceneNames[107];  // the scenes' names, by App_OpenScene's
