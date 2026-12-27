#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "core/asset_id.h"
#include "core/math.h"

struct AvatarParams;
struct GameWorld;
struct LevelTubes;

// A level element: this header, then the type's own fields from 0x34.
struct LevelElement
{
    uint32_t size;            // 0x00, the bytes to the next element
    uint16_t type;            // 0x04, the index into the handler table
    uint16_t id;              // 0x06
    uint16_t linkedElementId; // 0x08, the id of another element, or 0
    uint16_t groupElementId;  // 0x0A, the id of another element, or 0
    uint32_t gameRef;         // 0x0C
    uint8_t staysAfterGame;   // 0x10
    uint8_t isNetworked;      // 0x11
    uint8_t needsLonePlayer;  // 0x12
    uint8_t sitsOnBase;       // 0x13
    float position[3];        // 0x14, a position
    float anglesAndScale[4];  // 0x20, its first three are angles
    uint32_t typeBits;        // 0x30
};
static_assert(sizeof(LevelElement) == 0x34);

struct LevelElement2 : LevelElement
{
    uint32_t memberIds;       // 0x34, an Array of element ids World_util_82364768 makes, as a 32-bit address
    int32_t anyMemberApplies; // 0x38, set when a listed element's type applies
    int32_t unk3C;            // 0x3C
};

struct LevelElement4 : LevelElement
{
    int32_t spawnId; // 0x34, matched against a multiplayer object's playerValue and script command ids
    char droneActionName[0x40]; // 0x38, the drone action its player is sent along the linkedElementId chain, by name
    int32_t waitsForCommand;    // 0x78, set to wait for script command 21 unless the run's unk is set
};

// A sound at the element, or with a next element the first node of an audio path chained through linkedElementId.
struct LevelElement7 : LevelElement
{
    uint32_t cue;        // 0x34, the cue, 0 for none
    char sliderName[64]; // 0x38, the path's slider name
    float pathValue;     // 0x78, the node's value on the path
};

// A polyline's first element; the chain goes on through linkedElementId.
struct LevelElement19 : LevelElement
{
    uint8_t kind;  // 0x34, the polyline's
    uint8_t unk35; // 0x35, clears the polyline's unk3C
    uint8_t unk36[2];
    float radius; // 0x38, the radius its bounds are grown by
    float unk3C;  // 0x3C, its size goes to the polyline's unk34
};

// A multiplayer game's state 6 spawns its three assets and a vehicle from blueprint at it.
struct LevelElement21 : LevelElement
{
    int32_t spawnId;              // 0x34, matched against a multiplayer object's aiNumber, or offline the player value
    uint32_t blueprint;           // 0x38, the vehicle blueprint, 0 for the player's own
    uint32_t firstAsset;          // 0x3C, an asset; the type applies while it is set
    uint32_t firstStrategyAsset;  // 0x40, its spawn's strategyAsset, none when zero
    uint32_t secondAsset;         // 0x44, an asset
    uint32_t secondStrategyAsset; // 0x48, its spawn's strategyAsset
    uint32_t thirdAsset;          // 0x4C, an asset
    uint32_t thirdStrategyAsset;  // 0x50, its spawn's strategyAsset
    int32_t miscAssetId;          // 0x54, each spawned object's driveRulesId, the id of a misc asset
    int32_t areaId;               // 0x58, the enclosed area state 6 puts a placed player in, 0 for none
};

// A multiplayer objective point; points of one group chain through linkedElementId, then on to group nextGroup.
struct LevelElement22 : LevelElement
{
    float halfWidth;        // 0x34, its point's
    float halfHeight;       // 0x38, its point's halfExtent
    int32_t gateShape;      // 0x3C, 1 or 2 makes the gate; objectives skip it while clear
    int32_t pointKind;      // 0x40, its point's keepsState
    uint32_t pathPointType; // 0x44, its path point's type, which segment class leads to it
    int32_t group;          // 0x48, its group
    int32_t nextGroup;      // 0x4C, the group after it, 0 for none
    float innerOffset;      // 0x50, how far its path point's innerPoint sits along the point's facing
    float outerOffset;      // 0x54, likewise for outerPoint
    float speedLimit;       // 0x58, its point's minSpeed
    uint32_t avatarBits;      // 0x5C, for a course: the type 48 elements it has at this checkpoint
    uint32_t propsTargetBits; // 0x60, and the type 244 objects
    int32_t usesAngles;  // 0x64, its path point's
};

// A vehicle block objective kinds 2 and 8 make, with a vehicle around it.
struct LevelElement23 : LevelElement
{
    uint32_t blockAsset;   // 0x34, the block's asset
    int32_t onlyOnRequest; // 0x38, while clear the element is skipped; while set Run only makes it when asked to
    uint8_t unk3C[4];
    char indicatorName[1]; // 0x40, a HUD indicator name
};

struct LevelElement27 : LevelElement
{
    AssetId ropeAsset; // 0x34, the object's asset
    float extraLength; // 0x38, added to the gap to its linkedElementId element
    int32_t startKind; // 0x3C, its end: 1 holds it on the avatar, 2 is passed on as a flag
    int32_t endKind;   // 0x40, the linkedElementId element's end, likewise
};

// A water point at the element, and an effect there.
struct LevelElement31 : LevelElement
{
    int32_t unk34;    // 0x34, the point's unk50
    float strength;   // 0x38, its strength and nextStrength
    float length;     // 0x3C
    float nearRadius; // 0x40
    float farRadius;  // 0x44
    AssetId effect;   // 0x48, an effect, none when zero
};

// A block of elements: a count and byte size, then the elements back to back.
struct LevelElementList
{
    uint32_t count;
    uint32_t size;

    LevelElement* First() { return reinterpret_cast<LevelElement*>(this + 1); }
};

// 0x7D4 in a world: the ids up to 10000 are in lowIds, the rest in highIds.
struct LevelElementLists
{
    LevelElementList* lowIds;  // 0x00
    LevelElementList* highIds; // 0x04
    struct GameWorld* world;   // 0x08, the world
};

// Per element type handlers, 16 bytes; any slot may be null.
struct LevelElementType
{
    void (*run)(LevelElement* element, GameWorld* world, uint32_t unk);
    bool (*applies)(LevelElement* element);
    bool (*isMet)(LevelElement* element);
    int32_t (*value)(LevelElement* element);
};

constexpr uint32_t kLevelElementTypeCount = 52;

extern LevelElementType g_levelElementTypes[kLevelElementTypeCount]; // the game types are filled in at boot

// The type handlers; each runs one element of its type.
void LevelElement5_Run(LevelElement* element, GameWorld* world, uint32_t unk);        // 0x823642B8
void LevelElement7_Run(LevelElement* element, GameWorld* world, uint32_t unk);        // 0x823651E0
void LevelElement8_Run(LevelElement* element, GameWorld* world, uint32_t unk);        // 0x82364E58
void LevelElement9_Run(LevelElement* element, GameWorld* world, uint32_t unk);        // 0x823644D8
void LevelElement13_Run(LevelElement* element, GameWorld* world, uint32_t unk);       // 0x823650D8
void LevelElement14_Run(LevelElement* element, GameWorld* world, uint32_t unk);       // 0x82364398
void LevelElement15_Run(LevelElement* element, GameWorld* world, uint32_t unk);       // 0x823646A8
void LevelElement18_Run(LevelElement* element, GameWorld* world, uint32_t unk);       // 0x824F3528
void LevelElement22_Run(LevelElement* element, GameWorld* world, uint32_t onRequest); // 0x824F3EE0
void LevelElement19_Run(LevelElement* element, GameWorld* world, uint32_t unk);       // 0x824F32C8
struct LevelPole;
struct Vec4;
void Polyline_SetPoint(LevelPole* polyline, int32_t index, const Vec4* position,
                       const float* angles); // 0x825100C8
void LevelElement21_Run(LevelElement* element, GameWorld* world, uint32_t unk);       // 0x824F5308
void LevelElement23_Run(LevelElement* element, GameWorld* world, uint32_t onRequest); // 0x824F5AE0
void LevelElement24_Run(LevelElement* element, GameWorld* world, uint32_t unk);       // 0x824F3B38
void LevelElement27_Run(LevelElement* element, GameWorld* world, uint32_t unk);       // 0x824F4CA0
void LevelElement31_Run(LevelElement* element, GameWorld* world, uint32_t unk);       // 0x824F6148

// A point held on an entity (or on body) with two directions, 160 bytes; Common_util_8253D138 places an end by it.
struct Entity;
// The rope copies it as a RopeAttachBlock, so their fields have to be in the same places.
struct RopeAttachPoint // 0x8253D7B8
{
    uint8_t unk00[0x40];
    Entity* entity; // 0x40, the entity the point is on
    void* body;     // 0x44, a rigid body used in its place when Common_util_8253D138 is asked to
    Vec4 pivot;              // 0x50, the point, in the entity's space
    Vec4 twist;              // 0x60, a direction
    Vec4 plane;              // 0x70, another
    int32_t usesRagdoll;     // 0x80
    float coneLimit;         // 0x84
    float twistLimit;        // 0x88, 0.01
    float planeLimit;        // 0x8C, 0.1
    float tau;               // 0x90, 0.8
    float maxFrictionTorque; // 0x94, 0.5
    int32_t copiesLayer;     // 0x98
    int32_t usesChain;       // 0x9C
};
void Common_util_8253D7B8(RopeAttachPoint* point, Entity* entity, const Vec4* position, const Vec4* direction,
                          const Vec4* direction2, float coneLimit); // 0x8253D7B8
struct Object;
// Makes the asset's object from start to end, each end taken from its point when there is one; measuresLength measures
// the length instead of taking it, placesByBody places the points by their body.
Object* Common_util_8253D138(GameWorld* world, const AssetId* asset, const Vec4* start, const Vec4* end,
                             float length, bool startIsMagnet, RopeAttachPoint* startPoint, bool endIsMagnet,
                             RopeAttachPoint* endPoint, int32_t measuresLength, int32_t placesByBody); // 0x8253D138
void LevelElement25_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F4F70
void LevelElement28_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F4B08
void LevelElement30_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x82364D30
void LevelElement33_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F3230
void LevelElement34_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F3CE8
void LevelElement35_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F60B8
void LevelElement36_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F35B8
void LevelElement37_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F6040
void LevelElement38_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F3BF8
void LevelElement39_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x823645F0
struct EnclosedArea;
void LevelElement39_Run_helper(LevelElement* element, EnclosedArea* group); // 0x8238B430
void LevelElement40_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F5138
void LevelElement41_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F3DD0
void LevelElement42_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F3F00
void LevelElement43_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F3FE8
void LevelElement44_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F4070
void LevelElement45_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F4A70
void LevelElement47_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F51D0
void LevelElement48_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F4F00
void LevelElement49_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F4BA0
bool UsesStr_commonshop_jolly();                                                         // 0x82554198
bool WorldHook4_util_82353878();                                                         // 0x82353878
void LevelElement50_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x82364C30
struct WorldNavigation;
struct PathEnginePosition;
struct Vec4;
bool PathEnginePosition_Equals(const PathEnginePosition* a, const PathEnginePosition* b); // 0x8236EA30
void LevelElement50_Run_helper(WorldNavigation* job, uint32_t kind, float penalty, uint32_t unk2, const Vec4& from,
                               const Vec4& to); // 0x82397228
// Spawns the player's actor at the element; onRequest set skips waiting for script command 21.
void LevelElement4_Run(LevelElement* element, GameWorld* world, uint32_t onRequest); // 0x824F40E8
struct Object;
void LevelElement4_Run_helper_824F4948(GameWorld* world, Object* object, const LevelElement* element,
                                       uint16_t action, const Vec4* position, const float* angles); // 0x824F4948
bool LevelElement4_IsMet(LevelElement* element);     // 0x824F4940
int32_t LevelElement4_Value(LevelElement* element);  // 0x82A6DD90
bool LevelElement21_Applies(LevelElement* element);  // 0x824F59E8
bool LevelElement21_IsMet(LevelElement* element);    // 0x824F59F8
int32_t LevelElement21_Value(LevelElement* element); // 0x824F5A00
void LevelElement11_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x824F39E8
struct TownsfolkSpots;
struct LevelTownsfolkSpot;
struct LevelFillers;
void GameCallback3_helper(TownsfolkSpots* block);       // 0x82514D38
void WorldHook4_util_helper_82515580(TownsfolkSpots* block,
                                     LevelTownsfolkSpot* entry); // 0x82515580
void WorldHook4_util_821EC0A0(TownsfolkSpots* block, LevelTownsfolkSpot* entry); // 0x821EC0A0
void UsesStr_timeofdaysettings(LevelFillers* block); // 0x82510658

// The time of day spawner and the navigation calls it makes.
struct Element47Entry;
struct PathEnginePosition;
struct NavigationSetup;
struct Vec4;
bool Aabb_ContainsPointMinMax(const float* point, const float* min, const float* max); // 0x82368110
PathEnginePosition Common_util_82204F20(const NavigationSetup* setup, const Vec4& point);    // 0x82204F20
void entityMindHuman_util_8236E830(const Vec4* a, const Vec4* b, int32_t* corners);    // 0x8236E830
Vec4 entityMindHuman_util_8236E348(const NavigationSetup* setup, const PathEnginePosition* position); // 0x8236E348
bool WorldHook4_util_821F47C0(const LevelFillers* block, Vec4* out);       // 0x821F47C0
bool Common_util_82510D08(const Element47Entry* entry, const Vec4& margin, const Vec4& point); // 0x82510D08
bool WorldHook4_util_helper_82510A18(LevelFillers* block, const Element47Entry* entry,
                                     Vec4* out); // 0x82510A18
bool WorldHook4_util_82510858(LevelFillers* block, Element47Entry* entry, int32_t unk); // 0x82510858
void Common_util_82510780(LevelFillers* block, const Vec4* position); // 0x82510780, null: the local entity's
void WorldHook7_helper_821BD8F8(LevelFillers* fillers); // 0x821BD8F8, spawns the queued ones

void Quaternion_FromTwoVectors(Vec4* out, const Vec4& from, const Vec4& to); // 0x82531D40
void LevelElement40_Run_helper(LevelTubes* block, uint32_t noTube, const AssetId* texture,
                               const Vec4& from, const Vec4& to); // 0x82531E80

void LevelElements_RegisterGameTypes();                                         // 0x824F1F38
LevelElement* LevelElements_FindById(const LevelElementLists* lists, uint16_t id); // 0x82393330
void World_util_82393060(GameWorld* world, LevelElementList* low, LevelElementList* high, uint32_t mask,
                         uint32_t groups, uint32_t excluded, bool all); // 0x82393060
struct Array;
// Appends the asset's elements to the list, their ids raised by idOffset, and makes every type 2 element's ids; the
// list may move.
LevelElementList* World_util_82364768(const AssetId* id, LevelElementList* list, int16_t idOffset); // 0x82364768
LevelElementList* World_StepState_helper_823649C0(LevelElementList* list);    // 0x823649C0
void Level_util_82364958(LevelElementList* list);                           // 0x82364958
LevelElementList* World_StepState_helper_823ABF10(LevelElementList* list);    // 0x823ABF10
Array* World_StepState_helper_823AC158(Array* elements);      // 0x823AC158
void World_StepState_helper_823AC058(LevelElementList* list); // 0x823AC058
void World_StepState_helper_823ABE88(GameWorld* world);       // 0x823ABE88
uint16_t LevelElements_FindIdByType(const LevelElementLists* lists, uint16_t type, bool high, uint32_t mask,
                                    bool any); // 0x823933D8
uint16_t LevelElements_FindNextIdByType(const LevelElementLists* lists, uint16_t id, uint16_t type, bool high,
                                        uint32_t mask); // 0x823935B8
bool Common_util_823936E0(const LevelElementLists* lists, uint16_t id, Vec4* out);           // 0x823936E0
LevelElement* Common_util_82393740(const LevelElementLists* lists, uint16_t id, float* out); // 0x82393740
bool LevelElementType_bool_82364B60(GameWorld* world, LevelElement* element); // 0x82364B60
bool LevelElementType_bool_helper(LevelElement* element, GameWorld* world);   // 0x823662D0
bool LevelElementType_bool(LevelElement* element, GameWorld* world, uint32_t onRequest); // 0x82366258
extern uint8_t g_runsDeferredElements;
extern std::vector<uint16_t> g_deferredElementIds; // element ids LevelElementType_bool_helper deferred
extern std::map<uint32_t, int32_t> g_deferredRunObjectCounts; // counts of the objects made under each run number
extern uint32_t g_deferredRun; // the run number obj_Init gives the next object made while g_runsDeferredElements is set
void WorldHook4_util_8236AA08(GameWorld* world); // 0x8236AA08, runs the deferred elements
int32_t WorldChallenges_FindSortedName_wrapper(const char* name);                  // 0x821C3FE8
int32_t WorldChallenges_FindSortedName(int32_t count, const char* const* names,
                                       const char* name); // 0x822237D0
void Common_util_82366440(AvatarParams* params, const LevelElement* element, GameWorld* world); // 0x82366440

struct Object;
struct Vec4;
struct WorldPendingTask;
bool Common_util_82549B78(const GameWorld* world, const WorldPendingTask* task, Vec4* position,
                          Vec4* rotation); // 0x82549B78
struct CollectableQueue;
struct CollectablePlacement;
Object* LevelElement18_util(GameWorld* world, const AssetId* id, const Vec4* position, const float* angles,
                            uint32_t collectableId, uint16_t elementId, uint16_t linkedElementId, uint32_t gameRef, uint8_t staysAfterGame,
                            uint8_t placesByBase); // 0x82542050
Object* LevelElement18_util_helper(GameWorld* world, const AssetId* id, const Vec4* position,
                                   const float* angles, uint32_t collectableId, uint16_t elementId, uint16_t linkedElementId,
                                   uint32_t gameRef, uint32_t staysAfterGame, uint32_t placesByBase,
                                   int32_t placed); // 0x82542280
CollectablePlacement* LevelElement18_util_helper_82510510(CollectableQueue* queue,
                                                                   const AssetId* id, int32_t kind, uint16_t collectableId,
                                                                   const Vec4* position, uint16_t elementId,
                                                                   uint32_t gameRef, uint32_t staysAfterGame, uint32_t placesByBase,
                                                                   int32_t placed); // 0x82510510
// Makes the object the asset's params name at the position; a positive scale scales their 0xB0 and 0xB4.
Object* World_SpawnObjectFromAsset(GameWorld* world, const Vec4* position, const float* angles, float scale,
                                   const uint32_t* asset, const uint32_t* mindAsset, const uint32_t* strategyAsset, int32_t tag,
                                   uint16_t elementId, uint32_t gameRef, uint32_t staysAfterGame,
                                   uint32_t typeBits); // 0x823A2E48
Object* World_SpawnObjectFromAssetUnscaled(GameWorld* world, const Vec4* position, const float* angles,
                                           const uint32_t* asset, const uint32_t* mindAsset, const uint32_t* strategyAsset,
                                           uint32_t gameRef, uint32_t staysAfterGame, uint32_t typeBits); // 0x823A2FF8
// Spawns the actor and, with an action, sends it that drone action toward the destination.
Object* EntityAvatarShowDownTownPoliceSpawner_util_823A3060(
    GameWorld* world, const Vec4* position, const float* angles, float scale, const AssetId* asset,
    const AssetId* strategyAsset, int32_t tag, int32_t action, uint16_t droneIdleKind, const Vec4* destination,
    const float* destinationAngles, const uint8_t* droneEffects, int32_t more, uint16_t elementId, uint32_t gameRef,
    uint32_t staysAfterGame, uint32_t typeBits); // 0x823A3060
int32_t String_CompareNoCase_wrapper(const char* name); // 0x82333B58, a drone action's index by name, or -1
void LevelElement6_Run(LevelElement* element, GameWorld* world, uint32_t unk); // 0x82363F28
void LevelElement6_Run_helper(Object* object, LevelElementLists* lists, uint16_t id, uint16_t action); // 0x823641F0
Object* UsesStr_gate_params(LevelElement* element, GameWorld* world, uint32_t unk); // 0x825497B0
Object* UsesStr_gate_params_helper(GameWorld* world, const Vec4* position, const float* angles, float angle,
                                   uint32_t gameRef, uint8_t staysAfterGame); // 0x82549958
