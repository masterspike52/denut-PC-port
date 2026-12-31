#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "core/asset_id.h"
#include "core/block_pool.h"
#include "core/inline_array.h"
#include "core/jobs.h"
#include "core/math.h"
#include "core/recursive_lock.h"
#include "game/animated_range.h"
#include "game/asset_bundle.h"
#include "game/camera.h"
#include "game/display.h"
#include "game/hud_indicators.h"
#include "game/input.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/object_grid.h"
#include "game/objects.h"
#include "game/photo_mode.h"
#include "game/world_clock.h"

struct Array;
struct PitStopGarage;
struct Cutscene;
struct D3DTexture;
struct DrawContext;
struct Effect;
struct EffectManager;
struct LevelElementLists;
struct LevelWater;
struct ModelInstance;
struct Profile;
struct GameWorld;
class WorldEntityObject;

struct UIScene;

// What a level's 0x1B4C array points to, 0x1E0 bytes: a cone that pushes the bodies in it along its axis, or pulls them
// with a negative strength. LevelPusher_SplashWater makes its splashes where it meets water.
struct LevelPusher
{
    int32_t nextIsActive; // 0x00, what LevelPushers_Update copies to isActive each step
    float nextStrength;   // 0x04, the push's strength
    int32_t nextSpreads;  // 0x08, copied to spreadsBodies; while set the phantom's mass changers are for body
    uint8_t unk0C[4];
    Vec4 nextPosition; // 0x10, its position
    Vec4 nextRotation; // 0x20, its rotation quaternion
    int32_t placementChanged; // 0x30, set to have LevelPushers_Update redo axis and the matrices
    int32_t isActive;         // 0x34, nothing is pushed while clear
    int32_t spreadsBodies;    // 0x38, while set a body's push also spreads it out from the axis
    int32_t unk3C;            // 0x3C
    int32_t castsHitBody;     // 0x40, while clear its casts skip body
    class LevelPusherPhantom* phantom; // 0x44, its phantom
    struct Entity* entity;             // 0x48, the entity that pushes, whose splashes play, or null
    void* body;                        // 0x4C, a body
    int32_t unk50;                     // 0x50
    uint8_t unk54[0xC];
    Vec4 position; // 0x60, nextPosition again
    Vec4 axis;     // 0x70, z turned by rotation: the axis LevelPusher_GetCastDirection turns its 13 directions about
    Vec4 rotation; // 0x80, nextRotation again
    float strength;            // 0x90, nextStrength again
    float length;              // 0x94
    float nearRadius;          // 0x98
    float farRadius;           // 0x9C
    Matrix44 placement;        // 0xA0, its placement: rotation turned a quarter about x, at position
    Matrix44 inversePlacement; // 0xE0, its inverse
    float coneAngle;         // 0x120, the tilt LevelPusher_GetCastDirection gives the directions: atan(farRadius / length)
    float castLength;        // 0x124, the length of the span tested, past its first 0.7
    float straightPushShare; // 0x128, while positive, a point whose falloff is past 1 less it goes straight away
    int32_t isReleased;        // 0x12C, nothing is pushed while positive; 1 has LevelPushers_Update free it
    uint32_t castsBlocked[13]; // 0x130, per index: its cast hit something, and nothing is pushed while it did
    float castReaches[13];     // 0x164, per index: how far its cast got, castLength when it hit nothing
    void* castHits[13];        // 0x198, per index: what its cast hit
    uint32_t castIndex;        // 0x1CC, the current index
    float averageReach;        // 0x1D0, the average of castReaches over castLength once a round is done
    uint8_t unk1D4[0xC];
};

// At 0x4A1C in a level: the multiplayer menu scenes, a stack whose top is scenes[sceneCount - 1].
struct MultiplayerSceneStack
{
    GameWorld* world;    // 0x00, the world
    UIScene* scenes[16]; // 0x04
    uint32_t sceneCount; // 0x44, the depth
    uint32_t hiddenFrames; // 0x48, frames the top has been hidden; -1 once MultiplayerSceneStack_ShowTop has shown it again
};

struct Entity;

struct HudIndicatorSet;
struct WorldLevel;

// A multiplayer game's objective, one per record of type 4 and up; kObjectiveKinds has its kind's functions and size.
// Each kind's own fields follow from 0x80 on the Xbox.
struct MatchObjective
{
    int32_t kind;        // 0x00, the kind, its record's type less 4
    int32_t combineMode; // 0x04, its record's
    int32_t results[8];  // 0x08, per player value: what its update last gave
    int32_t groupId;     // 0x28, its group
    int32_t isSetUp;     // 0x2C, set once state 9 has set it up
    int32_t hasStarted;  // 0x30, set when its group starts
    int32_t isReleased;  // 0x34, set once LevelGame_Clear has let go of it
    HudIndicatorSet* indicators; // 0x38, its indicators, or null
    GameWorld* world;            // 0x3C, the world
    WorldLevel* level; // 0x40, the level, set by state 9
    uint8_t unk44[0xC];
    Vec4 elementPosition;         // 0x50, kind 30 puts the level's type 1 element's position here
    Vec4 elementRotation;         // 0x60, and its rotation turned round
    int32_t hasElementPlacement;  // 0x70, set with them
    struct ActorBody* playerBody; // 0x74, kind 30's player's
    uint8_t unk78[8];
};

// An entry of WorldLevel's 0x1DC8 array, 0xB8 bytes on the Xbox: a group of objectives.
struct ObjectiveGroup
{
    MatchObjective** objectives; // 0x00
    int32_t endsNow;             // 0x04, cleared when it starts
    int32_t isRunning;           // 0x08, set when it starts
    int32_t groupId;             // 0x0C, its id
    uint32_t objectiveCount;     // 0x10, how many objects objectives holds
    int32_t scores[8]; // 0x14, per player value: the objectives' scores added up
    int32_t scorePairs[8][2]; // 0x34, per player value: their score pairs added up
    int32_t results[8];         // 0x74, per player value: 1 or 2 once decided
    uint8_t resultsReported[8]; // 0x94, per player value: set once reported offline
    int32_t playersResult;      // 0x9C, offline: 1 or 2 once the players with a mind have decided it, 0 still open
    int32_t othersResult;       // 0xA0, likewise for the rest
    uint8_t hasTimeLimit;       // 0xA4, set when timeLimit is above 0 at the start
    uint8_t playedTimeUpCue;    // 0xA5, set once state 18 played cue 17 for its time being up
    uint8_t unkA6[2];
    float timeLimit;   // 0xA8, its 0x1DD0 entry's timeLimit at the start
    float elapsedTime; // 0xAC
    int64_t startTime; // 0xB0, the time it started
};

// An entry of a level's 0x1DD0 array, 32 bytes on the Xbox, from a type 2 record: what follows a group.
struct ObjectiveGroupLink
{
    int32_t groupId;             // 0x00, the group, the record's
    float timeLimit;             // 0x04, the record's
    int32_t nextGroupOnPass;     // 0x08, its passGroup: the group state 9 sets up after it, or -1
    int32_t nextGroupOnFail;     // 0x0C, its failGroup: likewise
    uint8_t passesWhenUndecided; // 0x10, its passesUndecided
    uint8_t unk11[3];
    int32_t combineMode;  // 0x14, its resultRule
    int32_t moodResult;   // 0x18, the record's
    uint8_t hasCountdown; // 0x1C, its showsCountdown
    uint8_t unk1D[3];
};

// LevelElementFillerRegion_Run's entries (element type 47), 0x100 bytes on the Xbox;
// LevelFillers_ApplyTimeOfDaySettings scales maxCount and fills in the grid entry.
struct LevelElementFillerRegionEntry
{
    uint32_t dialogIndex; // 0x00
    uint8_t unk04[0xC];
    Vec4 position;         // 0x10
    float angles[3];       // 0x20, angles; the second is the yaw
    float width;           // 0x2C, the width
    float depth;           // 0x30, the depth
    float height;          // 0x34, the height
    float fillMargin;      // 0x38, the margin LevelElementFillerRegionEntry_ContainsPoint grows the box by
    float roamMargin;      // 0x3C
    uint32_t playerInside; // 0x40, set while the position LevelFillers_FillRegionsAround takes is in the box
    int32_t placedCount;   // 0x44, how many it has placed; LevelFillers_ForgetObject takes one off
    int32_t maxCount;      // 0x48, how many it places at most
    float unk4C;
    AssetId fillerListId;  // 0x50, a zero-ended list of ids it picks from
    uint8_t unk54[0xC];
    ObjectGridEntry gridEntry; // 0x60
};
static_assert(offsetof(LevelElementFillerRegionEntry, gridEntry) == 0x60);

// LevelElementDialogEvent_Run's entries (element type 38), 64 bytes on the Xbox: WorldLevel_OnWorldStep posts event 265
// each time nextEventTimer runs out, then waits waitTimer out before starting it again from interval.
struct LevelElementDialogEventEntry
{
    AssetId dialogId; // 0x00
    uint8_t unk04[0xC];
    Vec4 position;        // 0x10, the position the event is posted with
    float eventRadius;    // 0x20
    float eventDuration;  // 0x24
    float interval;       // 0x28, the time between events
    uint32_t gameRef;     // 0x2C
    float nextEventTimer; // 0x30, the time to the next event
    float waitTimer;      // 0x34, the wait after one, while non-zero
};

// What LevelFillers_QueueRandomFiller places, 0x34 bytes on the Xbox.
struct FillerPlacement
{
    uint32_t assetId; // 0x00, the id picked from the entry's list
    uint8_t unk04[0xC];
    Vec4 position;          // 0x10, the position
    float angles[3];        // 0x20, angles: a random yaw
    LevelElementFillerRegionEntry* region; // 0x2C, the entry
    int32_t unk30;
};

// What a 0x4730 entry's follow points to: a model and a frame the entry's locator follows.
struct TownsfolkSpotFollow
{
    ModelInstance* model;  // 0x00
    const Matrix44* frame; // 0x04
};

// LevelElementTownsfolkSpot_Run's entries, 0x130 bytes on the Xbox.
struct LevelTownsfolkSpot
{
    uint32_t kind; // 0x00, the element's; TownsfolkSpots_AddToGrid centres kinds 2 to 4 on position plus halfDepth
    uint8_t unk04[0xC];
    Vec4 position;  // 0x10, the element's position
    Vec4 facing;    // 0x20, the way it faces
    Vec4 halfDepth; // 0x30, that way, scaled by half of depth
    Vec4 halfWidth; // 0x40, square to it, scaled by half of width
    Vec4 center;    // 0x50, the centre TownsfolkSpots_AddToGrid places
    float width;    // 0x60
    float depth;    // 0x64
    uint32_t unk68;
    uint32_t capacity;      // 0x6C
    uint32_t occupantCount; // 0x70, WorldLevel_OnWorldStep frees the madeSpots entries of kind 1 while it is clear
    float pickWeight;       // 0x74
    uint32_t isMade;        // 0x78
    Effect* locator;                          // 0x7C, a locator; kind 2 takes its position and facing
    TownsfolkSpotFollow* follow; // 0x80, what moves the locator, or null
    struct Entity* talker; // 0x84, which of the townsfolk there is talking
    uint8_t unk88[8];
    ObjectGridEntry gridEntry; // 0x90
};

// What WorldLevel_OnUpdateEnd takes off a level's queuedMotions at 0x4730: the avatar part on the entry's follow gets Havok motion
// type 1 while makesKeyframed is clear, else 6.
struct TownsfolkSpotMotion
{
    int32_t makesKeyframed;   // 0x00
    LevelTownsfolkSpot* spot; // 0x04
};

// At 0x4730 in a level.
struct TownsfolkSpots
{
    GameWorld* world;          // 0x00, the world
    InlineArray spots;         // 0x04, LevelTownsfolkSpot entries
    InlineArray madeSpots;     // 0x18, Mem_Alloc'd LevelTownsfolkSpot pointers
    InlineArray queuedMotions; // 0x2C, TownsfolkSpotMotion entries WorldLevel_OnUpdateEnd empties
    int32_t isInGrid; // 0x40, set once TownsfolkSpots_AddToGrid has put the entries in the grid
    uint8_t unk44[0xC];
};

// A placed filler LevelFillers_SpawnQueued made, 8 bytes on the Xbox.
struct PlacedFiller
{
    void* object;           // 0x00, the object, which script events name
    LevelElementFillerRegionEntry* region; // 0x04, the entry it counts against
};

// At 0x4780 in a level.
struct LevelFillers
{
    GameWorld* world;          // 0x00, the world
    InlineArray regions;       // 0x04, LevelElementFillerRegion_Run's entries
    InlineArray placedFillers; // 0x18, PlacedFiller entries LevelFillers_ForgetObject removes
    InlineArray queuedFillers; // 0x2C, FillerPlacement entries
    int32_t isInGrid;           // 0x40
    int32_t usesPlayerPosition; // 0x44, LevelFillers_FillRegionsAround takes the local entity's own position while set
    int32_t stepsSinceQueued;              // 0x48, LevelFillers_QueueRandomFiller clears it
    int32_t maxFillers;         // 0x4C, from the "timeofdaysettings" record
    float countScale;           // 0x50, likewise
};

// One of the two timers a dialog queue keeps, 16 bytes on the Xbox.
struct DialogQueueTimer
{
    uint32_t dialogId; // 0x00, the dialog to queue once timeLeft runs out, or 0
    float timeLeft;    // 0x04
    uint32_t priority; // 0x08, the priority of the dialog that set it
    uint8_t opensOwnBox;     // 0x0C, likewise its opensOwnBox
    uint8_t unk0D[3];
};

// A dialog queue's actor slot, 8 bytes on the Xbox.
struct DialogActorSlot
{
    AssetId actorId;    // 0x00, the slot's dialog actor asset
    int32_t objectType; // 0x04, the object type a line looks for its actor by
};

// The dialog queue at a level's 0x4AB8; offsets in comments are the Xbox's.
struct DialogManager : RingQueueHolder
{
    int32_t lastDialogId; // 0x08, the id the last queued dialog got; Dialog_QueueAsset counts with it
    DialogQueueTimer timers[2]; // 0x0C, Dialog_ClearAll resets them
    uint8_t unk2C[4];
    Camera camera;          // 0x30, a dialog's camera
    int32_t cameraDialogId; // 0x100, the dialog that added camera, or -1
    uint8_t unk104[0xC];
    Camera cutsceneCamera;  // 0x110, the camera of a dialog's cutscene
    DialogActorSlot actorSlots[33]; // 0x1E0, per actor slot
    Entity* levelLoadEntity; // 0x2E8, the entity Entity_ArriveForPendingChallenge finds for the pending level load
    int32_t isPaused;        // 0x2EC, the queue isn't stepped while it's set
};

struct LevelDisplay; // in game/info_point_display.h
class MultiplayerObject;
class LevelGameObject; // in game/multiplayer.h

// An entry of LooseBlocks's list, 12 bytes on the Xbox.
struct LooseBlockEntry
{
    uint32_t looseId;
    uint32_t gameRef; // 0x04, the bits World_RemoveMatchingObjects matches
    struct VehicleBlock* block; // 0x08
};

// What a level's looseBlocks points to.
struct LooseBlocks
{
    struct GameWorld* world; // 0x00, the world
    InlineArray blocks;      // 0x04, LooseBlockEntry each
};

// Where CollectableQueue_Add queues an object, 20 bytes.
struct CollectablePlacement
{
    float position[3];      // 0x00, the position
    uint16_t angleAndLower; // 0x0C, 1 when the element's sitsOnBase is set
    uint16_t indexAndMoved; // 0x0E, bit 0 set when the world's pending task placed it; the rest its index or the unk
    uint16_t elementId;     // 0x10, the element's id
    uint8_t unk12[2];
};
static_assert(sizeof(CollectablePlacement) == 20);

// An object World_RunElementLists makes from queuedCollectables, 16 bytes on the Xbox.
struct QueuedCollectables
{
    AssetId paramsId;        // 0x00, its params
    uint32_t gameRef;        // 0x04, the params'
    uint32_t staysAfterGame; // 0x08, likewise
    struct Array* placements; // 0x0C, CollectablePlacement each, handed over at 0x1CC of the params, then freed
};

// What a level's queuedCollectables points to: objects World_RunElementLists makes, then empties.
struct CollectableQueue
{
    struct GameWorld* world; // 0x00, the world
    uint32_t entryCount;     // 0x04, entries's count
    QueuedCollectables entries[8]; // 0x08
};

// One of a level's multiplayer game records, chained by size; type 0 ends them.
struct ChallengeGameRecord
{
    int32_t type;        // 0x00, the type
    int32_t combineMode; // 0x04, a type 4 and up record's objective keeps it
    int32_t groupId;     // 0x08, in a type 4 and up record: the group of its objective
    int32_t size;        // 0x0C, the record's size
    char worldNameKey[0x20]; // 0x10, in a type 1 record: the challenge loctext key of the world's name
    char nameKey[0x20];      // 0x30, likewise: the key of the challenge's name
    char styleKey[0x20];     // 0x50, likewise: the loctext key the challenge start shows third
    int32_t gameRef;      // 0x70, in a type 1 record
    uint32_t resetGroups; // 0x74, likewise: the element groups the level's reset adds back
    AssetId vehicleId;    // 0x78, likewise
    uint32_t playerCount; // 0x7C, likewise; offline, its low byte is the player count
    int32_t seatsPlayerInVehicle;   // 0x80, in a type 1 record; while set state 6 seats the player in the vehicle
    int32_t playerElementId;        // 0x84, likewise; the element state 6 places a player without a vehicle at, or 0
    int32_t usesPlayersVehicle;     // 0x88, in a type 1 record: with it state 6 spawns the player's blueprint offline
    int32_t holdsGroupsAtCountdown; // 0x8C, in a type 1 record: while clear state 4 lowers holdsWorldGroups again
    int32_t endlessResources;       // 0x90, in a type 1 record
    int32_t wheelsNotDriven;        // 0x94, in a type 1 record: state 6 sets its vehicles' hasNoDrivenWheels from it
    float finishLimit;              // 0x98, in a type 1 record: the time a first place's finishTimeLeft counts from
    int32_t usesCustomFinishLimit;  // 0x9C, likewise; set, state 18 counts from g_finishTimeLimit instead
    AssetId blockLimitsId;         // 0xA0, in a type 1 record
    uint32_t objectParamsId;       // 0xA4, likewise
    uint32_t secondObjectParamsId; // 0xA8, likewise
    int32_t gruntbotSetup;         // 0xAC, likewise: what state 1's gruntbot setup message carries
    uint8_t unkB0[4];
    AssetId soundTableId;  // 0xB4, in a type 1 record: 16-byte entries for the level's 0x1B98 table
    uint8_t unkB8[4];
    AssetId startDialogId;      // 0xBC, in a type 1 record: the dialog the challenge start opens with
    AssetId wonStartDialogId;   // 0xC0, likewise, once the player has the WorldChallenges_FindJiggyFlag flag
    AssetId objectivesDialogId; // 0xC4, in a type 1 record: the objectives dialog ChallengeStartDisplay_c_ShowObjectives queues
    AssetId passDialogId;       // 0xC8, in a type 1 record: state 16 queues it for a player who passed, medal suffixed
    AssetId failDialogId;       // 0xCC, likewise for a failing one
    AssetId introDialogId;      // 0xD0, in a type 1 record: the dialog ChallengeStartDisplay_c_QueueIntroDialog queues before step 2
    AssetId endDialogId;        // 0xD4, in a type 1 record: the dialog the teardown queues while queuesEndDialog is set
    char skipIntroFlagName[0x40];     // 0xD8, in a type 1 record: a game flag's name; set, objectives skip the intro
    char vehicleDialogFlagName[0x40];                // 0x118, likewise; set, step 2 follows the intro rather than step 1
    char notesFlagName[0x40];         // 0x158, in a type 1 record: a game flag's name
    char jiggyFlagName[0x40];         // 0x198, likewise
    char trophyFlagName[0x40];        // 0x1D8, likewise
    char winCounterName[0x40];        // 0x218, likewise: a game counter's name
    int32_t jiggyCount;               // 0x258, in a type 1 record
    char bestResultCounterName[0x40]; // 0x25C, likewise: the game counter that keeps a player's best
    uint32_t finishedFlag;            // 0x29C, likewise: the set 4 progress flag a finished game sets
    int32_t awardsBingoCard; // 0x2A0, in a type 1 record: bingo card params when set, jiggy params when clear
    int32_t hidesBestScore;  // 0x2A4, likewise; set, the challenge start hides its best score
    int32_t rankMode;        // 0x2A8, in a type 1 record: 1 ranks players by score, 0 by time
    int32_t lowerIsBetter;   // 0x2AC, likewise: 0 puts the higher first, 1 the lower
    uint32_t sideScoreRule; // 0x2B0, in a type 1 record: the game's results take it
    uint32_t sidePlaceRule; // 0x2B4, likewise
    int32_t showsDnf;         // 0x2B8, likewise, as a flag
    int32_t scoreIsPosition; // 0x2BC, in a type 1 record: state 11 hands it to the score and time scene
    int32_t showsHealth; // 0x2C0, likewise
    int32_t scoreIcon; // 0x2C4, likewise
    float medalMarks[4]; // 0x2C8, in a type 1 record
    int32_t isTimeLimited;   // 0x2D8, likewise: set, state 11 hands the score and time scene showsTime set
    int32_t showsScore;          // 0x2DC, likewise
    int32_t hasNoMedals;     // 0x2E0, likewise
    int32_t passScore;       // 0x2E4, likewise: what state 11 shows when shownPassScore is 0
    int32_t shownPassScore;          // 0x2E8, likewise
    float timeLimit;         // 0x2EC, likewise
    int32_t targetScoreRule; // 0x2F0, likewise: 0 or 1, how a side's targetScore comes from this one's
    int32_t targetScore;     // 0x2F4, likewise
    int32_t timeUpRule;      // 0x2F8, likewise: 0 to 2, swapped to 1, 0 and 2 for the score and time scene
    int32_t challengeId;     // 0x2FC, in a type 1 record: the challenge's id
    int32_t hasRounds;       // 0x300, likewise: set, state 11 sets the level's hasRounds
    int32_t roundCount;      // 0x304, likewise: then the level's roundCount
    AssetId movieId;         // 0x308, in a type 1 record: the movie state 17 plays, or 0
    char objectTypeName[0x40];          // 0x30C, likewise: an object type's name
    char indicatorTypeName[0x40];       // 0x34C, the indicator type's name for those objects
    char secondObjectTypeName[0x40];    // 0x38C, a second object type's name
    char secondIndicatorTypeName[0x40]; // 0x3CC, its indicator type's name
    char removedObjectTypeNames[8][0x40]; // 0x40C, state 7 takes one entity of each out; an unknown name ends them
};

// A player's scores in a level's multiplayer game, 0x60 bytes on the Xbox.
struct ChallengePlayerScores
{
    uint8_t isPlaying; // 0x00, LevelGame_GetPlayerInfo only counts an online player while it's set
    uint8_t unk01[3];
    int32_t score;   // 0x04, the score
    float time;      // 0x08, state 18 keeps the round's time here until the player finishes
    float shownTime; // 0x0C, what LevelScript_RecordScores records as event 97; the time state 18 shows
    int32_t medal;   // 0x10, 4 from state 1; the end countdown shows it and below 2 it picks dialog 23
    int32_t result;  // 0x14, the result: 0 none yet, 1 a pass, 2 a fail
    uint8_t unk18[8];
    Vec4 startPosition;   // 0x20, its entity's position at the start
    float startAngles[3]; // 0x30, the entity's angles then
    int32_t hadEntity;    // 0x3C, set when it had an entity at the start
    AssetId vehicleId;    // 0x40, set by LevelGame_ConfirmPlayerVehicle
    uint8_t gameEnded;    // 0x44, set once LevelGame_FinishPlayer has ended the player's game
    uint8_t unk45[3];
    int32_t place; // 0x48, the player's place from 0, shared by ties
    struct EnclosedArea* startEnclosedArea; // 0x4C, the entity's area at the start
    float finishWait;   // 0x50, cleared by the start
    uint8_t unk54[0xC];
};

// An entry of a level's 0x1B98 table, 16 bytes on the Xbox.
struct ChallengeCue
{
    uint32_t cueHash;  // 0x00
    void* soundHandle; // 0x04, entry 13's: the sound objective kind 24 plays, while it plays
    uint32_t unk08;    // 0x08
    uint32_t unk0C;    // 0x0C
};

// What a level's multiplayer game keeps for an online player and places for it, 0x60 bytes on the Xbox.
struct ChallengePlayer
{
    int32_t sideScores[2];  // 0x00, a pair NetPlayer_SetFinishScore puts in the player's 0x2E4 field
    uint8_t hasFinished[4]; // 0x08
    int32_t side;          // 0x0C
    int32_t color;         // 0x10
    Profile* profile;      // 0x14, the player
    int32_t place;         // 0x18, the player's place from 0, shared by ties
    int32_t finishedRound; // 0x1C, online: past roundIndex, the player has finished the round
    uint64_t finishTime;   // 0x20, then the time it took, in ms
    struct Entity* vehicle; // 0x28, the vehicle state 6 spawned, null when the player has none
    uint8_t unk2C[4];
    Vec4 position;                    // 0x30, its position
    float angles[3];                  // 0x40, its angles
    int32_t seatKind;                 // 0x4C, the kind state 6 seated the player by, or 2 when it spawned the entity
    uint8_t endCountdownShown;        // 0x50, set once state 18 shows the end countdown; 19 waits on endCountdownDone
    uint8_t endCountdownDone;         // 0x51, set once that countdown ran out
    uint8_t finishScoreSent;          // 0x52, set once objective kind 3's finish message has put the player's score
    uint8_t allowsScoreScenes;        // 0x53, 1 from state 1, clear in the end countdown: the scenes below need it
    uint8_t scoreTimeShown;           // 0x54, set while the player is shown the score and time scene
    uint8_t wantsFinishPositions;     // 0x55, asks for the finish positions; the end countdown's end sets it
    uint8_t refreshesFinishPositions; // 0x56, set to have every player's finish positions refreshed
    uint8_t finishPositionsShown;     // 0x57, set while the player is shown them
    uint64_t finishPositionsTime;     // 0x58, when they were shown, in ms
};

// A polyline point, 48 bytes.
struct LevelPolePoint
{
    Vec4 position;           // 0x00, its position, w 0
    Vec4 directionAndLength; // 0x10, the direction on to the next point, w the distance; zero for the last
    Vec4 angles;             // 0x20, its element's angles in x, y and z
};
// LevelElementPole_Run's polylines, 80 bytes on the Xbox.
struct LevelPole
{
    Vec4 lowCorner;        // 0x00, the points' low corner, less radius
    Vec4 highCorner;       // 0x10, their high corner, plus radius
    Vec4 nextPosition;     // 0x20, the position of the element after the last, when continues is set
    float radius;          // 0x30, the first element's radius
    float maxRoundAngle;           // 0x34, the size of its maxRoundAngle
    uint32_t kind;         // 0x38, its byte at 0x34
    uint32_t hasTopState;        // 0x3C, set while its byte at 0x35 is clear
    int32_t pointCount;    // 0x40, the points set
    int32_t pointCapacity; // 0x44, how many there's room for
    LevelPolePoint* points; // 0x48, the Mem_AllocZeroed points
    int32_t continues;  // 0x4C, set when the chain goes on past the last point
};

class TightropeEffect;

// LevelTubes_Add's entries, 48 bytes on the Xbox: a segment, its tube and its Havok capsule.
struct LevelTube
{
    Vec4 from;             // 0x00
    Vec4 to;               // 0x10
    TightropeEffect* tube; // 0x20, null when made without one
    void* body;            // 0x24, the hkpRigidBody
    uint8_t unk28[8];
};

// A level's 0x4700 entry, 48 bytes on the Xbox: a place a carried thing with its tag can go to.
struct LevelPlace
{
    Vec4 position;    // 0x00, a position
    Vec4 rotation;    // 0x10, and a rotation
    uint32_t tag;     // 0x20, 0x400 for the one LOG's palace adds
    uint32_t placeId; // 0x24, a security camera with this usedPlaceId gives the entry its avatar
    uint8_t kind;     // 0x28
    uint8_t isUsed;   // 0x29
    uint8_t unk2A[2];
    struct Entity* avatar; // 0x2C, cleared when the avatar leaves the scene
};

// What a world's quadLists points to, 4 bytes on the Xbox, zeroed by WorldQuadLists_Create.
struct WorldQuadLists
{
    struct QuadList* quadLists; // 0x00, the first of the world's quad lists, chained by next
};

struct VehicleBlock;
class HavokReferencedObject;

// A wheel a vehicle's block adds to the lists below, 272 bytes on the Xbox.
struct VehicleWheelEntry
{
    Vec4 position;            // 0x00, its position on the vehicle
    Vec4 suspensionDirection; // 0x10
    Vec4 forward;             // 0x20
    Vec4 restPosition;        // 0x30
    Vec4 axle;                // 0x40
    Vec4 offsetFromCenter;    // 0x50, position less its group's centre
    uint32_t flags;          // 0x60, flags 1 (steers) and 2 (driven) as its block's setting lets them; 4, 8, 0x10 too
    uint32_t automaticFlags; // 0x64, flags 1 and 2 by the side of its group's centre it's on
    float radius;                 // 0x68, its radius
    float width;                  // 0x6C, its width
    float maxFriction;            // 0x70
    float maxContactAcceleration; // 0x74
    float forceFeedbackScale;     // 0x78
    uint32_t unk7C;   // 0x7C
    int32_t quadKind; // 0x80, its quads' kind in the world's quadLists chain
    AssetId quadAssetIds[5]; // 0x84, their shaders and textures
    float baseFriction;       // 0x98
    float viscosityFriction;  // 0x9C
    float suspensionLength;   // 0xA0, its suspension's length
    float springStrength;     // 0xA4, its spring's strength
    float compressionDamping; // 0xA8, and damping in compression
    float relaxationDamping;  // 0xAC, and in relaxation
    float steerAngles[5]; // 0xB0, its steering samples' second values
    float steerSpeeds[5]; // 0xC4, and first
    float steerRates[5];       // 0xD8, and third
    float mass;        // 0xEC, its mass
    float friction;    // 0xF0, baseFriction moved toward its group's by the fixed params' frictionSharing
    float forwardSide; // 0xF4, offsetFromCenter's direction along its group's forward
    VehicleBlock* block; // 0xF8, its block
    int32_t isInFirstEnd; // 0xFC, which of its group's two ends it counts toward: 1 firstEndCenter, 0 secondEndCenter
    int32_t groupIndex;   // 0x100, its group, -1 until VehiclePhysicsLists_GroupWheels sets it
    int32_t blockGroup;   // 0x104, wheels only share a group with the same value
    uint8_t unk108[8];
};

// An engine a block adds, 64 bytes on the Xbox; the lists' engineBlend blends them.
struct VehicleEngineEntry
{
    float engineValues[10]; // 0x00, blended, each entry after the first half as much as the one before
    float downshiftRpm;     // 0x28, these four and gearCount are the first entry's only
    float upshiftRpm;       // 0x2C
    float clutchDelay;      // 0x30
    float reverseGearRatio; // 0x34
    float topSpeed;         // 0x38, the entries are sorted by it, greatest first; blended likewise
    int32_t gearCount; // 0x3C, the gears
};

// The thrust a jet, lift or sail block adds, 76 bytes on the Xbox;
// VehiclePhysicsLists_AddThrustSurfaces makes a surface for each.
struct VehicleThrusterEntry
{
    int32_t canSteer;
    float surfaceValues[5]; // 0x04, its surface's SetTurnStrengths takes them
    float topSpeed;         // 0x18
    float forceShares[3];   // 0x1C
    float thrustShare;      // 0x28
    float strength;            // 0x2C
    float position[3];      // 0x30, its position
    float direction[3];     // 0x3C, its direction; a y of 1 counts for the helicopter
    VehicleBlock* block; // 0x48
};

// A surface a block adds, 68 bytes on the Xbox; VehiclePhysicsLists_AddWingSurfaces makes one for each.
struct VehicleSurfaceEntry
{
    uint32_t flags;         // 0x00, flags: 2 and 1 become the surface's hasFlaps and canBeUsed
    float surfaceValues[5]; // 0x04, its surface's SetTurnStrengths takes them
    float liftArea;            // 0x18
    float position[3];      // 0x1C, its position
    float along[3];         // 0x28
    float across[3];        // 0x34
    VehicleBlock* block; // 0x40
};

// A block's 8-byte entry; the boat takes blockId.
struct VehicleBoatEntry
{
    float unk00;      // what it adds to its vehicle's extraWeight or buoyancy
    uint32_t blockId; // 0x04
};

// A group of wheels lying alike, 160 bytes on the Xbox, each with its own Havok vehicle.
struct VehicleWheelGroup
{
    Vec4 firstEndCenter;      // 0x00, the centre of its wheels with isInFirstEnd set
    Vec4 secondEndCenter;     // 0x10, and of the others
    Vec4 forward;             // 0x20, its first wheel's
    Vec4 suspensionDirection; // 0x30, likewise
    Vec4 axle;                // 0x40, likewise
    Vec4 center;              // 0x50, the centre of its wheels
    // 0x60, its own Havok vehicle parts.
    class VehicleData* vehicleData; // 0x60
    class VehicleBrake* brake;      // 0x64
    class VehicleSuspension* suspension; // 0x68
    class VehicleSteering* steering;  // 0x6C
    class VehicleTransmission* transmission; // 0x70
    class VehicleWheelCollide* wheelCollide; // 0x74
    int32_t hasOneWheel;     // 0x78, set while it has one wheel
    int32_t hasMerged;       // 0x7C, set once another group was merged into it
    int32_t index;           // 0x80, its index
    uint32_t wheelCount;     // 0x84, its wheels
    uint32_t drivenCount;    // 0x88, those with flag 2
    uint32_t steeringCount;  // 0x8C, those with flag 1
    uint32_t firstEndCount;  // 0x90, the wheels in firstEndCenter
    uint32_t secondEndCount; // 0x94, the wheels in secondEndCenter
    float friction;          // 0x98, its wheels' greatest baseFriction
    uint8_t unk9C[4];
};

// A spring a block adds, 80 bytes on the Xbox.
struct VehicleSpringEntry
{
    struct VehicleBlock* block; // 0x00, the block
    Vec4 position;            // 0x10
    Vec4 direction;           // 0x20
    float length;             // 0x30
    float strength;           // 0x34
    float compressionDamping; // 0x38
    float relaxationDamping;  // 0x3C
    int32_t actsWhenShorter; // 0x40
    int32_t actsWhenLonger; // 0x44
    float friction;   // 0x48
    uint8_t unk4C[4];
};

// What a vehicle keeps of its lists, 64 bytes at the lists' 0xA0 and the vehicle's 0x18F0.
struct VehicleDriveSummary
{
    int32_t flightKind;    // 0x00, 1 with surface entries; else 2 when a thruster's direction y is about 1
    int32_t wheelsAligned; // 0x04, cleared by a single-wheel group or a wheel off its group's centre in x or y
    float minRpm;          // 0x08, the engines' blended engineValues[2]
    float maxRpm;          // 0x0C, and engineValues[0]
    float torque;          // 0x10, and engineValues[3]
    float topSpeed;        // 0x14, and topSpeed
    uint8_t unk18[8];
    Vec4 wheelCenter;      // 0x20, the centre of the wheel groups
    float thrusterTopSpeed;    // 0x30, the thrusters' blended topSpeed
    float thrusterForceShare;  // 0x34, their forceShares[0], at most 1
    float thrustShareSum;  // 0x38, their thrustShare added up
    float topAngularSpeed; // 0x3C, the fixed params' maxSpinSpeed
};

// What VehicleParams_LoadAssets makes for a level's 0x1B04, 384 bytes on the Xbox; each vehicle's blocks fill it
// in turn as Vehicle_BuildPhysicsFromBlocks builds its physics.
struct VehiclePhysicsLists
{
    Matrix44 seatPlacement;   // 0x00, the seat's place in the vehicle
    int32_t hasSeat;          // 0x40, while clear wheels aren't sorted by their side; set with seatPlacement
    float mass;               // 0x44, the vehicle's mass
    uint32_t wheelGroupCount; // 0x48, the wheel groups
    // 0x4C, the Havok vehicle parts the groups share.
    class VehicleAerodynamics* aerodynamics; // 0x4C
    class VehicleCarEngine* engine;             // 0x50
    class VehicleDriverInput* driverInput;   // 0x54
    class VehicleInputStatus* inputStatus;   // 0x58
    class VehicleVelocityDamper* velocityDamper; // 0x5C
    VehicleEngineEntry engineBlend;   // 0x60, the engines' blend
    VehicleDriveSummary driveSummary; // 0xA0
    InlineArray wheels;        // 0xE0, VehicleWheelEntry
    InlineArray engines;       // 0xF4, VehicleEngineEntry
    InlineArray thrusters;         // 0x108, VehicleThrusterEntry
    InlineArray surfaces;      // 0x11C, VehicleSurfaceEntry
    InlineArray boatEntries;   // 0x130, VehicleBoatEntry
    InlineArray aircushionIds; // 0x144, 4-byte entries
    InlineArray wheelGroups;   // 0x158, VehicleWheelGroup
    InlineArray springs;       // 0x16C, VehicleSpringEntry
};

// A damage stage, 80 bytes on the Xbox; a vehicle is in the first whose share of health it still has.
struct VehicleDamageStage
{
    uint8_t unk00[0x40];
    float healthPercent; // 0x40, the share, as a percentage
    uint32_t pulseColor; // 0x44, the colour its blocks pulse with
    float pulseStrength; // 0x48, how strongly, not at all at 0
    float pulseSpeed;    // 0x4C, and how fast
};

// A level's block at 0x1AE8, 0x4C bytes on the Xbox.
struct LevelTubes
{
    struct GameWorld* world; // 0x00, its world
    InlineArray tubes;       // 0x04, LevelTube entries LevelTubes_Add adds
    // From 0x18 the vehicle params VehicleParams_LoadAssets fills; each asset is only set when it's found.
    const void* fixedParams;           // 0x18, "vehicleFixedParams"
    VehiclePhysicsLists* physicsLists; // 0x1C
    WorldQuadLists* quadLists;         // 0x20, the world's
    const void* flightFixedParams;     // 0x24, "vehicleFlightFixedParams"
    const void* planeFixedParams;      // 0x28, "vehiclePlaneFixedParams"
    const void* helicopterFixedParams; // 0x2C, "vehicleHelicopterFixedParams"
    const void* glidingFixedParams;    // 0x30, "vehicleGlidingFixedParams"
    const void* boatFixedParams;       // 0x34, "vehicleBoatFixedParams"
    const float* blockGlobals; // 0x38, "vehicleBlockGlobals"; BlueprintSpawner_Spawn takes repairTimeLeft from it
    const VehicleDamageStage* damageStages; // 0x3C, "vehicleBlockDamageLevels", a vehicle's three stages of health
    const void* blockProperties; // 0x40, "block_properties"
    const void* defaultSettings; // 0x44, "vehicledefaultsettings"
    const void* wheelFxSettings; // 0x48, "wheelfxsettings"
};

// Makes the params' physicsLists and loads the vehicle param assets; params is a level's vehicleParams.
void VehicleParams_LoadAssets(LevelTubes* params, GameWorld* world); // 0x82532280
void VehicleParams_ReleaseAssets(LevelTubes* params);                         // 0x82532550

// A dialog the level queues for its player once a timer runs out, 0x48 bytes on the Xbox.
struct LevelDialogHint
{
    uint32_t dialogId;  // 0x00, the dialog id
    char flagName[0x40]; // 0x04, the flag set once it's queued
    float delay;     // 0x44, the time the level's timer starts again from
};

// A Showdown Town warp pad as it last went into the scene, 48 bytes on the Xbox; the pads warp onto it.
struct WarpPadPlacement
{
    Vec4 position;      // 0x00, its position
    float angles[3];    // 0x10, its angles
    int32_t isSet;      // 0x1C, set once written
    int32_t isUnlocked; // 0x20, set while it's unlocked
    uint8_t unk24[0xC];
};

// An entity that flies to a goal, with the kind of group it may be in; 12 bytes on the Xbox.
struct WorldFlier
{
    Entity* entity; // 0x00
    int32_t type;   // 0x04, the entity's tag
    int32_t kind;   // 0x08, the kind
};

// The world slots at 0x82E18154 and the worlds in them; only the fields decompiled code reads.
struct WorldLevel
{
    InlineArray vehicles;      // 0x00, Entity pointers ScriptCondition_TestVehicleUpright checks, room for 50
    InlineArray vehicleBlocks; // 0x14, WorldEntityObject pointers World_CollectObjectsByTypeBits also picks from
    InlineArray fliers;        // 0x28, WorldFlier, room for 20
    uint8_t unk3C[4];
    PhotoMode photoMode; // 0x40, to 0x1D0; PhotoMode_Update steps it
    LevelScript script; // 0x1D0, what Level_CurrentScript returns; larger natively, so later offsets are the Xbox's
    uint8_t unk1ACC[4];
    GameWorld* poleWorld; // 0x1AD0, the world
    InlineArray poles;    // 0x1AD4, LevelElementPole_Run's 80-byte entries
    LevelTubes vehicleParams; // 0x1AE8
    GameWorld* pusherWorld;  // 0x1B34, the world LevelPushers_Update removes phantoms from
    InlineArray keptPushers; // 0x1B38, what LevelPushers_Update steps first
    InlineArray pushers;    // 0x1B4C, LevelPusher pointers; WorldLevel_OnWorldStep makes their splashes
    // From 0x1B60 to past 0x2418 runs the multiplayer game LevelGame_Step steps.
    GameWorld* world; // 0x1B60, the world; LevelElementIndicator_Run hands it to HudIndicators_Add
    const ChallengeGameRecord* gameRecords; // 0x1B64, the game's records
    LevelGameObject* netGame; // 0x1B68, the game's network object, or null
    AssetId gameId;           // 0x1B6C, the game's asset; while set Game_PauseReplayOrOpenMenu opens the pause menu on &world
    AssetId nextGameId;       // 0x1B70, the start compares it with the zero id
    int32_t gameState;            // 0x1B74, the game's state, 1 to 23
    int32_t gameRef;              // 0x1B78, the type 1 record's at the start
    int32_t gameEndlessResources; // 0x1B7C, its endlessResources, from state 1
    uint8_t playerControlsLocked[8]; // 0x1B80, per player value: what LevelGame_LockPlayerControls set
    uint8_t controlsLocked;          // 0x1B88, the last value it set
    uint8_t playerFlightBlocked[8];    // 0x1B89, likewise for LevelGame_SetFlightBlocked
    uint8_t flightBlocked;             // 0x1B91
    uint8_t unk1B92[2];
    void* blockLimits; // 0x1B94, the type 1 record's 0xA0 asset
    ChallengeCue challengeCues[27]; // 0x1B98, by index from the type 1 record's 0xB4 asset
    uint8_t playedCue; // 0x1D48, set once one of challengeCues's script cues played
    uint8_t unk1D49[3];
    int32_t playerCount; // 0x1D4C, offline: how many player values LevelGame_GetPlayerInfo counts
    uint32_t sessionPlayerCount; // 0x1D50, how many of the session's players take part
    int32_t playerSides[8];    // 0x1D54, per player value: -1, or online in a team game its object's side
    int32_t playersInRound[8]; // 0x1D74, per player value: 1; online, cleared for values no network player has
    uint8_t unk1D94[0x20];
    uint32_t objectParamsId;       // 0x1DB4, the type 1 record's at the start
    uint32_t secondObjectParamsId; // 0x1DB8, likewise
    AssetId gameVehicleId;         // 0x1DBC, its vehicleId
    uint32_t unk1DC0;       // 0x1DC0, ScriptCommand_FrontendE sets it from a non-zero argument
    Entity** playerEntities; // 0x1DC4, offline: each player value's entity, or null
    ObjectiveGroup* objectiveGroups; // 0x1DC8, what LevelGame_DrawObjectives walks
    uint32_t objectiveGroupCount;    // 0x1DCC, its entry count
    ObjectiveGroupLink* groupLinks;  // 0x1DD0
    uint32_t groupLinkCount;         // 0x1DD4, its entry count
    int32_t currentGroupId;          // 0x1DD8, the group started last
    int32_t defaultResult;           // 0x1DDC, the result state 14 gives players without one
    int32_t showsMedals;       // 0x1DE0, set by state 1 offline when the type 1 record's hasNoMedals is clear
    int32_t showsEndCountdown;           // 0x1DE4, offline: while set state 15 sets each player's camera->requestedMode to 14
    int32_t showsStartDisplay; // 0x1DE8, the start's unk
    int32_t isRestarting;      // 0x1DEC, cleared when the game reaches state 10; state 21 ends the game while it's set
    float medalMarks[4]; // 0x1DF0, the type 1 record's floats at 0x2C8, from state 1
    HudIndicatorSet* gameIndicators; // 0x1E00, the set LevelElementIndicator_Run adds to
    uint8_t isTeamGame; // 0x1E04, set online in a team game
    uint8_t unk1E05[3];
    int32_t groupTypesOut;     // 0x1E08, set while the 0x80 types of the start's groups are out
    int32_t hasTransitionHold; // 0x1E0C, set once states 2 and 20 have begun their transition
    int32_t holdsWorldGroups;  // 0x1E10, set once the start has lowered the world's groups
    int32_t needsGroupReset;   // 0x1E14, cleared by the start; set while the groups need resetting
    int32_t respawnsVehicles;  // 0x1E18, set by LevelGame_Abandon: LevelGame_Clear puts players' carts back
    uint8_t unk1E1C[4];
    int32_t playsResultDialog;     // 0x1E20, offline, state 22 moves on to state 16 while it's set
    int32_t clockStopped;          // 0x1E24, cleared by the start
    int32_t givesPrize;            // 0x1E28, state 21 makes the jiggy or bingo card params object while it's set
    int32_t gameCleared;           // 0x1E2C, set once state 21 has ended the game's round
    int32_t movieStarted;          // 0x1E30, set once state 17 has started the intro movie
    int32_t playsMovieAfterDialog; // 0x1E34, cleared by the teardown
    int32_t queuesEndDialog;       // 0x1E38, set, the teardown queues the type 1 record's endDialogId
    float recordingEndTime; // 0x1E3C, the world time state 15 last ended the recording at; 99999 after
    int32_t resultDialogId;         // 0x1E40, -1 from state 14
    int32_t rankMode;               // 0x1E44, the type 1 record's, from state 1
    float timeLimit;                // 0x1E48, likewise
    float gameTime;                 // 0x1E4C, likewise
    float finishTimeLeft;           // 0x1E50, cleared by state 1
    uint8_t finishCountdownRunning; // 0x1E54, likewise
    uint8_t unk1E55[3];
    float addedTime;  // 0x1E58, cleared by the start
    float leaveDelay; // 0x1E5C, the time state 20 waits before it moves on
    int32_t placedPlayers[8]; // 0x1E60, per place from the top: the player LevelGame_FinishPlayer put in it, or -1
    int32_t playersDone[8];   // 0x1E80, per player value: state 15 moves on once all of them are set
    uint8_t playersPlaced; // 0x1EA0, cleared by state 1
    uint8_t unk1EA1[0xF];
    struct
    {
        Camera camera; // 0x00, online: added to viewport 0 by LevelGame_Clear
        uint8_t unkCC[4];
        uint8_t isSet;   // 0xD0
        uint8_t isAdded; // 0xD1, set while it's added
        uint8_t unkD2[0xE];
    } stillCameras[2]; // 0x1EB0
    uint8_t playerSlotReady[4]; // 0x2070, online, per player slot: set by LevelGame_ConfirmPlayerVehicle
    int32_t roundIndex;       // 0x2074, objective kind 3's net message carries it
    int32_t lastStartedRound; // 0x2078, cleared by state 1
    uint8_t unk207C[4];
    uint64_t roundStartTime;    // 0x2080, cleared by state 1; state 18's start time in ms
    uint64_t scoreRefreshTime;  // 0x2088, likewise: when state 18 last refreshed the score rows
    uint64_t roundEndTime;      // 0x2090, likewise: when state 18 first saw the round end
    uint32_t onlinePlayerCount; // 0x2098, state 1 keeps the size of the party's netObjects->objectsByClass[1]
    int32_t fastestPlayer;      // 0x209C, cleared by state 1; state 18 keeps the fastest finisher's player value here
    uint8_t showsGameTime; // 0x20A0, objective kind 32 clears it at its start and sets it at its end; state 1 sets it
    uint8_t playedTimeRunningOutCue; // 0x20A1
    uint8_t queuedTimeRunningOutDialog; // 0x20A2, cleared by state 1
    uint8_t queuedFinishDialog; // 0x20A3, likewise
    int32_t playersReady; // 0x20A4, offline: set by LevelGame_ConfirmPlayerVehicle
    uint32_t nextState;   // 0x20A8, what state 3 hands LevelGame_SetState; online, state 2 sets it to 4
    int32_t resumeState;  // 0x20AC, cleared by the start
    uint8_t unk20B0[0x20];
    int32_t shownRankMode;      // 0x20D0, the start record's rankMode, from state 11
    int32_t shownLowerIsBetter; // 0x20D4, its lowerIsBetter
    int32_t playerSlotCount;    // 0x20D8, 8 at the start
    int32_t removedObjectCount;   // 0x20DC, the ids in removedObjectIds
    uint16_t removedObjectIds[8]; // 0x20E0, ids of entities state 7 took out for the record's removedObjectTypeNames
    ChallengePlayerScores playerScores[8]; // 0x20F0, per player value
    ChallengePlayer players[8];            // 0x23F0, per player value: what the game places
    struct
    {
        int32_t score;         // 0x00, the side's score
        int32_t finishedScore; // 0x04
        uint8_t hasNoPlayers;  // 0x08, set by state 1 on side 1 while it has no players and rankMode is 1
        uint8_t unk09[3];
        int32_t place;         // 0x0C
        int32_t targetScore;   // 0x10, the type 1 record's, times playerCount when its targetScoreRule is 1
        int32_t playerCount;   // 0x14, how many players are on the side
        int32_t finishedCount; // 0x18
        float slowestTime;     // 0x1C
        uint8_t allFinished;   // 0x20, set with hasNoPlayers
        uint8_t unk21[3];
    } sides[2]; // 0x26F0, per side in a team game
    int32_t hasRounds;  // 0x2738, cleared by state 21
    int32_t shownRound; // 0x273C, while hasRounds is set objective kind 21's start counts up here
    int32_t roundCount; // 0x2740, the start record's while hasRounds is set
    int32_t clockHolds; // 0x2744, cleared by the start
    uint8_t unk2748[8];
    HudIndicators indicators; // 0x2750
    InlineArray places;       // 0x4700, LevelPlace entries
    int32_t nextPlaceId;      // 0x4714, 1 from WorldLevel_Create
    GameWorld* eventWorld; // 0x4718, the world dialogEvents's timers run in
    InlineArray dialogEvents;    // 0x471C, LevelElementDialogEvent_Run's entries
    TownsfolkSpots townsfolkSpots; // 0x4730
    LevelFillers fillers;          // 0x4780
    int32_t boundsFound;  // 0x47D4
    uint8_t unk47D8[8];
    Vec4 boundsLow;        // 0x47E0, zero from WorldLevel_Create
    Vec4 boundsHigh;       // 0x47F0, likewise
    Vec4 fillPosition;     // 0x4800, the position WorldLevel_OnWorldStep fills fillers around
    int32_t fillRequested; // 0x4810, set to have WorldLevel_OnWorldStep do that once
    uint8_t unk4814[0xC];
    LevelDialogHint previousHint; // 0x4820, what hint replaced; WorldLevel_Create clears its dialog
    LevelDialogHint hint;         // 0x4868, while set WorldLevel_OnWorldStep tries queueing it each time hintTimer runs out
    float hintTimer;     // 0x48B0
    Profile* hintPlayer; // 0x48B4, the player the dialog and flag belong to
    uint8_t unk48B8[8];
    WarpPadPlacement warpPads[6]; // 0x48C0, the Showdown Town warp pads, by number
    uint8_t unk49E0[0x4A1C - 0x49E0];
    MultiplayerSceneStack menuStack; // 0x4A1C
    int32_t waitedDialogId;      // 0x4A68, the dialog ScriptCommand_FrontendB's 17 waits on, or -1
    uint32_t dialogAnswer;       // 0x4A6C, ScriptCommand_FrontendC tests it (0x1000 up) with g_levelFlagsOverride clear
    int32_t frontendStartedGame; // 0x4A70, set once ScriptCommand_FrontendB's 96 has started the game
    int32_t viewportSceneShown;  // 0x4A74, set while its 120 shows a full viewport scene
    int32_t isShopShown;             // 0x4A78, likewise for 147
    GameWorld* unk4A7C; // 0x4A7C, the world
    AssetId statSheetId; // 0x4A80, "stat_sheet"
    uint8_t unk4A84[4];
    void* statSheet;        // 0x4A88, 192-byte entries that start with a name; WorldLevel_OnWorldUnloaded releases it
    int32_t statSheetCount; // 0x4A8C, its entries up to and with the one named "objTag_Null"
    int32_t unk4A90;        // 0x4A90, WorldLevel_OnWorldUnloaded clears it
    TimeOfDay timeOfDay; // 0x4A94
    DialogManager* dialogQueue; // 0x4AB8, the dialog queue
    PitStopGarage* garage;      // 0x4ABC, what Session_UpdatePresence hands Garage_IncludesPlayer
    LevelDisplay* display;                // 0x4AC0
    LooseBlocks* looseBlocks;             // 0x4AC4
    CollectableQueue* queuedCollectables; // 0x4AC8
    int32_t timeOfDayIndex;          // 0x4ACC, the "timeofdaysettings" record LevelFillers_ApplyTimeOfDaySettings reads
    struct TargetBox* policeTarget; // 0x4AD0, the box of what the Showdown Town police chase
};

// Hands the level a new dialog hint for the player; false when it already has that dialog.
bool WorldLevel_SetHint(WorldLevel* level, Profile* player, const LevelDialogHint* hint); // 0x825138C0

// A link of the intrusive lists objects sit on; a list's first link has the list head as prev.
struct WorldLink
{
    WorldLink* prev;
    WorldLink* next;
};

// The inlined removal of a link from its list.
inline void UnlinkWorldLink(WorldLink* link)
{
    if (link->prev)
        link->prev->next = link->next;
    if (link->next)
        link->next->prev = link->prev;
    link->prev = nullptr;
    link->next = nullptr;
}

// The inlined insertion of a link just after a list's head.
inline void PushWorldLink(WorldLink* head, WorldLink* link)
{
    WorldLink* const first = head->next;
    head->next = link;
    link->prev = head;
    link->next = first;
    if (first)
        first->prev = link;
}

// The inlined insertion of a link at a list's end.
inline void AppendWorldLink(WorldLink* head, WorldLink* link)
{
    while (head->next)
        head = head->next;
    head->next = link;
    link->prev = head;
    link->next = nullptr;
}

// A node of the world's audioPaths list: a slider meTickPath drives from an audio path. sceneSfxCreatePath makes it.
struct WorldAudioPath : WorldLink
{
    int32_t path;             // 0x08, the path
    void* emitter;            // 0x0C, the emitter handle; null sets the global variable instead
    const char* variableName; // 0x10, the slider or variable name
};

struct RenderFrameMessage;
struct GameWorld;

// An object WorldObjects_Update steps, linked through link.
class WorldObject
{
public:
    virtual ~WorldObject() = default; // vf0, the deleting destructor
    virtual int32_t Update(float frameTime, int32_t index) = 0; // nonzero moves it to the retired list
    virtual void PrepareDraw(const RenderFrameMessage* message, int32_t slot) = 0; // before the slot's drawing
    virtual void BeginDraw(const RenderFrameMessage* message) = 0;
    virtual void Draw(const RenderFrameMessage* message, int32_t slot) = 0; // draws it for the viewport slot
    virtual void QueryWorld() = 0; // WorldObjectHolder_QueryWorld's, for the buckets kBucketQueriesWorld flags
    virtual void HandleMessage(void* message) = 0; // WorldObjectHolder_SendMessage sends messages through it

    uint8_t unk04[0xC];
    WorldLink link;        // 0x10
    float radius;          // 0x18
    float drawDistance;    // 0x1C
    Vec4 center;           // 0x20
    int32_t isShown;       // 0x30
    int32_t isShownSecond; // 0x34
    int32_t bucket;        // 0x38, the bucket it moves to from the pending list
    GameWorld* world; // 0x3C, its world
    uint32_t flags;            // 0x40, flags
    int32_t framesUntilDelete; // 0x44, frames left on the retired list before it's deleted
    uint8_t isStepped[8]; // 0x48, set per index once stepped

    static WorldObject* FromLink(WorldLink* link);
};

// The world object vtable 0x821139A8 starts: it links itself onto its world's pending list. Its memory is Mem_Alloc's.
class LinkedWorldObject : public WorldObject
{
public:
    LinkedWorldObject(GameWorld* world, int32_t bucket); // 0x82301340
    ~LinkedWorldObject() override; // 0x823013D8, the deleting form of 0x82301430
    void PrepareDraw(const RenderFrameMessage*, int32_t) override {}
    void QueryWorld() override {}
    void HandleMessage(void*) override {}

    static void* operator new(size_t size) noexcept; // Mem_Alloc, null when it fails
    static void operator delete(void* block);       // Mem_Free
};

constexpr int kWorldObjectBuckets = 35;

// The lists WorldObjects_Update walks: 35 buckets, then the pending and the retired list.
struct WorldObjects
{
    WorldLink buckets[kWorldObjectBuckets]; // 0x00
    WorldLink pending;                      // 0x118, pending
    WorldLink retired;                      // 0x120, retired
};

// An object a 0x540 entry owns; WorldPath_Destroy calls Destroy with 0 before freeing it.
class WorldPathPart
{
public:
    virtual void Destroy(int32_t flags) = 0;
};

// An entry of the list at 0x540 in a world; objective kind 1 takes the first with its group and mask.
struct WorldPath
{
    WorldPath* previous;   // 0x00, the previous, null for the first (the world's 0x53C on the Xbox)
    WorldPath* next;       // 0x04, the next
    GameWorld* world;      // 0x08, its world
    InlineArray segments;  // 0x0C, its WorldPathSegment segments, each destroyed and freed with it
    InlineArray points;    // 0x20, its WorldPathPoint points, likewise
    InlineArray followers; // 0x34, blocks freed with it; actorMind_SetPath keeps entities' blocks here
    float length;          // 0x48, the length of all its segments
    int32_t followerCount; // 0x4C, how many entities actorMind_SetPath put on it
    int32_t isLoop;        // 0x50, set when the last point leads back to the first
    int32_t lapCount;   // 0x54, objective kind 1 sets it from its record's 0x6C
    uint32_t groupMask; // 0x58, the mask bits it's in, 0 for none
    int32_t group;      // 0x5C, the group
};

// 0x544 in a world: assets it holds for a number of frames, and the objects it steps.
struct WorldObjectHolder
{
    GameWorld* world; // 0x00, the world, whose bufferIndex WorldObjects_Update is given
    WorldObjects* objects;  // 0x04, what WorldObjects_Update steps
    InlineArray assetHolds; // 0x08, {asset, frames left} entries; each is released when its count runs out
    // 0x1C: the "effect_sfx" asset's cues by index start here.
    uint32_t boltCue;            // 0x1C, the cue FxElectricBolt's bolts play
    uint32_t prizeCue;           // 0x20, the cue a Jinjo Bingo line's prize plays
    uint32_t rewardCue;              // 0x24
    int32_t hidesAmbientEffects; // 0x28, a cutscene event sets it while it runs
    void* iceOverlay;            // 0x2C, the "iceoverlay" asset
    void* iceNormalMap;          // 0x30, "icenormalmap"
    void* rustOverlay;           // 0x34, "rustoverlay"
    void* rustNormalMap;         // 0x38, "rustnormalmap"
    void* empBolt;               // 0x3C, "empbolt"
    ModelInstance* digitModels[10]; // 0x40, WorldObjectHolder_CreateDigitModels makes them from ten ids
    AssetId sharedEnvMapFaceIds[6];               // 0x68, script command 128's ids, handed to Render_DrawSharedEnvMapFaces
};
struct WorldAssetHold
{
    void* asset;
    int32_t framesLeft;
};

// 0x680 in a world: two sets of five values, the second used while usesOverride is set.
struct WorldDepthOfField
{
    float ranges[5];         // 0x00
    float overrideRanges[5]; // 0x14
    float fadeEnd;           // 0x28
    float fadeStart;         // 0x2C
    int32_t usesOverride;    // 0x30
    int32_t keepsValues;     // 0x34, World_Create only sets the defaults while it's clear
};

// What Game_RenderFrame hands each object on a world's 0x50C list.
struct RenderFrameMessage
{
    DrawContext* drawContext; // 0x00
    int32_t drawMode;         // 0x04, 4
    uint32_t boneSlot;        // 0x08, the world's frameIndex
    uint32_t viewport;        // 0x0C
    Vec4 color;               // 0x10, (1, 1, 1, 1)
    int32_t skipsAttachments; // 0x20
    float tintPulse;
    int32_t drawFlags; // 0x28
};

// What the scene passes hand each object on a world's 0x50C list through RenderScenePass.
struct ScenePassMessage
{
    int32_t unk00;     // 0
    uint32_t viewport; // 0x04, the viewport
    const RenderFrameMessage* unk08; // 0x08
};

// An object on a world's 0x50C list, linked through sceneLink; World_InsertArrivingSceneObjects also puts it on the 0x520 list
// through updateLink.
class SceneListObject
{
public:
    using Link = WorldLink;

    virtual void GetSize() = 0;
    virtual void Init() = 0;
    virtual void Destroy() = 0;
    virtual void HandleMessage(void* message) = 0; // what WorldMessages_Post hands each object
    virtual void CreateNetObject() = 0;
    virtual void Step(GameWorld* world, float frameTime) = 0; // UpdateSceneObjects' for the 0x520 list
    virtual void LateStep(GameWorld* world) = 0; // called by World_Update in state 1
    virtual void RenderFrame(const RenderFrameMessage* message) = 0; // pass 0, with the viewport's message
    virtual void RenderOncePerFrame(const RenderFrameMessage* message) = 0; // called each frame by Game_RenderFrame
    virtual void RenderScenePass(const ScenePassMessage* message) = 0; // the scene passes, after the particles

    int32_t type;  // 0x04 to 0x2F are Object's fields; its class table stands for the vtable
    int32_t unk08;
    uint32_t unk0C;
    uint32_t typeBits; // 0x10, flags; 0x1000 has the group reset end it
    uint32_t unk14;
    uint8_t unk18[4];
    int32_t unk1C;
    MultiplayerObject* unk20;
    int32_t unk24;
    int32_t unk28;
    uint32_t unk2C;
    GameWorld* world; // 0x30, its world
    float age;             // 0x34, how long it has been updated for
    Link sceneLink;        // 0x38
    WorldLink updateLink;  // 0x40
    WorldLink remoteLink;  // 0x48, on the world's 0x518 list while it isn't local
    WorldLink destroyLink; // 0x50, on the world's 0x528 list once it's to be destroyed

    static SceneListObject* FromLink(Link* link);
    static SceneListObject* FromUpdateLink(WorldLink* link);
};

// The same object as its class's own steps take it, type 3: 0x70 bytes on the Xbox.
struct SceneControlObj : Object
{
    GameWorld* world;    // 0x30
    float age;           // 0x34
    WorldLink sceneLink; // 0x38
    WorldLink unk40;
    WorldLink remoteLink;  // 0x48
    WorldLink destroyLink; // 0x50
    uint32_t wantsPauseBlocked;        // 0x58, its params' blocksPause
    uint32_t unk5C;        // 0x5C, their unk9C
    uint32_t unk60;        // 0x60, and unkA0
    uint8_t unk64[0xC];

    static SceneControlObj* FromDestroyLink(WorldLink* link);
};
static_assert(offsetof(SceneControlObj, world) == offsetof(SceneListObject, world));
static_assert(offsetof(SceneControlObj, sceneLink) == offsetof(SceneListObject, sceneLink));
static_assert(offsetof(SceneControlObj, destroyLink) == offsetof(SceneListObject, destroyLink));

// 48 bytes: a model SkyModels_Update updates and three angles it can spin.
struct SkyModel
{
    ModelInstance* model;   // 0x00
    float scale;            // 0x04, recorded in keyframes with spinRates to marksStencil
    float angles[3];        // 0x08, the angles
    float spinRates[3];     // 0x14, their rates
    int32_t isSpinning;     // 0x20, the angles only spin while set
    uint32_t staysAtOrigin; // 0x24
    uint32_t unk28;         // 0x28
    int32_t marksStencil;   // 0x2C, FxFog::skyMarksStencil is set while any entry's is
};
// 36 bytes per viewport at the start of a world's 0x1080 entry.
struct ScatterPatchView
{
    int32_t levelCounts[8]; // 0x00, the items at each level
    int32_t isFar;          // 0x20, set while all the items are at the last level, which isn't drawn
};
// 112 bytes on the Xbox: one item of a world's 0x1080 entry.
struct ScatterItem
{
    Matrix44 transform; // 0x00, its matrix; row 3 is its point
    Vec4 lowCorner;     // 0x40, its box's low corner
    Vec4 highCorner;    // 0x50, and high corner
    int32_t levels[2];  // 0x60, per viewport: its level
    uint32_t flags;     // 0x68, bit 31 while in the frustum; with bit 30, bits 22 to 29 are the lowest level it takes
    uint8_t unk6C[4];
};
// 256 bytes on the Xbox, in a world's 0x1080 array: a box with a DXT5 texture laid over its x-z extent, and items
// drawn with one model at levels by distance.
struct ScatterPatch
{
    ScatterPatchView views[2]; // 0x00, per viewport
    uint8_t unk48[8];
    Vec4 lowCorner;  // 0x50, the box's low corner
    Vec4 highCorner; // 0x60, and high corner
    Vec4 center;     // 0x70, the point distances are measured from
    float radius;    // 0x80, taken off them
    struct Entity* entity; // 0x84, the entity it belongs to
    struct ModelInstance* model; // 0x88, the model each item draws
    void* coverageAsset;         // 0x8C, an asset; sampler 16's mag filter goes to 0 while clear
    D3DTexture* coverageTexture; // 0x90, sampler 16's texture
    void* heightAsset;           // 0x94, an asset
    D3DTexture* heightTexture;   // 0x98, sampler 17's
    const uint8_t* coverageBlocks; // 0x9C, coverageTexture's blocks
    float waveAmplitude;       // 0xA0, the draw context's swayAmount
    float animationSpeed;       // 0xA4, its animationSpeed
    float waveFrequency;       // 0xA8, its waveScale
    int32_t itemCount; // 0xAC, the item count
    float levelDistances[8]; // 0xB0, the distance each level starts at
    int32_t levelCount;      // 0xD0, the level count
    uint8_t unkD4[0xC];
    float uvOffset[2];       // 0xE0, the texture coordinates at x and z of 0
    float uvScale[2];        // 0xE8, and their change per unit of x and z
    float heightScale;       // 0xF0, vertex constant 118's x
    uint32_t isFirstOfPatch; // 0xF4, 1 for the first made from its BackgroundPatch
    float itemSpacing;       // 0xF8, how far apart the items are
    ScatterItem* items; // 0xFC, the items
};
// 0xAF0 in a world.
struct SkyModels
{
    GameWorld* world;   // 0x00
    SkyModel models[4]; // 0x04; Game_RenderFrame checks the first's model to choose 48 or 63
};

struct WorldRenderer; // the world renderer, in game/render_frame.h

struct ModelInstance;

// A draw-list entry, 96 bytes on the Xbox.
struct WorldDrawEntry
{
    ModelInstance* model; // 0x00, the model drawn
    Matrix44* frames;     // 0x04, its frames
    Matrix44* matrix;     // 0x08, the matrix placing it
    int32_t frameCount;   // 0x0C, the frame count
    Vec4 center;          // 0x10, its bounding sphere's centre
    float radius;         // 0x20, and radius
    uint8_t unk24[0xC];
    float color[4]; // 0x30, 1.0 each when made; the last is its opacity
    float tint[3];  // 0x40, the graph's tint, set when flag 0x1000 is
    float tintAlpha;    // 0x4C, a vehicle block's unpackedColour[3]
    int32_t boxIndex;  // 0x50, the model box it draws, or -1
    uint32_t flags[2]; // 0x54, per viewport: flags
    uint8_t unk5C[4];
};

// 0xBA8 in a world: two draw lists, alternating with its bufferIndex.
struct WorldDrawList
{
    WorldDrawEntry entries[0x2000]; // 0x00, the entries
    Matrix44 matrices[0x2000];      // 0xC0000, the matrices they point at
    int32_t entryCount;             // 0x140000, the entry count
    int32_t matrixCount;            // 0x140004, the matrix count
};

// A new entry, cleared, with one matrix of its own: frames and matrix both point at it.
WorldDrawEntry* WorldDrawList_AddEntry(WorldDrawList* list); // 0x8221A110

// A link in the world's entity tree; it sits at 0x40 in each entity.
struct EntityNode
{
    EntityNode* parent;      // 0x00, the parent
    EntityNode* nextSibling; // 0x04, the next sibling
    EntityNode* firstChild;  // 0x08, the first child
};

// A sound a particle emitter holds: its handle, then its workspace and source once known (-1 until then).
struct AudioEmitterHandle
{
    void* emitter;      // 0x00
    uint32_t workspace; // 0x04
    int32_t source;     // 0x08
};

// One of an avatar object's nine sounds at 0x9C4, 20 bytes on the Xbox.
struct ModelNode;
struct EntitySound
{
    AudioEmitterHandle handle; // 0x00
    uint8_t unk0C;             // 0x0C, from kSoundPoints, unk0D too
    uint8_t unk0D;             // 0x0D
    uint16_t bone;             // 0x0E, its bone's skeleton slot, or 0xFFFF
    const ModelNode* node; // 0x10, the model node the sound follows, or null; avatar_PlaySlotSound sets it
};

// WorldEntityObject, what a world's 0x7FC list holds, is in game/entity.h on top of Entity.
// 0x7C8 in a world, 12 bytes on the Xbox.
// The block a world's setup.background points at, which ScriptCommand_World and replay event 60 fill.
struct WorldBackground
{
    struct GameWorld* world; // 0x00, the world; copied to the background object's params
    uint32_t modelId;           // 0x04, the model
    uint32_t animationId;       // 0x08
    uint32_t animationEventsId; // 0x0C
    AssetId paramsId;           // 0x10, background_params until set
    float boundsAndTint[5];             // 0x14
};

// What a world's 0x7D0 points at: object assets script commands 2 and 76 queue until the world loads.
struct QueuedObjectParams
{
    AssetId paramsIds[16]; // 0x00
    int32_t paramsCount;   // 0x40, how many
};

// 12 bytes on the Xbox.
struct WorldSetup
{
    int32_t hasLoaded; // 0x00, set to 1 when the world reaches state 2
    WorldBackground* background; // 0x04
    QueuedObjectParams* queuedObjects; // 0x08
};

// At a world's 0x550: a box WorldBounds_Set sets with its eight corners.
struct WorldBounds
{
    GameWorld* world; // 0x00, the world, World_Create sets it
    uint8_t unk04[0xC];
    uint8_t isSet;         // 0x10, set by WorldBounds_Set
    uint8_t hasGridBounds; // 0x11, replay event 38 sets it
    uint8_t unk12[0xE];
    Vec4 lowCorner;  // 0x20, the low corner less 5; a keyframe records it with highCorner and the world's own two
    Vec4 highCorner; // 0x30, the high corner plus 5
    Vec4 corners[8]; // 0x40, the corners: x, then y, then z low or high
};

// A node of a WorldGrid cell's list: two g_streamedTexturePool block indices of streamed textures.
struct WorldGridNode
{
    WorldGridNode* next; // 0x00, the next
    uint16_t blocks[2];  // 0x04, a second of 0xFFFF ends the list
};

// The world grid at 0x10 in a world's 0x10B0 block: per cell, the streamed textures used there.
struct WorldGrid
{
    float lowCorner[3]; // 0x00, the low corner
    uint8_t unk0C[4];
    float highCorner[3]; // 0x10, the high corner
    uint8_t unk1C[4];
    float cellSize[3]; // 0x20, a cell's size
    uint8_t unk2C[4];
    int32_t cellCounts[3]; // 0x30, the cells along x, y and z
    WorldGridNode** cells; // 0x3C, the cells, x fastest; null while there's no grid
    uint8_t unk40[4];
    int32_t wantedCellSizeX; // 0x44, replay event 60 sets 20
    int32_t wantedCellSizeY; // 0x48, and 4000
    int32_t wantedCellSizeZ; // 0x4C, and 20
    std::vector<void*> nodeBlocks; // 0x50, the node blocks, from Mem_Alloc; 0x18 bytes on the Xbox
    int32_t usedNodes;  // 0x68
    RecursiveLock lock; // 0x6C
};

// 0x109C in a world: the shaders FxGhostBlocks_Init loads ("fxGhostBlocksVertexShader" and "PixelShader").
struct GhostBlocksEffect
{
    struct D3DVertexShader* vertexShader; // 0x00
    struct D3DPixelShader* pixelShader;   // 0x04
    int32_t isRequested; // 0x08, while set pass 1 draws over the screen once and clears it
};

// A world's motion blur, 0xCB0; pass 1 makes its shaders and texture with FxMotionBlur_Init the first time it's needed.
struct FxMotionBlur
{
    Vec4 lastCameraPositions[2];          // 0x00, per viewport, its camera's position as last resolved
    struct D3DVertexShader* vertexShader; // 0x20, fxMotionBlurVertexShader
    struct D3DPixelShader* pixelShader;   // 0x24, fxMotionBlurPixelShader
    struct D3DTexture* lastFrame;         // 0x28, screen size: the last frame
    uint8_t hasLastFrame[2];              // 0x2C, per viewport, set once lastFrame holds its frame
    uint8_t unk2E[2];
    int32_t blurredFrames[2];              // 0x30, per viewport, the frames blurred since its camera last stopped
};

// The chameleon effect's part of a world, 0xE7C, set up by ChameleonEffect_Init.
struct ChameleonEffect
{
    struct D3DVertexShader* vertexShader;           // 0x00, fxChameleonVertexShader
    struct D3DPixelShader* pixelShader;             // 0x04, fxChameleonPixelShader
    const struct TextureAsset* perturbationTexture; // 0x08, fxChameleonPerturbationTexture
    int32_t isRequested[2]; // 0x0C, per viewport; replay event 118 sets both, and pass 2 draws the effect once then
    int32_t isDrawn[2];     // 0x14, per viewport, set once drawn; pass 2 clears both
    float addedBrightness;            // 0x1C
    float strength;         // 0x20
};

// The wind's part of a world, 0xFF0, set up by WorldWind_Init: the sprite sets of script command 122, moved on
// the GPU by memory export.
struct WorldWind
{
    Vec4 lowCorner;                                // 0x00, the low corner script command 121 sets, w 1
    Vec4 inverseSize;                              // 0x10, one over the size from it to the high corner
    struct D3DVertexShader* memExportVertexShader; // 0x20, fxWindMemExportVertexShader
    struct D3DPixelShader* memExportPixelShader;   // 0x24, fxWindMemExportDummyPixelShader
    struct D3DVertexShader* renderVertexShader;    // 0x28, fxWindRenderVertexShader
    struct D3DPixelShader* renderPixelShader;      // 0x2C, fxWindRenderPixelShader
    struct D3DTexture* windTexture;                // 0x30, the texture command 121 makes from its asset
    struct TextureAsset* noiseTexture;             // 0x34, noise1D
    float strength;                                // 0x38, 1 at first; never under 1 once stepped
    float strengthRate;                            // 0x3C, what strength grows by each second
    float gustLow;                                 // 0x40, a gust's low end, added to strengthRate; command 121 sets it
    float gustHigh;                                // 0x44, its high end
    float gustChance;                              // 0x48, the chance of a gust each frame
    float lastTime;                                // 0x4C, the world time it was last stepped at
    struct WorldWindSpriteSet* spriteSets;           // 0x50, script command 122's sprite sets, newest first
};

// The rain's part of a world, 0xE40, set up by WorldRain_Init and drawn by World_DrawRain.
struct WorldRain
{
    Vec4 direction;                                // 0x00, straight down, tipped up to 0.3 about a random level axis
    struct D3DVertexShader* streakVertexShader;    // 0x10, fxRainBillboardVertexShader, bound to 24-byte vertices
    struct D3DPixelShader* streakPixelShader;      // 0x14, fxRainBillboardPixelShader
    struct D3DVertexShader* compositeVertexShader; // 0x18, fxRainCompositeBillboardVertexShader, for 32-byte vertices
    struct D3DPixelShader* compositePixelShader;   // 0x1C, fxRainCompositeBillboardPixelShader
    struct TextureAsset* texture;                  // 0x20, fxRainBillboardTexture
    float unk24;                                   // 0x24
    float amount;                                  // 0x28, the rain is drawn only while it is above 0
    uint32_t unk2C;                                // 0x2C
};

// The block WorldTextureStreaming_Update works on, at a world's 0x10B0.
struct WorldTextureStreaming
{
    int32_t texturesReleased; // 0x00, set when World_OnLeaving released the bundles' or the avatar's streamed textures
    uint8_t unk04[0xC];
    WorldGrid grid; // 0x10
    uint8_t unk8C[4];
};

// A zone of a world's 0x1140 block: a cylinder whose reverb the listener takes while inside it.
struct ReverbZone
{
    int32_t isDisabled;     // 0x00, only zones with it clear are tested
    uint8_t unk04[4];
    uint32_t reverb;       // 0x08, the reverb
    float basePosition[3]; // 0x0C, the base's centre
    float axis[3];         // 0x18, the axis
    float radius;          // 0x24, the radius
    float height;          // 0x28, the height
};

// What a zone moves with: a model's bone and the frames it is placed by.
struct ReverbZoneFollow
{
    ModelInstance* model;       // 0x00
    const Matrix44* firstFrame; // 0x04, the first frame
    const Matrix44* lastFrame;  // 0x08, the last
};

// An entry of the 0x1140 block's zones, 8 bytes on the Xbox.
struct ReverbZoneEntry
{
    ReverbZone* zone;         // 0x00
    ReverbZoneFollow* follow; // 0x04, or null for a zone that stays put
};

// At 0x1140 in a world: the reverb zones and the reverb they pick for the listener.
struct WorldReverb
{
    struct GameWorld* world; // 0x00, the world
    uint32_t zoneReverb;    // 0x04, the listener reverb outside split screen, from the zone it is in
    uint32_t defaultReverb; // 0x08, the listener reverb in split screen, and outside every zone
    InlineArray zones;      // 0x0C, ReverbZoneEntry items
};

WorldGridNode** World_GridGetCellAtPos(WorldGrid* grid, const Vec4* position); // 0x82244258
void WorldTextureStreaming_Update(WorldTextureStreaming* block);            // 0x821E9998

// An entry of CutscenePlayer's cutscene list, 16 bytes on the Xbox; CutscenePlayer_Play puts new ones first.
struct QueuedCutscene
{
    Cutscene* cutscene;    // 0x00
    int32_t blendsCameraKeys;         // 0x04, what CutscenePlayer_Play was given with it
    int32_t canSkip;         // 0x08
    uint32_t endsWhenDone; // 0x0C
};

// What CutscenePlayer's cameraPath points to: a looping path its camera follows.
struct CutsceneCameraPath
{
    uint8_t unk00[4];
    float length;  // 0x04, its length
    uint32_t path; // 0x08, the path, as a 32-bit address
};

// A cut camera's keyframe; offsets in comments are the Xbox's.
struct CutCamKey
{
    Vec4 position;   // 0x00, the position
    float angles[3]; // 0x10, the angles
    float unk1C;
    Vec4 velocity;               // 0x20, the velocity toward the next key
    Vec4 acceleration;           // 0x30, the acceleration
    float turnSpeed;             // 0x40, the turn speed
    float fovSpeed;              // 0x44, the fov rate
    float depthOfFieldChange[4]; // 0x48, the change of each of depthOfField
    float moveTime;              // 0x58, the time since the move started
    float distanceMoved;         // 0x5C, the distance moved
    float halfDistance;          // 0x60, half the distance to the next key
    uint8_t unk64[0xC];
    int32_t state;            // 0x70, its state: 0 holding, 1 moving, 2 done
    int32_t stateChanged;     // 0x74, set for the update the state changed
    float fov;                // 0x78, the fov
    float holdTime;           // 0x7C, the hold time left
    float moveDuration;       // 0x80, how long the move takes
    int32_t usesDepthOfField; // 0x84, set when depthOfField is used
    float depthOfField[4];    // 0x88, the camera's first four
    int32_t moveKind;         // 0x98, how it moves: 0 cuts, 1 steadily, 2 speeding up then slowing
};

// A queued cut camera; only the fields known, the Xbox's elements are its queue's elementSize apart.
struct CutCam
{
    Array* keys;      // 0x00, its CutCamKey keys; freed when it's popped
    int32_t keyIndex; // 0x04, the key playing: -1 before it starts, -2 once it's done
    uint8_t unk08[8];
    Camera camera;     // 0x10
    void* owner;       // 0xE0, its queue's owner
    float unkE4;       // 0xE4
    uint32_t viewport; // 0xE8, the viewport
    void (*onStart)(CutCam* cutCam, void* data); // 0xEC, called with startData in place of CutCam_Start
    void* startData;    // 0xF0
    void (*onDone)(CutCam* cutCam, void* data); // 0xF4, called with doneData once it's done
    void* doneData;    // 0xF8, its data
};

struct CutCamQueue;
void CutCam_Init(CutCamQueue* queue, CutCam* cutCam, const void* keys, int32_t count); // 0x822D1468
void CutCam_Start(CutCam* cutCam);                            // 0x822D15F0
bool CutCam_Update(CutCam* cutCam, float frameTime);          // 0x822D1708, whether a key played
int32_t CutCam_AdvanceKeyframe(CutCam* cutCam, float frameTime); // 0x822D17F0, the key's new state
int32_t CutCam_MoveTowardNextKey(CutCamKey* key, CutCam* cutCam, float frameTime); // 0x822D19C0

// What a world's cutCams points to: its cut cameras, played from the front.
struct CutCamQueue : RingQueueHolder
{
    int32_t isHeld; // 0x08, WorldLevel_OnStateStep leaves the front alone while it's set
};

void CutCamQueue_PopFront(CutCamQueue* queue); // 0x822D1EB8, takes the front's camera out
void CutCamQueue_Clear(CutCamQueue* queue);    // 0x822D1E28, pops every camera

// The world's cutscene player (cutscenePlayer); the CutscenePlayer_ functions take it.
using CutsceneSpawnCallback = Entity* (*)(Cutscene* cutscene, GameWorld* world, int32_t index, Vec4* position,
                                          Vec4* rotation, uint32_t* unk, uint32_t* unk2, uint32_t* unk3,
                                          uint32_t* unk4, const Vec4* unk5, int32_t unk6, float unk7, int32_t* out);
struct CutscenePlayer
{
    GameWorld* world; // 0x00, its world
    int32_t state;    // 0x04, 1 while playing, 2 once the current one is stopped, 0 once all are
    uint8_t unk08[8];
    InlineArray cutscenes; // 0x10, QueuedCutscene each
    uint8_t unk24[0xC];
    Camera camera;       // 0x30, the camera it adds while playing
    int32_t cameraAdded; // 0x100, set while camera is added
    uint8_t unk104[0xC];
    float unk110;   // 0x110
    float time;     // 0x114, the time played
    float lastTime; // 0x118, the time before the last update
    Cutscene* current; // 0x11C, the cutscene playing; a camera anim event's dialog holds it
    float pathTime;   // 0x120, the time along cameraPath
    CutsceneCameraPath* cameraPath; // 0x124
    int32_t isCounted; // 0x128, set while it's counted in g_pauseBlockCount
    uint32_t heldGroups; // 0x12C, groups of the world's 0x60 block it raised
    CutsceneSpawnCallback onActorSpawned; // 0x130, called for each actor Cutscene_Begin spawns
};

// What an entry's scripts holds, 8 bytes on the Xbox: the script's next command, then the script or null.
struct ScriptStackItem
{
    void* nextCommand; // 0x00
    void* script;      // 0x04
};

// One entry of the world's 0xB68 block: two arrays, of 8 and 28 byte elements on the Xbox, and a value.
struct ScriptStack
{
    Array* scripts;       // 0x00
    Array* conditions;    // 0x04
    int32_t popsWhenDone; // 0x08
};

// 0xB68 in a world, 60 bytes on the Xbox; stackIndex picks the entry in use.
struct WorldScripts
{
    ScriptStack stacks[4];   // 0x00
    int32_t stackIndex;      // 0x30
    int32_t waitsOnCutscene; // 0x34, set while script command 16 or 19 waits on its cutscene
    uint8_t unk38[4];
};

// An entry of a world's 0x810 lists, 12 bytes on the Xbox.
struct ShownEntityEntry
{
    Entity* entity; // 0x00
    float unk04;    // 0x04, -1 when it's added
    uint8_t unk08;  // 0x08
    uint8_t unk09[3];
};

struct WorldObjectEntry // 8 bytes on the Xbox
{
    WorldEntityObject* object; // 0x00
    int32_t type;              // 0x04, the object type World_SendToObjectsOfType matches
};

// 0x8F4 in a world.
// A quad ScreenTextureQuad_Queue queued; 32 bytes on the Xbox.
struct ScreenQuad
{
    const struct TextureRecord* texture; // 0x00, the texture
    float position[2]; // 0x04, the position ScreenQuad_Draw moves the quad to
    float scale[2];    // 0x0C, the scale on the texture's half size; not queued while both are 0
    float angle; // 0x14, the angle about y; queued at 0
    uint32_t color; // 0x18, the RGBA colour
    uint8_t frame; // 0x1C, the frame TextureRecord_BindFrame binds; queued clear
    uint8_t unk1D[3];
};

struct QueuedQuads
{
    ScreenQuad quads[64]; // 0x00
    int32_t quadCount;    // 0x800, the count; cleared each frame by Worlds_EndFrame
};

// 0xA44 in a world: one per pad, 8 bytes on the Xbox.
struct WorldPlayer
{
    struct Entity* entity; // 0x00
    float groundSpeed;     // 0x04, the entity's ground speed, capped at 6 and eased towards
};

// An object in a world's 0x89C list; ViewportLayoutStack_SetLayout hands it a message through HandleMessage.
class WorldActorObject
{
public:
    virtual void GetSize() = 0;
    virtual void Init() = 0;
    virtual void Destroy() = 0;
    virtual void HandleMessage(void* message) = 0;
    virtual void CreateNetObject() = 0;
    virtual void Step(GameWorld* world) = 0; // WorldLevel_OnWorldStep steps the avatar and the entity tree with it
    virtual void StepAfterPhysics(GameWorld* world) = 0; // World_LateStepEntities and 82394418 call it each update
};

// An entry of a world's 0x89C list, 12 bytes on the Xbox.
struct WorldActorEntry
{
    WorldActorObject* actor; // 0x00, also read as an Entity by the script conditions
    int32_t type;            // 0x04, the id script conditions match
    int32_t kind;            // 0x08, World_CountLivingActors counts the entries where it is 1
};

struct Entity;

// An entry of a world's 0x8B0 list, 12 bytes on the Xbox.
struct WorldPlayerActor
{
    Entity* actor; // 0x00
    int32_t type;  // 0x04, the object type script command 7 matches
    int32_t kind;  // 0x08, command 7 only changes the entity when it's 1
};

// Message types, named by the type table's own strings (0x821051F8).
constexpr int32_t kObjMsgGeneralActivate = 1;              // objMsgId_General_Activate
constexpr int32_t kObjMsgGeneralDeactivate = 2;            // objMsgId_General_Deactivate
constexpr int32_t kObjMsgGeneralGetScene = 6;              // objMsgId_General_GetScene
constexpr int32_t kObjMsgAvatarAnimationEvent = 10;        // objMsgId_Avatar_AnimationEvent
constexpr int32_t kObjMsgAvatarAnimationEventKillAnim = 11; // objMsgId_Avatar_AnimationEvent_KillAnim
constexpr int32_t kObjMsgAvatarCutSceneBegin = 13;         // objMsgId_Avatar_CutScene_Begin
constexpr int32_t kObjMsgAvatarExplode = 21;               // objMsgId_Avatar_Explode
constexpr int32_t kObjMsgAvatarEscapedBackground = 22;     // objMsgId_Avatar_EscapedBackground
constexpr int32_t kObjMsgAvatarFlip = 24;                  // objMsgId_Avatar_Flip
constexpr int32_t kObjMsgAvatarDeleteShapeReferences = 29; // objMsgId_Avatar_DeleteShapeReferences
constexpr int32_t kObjMsgAvatarFindCollisionId = 30;       // objMsgId_Avatar_FindCollisionId
constexpr int32_t kObjMsgAvatarContactAdded = 31;          // objMsgId_Avatar_ContactAdded
constexpr int32_t kObjMsgAvatarPlayingChildImpactSound = 33; // objMsgId_Avatar_PlayingChildImpactSound
constexpr int32_t kObjMsgAvatarPlayObjectImpact = 35;      // objMsgId_Avatar_PlayObjectImpact
constexpr int32_t kObjMsgAvatarPlayObjectSliding = 36;     // objMsgId_Avatar_PlayObjectSliding
constexpr int32_t kObjMsgAvatarPlayObjectToppling = 37;    // objMsgId_Avatar_PlayObjectToppling
constexpr int32_t kObjMsgAvatarGetDrawIndicator = 43;      // objMsgId_Avatar_GetDrawIndicator
constexpr int32_t kObjMsgAvatarInEnclosedAccessPoint = 44; // objMsgId_Avatar_InEnclosedAccessPoint
constexpr int32_t kObjMsgAvatarLeftEnclosedArea = 45;      // objMsgId_Avatar_LeftEnclosedArea
constexpr int32_t kObjMsgAvatarMoveToPosition = 46;      // objMsgId_Avatar_MoveToPosition
constexpr int32_t kObjMsgAvatarPlayCustomAnim = 47;        // objMsgId_Avatar_PlayCustomAnim
constexpr int32_t kObjMsgAvatarActivateChild = 48;         // objMsgId_Avatar_ActivateChild
constexpr int32_t kObjMsgAvatarRegister = 53;              // objMsgId_Avatar_Register
constexpr int32_t kObjMsgAvatarSceneInsert = 56;           // objMsgId_Avatar_SceneInsert
constexpr int32_t kObjMsgAvatarSceneInsertHavok = 57;      // objMsgId_Avatar_SceneInsertHavok
constexpr int32_t kObjMsgAvatarSerialise = 58;             // objMsgId_Avatar_Serialise
constexpr int32_t kObjMsgAvatarSetGlow = 60;               // objMsgId_Avatar_SetGlow
constexpr int32_t kObjMsgAvatarSetIndicatorActiveStatus = 61; // objMsgId_Avatar_SetIndicatorActiveStatus
constexpr int32_t kObjMsgAvatarHitByLiquid = 64;           // objMsgId_Avatar_HitByLiquid
constexpr int32_t kObjMsgAvatarResetBreakable = 68;        // objMsgId_Avatar_ResetBreakable
constexpr int32_t kObjMsgAvatarMultiPlayerGetControllingPlayerID = 69; // objMsgId_Avatar_MultiPlayer_GetControllingPlayerID
constexpr int32_t kObjMsgAvatarMultiPlayerForceWarped = 70; // objMsgId_Avatar_MultiPlayer_ForceWarped
constexpr int32_t kObjMsgActorActionBegin = 71;            // objMsgId_Actor_ActionBegin
constexpr int32_t kObjMsgActorActionEnd = 72;              // objMsgId_Actor_ActionEnd
constexpr int32_t kObjMsgActorCourseRemoved = 79;            // objMsgId_Actor_CourseRemoved
constexpr int32_t kObjMsgActorEndDroneAction = 80;           // objMsgId_Actor_EndDroneAction
constexpr int32_t kObjMsgActorFlippedObject = 83;            // objMsgId_Actor_FlippedObject
constexpr int32_t kObjMsgActorGoalFlagSet = 84;              // objMsgId_Actor_GoalFlagSet
constexpr int32_t kObjMsgActorNoLongerInvulnerable = 94;     // objMsgId_Actor_NoLongerInvulnerable
constexpr int32_t kObjMsgActorPushOut = 97;                  // objMsgId_Actor_PushOut
constexpr int32_t kObjMsgActorReset = 99;                    // objMsgId_Actor_Reset
constexpr int32_t kObjMsgActorWithinExclusionRegion = 106;   // objMsgId_Actor_WithinExclusionRegion
constexpr int32_t kObjMsgActorMindTargetLost = 109;          // objMsgId_ActorMind_TargetLost
constexpr int32_t kObjMsgSceneActorHit = 113;                // objMsgId_Scene_ActorHit
constexpr int32_t kObjMsgSceneActorHitInvulnerable = 114;    // objMsgId_Scene_ActorHitInvulnerable
constexpr int32_t kObjMsgActorPlayCustomStateAnimation = 95; // objMsgId_Actor_PlayCustomStateAnimation
constexpr int32_t kObjMsgActorScriptedActionBegin = 100;     // objMsgId_Actor_ScriptedActionBegin
constexpr int32_t kObjMsgActorSetDroneAction = 101;          // objMsgId_Actor_SetDroneAction
constexpr int32_t kObjMsgActorSetNoAttackTimer = 102;        // objMsgId_Actor_SetNoAttackTimer
constexpr int32_t kObjMsgActorStateCreateNetSyncData = 104;       // objMsgId_Actor_State_CreateNetSyncData
constexpr int32_t kObjMsgActorTranslateInputsToCamRelative = 105; // objMsgId_Actor_TranslateInputsToCamRelative
constexpr int32_t kObjMsgActorStrategySetStrategyId = 110;   // objMsgId_ActorStrategy_SetStrategyId
constexpr int32_t kObjMsgLivePlayerLeft = 111;               // objMsgId_Live_PlayerLeft
constexpr int32_t kObjMsgSceneAvatarInserted = 118;        // objMsgId_Scene_AvatarInserted
constexpr int32_t kObjMsgSceneAvatarRemoved = 120;         // objMsgId_Scene_AvatarRemoved
constexpr int32_t kObjMsgSceneBegin = 121;                 // objMsgId_Scene_Begin
constexpr int32_t kObjMsgSceneControllerRemoved = 122;     // objMsgId_Scene_ControllerRemoved
constexpr int32_t kObjMsgSceneCutsceneAlloc = 123;         // objMsgId_Scene_CutsceneAlloc
constexpr int32_t kObjMsgSceneCutsceneFree = 124;          // objMsgId_Scene_CutsceneFree
constexpr int32_t kObjMsgSceneCutsceneSetCycle = 125;      // objMsgId_Scene_CutsceneSetCycle
constexpr int32_t kObjMsgSceneDisplayModeChanged = 126;    // objMsgId_Scene_DisplayModeChanged
constexpr int32_t kObjMsgSceneEnclosedAreasReset = 127;    // objMsgId_Scene_EnclosedAreasReset
constexpr int32_t kObjMsgSceneEnd = 128;                   // objMsgId_Scene_End
constexpr int32_t kObjMsgScenePrepare = 130;               // objMsgId_Scene_Prepare
constexpr int32_t kObjMsgSceneRigidBodyRemoved = 131;      // objMsgId_Scene_RigidBodyRemoved
constexpr int32_t kObjMsgSceneStackDemotion = 135;         // objMsgId_Scene_StackDemotion
constexpr int32_t kObjMsgSceneStackPromotion = 136;        // objMsgId_Scene_StackPromotion
constexpr int32_t kObjMsgSceneStackActive = 137;           // objMsgId_Scene_StackActive
constexpr int32_t kObjMsgSceneTargetRemoved = 138;         // objMsgId_Scene_TargetRemoved
constexpr int32_t kObjMsgSceneLightingUpdated = 140;       // objMsgId_Scene_LightingUpdated
constexpr int32_t kObjMsgSceneControlSceneInsert = 141;    // objMsgId_SceneControl_SceneInsert
constexpr int32_t kObjMsgEffectKill = 142;                 // objMsgId_Effect_Kill
constexpr int32_t kObjMsgEffectGenerateDone = 143;         // objMsgId_Effect_GenerateDone
constexpr int32_t kObjMsgEffectStopZapper = 144;           // objMsgId_Effect_StopZapper
constexpr int32_t kObjMsgObjectGetPosition = 145;          // objMsgId_Object_GetPosition
constexpr int32_t kObjMsgObjectGetInteractState = 146;     // objMsgId_Object_GetInteractState
constexpr int32_t kObjMsgObjectGetPenaltyState = 147;      // objMsgId_Object_GetPenaltyState
constexpr int32_t kObjMsgObjectGetIsContactingFloor = 148; // objMsgId_Object_GetIsContactingFloor
constexpr int32_t kObjMsgObjectGetHealth = 149;            // objMsgId_Object_GetHealth
constexpr int32_t kObjMsgObjectGetVelocity = 151;          // objMsgId_Object_GetVelocity
constexpr int32_t kObjMsgObjectGetScoreContribution = 152; // objMsgId_Object_GetScoreContribution
constexpr int32_t kObjMsgObjectGetSkittleState = 153;      // objMsgId_Object_GetSkittleState
constexpr int32_t kObjMsgObjectGetControllerPlayerId = 154; // objMsgId_Object_GetControllerPlayerId
constexpr int32_t kObjMsgObjectGetGameRef = 155;           // objMsgId_Object_GetGameRef
constexpr int32_t kObjMsgObjectGetCreatorPlayerId = 156;   // objMsgId_Object_GetCreatorPlayerId
constexpr int32_t kObjMsgObjectGetSuitableForNetObject = 158; // objMsgId_Object_GetSuitableForNetObject
constexpr int32_t kObjMsgDirectorPlayerTalkToNPC = 160;    // objMsgId_Director_PlayerTalkToNPC
constexpr int32_t kObjMsgDirectorGhoulyTriggered = 161;    // objMsgId_Director_GhoulyTriggered
constexpr int32_t kObjMsgBanjoActorApplyVelocityAccumulator = 165; // objMsgId_Banjo_Actor_ApplyVelocityAccumulator
constexpr int32_t kObjMsgBanjoActorOccupiedBlockDetaching = 174; // objMsgId_Banjo_Actor_OccupiedBlockDetaching
constexpr int32_t kObjMsgBanjoActorVehiclePostMergeCarryRequest = 179; // objMsgId_Banjo_Actor_VehiclePostMergeCarryRequest
constexpr int32_t kObjMsgBanjoAvatarDrivenByActor = 185; // objMsgId_Banjo_Avatar_DrivenByActor
constexpr int32_t kObjMsgBanjoAvatarConstraintNotification = 188; // objMsgId_Banjo_Avatar_ConstraintNotification
constexpr int32_t kObjMsgBanjoAvatarInPhantomRegion = 198; // objMsgId_Banjo_Avatar_InPhantomRegion
constexpr int32_t kObjMsgBanjoAvatarGateChangeState = 230; // objMsgId_Banjo_Avatar_Gate_ChangeState
constexpr int32_t kObjMsgBanjoChallengeObjectsInitialised = 248; // objMsgId_Banjo_Challenge_ObjectsInitialised
constexpr int32_t kObjMsgBanjoChallengeBeginCollecting = 251; // objMsgId_Banjo_Challenge_BeginCollecting
constexpr int32_t kObjMsgBanjoChallengeCollectedObject = 252; // objMsgId_Banjo_Challenge_CollectedObject
constexpr int32_t kObjMsgBanjoChallengeContactedObject = 253; // objMsgId_Banjo_Challenge_ContactedObject
constexpr int32_t kObjMsgBanjoChallengeDestroyedObject = 254; // objMsgId_Banjo_Challenge_DestroyedObject
constexpr int32_t kObjMsgBanjoChallengeCanCheckObjectsDistance = 255; // objMsgId_Banjo_Challenge_CanCheckObjectsDistance
constexpr int32_t kObjMsgBanjoChallengeMultiPlayerGetLastContactID = 260; // objMsgId_Banjo_Challenge_MultiPlayerGetLastContactID
constexpr int32_t kObjMsgBanjoChallengeMultiPlayerAwardKill = 261; // objMsgId_Banjo_Challenge_MultiPlayerAwardKill
constexpr int32_t kObjMsgBanjoDialogPending = 262;         // objMsgId_Banjo_Dialog_Pending
constexpr int32_t kObjMsgBanjoDialogStarted = 263;         // objMsgId_Banjo_Dialog_Started
constexpr int32_t kObjMsgBanjoDialogEnded = 264;           // objMsgId_Banjo_Dialog_Ended
constexpr int32_t kObjMsgDirectorBroadcastInterceptableDialog = 265; // objMsgId_Director_BroadcastInterceptableDialog
constexpr int32_t kObjMsgBanjoSceneVehicleBreakUp = 272; // objMsgId_Banjo_Scene_Vehicle_BreakUp
constexpr int32_t kObjMsgBanjoSceneVehicleMerge = 274; // objMsgId_Banjo_Scene_Vehicle_Merge
constexpr int32_t kObjMsgBanjoSceneDetachAvatar = 277; // objMsgId_Banjo_Scene_DetachAvatar
constexpr int32_t kObjMsgBanjoShowdownTownLawBroken = 286;       // objMsgId_Banjo_ShowdownTown_LawBroken
constexpr int32_t kObjMsgBanjoShowdownTownCanBribePikelet = 289; // objMsgId_Banjo_ShowdownTown_CanBribePikelet
constexpr int32_t kObjMsgBanjoShowdownTownPikeletBribed = 290;   // objMsgId_Banjo_ShowdownTown_PikeletBribed
constexpr int32_t kObjMsgBanjoVehicleCheckInContainer = 304; // objMsgId_Banjo_Vehicle_CheckInContainer
constexpr int32_t kObjMsgBanjoVehicleDamaged = 305; // objMsgId_Banjo_Vehicle_Damaged
constexpr int32_t kObjMsgBanjoVehicleSetFuelVisible = 313; // objMsgId_Banjo_Vehicle_SetFuelVisible
constexpr int32_t kObjMsgBanjoVehicleBlockBeingEditedChange = 326; // objMsgId_Banjo_VehicleBlock_BeingEditedChange
constexpr int32_t kObjMsgBanjoVehicleBlockGetStickyballRope = 332; // objMsgId_Banjo_VehicleBlock_GetStickyballRope
constexpr int32_t kObjMsgBanjoVehicleBlockGetFreezeProperties = 334; // objMsgId_Banjo_VehicleBlock_GetFreezeProperties
constexpr int32_t kObjMsgBanjoVehicleBlockGetEditHelperSwitch = 335; // objMsgId_Banjo_VehicleBlock_GetEditHelperSwitch
constexpr int32_t kObjMsgBanjoVehicleBlockSceneIdBlockRemoved = 336; // objMsgId_Banjo_VehicleBlock_SceneIdBlockRemoved
constexpr int32_t kObjMsgBanjoVehicleSampleRegisterWheel = 337; // objMsgId_Banjo_VehicleSample_RegisterWheel
constexpr int32_t kObjMsgBanjoCollectableReset = 338; // objMsgId_Banjo_Collectable_Reset
constexpr int32_t kObjMsgTypeCount = 340;

// Messages start with their type; WorldMessage_Init clears the rest.
struct WorldMessage
{
    int32_t type;
};

// 0x822107C8. The Xbox clears each type's size there, which is too little here: pointers are twice as big.
template <typename T>
    requires(sizeof(T) >= sizeof(WorldMessage))
void WorldMessage_Init(T* message, int32_t type)
{
    std::memset(static_cast<void*>(message), 0, sizeof(T));
    reinterpret_cast<WorldMessage*>(message)->type = type;
}
template <size_t Size>
void WorldMessage_Init(uint8_t (&message)[Size], int32_t type)
{
    std::memset(message, 0, Size);
    reinterpret_cast<WorldMessage*>(message)->type = type;
}

struct WorldMessageRange : WorldMessage // objMsgId_Avatar_DeleteShapeReferences
{
    const void* begin;
    const void* end;
};
struct WorldMessageContactAdded : WorldMessage // objMsgId_Avatar_ContactAdded, 48 bytes on the Xbox
{
    void* body;            // 0x04, the body touched
    struct Entity* other;  // 0x08, what touched it
    uint8_t unk0C[0x24];   // the rest WorldMessage_Init clears
};
// In these the part is the object of the entity's own that touched, or null.
struct WorldMessageFindCollisionId : WorldMessage // objMsgId_Avatar_FindCollisionId, 32 bytes on the Xbox
{
    struct Object* part; // 0x04
    int32_t soundIndex;  // 0x08, the answer: a g_physicsSounds entry, or -1
    Vec4 position;       // 0x10, the point touched
};
struct WorldMessagePlayingChildImpactSound : WorldMessage // objMsgId_Avatar_PlayingChildImpactSound, 8 bytes
{
    AudioEmitterHandle* sound; // 0x04, the sound
};
struct WorldMessagePlayObjectImpact : WorldMessage // objMsgId_Avatar_PlayObjectImpact, 24 bytes on the Xbox
{
    struct Object* part;       // 0x04
    float strength;            // 0x08, how hard, 0 to 1
    float sharpness;           // 0x0C, the "impact_surface_sharpness"
    AudioEmitterHandle* sound; // 0x10, where a sound of the object's own goes
    int32_t wasPlayed;         // 0x14, the answer: set when it played one
};
struct WorldMessagePlayObjectSliding : WorldMessage // objMsgId_Avatar_PlayObjectSliding, 12 bytes on the Xbox
{
    struct Object* part;       // 0x04
    AudioEmitterHandle* sound; // 0x08, where a sound of the object's own goes
};
struct WorldMessagePlayObjectToppling : WorldMessage // objMsgId_Avatar_PlayObjectToppling, 16 bytes on the Xbox
{
    const uint32_t* creakCue; // 0x04, the answer: the creak cue
    const char* sliderName;   // 0x08, a slider of the cue's to set, or null
    float sliderSetting;      // 0x0C, to what
};
struct WorldMessageTranslateInputs : WorldMessage // objMsgId_Actor_TranslateInputsToCamRelative, 12 bytes on the Xbox
{
    float* inputs; // 0x04, the two inputs, changed in place
    float angle;   // 0x08, an angle
};
struct WorldMessageSuitableForNetObject : WorldMessage // objMsgId_Object_GetSuitableForNetObject, 20 bytes on the Xbox
{
    uint8_t isSuitable;  // 0x04, the answer
    uint8_t wasAnswered; // 0x05, set when the object answered
    uint8_t unk06[0xE];
};
struct WorldMessagePosition : WorldMessage // objMsgId_Object_GetPosition, 32 bytes on the Xbox
{
    int32_t wantsMiddle; // 0x04, set by some askers
    uint8_t unk08[8];
    Vec4 position; // 0x10, the position
};
struct WorldMessagePenaltyState : WorldMessage // objMsgId_Object_GetPenaltyState, 20 bytes on the Xbox
{
    int32_t hasNoneYet;   // 0x04, set by an object with nothing to give yet
    int32_t penaltyCount; // 0x08, how many penalties
    int32_t staysListed;  // 0x0C, set by an object to stay on the list
    float pointsEach;     // 0x10, each one's points, or 0 for the objective's
};
struct WorldMessageInteractState : WorldMessage // objMsgId_Object_GetInteractState, 12 bytes on the Xbox
{
    uint32_t state; // 0x04, the state
    int32_t points; // 0x08, the points
};
struct WorldMessageHitByLiquid : WorldMessage // objMsgId_Avatar_HitByLiquid, 8 bytes on the Xbox
{
    uint8_t unk04[4];
};
struct WorldMessageControllerPlayer : WorldMessage // objMsgId_Object_GetControllerPlayerId
{
    Profile* player;     // 0x04, the player
    int32_t wasAnswered; // 0x08, set by an object that has one
};
struct WorldMessageIndicatorActive : WorldMessage // objMsgId_Avatar_SetIndicatorActiveStatus, 8 bytes on the Xbox
{
    int32_t isActive; // 0x04
};
struct WorldMessageFuelVisible : WorldMessage // objMsgId_Banjo_Vehicle_SetFuelVisible, 8 bytes on the Xbox
{
    int32_t isVisible; // 0x04, 0 hides it
};
struct WorldMessageDrivenByActor : WorldMessage // objMsgId_Banjo_Avatar_DrivenByActor, 12 bytes on the Xbox
{
    int32_t isDriven;      // 0x04, the answer
    struct Entity* driver; // 0x08, another: the driver
};
struct WorldMessageHealth : WorldMessage // objMsgId_Object_GetHealth, 12 bytes on the Xbox
{
    float health;         // 0x04, the health
    uint32_t isDestroyed; // 0x08
};
struct WorldMessageContactingFloor : WorldMessage // objMsgId_Object_GetIsContactingFloor, 8 bytes on the Xbox
{
    int32_t isOnFloor; // 0x04
};
struct WorldMessageFreezeProperties : WorldMessage // objMsgId_Banjo_VehicleBlock_GetFreezeProperties, 12 bytes on the Xbox
{
    int32_t hidesOverlay;
    int32_t hidesCrystal; // 0x08, nonzero keeps a frozen effect's crystal off the block
};
struct WorldMessageEditHelperSwitch : WorldMessage // objMsgId_Banjo_VehicleBlock_GetEditHelperSwitch, 12 bytes on the Xbox
{
    int32_t modelValueIndex; // 0x04, the model value the block is outlined with, or -1
    int32_t modelValue;      // 0x08, what it's set to
};
struct WorldMessageScoreContribution : WorldMessage // objMsgId_Object_GetScoreContribution, 8 bytes on the Xbox
{
    int32_t points; // 0x04, the points
};
struct WorldMessageSkittleState : WorldMessage // objMsgId_Object_GetSkittleState, 8 bytes on the Xbox
{
    int32_t state; // 0x04, objective kind 30 starts on 1 and counts 2 as down
};
struct WorldMessageCollectedObject : WorldMessage // objMsgId_Banjo_Challenge_CollectedObject, 24 bytes on the Xbox
{
    class WorldEntityObject* object; // 0x04, the object
    struct Entity* collector;        // 0x08, who took it, or null
    const struct LevelShape* region; // 0x0C, the region it's in, or null
    int32_t vanishes;                   // 0x10
    int32_t wasCounted;              // 0x14, set by the objective that counted it
};
struct WorldMessageDestroyedObject : WorldMessage // objMsgId_Banjo_Challenge_DestroyedObject, 48 bytes on the Xbox
{
    uint8_t unk04[0xC];
    Vec4 position;  // 0x10, where
    int32_t points; // 0x20, the points
    uint8_t unk24[0xC];
};
struct WorldMessageContactedObject : WorldMessage // objMsgId_Banjo_Challenge_ContactedObject, 20 bytes on the Xbox
{
    struct Entity* detector; // 0x04, the contact detector
    int32_t isForced;           // 0x08
    struct Entity* toucher;  // 0x0C, what touched it
    int32_t wasHitHard;           // 0x10, offline only
};
struct WorldMessageAwardKill : WorldMessage // objMsgId_Banjo_Challenge_MultiPlayerAwardKill, 12 bytes on the Xbox
{
    struct Profile* killer; // 0x04, the player awarded the kill
    struct Profile* victim; // 0x08, the player whose vehicle was destroyed, or null
};
struct WorldMessageControllingPlayer : WorldMessage // objMsgId_Avatar_MultiPlayer_GetControllingPlayerID, 12 bytes
{
    uint8_t wasAnswered;         // 0x04, set by an object that answers
    uint8_t unk05[3];
    struct Profile* player; // 0x08, the player controlling it
};
struct WorldMessageVehicleDamaged : WorldMessage // objMsgId_Banjo_Vehicle_Damaged, 16 bytes on the Xbox
{
    struct Entity* vehicle; // 0x04, the vehicle
    float damage;           // 0x08, the damage
    uint32_t damageFlags;   // 0x0C, the source's, or 0
};
struct WorldMessageInRegion : WorldMessage // objMsgId_Banjo_Avatar_InPhantomRegion, 16 bytes on the Xbox
{
    void* object;        // 0x04, the object asked about
    int32_t isInRegion;  // 0x08, set while it's in a region
    int32_t wasAnswered; // 0x0C, set once a region answered
};
struct WorldMessageGateState : WorldMessage // objMsgId_Banjo_Avatar_Gate_ChangeState, 12 bytes on the Xbox
{
    uint32_t playerSlot; // 0x04, the player slot
    int32_t state;       // 0x08, the state
};
struct WorldMessageDroneAction : WorldMessage // objMsgId_Actor_SetDroneAction, 64 bytes on the Xbox
{
    int32_t action; // 0x04, the action; dialogs use 22
    uint8_t unk08[8];
    Vec4 position;    // 0x10, a position
    float angles[3]; // 0x20, angles
    GameWorld* world;      // 0x2C, the world
    int32_t hasMorePoints; // 0x30, set while more points of a chain follow
    uint8_t unk34[0xC];
};
struct WorldMessageScriptedAction : WorldMessage // objMsgId_Actor_ScriptedActionBegin, 76 bytes on the Xbox
{
    uint8_t actionName[0x40];  // 0x04
    const uint32_t* arguments; // 0x44, the script command's arguments from byte 0x48
    uint32_t repeatsGoals;            // 0x48
};
struct WorldMessageNoAttackTimer : WorldMessage // objMsgId_Actor_SetNoAttackTimer
{
    float time; // 0x04
};
struct WorldMessageStrategy : WorldMessage // objMsgId_ActorStrategy_SetStrategyId
{
    int32_t strategyId; // 0x04, 1000, or 1001 plus the strategy name's index
};
struct WorldMessageDialog : WorldMessage // objMsgId_Director_BroadcastInterceptableDialog
{
    AssetId dialogId; // 0x04
};
struct WorldMessageObject : WorldMessage // objMsgId_Scene_ControllerRemoved
{
    void* object;
};
struct Dialog;
struct WorldMessageDialogEnded : WorldMessage // objMsgId_Banjo_Dialog_Ended
{
    Dialog* dialog;
};
struct WorldMessageBody : WorldMessage // objMsgId_Avatar_SceneInsertHavok from WorldPhysics_AddBody
{
    void* body;
};
struct WorldMessageRigidBody : WorldMessage // objMsgId_Scene_RigidBodyRemoved
{
    void* owner; // the body's unk0C
    void* body;
};
struct WorldMessageWorld : WorldMessage // objMsgId_SceneControl_SceneInsert, objMsgId_Avatar_SceneInsert
{
    GameWorld* world;
};
struct WorldMessageStackActive : WorldMessage // objMsgId_Scene_StackActive, 12 bytes on the Xbox
{
    GameWorld* world;  // the world told, which was active
    GameWorld* active; // the world active now
};
struct WorldMessageCollectableReset : WorldMessage // objMsgId_Banjo_Collectable_Reset, 80 bytes on the Xbox
{
    uint8_t unk04[0xC];
    Vec4 position;        // 0x10, where its body goes
    Vec4 rotation;        // 0x20, and its rotation
    Vec4 linearVelocity;  // 0x30, its linear velocity
    Vec4 angularVelocity; // 0x40, and its angular one
};
struct WorldMessageHitByActor : WorldMessage // objMsgId_Avatar_HitByActor, 80 bytes on the Xbox
{
    int32_t wasTaken; // 0x04, set by an actor that takes it
    uint8_t unk08[8];
    struct Entity* attacker; // 0x10, who attacks
    Vec4 direction;          // 0x20
    const struct Array* hits; // 0x30, the WorldQuery_Hits the attack made
    Vec4 point;               // 0x40
};
struct WorldMessageAvatarInserted : WorldMessage // objMsgId_Scene_AvatarInserted, and _AvatarRemoved
{
    void* object;
    GameWorld* world;
};
struct WorldMessageTargetRemoved : WorldMessage // objMsgId_Scene_TargetRemoved
{
    void* target;
    int32_t wasHidden;
};
struct WorldMessageTargetLost : WorldMessage // objMsgId_ActorMind_TargetLost, 8 bytes on the Xbox
{
    int32_t wasHidden;
};
struct WorldMessageGoalFlagSet : WorldMessage // objMsgId_Actor_GoalFlagSet, 12 bytes on the Xbox
{
    int32_t clearsGoals; // 0x04, set by whoever answers to clear the actor's goals
    int32_t goalFlag;    // 0x08, 1 plus the flag name's index in kActorGoalFlagNameTable, or 0
};
struct WorldMessageRespondToCrime : WorldMessage // objMsgId_Banjo_Actor_RespondToCrime, 32 bytes on the Xbox
{
    uint32_t crime;           // 0x04, the crime: the flag it sets
    struct Entity* offender;  // 0x08, who broke the law
    struct Entity* victim;    // 0x0C, whom it was done to, or null
    struct Entity* officer;   // 0x10, the officer it comes from, or null
    struct TargetBox* target; // 0x14, what to chase
    float duration;           // 0x18, for how long, set by an officer
    int32_t wasTaken;         // 0x1C, set by an officer that does
};
struct WorldMessageLawBroken : WorldMessage // objMsgId_Banjo_ShowdownTown_LawBroken, 28 bytes on the Xbox
{
    uint32_t crime;           // 0x04 to 0x10, as in WorldMessageRespondToCrime
    struct Entity* offender;  // 0x08
    struct Entity* victim;    // 0x0C
    struct Entity* officer;   // 0x10
    struct TargetBox* target; // 0x14, the box of who broke it
    int32_t wasAnswered;      // 0x18, set once answered
};
struct WorldMessageActorHit : WorldMessage // objMsgId_Scene_ActorHit and _ActorHitInvulnerable
{
    struct Entity* actor;    // 0x04, the actor
    struct Entity* attacker; // 0x08, who hit it, or null
    int32_t damage;           // 0x0C, a player's mind reads it for the second
    int32_t isKnockDown;           // 0x10, and these two for the first
    uint8_t unk14[4];
    int32_t tellsAttacker; // 0x18
};
struct WorldMessageGhoulyTriggered : WorldMessage // objMsgId_Director_GhoulyTriggered, 12 bytes on the Xbox
{
    int32_t objectType;     // 0x04, the actor's object tag
    int32_t rousedByPlayer; // 0x08, set when a player roused it
};
struct WorldMessageFlip : WorldMessage // objMsgId_Avatar_Flip, 72 bytes on the Xbox
{
    void* body;           // 0x04, the body to flip
    int32_t isForced;        // 0x08
    int32_t flipsUpright;        // 0x0C
    int32_t ignoresUpVector;        // 0x10
    Vec4 flipperPosition; // 0x20, where who flips it stands
    Vec4 rotation;        // 0x30, the rotation wanted
    Entity* flipper;      // 0x40, who flips it
    int32_t wasFlipped;   // 0x44, set by an entity that is flipped
};
struct WorldMessageApplyVelocity : WorldMessage // objMsgId_Banjo_Actor_ApplyVelocityAccumulator, 44 bytes on the Xbox
{
    Vec4 velocity;    // 0x10, the velocity
    int32_t wearsOff; // 0x20, set for one that wears off
    Entity* source;   // 0x24, what gives it
    int32_t wasTaken; // 0x28, set by an actor that took it
};
struct WorldMessageCustomAnim : WorldMessage // objMsgId_Avatar_PlayCustomAnim
{
    uint32_t blockAnimIds[4];
};
struct WorldMessageActivateChild : WorldMessage // objMsgId_Avatar_ActivateChild
{
    uint32_t vehicleId;    // 0x04
    uint32_t blockAssetId; // 0x08
    uint32_t isActive;     // 0x0C, on or off
};
struct WorldMessageCustomStateAnim : WorldMessage // objMsgId_Actor_PlayCustomStateAnimation
{
    const struct EntityAnimEntry* animEntry; // 0x04
    AssetId animationId;                     // 0x08
    AssetId animationEventsId;
};

struct ParticleEmitter;

// Five values each moving towards a target at its own speed, 68 bytes on the Xbox; a particle's colour.
struct ParticleColorFade
{
    float currentValues[5]; // 0x00, the values
    float targets[5];       // 0x14, their targets
    float speeds[5];        // 0x28, their speeds, cleared as each arrives
    uint32_t movingParts;   // 0x3C, which move: 1 the first three, 2 the fourth, 4 the fifth
    int32_t checkCountdown; // 0x40, updates to the next arrival check
};

// A particle, 464 bytes on the Xbox.
struct Particle
{
    Vec4 position;   // 0x00, its position
    float angles[3]; // 0x10, its angles, from the emitter's
    uint8_t unk1C[4];
    Vec4 lastCheckPosition; // 0x20, its spawn position, then where the last collision check left it
    void* body;             // 0x30, its rigid body
    uint8_t unk34[0xC];
    Vec4 velocity;            // 0x40, its velocity
    float angularVelocity[3]; // 0x50, its angles' speed under flag 0x40 of flags
    uint8_t unk5C[0x14];
    float collisionRadiusScale;      // 0x70, scales radius for the world check
    float bounceScale;               // 0x74, scales the velocity off a surface with flag 8, 1 at spawn
    float spinBounceScale;           // 0x78, scales angularVelocity on a bounce, 1 at spawn
    float radius;                    // 0x7C, its radius, 1 at spawn
    float verticalAcceleration;      // 0x80, added to the velocity's y each second
    float drag;                      // 0x84, its drag under flag 0x80 of flags
    int32_t angleWrapCountdown;      // 0x88, updates to the next angle wrap
    int32_t collisionCheckCountdown; // 0x8C, updates to the next collision check, 1 at spawn
    uint32_t flags;                  // 0x90, flags
    uint8_t isResting;               // 0x94, set when it hit the world on two checks running; it stops moving then
    uint8_t checksSinceHit;          // 0x95, checks since its last hit, 1 at spawn
    uint8_t isBodyRemoved;           // 0x96, set once the body is being removed
    uint8_t unk97[9];
    // Particle_Init clears everything before here.
    uint16_t runningFlags; // 0xA0, flags: 1 oscillator runs, 2 the angle ranges, 4 frameRange, 8 lifeLeft counts down
    uint16_t nextFree;     // 0xA2, the next free particle, or 0xFFFE while in use
    int32_t hitCount;      // 0xA4, its hits
    ParticleColorFade colorFade; // 0xA8
    float radiusSpeed;  // 0xEC, the speed radius moves towards targetRadius at, cleared on arrival
    float targetRadius; // 0xF0, 1 at spawn
    float radiusScale;        // 0xF4, the emitter's particleRadiusScale times 1 +- its radiusScaleVariation at random
    float lifeLeft;     // 0xF8, its life left under flag 8 of runningFlags
    float waitRange[3]; // 0xFC, -1 at spawn
    uint8_t unk108[8];
    SineOscillator3 oscillator; // 0x110
    uint8_t unk164[0xC];
    AnimatedRange frameRange;  // 0x170, 0 to the emitter's lastFrame
    float scriptWait;          // 0x184
    AnimatedRange angleRangeX; // 0x188
    AnimatedRange angleRangeY; // 0x19C
    AnimatedRange angleRangeZ; // 0x1B0
    ParticleEmitter* emitter; // 0x1C4, its emitter
    const void* script;       // 0x1C8, its script, the emitter's when it was spawned
    uint8_t unk1CC[4];
};
constexpr uint16_t kParticleInUse = 0xFFFE;

struct ModelInstance;
struct ParticleManager;
struct ParticleEmitter;

// What a particle emitter's drawObject points to, in world object bucket 0x22; it draws the emitter, and destroying the
// emitter only flags it. 0x60 bytes on the Xbox.
class ParticleEmitterObject final : public LinkedWorldObject // 0x82113B60
{
public:
    ParticleEmitterObject(GameWorld* world, ParticleEmitter* emitter);
    ~ParticleEmitterObject() override; // 0x8230E350, the deleting form of 0x8230E3A8
    int32_t Update(float frameTime, int32_t index) override; // 0x8230E408, isReleased
    void BeginDraw(const RenderFrameMessage* message) override; // 0x8230E410
    void Draw(const RenderFrameMessage* message, int32_t slot) override; // 0x8230E420

    ParticleEmitter* emitter; // 0x50
    int32_t isReleased;       // 0x54, set when the emitter goes; retires it
    int32_t emitterInUse;     // 0x58, cleared then; while clear the destructor destroys the emitter
};

// A particle emitter; its capacity particles follow it. Offsets in comments are the Xbox's.
struct ParticleEmitter
{
    ParticleManager* manager; // 0x00, the world's 0xB08 block
    int16_t usedCount;       // 0x04, the particles in use
    int16_t capacity;        // 0x06, how many particles it has
    int16_t deadCount;       // 0x08, done once it reaches capacity
    uint16_t firstFree;      // 0x0A, the first free particle, or 0xFFFF
    float spawnInterval;     // 0x0C, the spawn interval; -1 stopped, -2 a burst, -3 none
    float nextSpawnTimer;    // 0x10, the time to the next spawn
    float timeLeft;          // 0x14, the time left before it stops, or -1
    int32_t hasPendingBurst; // 0x18, a burst of one is pending
    uint32_t updateCount;    // 0x1C, set after the first update, then counted
    uint32_t flags;          // 0x20, flags
    uint8_t unk24[0xC];
    Vec4 position;        // 0x30, its position
    Vec4 boundsLow;       // 0x40, its particles' box min, rebuilt each update
    Vec4 boundsHigh;      // 0x50, and max
    Vec4 currentPosition; // 0x60, where it is now
    Vec4 lastPosition;    // 0x70, where it was last update
    Vec4 velocity;        // 0x80, its velocity
    float velocityScale;       // 0x90, the velocity scale
    float angles[3];           // 0x94, its angles
    float offsetAngles[3];     // 0xA0, the offset's angles
    float offsetSpinSpeeds[3]; // 0xAC, and their speed
    uint8_t unkB8[8];
    float spawnJitter[3];  // 0xC0, how far a spawn point is jittered under flag 0x10
    uint8_t unkCC[4];
    Vec4 offset;        // 0xD0, its offset
    Vec4 addedVelocity; // 0xE0, added to every spawn velocity
    float rotationAngles[3]; // 0xF0, the angles rotation is built from
    float rotationSpeeds[3]; // 0xFC, and their speed under flag 0x8000
    uint8_t unk108[8];
    Matrix44 rotation;       // 0x110, its rotation
    int32_t rotationChanged; // 0x150, set when rotation needs rebuilding
    int32_t awaitsDraw;      // 0x154, set after an update
    int32_t skippedUpdates;  // 0x158, the updates skipped since
    float particleRadiusScale;            // 0x15C, its particles' radiusScale
    float radiusScaleVariation;            // 0x160, and how far that varies, as a fraction
    float aspectRatio;       // 0x164, 1 at start
    uint32_t secondColor;    // 0x168
    float displacementReach;            // 0x16C
    ParticleEmitterObject* drawObject; // 0x170
    uint32_t highlightColour; // 0x174
    float highlightPower;       // 0x178
    float spatialSize;       // 0x17C
    float unk180;       // 0x180
    float scale;                     // 0x184, scales the spawn shape and velocity
    float nearScriptDistanceSquared; // 0x188, under flag 0x4000 a particle this squared distance away runs nearScript
    Entity* entity;                  // 0x18C, what it's attached to
    uint32_t attachMode;             // 0x190, how: 0 a node of a kind, 1 a model node, 2 a bone, 3+ not moved
    uint32_t nodeKinds;              // 0x194, the node kinds for mode 0
    const void* kindNode;     // 0x198, the node mode 0 found
    uint16_t nodeId;          // 0x19C, the model node id for mode 1
    const void* attachedNode; // 0x1A0, the node mode 1 found
    int32_t bone;   // 0x1A4, the bone for mode 2, or -1
    uint8_t unk1A8[8];
    uint32_t spawnShape;  // 0x1B0, its spawn shape: 1 line, 2 disc, 3 rectangle, 4 box, 5 and 6 angle ranges
    uint8_t unk1B4[0xC];
    Vec4 shapeSize;           // 0x1C0, the shape's size
    float shapeLowAngles[3];  // 0x1D0, the shape's lowest angles
    float shapeHighAngles[3]; // 0x1DC, and highest
    uint8_t unk1E8[0x14];
    uint32_t velocityMode;       // 0x1FC, 1, 2 away from position or currentPosition, 3 to 5 angle ranges
    float lowSpeed;              // 0x200, the lowest spawn speed
    float highSpeed;             // 0x204, and highest
    float velocityLowAngles[3];  // 0x208, the velocity's lowest angles
    float velocityHighAngles[3]; // 0x214, and highest
    void* script; // 0x220, its particles' script; an asset released when ownsScript is set
    const void* nearScript; // 0x224, the script after script's record 7006, found once
    void* definitionAssets[4]; // 0x228, assets; the first three make the child emitter
    int32_t childIndex;        // 0x238, a child emitter's index in the world's tables, or -1
    int32_t childFailed;       // 0x23C, set when making the child failed
    int32_t holderCount;     // 0x240, how many emitters have it as parent
    ParticleEmitter* parent; // 0x244, the emitter that holds this one as childIndex
    int32_t ownsScript;      // 0x248
    int32_t borrowsTexture;       // 0x24C, texture isn't its own while set
    int32_t borrowsSecondTexture; // 0x250, secondTexture likewise
    int32_t state;                // 0x254, its state: 6 at start, 4 with a draw object, 7 once its model is made
    uint32_t depthMode; // 0x258
    void* texture;       // 0x25C, an asset
    void* secondTexture; // 0x260, an asset
    uint32_t lastFrame;   // 0x264, the top of its particles' frameRange
    float lowFrameSpeed;  // 0x268, the lowest frameRange speed
    float highFrameSpeed; // 0x26C, and the highest
    uint8_t frameFlags;   // 0x270, frameRange flags: 1 random start, 4 wrap, 8 bounce, a random way first, 0x10 still
    uint8_t unk271[3];
    ModelInstance* model; // 0x274
    uint32_t hitSfx;       // 0x278, from SetHitSfx
    uint32_t secondHitSfx; // 0x27C, likewise
    uint32_t hitFx;        // 0x280, from SetHitFx
    AudioEmitterHandle sound; // 0x284
    AssetId pendingModelId; // 0x290, a model to make on the next update
    void* debrisAsset;      // 0x294, an asset
    uint8_t unk298[8];

    Particle* Particles() { return reinterpret_cast<Particle*>(this + 1); }
};

// An emitter and its squared distance from the eye, as ParticleEmitterTable_Render sorts them.
struct ParticleEmitterDistance
{
    ParticleEmitter* emitter; // 0x00
    float distance;           // 0x04
};

// One of the world's six particle emitter tables.
struct ParticleEmitterTable
{
    int32_t count;
    ParticleEmitter** entries;
    ParticleEmitterDistance* distances; // 0x08, room for count, filled each draw
};

constexpr int kParticleEmitterTables = 6;

// 0xB08 in a world: its particle emitters.
struct ParticleManager
{
    ParticleEmitterTable* tables[kParticleEmitterTables]; // 0x00
    int32_t lastEmitterIndex;                             // 0x18, the index of the emitter made last, or -1
    GameWorld* world;                                     // 0x1C, the world
};

// What a new emitter is attached to; mode is the emitter's attachMode, and attachPoint its value for that mode.
struct ParticleSpawnAttach
{
    uint32_t mode;  // 0x00
    Entity* entity; // 0x04
    union
    {
        uint32_t kinds; // mode 0
        uint16_t id;    // mode 1, the word's first half
        int32_t bone;   // mode 2, -1 for none
    } attachPoint;           // 0x08
};

// Where ParticleManager_RunEmitterScript places a new emitter.
struct ParticleSpawnParams
{
    uint32_t flags;     // 0x00, flags: 1 position is set, 4 angles is, 8 attach is, 0x20 direction is, 0x40 scale is
    float position[3];  // 0x04, a position
    float angles[3];    // 0x10, angles
    float direction[3]; // 0x1C, a direction
    uint8_t unk28[4];
    float scale;      // 0x2C, the emitter's
    int32_t padIndex; // 0x30, a pad index the rumble callout uses under flag 0x80
    const ParticleSpawnAttach* attach; // 0x34
};

using WorldMessageCallback = void (*)(GameWorld* owner, void* message);
void WorldLevel_HandleMessage(GameWorld* world, void* message); // 0x82513DB8, WorldLevel_Create's messageCallback

// One of a world environment's two 448-byte settings records.
struct WorldEnvironmentRecord
{
    Vec4 ambientColor;         // 0x00
    Vec4 lightColor;           // 0x10
    Vec4 lightDirection;       // 0x20
    Vec4 secondLightColor;     // 0x30
    Vec4 secondLightDirection; // 0x40
    int32_t unk50;             // 0x50, script command 126 sets it
    float intensity;            // 0x54
    float lightIntensity;       // 0x58
    float secondLightIntensity; // 0x5C
    Vec4 alternateAmbientColor; // 0x60, for ambientColor while usesAlternateAmbient and hasAlternateAmbient are set
    int32_t unk70;         // 0x70, script command 83 fills 0x70 to 0xC8 when its 0x28 isn't positive
    float desaturateStart; // 0x74
    float desaturateEnd;   // 0x78
    float desaturation;    // 0x7C
    float waterFogValues[4]; // 0x80, command 83 sets it either way
    Vec4 fogColor;           // 0x90
    Vec4 waterFogColor;      // 0xA0
    Vec4 waterEffectColor;   // 0xB0
    float fogStart;          // 0xC0
    float fogEnd;            // 0xC4
    float fogAmount;         // 0xC8
    uint8_t unkCC[4];
    int32_t unkD0;                 // 0xD0, command 83 fills 0xD0 to 0x128 and 0x190 to 0x19C when its 0x28 is positive
    float targetDesaturateStart;   // 0xD4
    float targetDesaturateEnd;     // 0xD8
    float targetDesaturation;      // 0xDC
    float targetWaterFogValues[4]; // 0xE0
    Vec4 targetFogColor;           // 0xF0
    Vec4 targetWaterFogColor;      // 0x100
    Vec4 targetWaterEffectColor;   // 0x110
    float targetFogStart;          // 0x120
    float targetFogEnd;            // 0x124
    float targetFogAmount;         // 0x128
    uint8_t unk12C[4];
    int32_t unk130;                 // 0x130
    float blendedDesaturateStart;   // 0x134
    float blendedDesaturateEnd;     // 0x138
    float blendedDesaturation;      // 0x13C
    float blendedWaterFogValues[4]; // 0x140
    Vec4 blendedFogColor;           // 0x150
    Vec4 blendedWaterFogColor;      // 0x160
    Vec4 blendedWaterEffectColor;   // 0x170
    float blendedFogStart;          // 0x180
    float blendedFogEnd;            // 0x184
    float blendedFogAmount;         // 0x188
    uint8_t unk18C[4];
    float fogBlendTime;     // 0x190
    float fogBlendTimer;    // 0x194, runs with the world's time while fogBlendMode is set
    float fogBlendBackTime; // 0x198
    int32_t fogBlendMode;   // 0x19C
    float bloomValues[5]; // 0x1A0, script command 108 sets them
    float bloomTint; // 0x1B4, a cutscene event blends it
    uint8_t unk1B8[8];
};
static_assert(sizeof(WorldEnvironmentRecord) == 0x1C0);

struct Movie;

// 0xBD0 in a world: its movie, 0x60 bytes on the Xbox.
struct WorldMovie
{
    Movie* movie;           // 0x00, while one plays
    Movie* openedMovies[4]; // 0x04, the movies World_PreopenMovie opened; openedCount counts them
    int32_t openedCount;    // 0x14
    float time;   // 0x18, how long it has run
    float lastTime;   // 0x1C
    int32_t state; // 0x20, 1 once started; at 2 or 4 stopping hands the player 0 first
    int32_t renderFlags; // 0x24, 2 when started with the flag, else 0
    int32_t isShowingIntro; // 0x28, set while the intro scene shows
    int32_t raisesButtonBar; // 0x2C, set for intros 1 to 5 and 8; then message boxes raise their button bar in them
    int32_t wantsPause; // 0x30
    int32_t overridesPause; // 0x34
    int32_t skipPromptShown; // 0x38, set while the skip prompt shows
    int32_t frameRendered; // 0x3C
    int32_t loops; // 0x40, whether it loops
    float fadeInTime;   // 0x44
    float fadeOutStart;   // 0x48
    void* storageData;   // 0x4C, the movie's data when it came from the player's storage
};

struct D3DTexture;
struct D3DVertexShader;
struct D3DPixelShader;
struct TextureAsset;
// What FxFog_Create (0x8231DE60) makes, 44 bytes on the Xbox; 0xC2C in a world.
struct FxFog
{
    D3DVertexShader* vertexShader;           // 0x00, fxFogVertexShader
    D3DPixelShader* pixelShader;             // 0x04, fxFogPixelShader
    D3DPixelShader* desaturateShader;        // 0x08, fxFogDesatPixelShader
    D3DPixelShader* desaturateStencilShader; // 0x0C, fxFogDesatStencilPixelShader
    D3DPixelShader* waterEffectsShader;      // 0x10, fxFogWaterEffectsPixelShader
    D3DPixelShader* waterTransitionShader;   // 0x14, fxFogWaterEffectsTransitionPixelShader
    int32_t skyMarksStencil; // 0x18, set while one of the world's skyModels has its marksStencil set
    const TextureAsset* perturbationAsset; // 0x1C, fxFogWaterPerturbationTexture
    D3DTexture* perturbationTexture;       // 0x20, its texture
    void* causticsTexture;                 // 0x24, the volume texture made from fxFogWaterCausticsTexture
    float time;                            // 0x28, the world clock's time when it was made
};

// A 64-byte slot of SortedBoxes: a box, from lowCorner to highCorner; isUsed is set while it's in use.
struct SortedBox
{
    Vec4 lowCorner;         // 0x00
    Vec4 highCorner;        // 0x10
    uint32_t userValues[4]; // 0x20
    uint32_t isUsed;        // 0x30
    uint8_t unk34[0xC];
};
// One of SortedBoxes's box ends along an axis, 12 bytes.
struct SortedBoxEnd
{
    uint8_t unk00[8];
    float position; // 0x08, where it is on the axis
};
// Boxes kept with their ends sorted along each axis; offsets in comments are the Xbox's.
struct SortedBoxes // 0x822EDF50
{
    uint8_t needsSorting; // 0x00, set when a box is added or freed, until the ends are sorted again
    uint8_t unk01[3];
    int32_t capacity;  // 0x04, the slots
    int32_t usedCount; // 0x08, the slots in use
    SortedBox* boxes;  // 0x0C
    uint32_t* unk10;   // 0x10, one per slot
    int32_t pairCapacity;     // 0x14, 1024: how many pairs has room for
    int32_t pairCount; // 0x18, cleared when a slot is added or freed
    uint64_t* pairs;         // 0x1C, pairCapacity 8-byte values
    SortedBoxEnd* ends[3];   // 0x20, per axis: the ends
    uint32_t* endIndices[3]; // 0x2C, per axis: each slot's two ends, min then max
    int32_t lowestFreeSlot; // 0x38, the lowest slot that may be free
    int32_t slotsEnd;       // 0x3C, one past the highest slot in use
};

// One of a world environment's lights, 208 bytes.
struct WorldEnvironmentLight
{
    Vec4 position;       // 0x00, where it is
    Vec4 color;          // 0x10, its colour
    Vec4 direction;      // 0x20, its direction
    Vec4 localPosition;  // 0x30, where it is in its model's space
    Vec4 localDirection; // 0x40, its direction in its model's space
    Vec4 firstColor;     // 0x50, its colour
    Vec4 secondColor;    // 0x60, the colour it changes to
    uint8_t unk70[0x20];
    float radius;       // 0x90, its radius
    float innerRadius;  // 0x94
    float coneCosine;   // 0x98, the cosine of its cone's angle, -2 without a cone
    int32_t bone;       // 0x9C, the bone it follows, -1 for none
    int32_t changeMode; // 0xA0, how its colour changes: 1 blinks, 2 pulses, 3 flickers
    float changeTime;   // 0xA4, how long a change takes
    int32_t lightId;    // 0xA8, the id WorldEnvironment_SwitchLights matches
    int32_t isOn;       // 0xAC, set when lightId is 0, else by WorldEnvironment_SwitchLights
    uint8_t unkB0[0xC];
    float changeProgress; // 0xBC, how far through the change it is
    int32_t hasChanged;   // 0xC0, set when it changed
    uint8_t unkC4[0xC];
};
static_assert(sizeof(WorldEnvironmentLight) == 0xD0);
struct WorldEnvironment;
struct WorldEnvironmentLightBoxes
{
    WorldEnvironment* environment; // 0x00, its environment
    SortedBoxes* boxes;            // 0x04
    uint32_t pairCount;            // 0x08
    uint32_t pairs;                // 0x0C
};
// Empties the pool with 1280 slots.
SortedBoxes* ParticlePool_Init(SortedBoxes* pool); // 0x822EDD88
void SortedBoxes_Destroy(SortedBoxes* pool); // 0x82219598, frees it
// Sets both records to the defaults and gives each of the 80 light entries its own handle.
void WorldEnvironment_InitLights(WorldEnvironment* environment); // 0x8238ED50

// 0x67C in a world: what WorldEnvironment_Apply applies.
struct WorldEnvironment
{
    struct GameWorld* world; // 0x00, its world
    uint8_t unk04[0xC];
    WorldEnvironmentRecord records[2]; // 0x10
    int32_t recordIndex;               // 0x390, the record in use
    int32_t isUnderwater[2];        // 0x394, per viewport: its camera has flag 0x20 or 0x80
    int32_t usesOtherWaterColor[2]; // 0x39C, per viewport: its camera has flag 0x100
    int32_t challengeStarted;     // 0x3A4
    int32_t usesAlternateAmbient; // 0x3A8
    int32_t hasAlternateAmbient;  // 0x3AC
    int32_t isApplied;            // 0x3B0, set once applied
    WorldEnvironmentLightBoxes* lightBoxes; // 0x3B4
    uint8_t unk3B8[8];
    WorldEnvironmentLight lights[80]; // 0x3C0, those below lightCount are in use
    int32_t lightOfHandle[80]; // 0x44C0, per handle: its entry
    int32_t boxOfHandle[80];   // 0x4600, per handle: its slot in lightBoxes's boxes, or below 0 for none
    int32_t lightCount;        // 0x4740, the entries in use
};

// hkArray's layout: capacityAndFlags has 0x80000000 set when the array doesn't own its data.
struct HavokArray
{
    void* data;
    int32_t size;
    int32_t capacityAndFlags;
};
constexpr int32_t kHavokArrayDontDeallocate = static_cast<int32_t>(0x80000000);
constexpr int32_t kHavokArrayLocked = 0x40000000;
constexpr int32_t kHavokArrayCapacityMask = 0x3FFFFFFF;

// hkPointerMap's layout.
struct HavokMap
{
    void* elements;
    int32_t numElements;
    int32_t hashMod; // findKey returns past it for a missing key
};

// 96 bytes on the Xbox; shapeKeys holds 4-byte elements.
struct BreakOffPart
{
    Matrix44 transform;   // 0x00, its transform on the entry's body
    HavokArray shapeKeys; // 0x40, shape keys
    float breakImpulse; // 0x4C, the impulse that breaks it off
    void* body;         // 0x50, an hkpEntity, the part's body
    uint8_t unk54[0xC];
};

// One of the 0x6E0 block's entries, 40 bytes on the Xbox.
struct BreakOffBody
{
    HavokMap partOfShapeKey;    // 0x00, shape key to parts index
    void* body;                 // 0x0C, an hkpEntity
    HavokArray heldPartIndices; // 0x10, int32_t parts indices, 0xFFFFF once that item is broken off
    HavokArray parts;           // 0x1C, BreakOffPart elements
};

// A part broken off a body: the body, the shape key and the part's own body. 12 bytes on the Xbox.
struct BrokenOffPart
{
    void* body;       // 0x00
    int32_t shapeKey; // 0x04
    void* partBody;   // 0x08
};

// 0x6E0 in a world's 0x6D0 block, defined in game/physics_world.h.
struct BreakOffPartsRegistry;

// What a world's 0x6D0 block points to at 0x18, defined in game/physics_world.h.
struct WorldBorder;

// What a world's 0x700 points to: the splash effects World_SpawnEdgeSplash picks from.
struct ImpactEffectSettings
{
    float minImpactImpulse;       // 0x00, the least impulse that shows an impact
    float strongImpactImpulse;    // 0x04, from here on it's a strong one
    float longestImpactImpulse;   // 0x08, where an impact effect lasts longest
    float minImpactTime;          // 0x0C, the shortest it lasts
    float maxImpactTime;          // 0x10, and the longest
    float minScrapeSpeed;         // 0x14, the least speed that shows a scrape
    float fastScrapeSpeed;        // 0x18, above this it's a fast one
    float scrapeDelay;            // 0x1C, how long it slides before that
    float sameScrapeDistance;     // 0x20, how near a contact is to be the same scrape
    float impactSpacing;          // 0x24, how near a live impact effect keeps new ones away
    AssetId waterSplashId;        // 0x28, the splash for falling into water
    AssetId strongSplashId;       // 0x2C, the first splash for a strength above 0.3
    AssetId weakSplashId;         // 0x30, the first for one up to it
    AssetId secondStrongSplashId; // 0x34, the second above
    AssetId secondWeakSplashId;   // 0x38, the second up to it
};

// 0x6D0 in a world: the block WorldPhysics_FinishStep and WorldPhysics_StartStep work on.
struct WorldPhysics
{
    int32_t resetsBreakables; // 0x00, WorldPhysics_FinishStep posts a type-68 message and clears it
    class WorldSurfaceListener* surfaceListener; // 0x04
    void* havokWorld;   // 0x08, the hkpWorld
    void* breakOffUtil; // 0x0C, the util hkpBreakOffPartsUtil_ctor builds over havokWorld and breakOffParts
    BreakOffPartsRegistry* breakOffParts; // 0x10, 0x6E0 in the world
    void* groupFilter; // 0x14, the hkpGroupFilter
    WorldBorder* border; // 0x18, what WorldPhysics_FinishStep hands WorldBorder_NotifyEscaped
    const struct MeshMaterialPhysics* surfaceMaterials; // 0x1C, 0x6EC in the world, per mesh material; a car's
    void* wheelmarksTable; // 0x20, the "wheelmarks_table" asset
    void* surfaceSfx;      // 0x24, the "surface_sfx" asset
    void* surfaceFx;       // 0x28, the "surface_fx" asset
    void* unk2C;           // 0x2C, an asset the teardown releases; nothing seen sets it
    ImpactEffectSettings* impactSettings; // 0x30, 0x700 in the world
    class SurfaceContactListener* contactListener; // 0x34, the listener made from surfaceMaterials
    uint8_t unk38[4];
    int32_t isActive; // 0x3C, 0x70C in the world, WorldPhysics_FinishStep runs while set
    uint8_t unk40[8];
    // Havok work queued until WorldPhysics_FlushQueues hands it to the hkpWorld.
    InlineArray bodiesToAdd;         // 0x48, rigid bodies to add
    InlineArray bodiesToRemove;      // 0x5C, rigid bodies to remove
    InlineArray actionsToAdd;        // 0x70, actions to add
    InlineArray actionsToRemove;     // 0x84, actions to remove
    InlineArray constraintsToAdd;    // 0x98, constraints to add
    InlineArray constraintsToRemove; // 0xAC, constraints to remove
    InlineArray phantomsToAdd;       // 0xC0, phantoms to add
    InlineArray phantomsToRemove;    // 0xD4, phantoms to remove
    int32_t stepFinished; // 0xE8, 0x7B8 in the world: set by WorldPhysics_FinishStep; WorldPhysics_StartStep clears it after a physics step
    uint8_t unkEC[4];
};

struct GameWorld;
struct Array;

// A world query's hit record, 128 bytes on the Xbox; offsets in comments are the Xbox's.
struct CastHit
{
    Vec4 position;         // 0x00, where
    Vec4 normal;           // 0x10, the normal
    uint16_t bone;        // 0x20
    uint8_t isHit;         // 0x22, set once filled
    uint8_t surface;       // 0x23, the mesh material's byte 4; 0 off a mesh
    uint32_t surfaceFlags; // 0x24, the material's flags; 4 off a mesh
    void* entity;          // 0x28, the user data of the entity hit
    uint32_t part;         // 0x2C, what HavokEntity_GetPartForShapeKey gives for shapeKey
    int32_t shapeKind;     // 0x30, 0 when shapePoints holds a triangle's corners, 5 when the point and normal
    int32_t unk34;         // 0x34, 64
    int32_t unk38;         // 0x38, 1
    uint8_t unk3C[4];
    Vec4 shapePoints[3];   // 0x40
    uint32_t contactFlags; // 0x70
    void* body;            // 0x74, the entity hit
    int32_t shapeKey;      // 0x78, the shape key hit, -1 for none
    uint8_t unk7C[4];
};

// A query result of WorldQuery, 12 bytes on the Xbox.
struct WorldQueryResult
{
    uint32_t unk00;
    void* body;  // 0x04, the entity its hit record hit
    Array* hits; // 0x08, its CastHit records
};

// What a world query skips: entities and user data in [begin, end).
struct WorldQueryIgnored
{
    void** begin; // 0x00
    void** end;   // 0x04
};

// What WorldQueries_ClaimQuery returns from a world's queries, 420 bytes on the Xbox.
struct WorldQuery
{
    GameWorld* world;             // 0x00, the world
    int32_t resultCount;          // 0x04, the results in results
    WorldQueryResult results[32]; // 0x08
    uint32_t slot;                // 0x188, the world's grid query slot it is
    InlineArray ignored;          // 0x18C, the entities its queries skip, 4-byte elements on the Xbox
    uint8_t unk19E[2];
    uint32_t collisionLayers; // 0x1A0, the layers its queries collide with
};

// The entry's ignored as its queries take it.
inline WorldQueryIgnored WorldQuery_Ignore(const WorldQuery* entry)
{
    return {reinterpret_cast<void**>(entry->ignored.data), reinterpret_cast<void**>(entry->ignored.end)};
}

// What a world's queries points to: the world, then an entry per grid query slot.
struct WorldQueries
{
    GameWorld* world;       // 0x00
    WorldQuery queries[27]; // 0x04
};

struct Array;

// A zone's cue in MusicZones, 8 bytes on the Xbox.
struct MusicZoneCue
{
    uint32_t zoneId; // 0x00, the zone id
    uint32_t cue;    // 0x04, the cue played in it
};

// What a MusicTrack's zones points to: the cue changes with the zone the player is in.
struct MusicZones
{
    int32_t playingIndex; // 0x00, the cues index playing
    int32_t cueCount;     // 0x04, cues's count
    float checkDelay;     // 0x08, the time before the zone is looked at again
    float changeDelay;    // 0x0C, the time a different zone must last before the cue changes
    uint32_t zoneId;      // 0x10, the zone id
    uint8_t unk14[4];
    uint32_t zoneSource; // 0x18, where the zone comes from: 0 the level shapes, 1 the player's area, 2 its camera's
    MusicZoneCue cues[1]; // 0x1C, cueCount of them, stored inline
};

// An entry of WorldMusic, 44 bytes on the Xbox; offsets in comments are the Xbox's.
struct MusicTrack
{
    uint32_t cue; // 0x00, the cue
    void* sound;  // 0x04, a sound
    MusicZones* zones; // 0x08
    float volume;          // 0x0C, the volume
    float unduckedVolume;  // 0x10, the volume a duck fades back to
    float fadeStartVolume; // 0x14, the volume a fade starts from
    float fadeEndVolume;   // 0x18, the volume it ends on
    float fadeTimer;       // 0x1C, the time it has run
    float fadeTime;        // 0x20, its length
    uint8_t isTaken;         // 0x24, set while the entry is taken
    uint8_t isPlaying;       // 0x25, set while the sound plays
    uint8_t ducksBackground; // 0x26, set while it ducks backgroundStack's entries
    uint8_t ducksMusic;      // 0x27, likewise musicStack's
    int8_t duckCount;        // 0x28, how many entries duck it
    uint8_t unk29;
    uint8_t isPaused;         // 0x2A, cleared when World_PauseSounds unpauses the sound
    uint8_t playsWhilePaused; // 0x2B, the sound is only unpaused with isPlaying and this set; plays off the workspace
};

// What a world's 0xB64 points to: entries and two stacks of indices into them.
struct WorldMusic
{
    uint32_t workspace;    // 0x00, the audio workspace
    MusicTrack tracks[12]; // 0x04
    int32_t backgroundStack[6]; // 0x214
    int32_t backgroundDepth;    // 0x22C, backgroundStack's depth
    int32_t musicStack[6];      // 0x230
    int32_t musicDepth;         // 0x248, musicStack's depth
    int32_t tracksToStart[12];  // 0x24C, entries to start on the next state 1 update
    int32_t tracksToStartCount; // 0x27C, how many
    float musicVolume;          // 0x280, the volume scale of the entries in musicStack
    float backgroundVolume;     // 0x284, of the others
};

// A pad in a world's pad list, 412 bytes on the Xbox; its maker sets the callbacks for its kind.
struct Profile;
struct WorldPad
{
    WorldPad* previous; // 0x00, the pad before it, on a world's multiplayerPads
    WorldPad* next;     // 0x04, the next pad
    int32_t kind;       // 0x08, its kind: 1 scene, 2 actor, 3 a user's, 4 merged
    uint32_t flags;     // 0x0C, bit 0 is set for kinds 3 and 4 until Pad_Destroy
    PadState state;     // 0x10
    uint8_t unk16C[4];
    Profile* profile; // 0x170, the user a kind 3 pad is bound to
    uint32_t mask;    // 0x174, the mask Pad_SetController sets; a merged pad skips every pad while it's set
    void (*destroy)(WorldPad* pad);                          // 0x178, frees it
    void (*reset)(WorldPad* pad);                            // 0x17C, resets its samples
    bool (*sample)(WorldPad* pad);                           // 0x180, takes the next sample
    Profile* (*getProfile)(WorldPad* pad);                   // 0x184, its user
    void (*bindProfile)(WorldPad* pad, Profile* user);       // 0x188, binds the user
    void (*setMask)(WorldPad* pad, uint32_t mask);           // 0x18C
    uint32_t (*isConnected)(WorldPad* pad);                  // 0x190, zero while the pad is disconnected
    Profile* (*releasedBy)(WorldPad* pad, uint32_t buttons); // 0x194, the user releasing any of the buttons
    Profile* (*pressedBy)(WorldPad* pad, uint32_t buttons);  // 0x198, the user pressing any of them
};

// What a world's multiplayerPads points to, 40 bytes on the Xbox: World_Create gives it a scene pad.
struct MultiplayerPads
{
    WorldPad* scenePad; // 0x00
    char name[0x20];    // 0x04, the name its pads are attached to the world by
    int32_t addedCount; // 0x24, how many pads past the scene's it has
};

// An element of a world's padLists array, 52 bytes on the Xbox.
struct WorldPadList
{
    WorldPad* pad; // 0x00, the first pad
    char name[0x20]; // 0x04, the name World_AttachPad gave it
    int32_t isCurrent;       // 0x24, World_DetachPad sets it on the list it brings back into use
    int32_t lastFrame;       // 0x28, the frame it was last stepped
    int32_t priority;        // 0x2C, lists stay sorted by it; World_AttachPad inserts after those it isn't below
    uint8_t worksUnderMenus; // 0x30
    uint8_t unk31[3];
};

// An object a box of a 0x1168 entry holds, 8 bytes on the Xbox.
struct EnclosedAreaOccupant
{
    int32_t overlapState;  // 0x00, 1 while the phantom overlaps it, else 2
    struct Entity* entity; // 0x04
};

// A box of a 0x1168 entry's boxes, 112 bytes on the Xbox; EnclosedArea_AddBox makes it from an element.
class HavokReferencedObject;
struct EnclosedAreaBox
{
    uint32_t areaId;                // 0x00, the element's
    InlineArray occupants;          // 0x04, EnclosedAreaOccupant items
    HavokReferencedObject* phantom; // 0x18, an AABB phantom over lowCorner to highCorner
    Vec4 lowCorner;                 // 0x20, the box's lowest corner
    Vec4 highCorner;                // 0x30, its highest
    Vec4 facing;                    // 0x40, the element's facing, normalized
    Vec4 position;                  // 0x50, the element's position, w 0
    uint32_t surfaceKind;           // 0x60, the element's
    float planeDistance;            // 0x64, facing dotted with position
    uint32_t gameRef;               // 0x68, the element's
    uint32_t isRemoved;             // 0x6C
};

// An entry of a world's 0x1168 array, 52 bytes on the Xbox; it goes once boxes is empty.
struct EnclosedArea
{
    InlineArray members;  // 0x00, Entity pointers, 4 bytes each on the Xbox
    int32_t areaId;       // 0x14, the areaId of the elements it groups; the zone WorldMusic_UpdateTrackZone takes in mode 1
    int32_t unk18;        // 0x18
    InlineArray boxes;    // 0x1C, EnclosedAreaBox items
    uint32_t surfaceKind; // 0x30, the first element's; the world's enclosedAreaSurfaces are keyed by it
};

// Gives the surface height, its rate, plane and velocity at the position for the entity a Havok body belongs to; the
// outputs are optional, though the Xbox writes some unchecked.
using WorldGroupCallback = void (*)(void* unk, void* body, const Vec4* position,
                                    float* height, float* rate, Vec4* plane, Vec4* velocity);
// Gives the air's density and its push at the position, as a probe's airCallback does (game/water_query.h).
using WorldGroupAirCallback = void (*)(void* unk, void* body, const Vec4* position, float radius, float* density,
                                       Vec4* push);

// The group callbacks WorldLevel_Create adds for keys 0 to 2.
void EnclosedArea_GetWaterSurface(void* unk, void* body, const Vec4* position, float* height,
                         float* rate, Vec4* plane, Vec4* velocity); // 0x825110E8
void EnclosedArea_GetThinAir(void* unk, void* body, const Vec4* position, float radius, float* density,
                                  Vec4* push); // 0x82511238
void EnclosedArea_GetWaterIfHeightAsked(void* unk, void* body, const Vec4* position,
                                  float* height, float* rate, Vec4* plane, Vec4* velocity); // 0x82511270

// An entry of a world's 0x117C array, 16 bytes on the Xbox.
struct EnclosedAreaSurface
{
    uint32_t surfaceKind; // 0x00, a group's
    WorldGroupCallback waterCallback; // 0x04
    WorldGroupAirCallback airCallback; // 0x08
    int32_t hasWater;  // 0x0C, set when a vehicle's new rider goes into its vehicle's group
};

// An entry of a world's 0x1190 array, 64 bytes on the Xbox; EnclosedAreaBox_Update tests its segment.
struct EnclosedAreaSegment
{
    const void* owner; // 0x00, the key: a camera, or another entry
    uint8_t unk04[0xC];
    Vec4 end;             // 0x10, the segment's end
    Vec4 start;           // 0x20, its start
    EnclosedArea* area;   // 0x30, the group whose box it enters
    EnclosedAreaBox* box; // 0x34, the box it is inside
    uint8_t unk38[8];
};

void EnclosedAreas_RemoveEntity(InlineArray* groups, struct Entity* entity); // 0x8238B2E8, groups is a world's enclosedAreas
// Adds the entity to the group's members unless it's its world's avatar, then tells it it's in the group.
void EnclosedArea_AddEntity(EnclosedArea* group, struct Entity* entity); // 0x8238B3A8
// Puts the split vehicle in the groups and boxes of groups (a world's enclosedAreas) that hold the vehicle.
void EnclosedAreas_AddSplitVehicle(InlineArray* groups, struct Entity* vehicle, struct Entity* split); // 0x8238B1C8
// The Xbox passes &world->enclosedAreas to both and reaches enclosedAreaSegments from it.
void EnclosedArea_Update(struct GameWorld* world, EnclosedArea* group); // 0x8238B5C0
void EnclosedAreaBox_Update(struct GameWorld* world, EnclosedArea* group,
                                  EnclosedAreaBox* box); // 0x8238B718

// A request on the 0xAA8 block's requests list: 0 plays a cutscene, 1 queues a dialog, 2 runs a script asset.
struct WorldScriptRequest
{
    uint32_t kind;     // 0x00
    uint32_t priority; // 0x04
    AssetId assetId;   // 0x08, what it names
};

// A world's block at 0xAA8, 0x48 bytes on the Xbox: what WorldScriptRequests_TakeNext starts and waits for.
struct WorldScriptRequests
{
    struct GameWorld* world; // 0x00, its world
    CutCam* cutCam; // 0x04, the cut camera script command 106 queued, until it's done
    InlineArray startedScripts; // 0x08, the script assets it started
    InlineArray requests;       // 0x1C, WorldScriptRequest requests, taken from the front
    struct Array* foundObjects; // 0x30, script command 118 compares its count with its argument
    WorldPad* movieSkipPad; // 0x34, the pad ScriptCommand_RunMovie attaches while a movie plays
    int32_t waitsOnScene;    // 0x38, set by script command 138 while the scene it waits on is open
    int32_t holdCount;       // 0x3C, nothing starts while it's set
    int32_t waitedDialogId;  // 0x40, the dialog being waited for, or -1
    int32_t waitsOnCutscene; // 0x44, set while a cutscene it started plays
};

// A world's block at 0x60, 48 bytes on the Xbox: four counters EntityGroupPauses_HoldOrRelease raises and drops.
struct EntityGroupPauses
{
    struct GameWorld* world; // 0x00, the world it's in
    int32_t holdCounts[4];   // 0x04, per group
    float releaseTimers[4];  // 0x14, per group; 0.5 once its counter drops to 0
    uint8_t unk24[0xC];
};

// An entry of the 0x90 block, 64 bytes on the Xbox; WorldTypeSettings_FindChallengeStartPlace finds it by challengeId or secondChallengeId.
struct ChallengeStartPlace
{
    Vec4 position;               // 0x00, the position Entity_ArriveForPendingChallenge moves the entity to
    float angles[3];             // 0x10, its angles
    int32_t hasPosition;         // 0x1C, the entity is only moved while set
    int32_t npcType;             // 0x20, the id the world's 0x89C entries match
    int32_t challengeFlag;       // 0x24, a game state flag script command 111 sets
    int32_t secondChallengeFlag; // 0x28, the flag command 111 sets on an entry already there
    AssetId challengeId;         // 0x2C
    AssetId secondChallengeId;   // 0x30
    uint32_t goalsId;            // 0x34
    uint32_t runningGoalsId;     // 0x38
    uint32_t doneGoalsId;        // 0x3C
};

// A world's block at 0x90. At most 12 entries fit before the world's 0x508.
struct WorldTypeSettings
{
    int32_t searchRangeCount; // 0x00, the entries of searchRanges in use
    struct
    {
        int32_t objectType; // 0x00, an object type
        uint16_t range;     // 0x04, script command 7's value
        uint8_t unk06[2];
    } searchRanges[12]; // 0x04
    int32_t noAttackTimeCount; // 0x64, the entries of noAttackTimes in use
    struct
    {
        int32_t objectType; // 0x00, an object type
        float time;         // 0x04, script command 8's value
    } noAttackTimes[12]; // 0x68
    int32_t stallTimeCount; // 0xC8, the entries of stallTimes in use
    struct
    {
        int32_t objectType; // 0x00, an object type
        float shortestTime; // 0x04, the least and most its actors' strategies set stallTime to
        float longestTime;  // 0x08
    } stallTimes[12]; // 0xCC
    uint8_t unk15C[4];
    int32_t npcChallengeCount; // 0x160, the entries in use
    uint8_t unk164[0xC];
    ChallengeStartPlace npcChallenges[12]; // 0x170
};

// An entry of a world's 0x7E0 list, 112 bytes on the Xbox: a message, copied by its type's size, then a count.
struct QueuedWorldMessage
{
    uint8_t message[0x60]; // 0x00
    int32_t stepsLeft;     // 0x60, the world steps left before 821C9910 posts the message
    uint8_t unk64[0xC];
};

// One of a world's turning parts, 32 bytes on the Xbox. The Xbox keeps frameModel and attachedModel as their
// instances' 0x54.
struct TurningPart
{
    ModelInstance* boneModel;     // 0x00, the instance whose bone it turns, if it has bones
    ModelInstance* frameModel;    // 0x04, else the instance whose frame it turns
    ModelInstance* attachedModel; // 0x08, an instance placed by the turned bone, or null
    int32_t frame;                // 0x0C, the frame
    int32_t bone;                 // 0x10, the bone
    float turnRate;               // 0x14, the turn rate, by the world clock
    uint32_t axis;                // 0x18, the axis: 0 x, 1 y, else z
    const Matrix44* afterTurn;    // 0x1C, applied after the turn when set
};

// At 0x1050 in a world.
struct TurningParts
{
    GameWorld* world;  // 0x00, the world
    InlineArray parts; // 0x04, TurningPart items
    InlineArray queuedMotions; // 0x18, QueuedPartMotion items TurningParts_RunQueuedMotions runs at load
};

// A motor change queued in a world's 0x1068 list, 20 bytes on the Xbox.
struct QueuedPartMotion
{
    int32_t kind;    // 0x00, 0: constraintName names the constraints; 1: assetId is the asset
    AssetId assetId; // 0x04
    float speed;     // 0x08
    union
    {
        uint32_t bone;   // 0x0C, kind 1
        float motorForce; // 0x0C, kind 0
    };
    uint32_t axis;             // 0x10
    const char* constraintName; // 0x14, the name; the Xbox keeps it in assetId
};

// 0x638 in a world: the groups WorldActorGroups_Update steers, 48 bytes each on the Xbox.
struct WorldActorGroups
{
    GameWorld* world;            // 0x00, the world
    InlineArray groups;          // 0x04, WorldActorGroup
    InlineArray avoidedEntities; // 0x18, Entity pointers
};

// 0x664 in a world: the cylinders LevelElementCylinderVolume_Run adds, 64 bytes each.
struct WorldCylinders
{
    GameWorld* world;      // 0x00, the world
    InlineArray cylinders; // 0x04 (0x668 in the world), LevelElementCylinderVolumeEntry
};

struct D3DSurface;
struct D3DVertexBuffer;
struct VolumeCloud;
struct VolumeCloudsFlatCloud;

// 0xB8 bytes from XMemAlloc, six of them at 0xC0 in VolumeClouds; 0x98 is 128 KB of its own.
struct VolumeCloudsCommandBuffer
{
    uint32_t magic; // 0x500009
    uint32_t references; // 1
    uint8_t unk08[0xC];
    uint32_t baseFlush; // 0xFFFF0000
    uint8_t unk18[0x80];
    void* memory;        // 0x98
    uint32_t memorySize; // 0x9C, its size
    uint8_t unkA0[0x18];
};

// 12 bytes from Mem_Alloc: a texture cached by asset id, in the lists at 0x12C to 0x134 of VolumeClouds.
struct VolumeCloudsTextureEntry
{
    AssetId textureId; // 0x00
    void* texture;     // 0x04, the D3DX texture at 0x12C and 0x130, the asset at 0x134
    VolumeCloudsTextureEntry* next; // 0x08, the next
};

// 0xCF0 in a world: the volumetric clouds VolumeClouds_AddCloud adds to.
struct VolumeClouds
{
    Vec4 color;        // 0x00, their colour
    D3DVertexShader* hullVertexShader;            // 0x10, "fxVolumeCloudsHullVertexShader"
    D3DVertexShader* tessellatedHullVertexShader; // 0x14, "fxVolumeCloudsTessellatedHullVertexShader"
    D3DVertexShader* initVertexShader;            // 0x18, "fxVolumeCloudsInitVertexShader"
    D3DPixelShader* initPixelShader;              // 0x1C, "fxVolumeCloudsInitPixelShader"
    D3DVertexShader* renderVertexShader;          // 0x20, "fxVolumeCloudsRenderVertexShader"
    D3DPixelShader* renderPixelShader;            // 0x24, "fxVolumeCloudsRenderPixelShader"
    D3DPixelShader* dilatePixelShader;            // 0x28, "fxVolumeCloudsDialatePixelShader"
    D3DPixelShader* blurPixelShader;              // 0x2C, "fxVolumeCloudsBlurPixelShader"
    D3DPixelShader* blendPixelShader;             // 0x30, "fxVolumeCloudsBlendPixelShader"
    D3DVertexShader* shadowVertexShader;          // 0x34, "fxVolumeCloudsShadowVertexShader"
    D3DPixelShader* shadowPixelShader;            // 0x38, "fxVolumeCloudsShadowPixelShader"
    D3DVertexShader* shadowBlendVertexShader;     // 0x3C, "fxVolumeCloudsShadowBlendVertexShader"
    D3DPixelShader* shadowBlendPixelShader;       // 0x40, "fxVolumeCloudsShadowBlendPixelShader"
    D3DVertexBuffer* cubeVertices;                // 0x44, a cube's 24 corners
    D3DSurface* colorSurface;                     // 0x48, 320x180
    D3DSurface* depthSurface;                     // 0x4C, 320x180 depth
    uint8_t colorTexture[0x34];                   // 0x50, a 320x180 D3DTexture header over the big post-process buffer
    uint8_t depthTexture[0x34];                   // 0x84, the depth one after it
    D3DSurface* shadowSurface;                    // 0xB8, 128x128
    D3DTexture* shadowTexture;                    // 0xBC, 128x128
    VolumeCloudsCommandBuffer* commandBuffers[6]; // 0xC0
    VolumeCloudsCommandBuffer* currentCommands; // 0xD8, the one in use; pass 1 moves it round the first three
    uint8_t unkDC[4];
    D3DViewport viewport;          // 0xE0, the device's when VolumeClouds_Init ran
    D3DSurface* blendSurface;      // 0xF8, g_tileColourTarget
    D3DSurface* blendDepthSurface; // 0xFC, g_tileDepthTarget
    D3DSurface* screenSurface;            // 0x100, g_screenColourTarget
    D3DSurface* screenDepthSurface;            // g_screenDepthTarget
    int32_t unk108;                // 0x108
    int32_t nextShadowBuffer;      // 0x10C, which of commandBuffers[3] to [5] VolumeClouds_Render records into next
    int32_t shadowFrames[3];       // 0x110, frameCount plus one when that buffer was recorded; -1 to start with
    uint8_t isLocked; // 0x11C, held while clouds are added
    uint8_t isReady;  // 0x11D, set once VolumeClouds_Init has run
    uint8_t unk11E[2];
    int32_t frameCount;    // 0x120
    VolumeCloud* clouds;              // 0x124, VolumeClouds_AddCloud's clouds, oldest first
    VolumeCloudsFlatCloud* scriptClouds;        // 0x128, VolumeClouds_AddFlatCloud's, newest first
    VolumeCloudsTextureEntry* cloudTextures;       // 0x12C, the clouds' D3DX textures
    VolumeCloudsTextureEntry* secondCloudTextures; // 0x130, likewise for their second ones
    VolumeCloudsTextureEntry* textureAssets;       // 0x134, texture assets
    TextureAsset* shapeNormalMap;          // 0x138, "fxVolumeCloudsCloudShapeNormalMap"
    float shadowRange;         // 0x13C, 600 to start with
    int32_t hasShadowSettings; // 0x140, script command 131 sets it with shadowStrength and darkestShadow
    float shadowStrength;              // 0x144
    float darkestShadow;              // 0x148
};

// A segment of a droplet's trail, 28 bytes from Mem_AllocZeroed, in screen space.
struct ScreenDropletSegment
{
    float startX; // 0x00, its start
    float startY; // 0x04
    float endX;   // 0x08, its end, which grows by speedX and speedY until the next segment starts
    float endY;   // 0x0C
    float speedX; // 0x10, how fast its end moves
    float speedY; // 0x14
    ScreenDropletSegment* next; // 0x18, the next
};

// A droplet running down the screen and the trail it leaves, 36 bytes on the Xbox.
struct ScreenDropletTrail
{
    int32_t viewport; // 0x00, the viewport it shows in
    float age;        // 0x04, its age
    float lifetime;   // 0x08, its life; it fades over the 1.5 seconds before that and goes 1.5 after
    float showAge;    // 0x0C, the age it shows from
    float growDelay;  // 0x10, how long after that it starts to grow
    float size;       // 0x14, its size
    uint32_t color; // 0x18, its colour, without alpha
    ScreenDropletSegment* segments; // 0x1C, its segments
    ScreenDropletTrail* next;       // 0x20, the next
};

// A splat on the screen, which stays where it is, 44 bytes on the Xbox.
struct ScreenDropletSplat
{
    int32_t viewport; // 0x00, the viewport it shows in
    float age;        // 0x04, its age
    float lifetime;   // 0x08, its life, as a trail's
    float showAge;    // 0x0C, the age it shows from
    float centerX;    // 0x10, its centre
    float centerY;    // 0x14
    float width;      // 0x18, the rest of its vertices
    float height;     // 0x1C
    float angle;      // 0x20
    uint32_t color; // 0x24, its colour, without alpha
    ScreenDropletSplat* next; // 0x28, the next
};

// One of the screen's splat lists, one per splat texture.
struct ScreenDropletSplatList
{
    float aspectRatio; // 0x00, ScreenDroplets_Create sets 0.63, 0.96 and 1 in turn
    int32_t splatCount;         // 0x04, how many
    ScreenDropletSplat* splats; // 0x08
};

// What ScreenDroplets_Draw draws a trail's segments with: a position, a u across it and a colour.
struct ScreenDropletTrailVertex
{
    float x;
    float y;
    float u;
    uint32_t color;
};

// What it draws the droplet at a trail's end with.
struct ScreenDropletEndVertex
{
    float x;
    float y;
    float u;
    float v;
    uint32_t color;
};

// A light probes asset's 0x04 block, 0x34 bytes.
struct LightProbesParams
{
    uint8_t unk00[4];
    float unk04;
    float unk08; // 0x08
    float unk0C;
    float unk10; // 0x10
    uint8_t unk14[3];
    uint8_t unk17;
    uint8_t unk18[3]; // 0x18
    uint8_t unk1B;
    float unk1C;
    float unk20; // 0x20
    float unk24;
    float unk28; // 0x28
    float unk2C;
    float unk30; // 0x30
};

// 0xE70 in a world, 4560 bytes on the Xbox; with isOn and isLoaded set, the GPU particles tint by baseRed, baseGreen
// and baseBlue.
struct LightProbes
{
    float baseRed; // 0x00, the first 0x70 bytes are the light probes asset's 0x1050
    uint8_t unk04[0x20];
    float baseGreen; // 0x24
    uint8_t unk28[0x20];
    float baseBlue; // 0x48
    uint8_t unk4C[0x24];
    uint8_t upperBaseLight[0x70]; // 0x70, the asset's 0x10C0
    uint8_t unkE0[0x70];
    struct GameWorld* world; // 0x150, the world
    int32_t isOn;           // 0x154
    int32_t probeCount;     // 0x158, the asset's 56-byte entries
    int32_t isLoaded;       // 0x15C
    int32_t gridPointCount; // 0x160, the asset's 16-bit values after them
    const uint8_t* probes; // 0x164, the asset's entries, at its 0x1140
    int32_t usesWorldLight;       // 0x168, set, the world's own light is used in place of the probes
    const uint16_t* probeIndices; // 0x16C, the 16-bit values
    const uint8_t* heights;       // 0x170, what follows them
    uint8_t unk174[0xC];
    uint8_t regions[0x1000]; // 0x180, the asset's 0x50
    int32_t regionCount;     // 0x1180, the asset's 0x4C
    float strengths[3];      // 0x1184, the asset's 0x40
    const struct LightProbesAsset* asset; // 0x1190, the asset
    LightProbesParams settings;           // 0x1194, the asset's 0x04; World_Create sets its defaults
    uint8_t unk11C8[8];
};

// A light probes asset (type 39), version 6.
struct LightProbesAsset
{
    int32_t version;            // 0x00, the version, 6
    LightProbesParams settings; // 0x04
    int32_t probeCount;     // 0x38, the 56-byte entries at probes
    int32_t gridPointCount; // 0x3C, the 16-bit values after them
    float strengths[3];     // 0x40
    int32_t regionCount;    // 0x4C
    uint8_t regions[0x1000];      // 0x50
    uint8_t baseLight[0x70];      // 0x1050
    uint8_t upperBaseLight[0x70]; // 0x10C0
    uint8_t unk1130[0x10];
    uint8_t probes[1]; // 0x1140, the entries, then the values, then the rest
};

struct D3DSurface;

// 0xF60 in a world: the "fxSSAO" shaders and two 640 by 360 targets with texture headers over their memory.
struct WorldAmbientOcclusion
{
    D3DVertexShader* vertexShader;   // 0x00, fxSSAOVertexShader
    D3DPixelShader* pixelShaders[5]; // 0x04: fxSSAOPixelShader, then ZConstruct, Dialate, Blur and Blend
    D3DSurface* colorSurface;        // 0x18
    uint8_t colorTexture[0x34];      // 0x1C, a D3DTexture header
    D3DSurface* secondSurface;       // 0x50
    uint8_t secondTexture[0x34];     // 0x54, a D3DTexture header after colorTexture's memory
};
// Made only when the shaders all load, though the ZConstruct shader isn't checked.
void WorldAmbientOcclusion_Init(WorldAmbientOcclusion* ssao); // 0x8232E488

// 0xC20 in a world: the droplets and splats on the players' screens, drawn over the scene. ScreenDroplets_Create makes
// it, with "screenDroplet" shaders and textures.
struct ScreenDroplets
{
    int32_t trailCount;  // 0x00, how many trails
    float sidewaysSpeed; // 0x04, a random value from -0.015 to 0.015
    ScreenDropletTrail* trails;           // 0x08
    ScreenDropletSplatList splatLists[3]; // 0x0C
    TextureAsset* trailTexture;         // 0x30, the trails' texture
    TextureAsset* endTexture;           // 0x34, the one of the droplets at their ends
    TextureAsset* splatTextures[3];     // 0x38, each splat list's
    D3DVertexShader* trailVertexShader; // 0x44, the trails' shaders
    D3DPixelShader* trailPixelShader;   // 0x48
    D3DVertexShader* endVertexShader;   // 0x4C, the droplets'
    D3DPixelShader* endPixelShader;     // 0x50
    D3DVertexShader* splatVertexShader; // 0x54, the splats'
    D3DPixelShader* splatPixelShader;   // 0x58
    ScreenDropletTrailVertex trailVertices[2000]; // 0x5C
    ScreenDropletEndVertex endVertices[400];      // 0x7D5C
};

// A body of a 0xCA4 instance set: its slot in the instance buffer and its Havok entity.
struct InstancedBody
{
    int32_t index; // 0x00
    void* entity;  // 0x04, the hkpEntity
    InstancedBody* next; // 0x08, the next
};

// Four of what the instances read per body: its position and its rotation as halves.
struct InstancedBodyVertex
{
    Vec4 position; // 0x00
    uint8_t unk10[8];
    uint32_t rotation[2]; // 0x18
};

// 0xCA4 in a world: a set of instanced bodies whose transforms 822F9DA0 copies each step.
struct InstancedBodySet
{
    InstancedBody* bodies;            // 0x00
    void* textureAsset;               // 0x04, the asset texture comes from
    void* secondTextureAsset;         // 0x08, secondTexture's
    struct D3DTexture* texture;       // 0x0C, drawn on sampler 0
    struct D3DTexture* secondTexture; // 0x10, drawn on sampler 1
    int32_t bodyCount;                // 0x14, the bodies drawn, a quad each
    uint8_t unk18[4];
    InstancedBodyVertex* vertices; // 0x1C, four per body
    void* vertexBuffer;     // 0x20, the vertex buffer holding vertices, 32 bytes a vertex
    InstancedBodySet* next; // 0x24, the next
};

struct FxBlobSetEntry;
struct FxBlobsInstanceEntry;
// A node of a world's 0xC24 list, 12 bytes on the Xbox.
struct WorldBlobsNode
{
    uint8_t unk00[4];
    struct FxBlobs* blobs; // 0x04
    WorldBlobsNode* next;  // 0x08, the next
};
// A world's blob sets, one per type in use, and the instances spawning into them (fx_blobs.h).
struct FxBlobsManager
{
    FxBlobSetEntry* sets;      // 0x00
    FxBlobsInstanceEntry* instances; // 0x04
};

struct GameWorld
{
    AssetId assetId;           // 0x00
    AssetId elementsId;        // 0x04, the elements to load, which the level script's command 78 sets
    AssetId highElementsId;    // 0x08, those whose ids go up by 10000, or 0
    int32_t stateAfterLoad;    // 0x0C, the state Level_FinishLoad is given once state 2 is done
    int32_t state;             // 0x10, its time only runs in state 1
    int32_t queuedStates[4];   // 0x14, states to enter, oldest first
    int32_t queuedStateCount;  // 0x24, how many
    int32_t stepStartState;    // 0x28, state as World_StepState started
    int32_t holdsQueuedStates; // 0x2C, the queued states wait while set
    int32_t isLoading;         // 0x30, likewise; set on entering state 2
    int32_t hasLoaded;         // 0x34, set once state 2 has finished the load
    uint8_t unk38[4];
    int32_t releasesBundles; // 0x3C, the "Slave" lobby clears it for the two test tracks, sets it for any other level
    int32_t isMapShown;           // 0x40, cleared with drawsDepthQuad
    int32_t drawsDepthQuad;  // 0x44, pass 0 first draws a depth-only quad while set, then clears it
    int32_t unk48;           // 0x48, 4 on entering state 2
    int32_t bufferIndex;     // 0x4C, flips each rendered frame and picks the drawLists list
    uint32_t frameIndex;     // 0x50, counts frames 0 to 3
    uint32_t lastFrameIndex; // 0x54, frameIndex's previous value
    int32_t levelNumber; // 0x58, Session_UpdatePresence's value for presence 4 when it is 1 to 8
    WorldPad* fixedPad; // 0x5C, the "Scene Fixed Pad"
    EntityGroupPauses holds;        // 0x60
    WorldTypeSettings typeSettings; // 0x90
    WorldLink actorSyncLists;        // 0x500, its next is the first ActorSyncList
    WorldLink sceneObjects;          // 0x508, its next (0x50C) is the first SceneListObject, linked through sceneLink
    WorldLink arrivingSceneObjects;  // 0x510, objects World_InsertArrivingSceneObjects moves to the 0x508 and 0x520 lists
    WorldLink remoteSceneObjects;    // 0x518, its next is the first object that isn't local, linked through remoteLink
    WorldLink steppedSceneObjects;   // 0x520, its next (0x524) is the first SceneListObject linked through updateLink
    WorldLink sceneObjectsToDestroy; // 0x528, its next is the first World_Update is to destroy, through destroyLink
    GameWorld* messageWorld;              // 0x530, handed to messageCallback; the 0x524 list is stepped in its time
    WorldMessageCallback messageCallback; // 0x534, called first by WorldMessages_Post
    GameWorld* unk538;               // 0x538, the world, set by World_Create
    int32_t unk53C;                  // 0x53C
    WorldPath* paths;                // 0x540, a list linked through next
    WorldObjectHolder* objectHolder; // 0x544
    uint8_t unk548[0x8];
    WorldBounds bounds; // 0x550
    Vec4 lowCorner;     // 0x610, the lowest corner of the world's bounds
    Vec4 highCorner;    // 0x620, the highest
    uint32_t flags; // 0x630, script command 4 sets it
    uint8_t unk634[4];
    WorldActorGroups actorGroups;    // 0x638, the block WorldActorGroups_Update works on
    WorldCylinders cylinders;        // 0x664, LevelElementCylinderVolume_Run's entries keep its address
    WorldEnvironment* environment;   // 0x67C, what WorldEnvironment_Apply applies
    WorldDepthOfField* depthOfField; // 0x680
    uint8_t unk684[0xC];
    GameWorld* gravityWorld;     // 0x690, the world itself; World_Update hands its hkpWorld gravity
    uint8_t unk694[0xC];
    Vec4 baseGravity;       // 0x6A0, scaled by gravityScale into gravity each step while gravityChanged is set
    Vec4 gravity;           // 0x6B0, handed to gravityWorld's hkpWorld while gravityChanged is set
    float gravityScale;     // 0x6C0, objective kind 36 keeps it as it sets up
    int32_t gravityChanged; // 0x6C4
    uint8_t unk6C8[8];
    WorldPhysics physics; // 0x6D0
    GameWorld* tearDownWorld;    // 0x7C0, the world itself
    uint32_t isTearingDown; // 0x7C4, the listener water checks are skipped while set
    WorldSetup setup; // 0x7C8
    LevelElementLists* elementLists; // 0x7D4, the level's elements
    ScriptEventList scriptEvents; // 0x7D8, the script events not consumed yet
    InlineArray queuedMessages; // 0x7E0, QueuedWorldMessage entries
    struct MultiplayerPads* multiplayerPads; // 0x7F4
    GameWorld* objectsWorld;     // 0x7F8, starts the block World_Update hands World_LateStepEntities
    InlineArray objects; // 0x7FC, WorldObjectEntry entries
    InlineArray shownEntities[3][2]; // 0x810, three lists per player slot of ShownEntityEntry entries
    InlineArray updatedObjects; // 0x888, WorldEntityObject pointers; World_Update empties it each frame
    union
    {
        InlineArray actorArray; // 0x89C, the entries, 12 bytes each on the Xbox
        struct
        {
            WorldActorEntry* actors;    // 0x89C, its first
            WorldActorEntry* actorsEnd; // 0x8A0, its end
        };
    };
    union
    {
        InlineArray playerActorArray; // 0x8B0, the entries, 12 bytes each on the Xbox
        struct
        {
            WorldPlayerActor* playerActors;    // 0x8B0, its first
            WorldPlayerActor* playerActorsEnd; // 0x8B4, its end
        };
    };
    union
    {
        EntityNode entityRootNode; // 0x8C4, the node the entities without a parent are under
        struct
        {
            EntityNode* unk8C4Pad[2];
            EntityNode* entityRoot; // 0x8CC, the root of the entity tree
        };
    };
    void* background; // 0x8D0, the background entity, the level's scenery
    WorldLink arrivingObjects; // 0x8D4, its next (0x8D8) is the first object waiting for World_InsertArrivingObjects
    WorldLink leavingObjects;  // 0x8DC, objects linked through removalLink; World_FreeLeavingObjects frees them
    uint8_t unk8E4[0x10];
    QueuedQuads* screenQuads; // 0x8F4
    int32_t drawsShadowTiles; // 0x8F8, set while the light's 16 shadow tiles are drawn, one a frame
    uint32_t drawsFarShadowTile;          // 0x8FC, script command 135 sets it with the two ranges after it
    float shadowDistanceLow;  // 0x900, the lower of the first range
    float shadowDistanceHigh; // 0x904, its higher
    float shadowScaleLow;     // 0x908, the lower of the second
    float shadowScaleHigh;    // 0x90C, its higher
    float shadowBiases[3];    // 0x910, the render buffer's per-cascade shadowConstant
    int32_t shadowTileColumn; // 0x91C, the next shadow tile's column
    int32_t shadowTileRow;    // 0x920, its row
    WorldQueries* queries; // 0x924, what World_Update hands WorldQueries_ClaimQuery
    ObjectGrid objectGrid;      // 0x928
    WorldNavigation navigation; // 0x9C0, World_Update posts it as a type-15 job
    GameWorld* navigationWorld;         // 0xA3C, the world itself
    WorldNavigation* currentNavigation; // 0xA40, navigation
    WorldPlayer players[4]; // 0xA44, per pad
    int32_t queuedPlayerElementCount;   // 0xA64, queuedPlayerElementIds's count
    uint32_t queuedPlayerElementIds[4]; // 0xA68, element ids script command 21 queues when its unk is clear
    LevelShapes levelShapes;            // 0xA78
    WorldScriptRequests scriptRequests; // 0xAA8
    SkyModels* skyModels; // 0xAF0
    InlineArray targets; // 0xAF4, 8-byte {TargetBox*, kind} items TargetBox_Create adds
    ParticleManager particles; // 0xB08, the block ParticleManager_UpdateModelEmitters and ParticleManager_UpdateModellessEmitters work on
    WorldClock clock;    // 0xB28; time only runs while stopTime isn't positive
    float stepTicks; // 0xB48, the ticks (300 a second) in this frame; whole on the Xbox, with the rest kept at 0xB4C
    CutscenePlayer* cutscenePlayer; // 0xB50
    CutCamQueue* cutCams; // 0xB54
    uint32_t audioWorkspace; // 0xB58, the level's audio workspace; meTickPath is handed its address
    WorldLink audioPaths; // 0xB5C, its next (0xB60) is the first WorldAudioPath, kept by falling path; World_Update
                      // hands each to meTickPath
    WorldMusic* music; // 0xB64
    WorldScripts scripts; // 0xB68
    WorldRenderer* renderer; // 0xBA4
    WorldDrawList* drawLists[2]; // 0xBA8
    uint32_t texturePoolSize;       // 0xBB0, the texture pools' size as the world was left, made again as it's active
    uint32_t texturePoolBlockCount; // 0xBB4, and their block count
    struct WorldParticleBuffer* particleBuffers; // 0xBB8, particle buffers pass 0 draws
    LevelWater* water; // 0xBBC, the water the listeners check against
    Array* padLists;      // 0xBC0, WorldPadList entries; the last is the one in use
    int32_t padListCount; // 0xBC4, the pad lists are only walked while set
    uint8_t unkBC8[8];
    WorldMovie movie;     // 0xBD0, its movie
    ScreenDroplets* screenDroplets; // 0xC20, the droplets on the players' screens
    struct WorldBlobsNode* blobSets; // 0xC24, blob sets, freed with the world
    WorldQuadLists* quadLists; // 0xC28, from WorldQuadLists_Create, made by the first VehicleParams_LoadAssets
    FxFog* fog;                   // 0xC2C
    EffectManager* effectManager; // 0xC30, its effect manager
    D3DVertexShader* unkC34; // 0xC34
    D3DPixelShader* unkC38;  // 0xC38
    uint8_t unkC3C[0x54];
    D3DVertexShader* unkC90; // 0xC90
    D3DPixelShader* unkC94;  // 0xC94
    D3DPixelShader* unkC98;  // 0xC98
    void* unkC9C;            // 0xC9C, a D3D resource
    void* unkCA0;            // 0xCA0, a D3D resource
    InstancedBodySet* instancedBodies;          // 0xCA4, the body instances, linked through next
    D3DVertexShader* instancedBodyVertexShader; // 0xCA8, drawing instancedBodies
    D3DPixelShader* instancedBodyPixelShader;   // 0xCAC, likewise
    FxMotionBlur motionBlur;                    // 0xCB0
    uint8_t unkCE8[8];
    VolumeClouds volumeClouds;   // 0xCF0
    uint8_t unkE3C[4];
    WorldRain rain; // 0xE40, the rain
    LightProbes* lightProbes; // 0xE70
    FxBlobsManager blobsManager; // 0xE74
    ChameleonEffect chameleon; // 0xE7C
    const void* collisionEffects; // 0xEA0, an asset naming the collision effects, 64 bytes a name
    uint8_t unkEA4[0xBC];
    WorldAmbientOcclusion ambientOcclusion; // 0xF60, the ambient occlusion's shaders and targets
    struct VolumetricDecalSet* decalEntries; // 0xFE8, the decal shader entries, newest first
    struct D3DVertexShader* decalCullShader; // 0xFEC, VolumetricDecals_Init's cull shader
    WorldWind wind;   // 0xFF0, the wind; 0x54 bytes and padding to 0x1050 on the Xbox
    TurningParts turningParts; // 0x1050, the block TurningParts_Update steps
    GameWorld* scatterWorld; // 0x107C, the world
    InlineArray scatterPatches; // 0x1080, ScatterPatch entries
    int32_t unk1094;            // 0x1094, 1 from World_Create
    uint32_t scatterVariant; // 0x1098, script command 148 sets it
    GhostBlocksEffect ghostBlocks; // 0x109C
    uint8_t unk10A8[8];
    WorldTextureStreaming textureGrid; // 0x10B0
    WorldReverb reverb;                // 0x1140, the reverb zones
    uint32_t reverbLevelsId; // 0x1160, script command 146 sets it with reverb's defaultReverb
    float* reverbLevels; // 0x1164, the level of each reverb
    InlineArray enclosedAreas;        // 0x1168, LevelElementEnclosedAreaBox_Run's 52-byte EnclosedArea entries
    InlineArray enclosedAreaSurfaces; // 0x117C, EnclosedAreaSurface entries
    InlineArray enclosedAreaSegments; // 0x1190, 64-byte EnclosedAreaSegment entries
    BundleOwner bundles;              // 0x11A4, the bundles it loaded
    GameWorld* pendingTaskWorld; // 0x15A8, the world itself
    struct WorldPendingTask* pendingTask; // 0x15AC, the task for its levelNumber, taken at load
    WorldLevel* level; // 0x15B0
};

// A world slot, 32 bytes on the Xbox.
struct WorldSlot
{
    uintptr_t requestKey; // 0x00, Level_Request's first argument
    GameWorld* world; // 0x04, the world, or null
    uint32_t isUnloading; // 0x08, set while it unloads; LevelLoad_Load then destroys it
    int32_t runsInBackground; // 0x0C, the world updates even while another slot is active
    uint32_t sceneId; // 0x10, script command 86 sets it on its world's slot
    class HavokBlockPool* havokPool; // 0x14, made with the first world, g_havokBlockPool too
    int32_t activatesOnLoad; // 0x18, set when the world becomes the active one once made
    int32_t stateAfterLoad;  // 0x1C, what World_Create gives the world's
};

constexpr int kWorldSlotCount = 4;

extern WorldSlot g_worldSlots[kWorldSlotCount];
extern WorldSlot* g_currentWorldSlot; // the slot being worked on
extern WorldSlot* g_activeWorldSlot;  // the active slot, while the others are walked
extern void (*g_worldsSteppedHook)(GameWorld* world); // after Game_Update steps the worlds; nothing sets it
extern void (*g_levelsUpdatedHook)(GameWorld* world); // after Levels_Update; nothing sets it

// What Levels_Update copies out of the active world's depthOfField.
extern float g_depthOfFieldRanges[5]; // flt_82D9B9D4 to flt_82D9B9E4
extern float g_depthOfFieldFadeEnd;
extern float g_depthOfFieldFadeStart;

// 0x82E0AF40: shader constants WorldEnvironment_Apply fills; only the fields it writes.
struct EnvironmentConstants
{
    Vec4 ambientColor;      // 0x000
    float ambientRed[16];   // 0x010, the ambient hemisphere's red SH coefficients
    float ambientGreen[16]; // 0x050, green
    float ambientBlue[16];  // 0x090, blue
    Vec4 scaledAmbientRed[2];   // 0x0D0, ambientRed's first four, scaled; both go to pixel constants 35 and 36
    Vec4 scaledAmbientGreen[2]; // 0x0F0, ambientGreen's; pixel constants 37 and 38
    Vec4 scaledAmbientBlue[2];  // 0x110, ambientBlue's; pixel constants 39 and 40
    Vec4 ambientRest;                // 0x130, pixel constant 41
    Vec4 fogColor;              // 0x140
    Vec4 waterFogColor;         // 0x150
    Vec4 otherWaterFogColor; // 0x160, (1, 0, 0, 1) from SoundEffects_Init
    Vec4 waterEffectColor;   // 0x170
    int32_t unk180;          // dword_82E0B0C0
    float fogAmount;         // 0x184, flt_82E0B0C4
    float desaturation;      // 0x188, flt_82E0B0C8
    float fogStart;          // 0x18C, flt_82E0B0CC
    float fogEnd;            // 0x190, flt_82E0B0D0
    float desaturateStart;   // 0x194, flt_82E0B0D4
    float desaturateEnd;     // 0x198, flt_82E0B0D8
    float waterFogValues[4]; // 0x19C, flt_82E0B0DC to flt_82E0B0E8
    uint8_t unk1AC[4];
    Vec4 lightDirection;              // 0x1B0
    Vec4 lightColor;                  // 0x1C0
    Vec4 secondLightColor;            // 0x1D0
    Vec4 secondLightDirection;        // 0x1E0
    WorldEnvironmentLightBoxes* lightBoxes; // 0x1F0, dword_82E0B130
};
extern EnvironmentConstants g_environmentConstants;

void Levels_Update(); // 0x821C55F0
void World_StepState(GameWorld* world); // 0x82268F78
void World_EnterQueuedState(GameWorld* world, int32_t state); // 0x82392610
void World_PauseSounds(GameWorld* world, bool pause);             // 0x82392A90
void SceneStream_Reset(WorldMusic* block);                          // 0x8239FEA8
// Makes a world for the level asset; state is what its stateAfterLoad starts as.
GameWorld* World_Create(const AssetId* id, int32_t state); // 0x8238F8D8
// Tears down what the world's objects, scripts and systems hold; the Xbox also passes world+0x7C0.
void World_TearDown(GameWorld* world); // 0x82391510
// Frees what World_Create made, then the world.
void World_Destroy(GameWorld* world); // 0x823903A8
void ScatterPatch_ReleaseResources(struct ScatterPatch* entry); // 0x8238DA10, releases what the entry holds
// Frees the world's GPU memory while another runs; next is the level being loaded, or null.
void World_OnLeaving(GameWorld* world, const AssetId* next); // 0x82392B60
void World_OnActivated(GameWorld* world);                    // 0x82392E80
void WorldPhysics_FinishStep(WorldPhysics* block, GameWorld* world);       // 0x821C9878
void WorldBorder_NotifyEscaped(WorldBorder* lists, GameWorld* world); // 0x8238DDD8
void WorldPhysics_FlushQueues(WorldPhysics* block, GameWorld* world); // 0x821BDA30
void WorldPhysics_StartStep(WorldPhysics* block, GameWorld* world, float frameTime); // 0x8224B3A8
extern uint8_t g_isWorldLoading; // set while a world is in state 2, when it's counted in g_pauseBlockCount
void World_Update(GameWorld* world);                                    // 0x822309B8
void World_InsertArrivingSceneObjects(GameWorld* world, GameWorld* insertWorld); // 0x8226B848
void World_InsertArrivingObjects(GameWorld* world);                           // 0x82268DD0
void WorldObjects_Update(WorldObjects* objects, float frameTime, int32_t index); // 0x82202B58
void WorldEnvironment_Apply(WorldEnvironment* environment);                   // 0x8226A858
void WorldEnvironment_UpdateBlend(WorldEnvironment* environment);             // 0x8238F378
void FxGravityGun_RemoveEntry(WorldEnvironment* environment, int32_t handle); // 0x8238F180
void WorldEnvironment_SwitchLights(WorldEnvironment* environment, int32_t id,
                                                int32_t value); // 0x8238F240
void SortedBoxes_Remove(SortedBoxes* block, int32_t index);                 // 0x822EDF50
// The light's handle, or -1 once all 80 entries are in use.
int32_t FxGravityGun_AddEntry(WorldEnvironment* environment, const Vec4* position, const Vec4* color,
                               float innerRadius, float radius, int32_t lightId); // 0x8238EFD8
// Places the handle's light by the transform, or by its bone of the instance; steps its colour change.
void WorldEnvironment_UpdateLight(WorldEnvironment* environment, int32_t handle, const Matrix44& transform,
                  struct ModelInstance* instance); // 0x821C1E38
// A box of the radius about the centre in a free slot, or -1 without one.
int32_t SortedBoxes_Add(SortedBoxes* block, const Vec4& center, int32_t kind, int32_t unk2, int32_t handle,
                             float radius); // 0x823533A0
void SortedBoxes_Move(SortedBoxes* block, int32_t slot, const Vec4& center, float radius); // 0x823534C0
extern float g_environmentColorScales[6]; // [4] and [5] scale the ambient hemisphere's top and bottom
void WorldEnvironment_FillAmbientConstants(float intensity);                            // 0x8226A9D8
void World_PreopenMovie(GameWorld* world, const AssetId* id); // 0x82393940
void World_PlayMovie(GameWorld* world, const AssetId* id, int32_t flag, bool loop); // 0x823937A8
bool World_PlayPreopenedMovie(GameWorld* world, int32_t flag, bool loop);                      // 0x82393A10
void World_StartMoviePlayback(GameWorld* world, int32_t intro, int32_t skip);       // 0x82393AF0
void World_StopMovie(GameWorld* world);                                             // 0x82393D00
void World_UpdateMovie(GameWorld* world);                                      // 0x8226A5B0, the level movie
void World_PauseMovie(GameWorld* world);                                         // 0x82393EF0
void World_ResumeMovie(GameWorld* world);                                         // 0x82393F98
struct Object;
Object* World_CreateObjectAt(GameWorld* world, const AssetId* id, const Vec4* position, const float* angles,
                             float scale, uint32_t gameRef, uint32_t staysAfterGame, uint32_t bodyStartsActive); // 0x82384028
Object* World_CreateObjectWithRotation(GameWorld* world, const AssetId* id, const Vec4* position,
                             const Vec4* rotation); // 0x82384248
void World_RemoveMatchingObjects(GameWorld* world, uint32_t groups, uint32_t types, bool all); // 0x823ACBD0
void Entity_QueueRemoval(Entity* entity);                                    // 0x823843C8
void EntityNode_QueueTreeRemoval(EntityNode* node, bool filtered, const Entity* root); // 0x823844A0
void Entity_RemoveWithChildren(Entity* entity, int32_t filtered); // 0x82384340, takes it and its children out
void SceneListObject_QueueDestroy(SceneListObject* object); // 0x82384910
void WorldPath_Destroy(WorldPath* entry);                       // 0x822CFFC0
bool Entity_AreCollisionEffectsHeld(Entity* entity);       // 0x822A2A98, whether the entity is held
void WorldBounds_Set(WorldBounds* box, const Vec4* low, const Vec4* high); // 0x8238BA98
WorldPadList* World_CurrentPadList(const GameWorld* world); // inlined: the last of padLists's elements

// Inlined: pushes a state on the world's stack unless it's already on top.
inline void World_PushState(GameWorld* world, int32_t state)
{
    const int32_t depth = world->queuedStateCount;
    if (depth > 0 && world->queuedStates[depth - 1] == state)
        return;
    world->queuedStates[depth] = state;
    ++world->queuedStateCount;
}
// Gives the first two disconnected pads, or null; true when there are none.
bool World_AreAllPadsConnected(GameWorld* world, WorldPad** first, WorldPad** second); // 0x82395658
void World_DetachPad(GameWorld* world, WorldPad* pad);                  // 0x82395568
WorldPadList* World_AttachPad(GameWorld* world, WorldPad* pad, const char* name, int32_t priority,
                              uint8_t worksUnderMenus);   // 0x82395468
void WorldMessages_Post(GameWorld* world, void* message); // 0x82384818, the Xbox passes world+0x508
void World_SendToObjectsOfType(GameWorld* world, void* message, int32_t type); // 0x82395100
void World_SendToObjects(GameWorld* world, void* message);              // 0x8220B828
// Takes four D3DCOLORs (r4, r5, r8 and r10), two angles and 13 floats; the world comes in r9.
void WorldEnvironment_OverrideLighting(WorldEnvironment* environment, uint32_t color0, uint32_t color1, const float* angles,
                   uint32_t color2, GameWorld* world, uint32_t color3, float f1, float f2, float f3,
                   float f4, float f5, float f6, float f7, float f8, float f9, float f10, float f11, float f12,
                   float f13); // 0x8226B1E8
void WorldPhysics_SplitIslands(WorldPhysics* block);               // 0x8238E848
void WorldObjectHolder_QueryWorld(WorldObjectHolder* objects); // 0x8225A2A0
void App_BroadcastWorldMessage(void* message);                 // 0x823AE938
extern const int32_t kBucketQueriesWorld[kWorldObjectBuckets];
WorldQuery* WorldQueries_ClaimQuery(WorldQueries* block);              // 0x8223A330
// Tests an audio occlusion query (an AudioOcclusionQuery) against the world.
void WorldQuery_TestAudioOcclusion(WorldQuery* entry, void* event); // 0x821DB5B0
extern int32_t g_placementShuffleCount; // g_placementShuffles's count; cleared when a world reaches state 2
extern int32_t g_placementSwapCount;    // g_placementSwaps's count; cleared with it
// Script command 42's queue: two halfword arguments an entry.
struct PlacementSwap // 0x82E0B628
{
    uint16_t firstElementId;  // 0x00
    uint16_t secondElementId; // 0x02
};
extern PlacementSwap g_placementSwaps[32];
// Script command 61's queue: ten halfword arguments an entry.
struct PlacementShuffle // 0x82E0B6AC
{
    uint16_t elementIds[10]; // 0x00
};
extern PlacementShuffle g_placementShuffles[4];
extern void (*g_worldLoadHook)(); // called when a world reaches state 2
void WorldSetup_BeginLoad(WorldSetup* block, GameWorld* world); // 0x82391A48

// A doubly linked list link; the list head is just one of these.
struct WorldPendingTaskLink
{
    WorldPendingTaskLink* previous; // 0x00, the previous link
    WorldPendingTaskLink* next;     // 0x04, the next
};

// 32 bytes on the Xbox. Pushed for a world's levelNumber when its level is destroyed.
struct WorldPendingTask : WorldPendingTaskLink
{
    int32_t levelNumber;    // 0x08, the world's
    InlineArray placements; // 0x0C, WorldPendingTaskPlacement
};

// 20 bytes: where an element's object was, for the world to put it back.
struct WorldPendingTaskPlacement
{
    uint32_t rotation;         // 0x00, the rotation, for Quaternion_Decompress32
    float position[3];         // 0x04, the position
    uint16_t elementIdAndKind; // 0x10, the element id in the low 13 bits; 0x6000 with id 0 is the others' frame
    uint16_t ageAndInFrame;    // 0x12, with 0x8000 set the position and rotation are in that frame
};
Vec4 Quaternion_Decompress32(const uint32_t* packed); // 0x8239F000
// Adds an entry to the task, its two words made of kind over the id and isInFrame over age.
void WorldPendingTask_AddPlacement(WorldPendingTask* task, const Vec4* position, const Vec4* rotation, uint32_t kind,
                          uint32_t isInFrame, uint32_t id, uint32_t age); // 0x8239EEB0

extern WorldPendingTaskLink g_pendingTasks; // the list head; its next (dword_82E0B5A8) is the first task
extern void (*g_worldScriptIdHook)(AssetId* id); // nothing sets it
extern void (*g_worldScriptHook)(void* script); // nothing sets it
extern void (*dword_82E0B5B8)(void* unk);        // nothing sets it
void WorldPendingTask_Destroy(WorldPendingTask* task); // 0x8239F0C0, unlinks and frees it
// Queues a task for the world's levelNumber and has the objects fill it; the Xbox passes world+0x15A8.
void World_SaveObjectPlacements(GameWorld* world); // 0x8239EDB0
// Frees the 0xB68 entries and the script events left, then resets the fade globals.
void World_FreeScripts(GameWorld* world); // 0x8239F660

struct WorldMessageSerialise : WorldMessage // objMsgId_Avatar_Serialise
{
    WorldPendingTask* task;
};
void WorldSetup_FinishLoad(WorldSetup* block, GameWorld* world); // 0x82391AF0
// The world load: resets the fade globals, builds the paths, physics and grids, and spawns the objects.
void WorldSetup_LoadWorld(WorldSetup* block, GameWorld* world); // 0x82391BA0
void World_SpawnPendingBackground(WorldBackground* background); // 0x823923C8
void World_CreateNuttyAcresBackgroundCollision(GameWorld* world);  // 0x82391F28
void World_DestroyNuttyAcresBackgroundCollision(GameWorld* world); // 0x823921E0
void World_LoadLevelLightProbes(GameWorld* world);  // 0x8238F5C8, the light probes
void World_LoadLightProbesFromAsset(GameWorld* world, const AssetId* id); // 0x8238F658
void World_CreateBackgroundObject(WorldBackground* background, const AssetId* model, const AssetId* animationId,
                                  const AssetId* animationEventsId); // 0x823924A0
void World_BeginSceneObjects(GameWorld* world); // 0x823848A0, Scene_Begin to the 0x524 objects
void World_BeginObjects(GameWorld* world); // 0x82394308, Scene_Begin to the 0x888 actors
void World_PrepareObjects(GameWorld* world); // 0x82394398, Scene_Prepare to the 0x888 actors

// Six 32-byte slots at 0x82DF0930 whose first word the world load clears; nothing else names them yet.
struct Struct82DF0930
{
    int32_t unk00;
    uint8_t unk04[0x1C];
};
extern Struct82DF0930 unk_82DF0930[6];
void World_RunLevelScript(GameWorld* world); // 0x8239F528, the level script and XUI package
void WorldScripts_ResetStack(WorldScripts* block, int32_t value);           // 0x823A16B8
bool WorldScriptRequests_Update(WorldScriptRequests* block); // 0x8225F138, true while it waits or scripts run
bool World_RunScripts(GameWorld* world);             // 0x8225F288, true once a script ended
void ScriptConditions_Test(Array* conditions, GameWorld* world); // 0x8225F4B8
bool WorldScriptRequests_TakeNext(WorldScriptRequests* block); // 0x8225F690, true when a request was taken and done
// Ask for a script asset to run, or a dialog to queue, and take the first request; the lowest priority goes first.
bool WorldScriptRequests_RequestScript(WorldScriptRequests* block, const AssetId* id, int32_t priority); // 0x82399958
bool WorldScriptRequests_RequestDialog(WorldScriptRequests* block, const AssetId* id, int32_t priority); // 0x823999D0
int WorldScriptRequest_ComparePriority(const void* a, const void* b); // 0x82399A48, a qsort callback by priority
bool World_CanTakeScriptRequest(const GameWorld* world);  // 0x823998F0, true while nothing holds requests back
void World_PushScript(GameWorld* world, void* script, int32_t keep); // 0x823A15F8
void World_PushScriptOnNewStack(GameWorld* world, void* script, int32_t value); // 0x823A1658
void WorldScriptRequests_NoteStartedScript(WorldScriptRequests* block, void* script, const AssetId* id); // 0x82399828
extern AssetId g_terroriumAct3LightSetupId; // aid_script_banjox_lightsetup_terrorium_act3_main
void AssetId_FromName_aid_script_banjox_lightsetup_terrorium_a(); // 0x82CF1740
bool LevelScript_SupportsScript(LevelScript* script, const AssetId* id);              // 0x8252D6F8
void WorldObjectHolder_SendMessage(WorldObjectHolder* objects, void* message); // 0x8238B010
void WorldObjectHolder_HoldAsset(WorldObjectHolder* objects, void* asset);  // 0x8238B0E8
// Makes a world's objectHolder: its object lists, held assets, overlay textures and "effect_sfx" cues.
WorldObjectHolder* WorldMaterials_Create(GameWorld* world); // 0x8238AB30
void WorldObjectHolder_Destroy(WorldObjectHolder* objects); // 0x8238ACC8, deletes its objects and frees it
void World_AnnounceBodyRemoval(GameWorld* world, void* body);                  // 0x8238EA20
void WorldPhysics_RemoveBody(WorldPhysics* block, GameWorld* world, void* body, int32_t unk); // 0x8238E990
void WorldPhysics_AddBody(WorldPhysics* block, void* body, int32_t startsInactive); // 0x8238E8E8
void WorldPhysics_RemoveAction(WorldPhysics* block, void* action);                       // 0x8238EAB0
// A phantom still queued to be added just leaves the queue; one in a world is queued to go, or taken out at once
// with unk.
void WorldPhysics_AddPhantom(WorldPhysics* block, void* phantom, int32_t now);         // 0x8238EB08
void WorldPhysics_RemovePhantom(WorldPhysics* block, void* phantom, int32_t immediately); // 0x8238EB90
void BreakOffPartsRegistry_RemoveBody(BreakOffPartsRegistry* block, void* body);       // 0x8233CAC0
void BreakOffPartsRegistry_ReleaseAllParts(BreakOffPartsRegistry* bodies, GameWorld* world); // 0x8233D748
bool* hkMap_hasKey(bool* out, HavokMap* map, void* key);                  // 0x8233D8E8
// Breaks the part at the shape key off the body into the hkpWorld, with what it holds up; gives its body, or null.
void* BreakOffPartsRegistry_BreakOffPart(BreakOffPartsRegistry* block, void* body, int32_t key); // 0x8233D498
void ParticleEmitters_FreeParticlesWithBody(ParticleManager* emitters, void* body); // 0x8232BC38
void ParticleEmitter_FreeParticle(ParticleEmitter* emitter, Particle* particle);  // 0x82327DE0

// The particle emitters' updates, in game/particles.cpp.
void ParticleManager_UpdateModelEmitters(ParticleManager* emitters);          // 0x821BB5F0, the emitters whose model is made
void ParticleManager_UpdateModellessEmitters(ParticleManager* emitters); // 0x8226D238, the others
void ParticleEmitterTable_DestroyAt(ParticleEmitterTable* table, int32_t index);           // 0x82325280
void ParticleEmitter_ReleaseAssets(ParticleEmitter* emitter);                  // 0x82325490
void ParticleEmitter_UpdateModel(GameWorld* world, ParticleEmitter* emitter); // 0x82327948
void ParticleEmitter_UpdateParticles(GameWorld* world, ParticleEmitter* emitter, float time); // 0x82327078
void AudioEmitter_Release(AudioEmitterHandle* sound, bool stop, int32_t unk);              // 0x8239F790
bool ParticleEmitter_Update(GameWorld* world, ParticleEmitter* emitter, float time); // 0x82327330, false once done
void ParticleEmitter_FollowAttachment(ParticleEmitter* emitter, float time);                   // 0x82326AD8
void ParticleEmitter_SpawnParticle(GameWorld* world, ParticleEmitter* emitter, float time); // 0x82327248
void AudioEmitter_SetPosition(AudioEmitterHandle* sound, const Vec4* position);                // 0x82204B98
void Particle_Init(Particle* particle);                                                     // 0x82327A68
void ParticleEmitter_StartParticleFrames(ParticleEmitter* emitter, Particle* particle);               // 0x82327C18
void ParticleEmitter_PlaceParticle(ParticleEmitter* emitter, Particle* particle, GameWorld* world); // 0x82326FC8
void ParticleEmitter_PickSpawnPoint(const ParticleEmitter* emitter, Vec4* out);                 // 0x82326CD8, a spawn point
void ParticleEmitter_PickSpawnVelocity(const ParticleEmitter* emitter, const Vec4* position,
                                Vec4* out); // 0x82326680, a spawn velocity
void ParticleEmitter_JitterPoint(const ParticleEmitter* emitter, Vec4* point);                      // 0x823269C8
bool ParticleEmitter_UpdateParticle(GameWorld* world, Particle* particle, float time, int32_t* hit,
                                    int32_t* hits); // 0x8232B170, false once it's done
void ParticleColorFade_Update(ParticleColorFade* fade, float time);                         // 0x8232B878
Vec4 HavokRigidBody_GetCurrentPosition(void* body);                                                      // 0x8234ABB0
HavokReferencedObject* RigidBody_CreateFixed(const HavokReferencedObject* shape, void* owner, float friction,
                                             float restitution, const Vec4& position, const Vec4& rotation); // 0x8234ABF8
void HavokRigidBody_GetCurrentPositionAndRotation(void* body, Vec4* position, Vec4* rotation); // 0x8221CFC8, both at the world's current time
struct HavokMassProperties;
HavokReferencedObject* RigidBody_CreateDynamic(const HavokReferencedObject* shape, void* owner, uint32_t filterInfo,
                                               const HavokMassProperties* mass, float friction, float restitution,
                                               const Vec4& position, const Vec4& rotation); // 0x8234ACD8
bool Particle_Move(GameWorld* world, Particle* particle, int32_t* events, float time); // 0x823243B0
bool World_SweepParticle(GameWorld* world, const Vec4* from, Vec4* to, float radius); // 0x82324168
bool Particle_ClipMoveToNearPlane(const Vec4* from, Vec4* to, Vec4* normal);                // 0x823A8200
void Particle_Bounce(Particle* particle);                                               // 0x82324240, a bounce
void Particle_GetHitPlacement(const Particle* particle, Vec4* position, float* angles);          // 0x8232A738
int32_t ParticleManager_SpawnFromAsset(ParticleManager* emitters, const AssetId* asset,
                                       ParticleSpawnParams* params); // 0x8232BD18
extern float g_lastHitSoundTime;
void ParticleEmitter_PlayHitEffects(GameWorld* world, ParticleEmitter* emitter, Particle* particle,
                                bool useSecondCue); // 0x823265B0
void World_SpawnParticleEffect(GameWorld* world, const AssetId* effect, const Vec4* position); // 0x823A9218
bool World_EndLastEmitterWhenDone(GameWorld* world, float time);                               // 0x823A93D8
int32_t Particle_RunHitScript(GameWorld* world, Particle* particle);                // 0x8232A7E8
void* World_PlayCue(GameWorld* world, const uint32_t* cue, const Vec4* position, const Vec4* direction,
                    float volume); // 0x8239F850
void Particle_RemoveRigidBody(GameWorld* world, Particle* particle);  // 0x82327E48
void Particle_CreateDebrisRigidBody(Particle* particle, void* asset); // 0x823248E8, asset is a HavokAsset
// Particle_RunScript's 7006 condition 1 lets a particle on while its fall is no faster than this; -20 at start.
extern float g_particleFastFallSpeed;
bool Particle_IsScriptConditionMet(const Particle* particle, const void* record);  // 0x82329930, a 7006 condition
void ParticleColorFade_SetTargetRgb(ParticleColorFade* fade, uint8_t r, uint8_t g, uint8_t b,
                                    float time);                                   // 0x8232BAB8
void Particle_SetSpin(Particle* particle, const float* angles);       // 0x82324838
void Particle_StartOscillation(Particle* particle, const Vec4* phases, int32_t random, const Vec4* speeds,
                                  const Vec4* low, const Vec4* high);            // 0x8232B370
void Particle_StartAngleRanges(Particle* particle, const float* start, int32_t random, const float* speeds,
                                  const float* low, const float* high);          // 0x8232B570
bool Particle_RunScript(Particle* particle, const void** script);                // 0x82329A50
const void* ParticleDef_FindChunk(const void* record, int32_t type);              // 0x82326538
bool Multiplayer_HasTooManyObjects();                                                       // 0x823589D8
ParticleEmitter* ParticleEmitter_CreateInFreeSlot(ParticleManager* emitters, const void* record, void* script,
                                                  const Vec4* position, const float* angles); // 0x82325820
ParticleEmitter* ParticleEmitter_Create(ParticleManager* emitters, void* script, const AssetId* id,
                                        uint16_t count, const Vec4* position, const float* angles); // 0x82324C08
void ParticleEmitter_SetScript(ParticleEmitter* emitter, void* script, const AssetId* id); // 0x82324A38
void ParticleEmitter_Destroy(ParticleEmitter* emitter, bool force);               // 0x82324D50
const float* OptionalVector3_GetOrZero(const ParticleSpawnParams* params);        // 0x822D7CA8
struct TextureAsset;
uint32_t ParticleEmitter_SetTextures(ParticleEmitter* emitter, TextureAsset* texture, void* texture2, float speed,
                                    float variance, uint32_t depthMode, int32_t mode, int32_t randomStart,
                                    int32_t facesCamera, int32_t flag100, int32_t flag200, int32_t flag400,
                                    uint32_t highlightColour, float highlightPower, int32_t usesSpatialTexture, float spatialSize, float unk180,
                                    int32_t flag20000); // 0x82325558, returns lastFrame
void ParticleEmitter_CreateDrawObject(ParticleEmitter* emitter, GameWorld* world, void* texture, void* texture2,
                                float unk16C, uint32_t secondColour, int32_t flag1000); // 0x82325758
bool ParticleManager_RunEmitterScript(ParticleManager* emitters, ParticleEmitter* emitter, const void** script,
                         void* scriptAsset, void* texture, void* texture2,
                         const ParticleSpawnParams* params); // 0x82325940, false when it can't make the emitter
bool AudioEmitter_IsPlaying(AudioEmitterHandle* sound);                            // 0x82211450
void* AudioEmitter_PlayCue(const uint32_t* workspace, AudioEmitterHandle* sound, const uint32_t* cue,
                           Entity* entity, int32_t index, const Vec4* position, const Vec4* direction,
                           float volume); // 0x82261608
void avatar_UpdateModelLightTransforms(Entity* entity);              // 0x822B0A68
void EntityNode_UpdateTreeModelLights(EntityNode* node, GameWorld* world); // 0x82395370
void EntityNode_StepTree(EntityNode* node, GameWorld* world); // 0x823952C0
void TurningParts_Update(TurningParts* block);                    // 0x822683B0
struct ModelInstanceAttachment;
void ModelInstanceAttachment_MarkTreeTurning(ModelInstanceAttachment* attachment); // 0x82397C70
void TurningParts_AddMatchingAttachments(TurningParts* block, ModelInstance* instance, const AssetId* id, float value,
                         uint32_t bone, uint32_t axis, const Matrix44* postMatrix); // 0x82397900
// While immediately is clear it queues a kind 1 item on the block's queuedMotions instead.
void TurningParts_TurnModel(TurningParts* block, const AssetId* id, float value, uint32_t bone,
                                         uint32_t axis, bool immediately); // 0x82397840
void TurningParts_RunQueuedMotions(TurningParts* block, GameWorld* world); // 0x82397758
void World_ApplyVelocityMotorToNamedConstraints(GameWorld* world, const char* name, float targetVelocity,
                                                float maxForce); // 0x82397A28
Object* World_CreateObjectFromParams(const AssetId* id, GameWorld* world); // 0x823849B8, makes the object the asset names
void avatar_RemovePhysicsPartsById(Entity* entity, const ModelInstanceAttachment* attachment); // 0x822ADD10
void ModelEffects_StartByName(GameWorld* world, ModelInstance* model, const char* name, float unk); // 0x823A8DB8
void SkyModels_Update(SkyModels* block);                      // 0x821CFAE8
FxFog* FxFog_Create(GameWorld* world); // 0x8231DE60
void FxFog_Destroy(FxFog* fog);        // 0x8231DBB8, frees it
void SkyModels_SetModel(SkyModels* block, int32_t index, const AssetId* id, float value,
                                 int32_t marksStencil); // 0x8239FBB0, the Xbox's r6 is unused
void SkyModels_SetSpinRates(SkyModels* block, int32_t index, const float* rates); // 0x8239FC90
bool World_IsOnScatterPatch(GameWorld* world, const Vec4& point); // 0x821B57F8, takes its 0x107C on the Xbox
void LevelPusher_SplashWater(LevelPusher* object);      // 0x825376C8
Vec4 LevelPusher_GetCastDirection(LevelPusher* object, uint32_t index); // 0x82536B18, a direction
void LevelPusher_UpdatePlacement(LevelPusher* object);        // 0x82537280, placement and inversePlacement
void LevelPushers_Update(WorldLevel* level); // 0x821BE770, takes the level's 0x1B34 on the Xbox
// The entry's box: the larger of nearRadius and farRadius over root 2 either way of its axis, length along it.
void LevelPusher_GetAabb(const LevelPusher* object, Vec4* min, Vec4* max); // 0x825378C8
// Whether the point, through the matrix, is in the cone along y from 0 to height whose radius runs from bottom to top;
// falloff is 1 at its base and 0 at its tip.
bool LevelPusher_IsPointInCone(const Vec4* point, const Matrix44* matrix, float bottom, float top, float height,
                              float* falloff); // 0x825375F8
// Whether a pusher's phantom overlaps the body, other than one pushing the body's own entity. Both take the level's
// 0x1B34 on the Xbox.
int32_t LevelPushers_HasBodyInside(WorldLevel* level, void* body); // 0x82536230
int32_t LevelPushers_GetPushAtPoint(WorldLevel* level, void* body, const Vec4* point, Vec4* out,
                                      float lead); // 0x82232750
// Makes a point at the position and rotation and adds it to the level's keptPushers, or pushers without isKept.
LevelPusher* LevelPusher_Create(WorldLevel* level, int32_t unk, float strength,
                                                     float length, float nearRadius, float farRadius, Entity* entity,
                                                     void* body, const Vec4& position, const Vec4& rotation,
                                                     int32_t isActive, int32_t isKept, int32_t unk9); // 0x82536018
void WorldPlayers_UpdateGroundSpeeds(WorldPlayer* pads, GameWorld* world); // 0x821BE148
void LevelGame_Step(WorldLevel* level); // 0x821BD590, takes the level's 0x1B60 on the Xbox
void LevelGame_StepBeginTransition(WorldLevel* level); // 0x82500648, state 2
void LevelGame_CreateNetGame(WorldLevel* level); // 0x825006F0, state 3
void LevelGame_SetState(WorldLevel* level, uint32_t state); // 0x824FEDD8, enters the state
void LevelGame_StepPrepareLevel(WorldLevel* level); // 0x82500780, state 4
void LevelGame_StepTransitionOut(WorldLevel* level); // 0x82503978, state 20
void LevelGame_StepEndMovie(WorldLevel* level); // 0x82503E90, state 17
void LevelGame_StepEndTransitionIn(WorldLevel* level); // 0x82503B98, state 22
void LevelGame_StepTransitionIn(WorldLevel* level); // 0x825014D8, state 10
void LevelGame_StepWaitForPlayersDone(WorldLevel* level); // 0x82503770, state 15
void LevelGame_StepWaitForEndCountdowns(WorldLevel* level); // 0x82507EF8, state 19
void LevelGame_SpawnPlayers(WorldLevel* level); // 0x824FCE00, state 5
// Fills a player value's end entry: has, place, score, event 113's pair, time, hasFinished and isInRound.
void WorldLevel_GetPlayerResult(WorldLevel* level, int32_t value, bool* has, int32_t* place,
                                     int32_t* score, int32_t* pair, float* time, bool* hasFinished,
                                     bool* isInRound); // 0x824FEC30
// The Xbox's r5 is unused.
void ScriptEvents_Add(ScriptEventList* list, const void* message, const Vec4* position, float lifetime,
                         float radius); // 0x82394020
struct HavokCharacterRigidBody;
void hkpCharacterRigidBody_setLinearVelocity(HavokCharacterRigidBody* body, const Vec4* target, float time); // 0x82223D10
void LevelPusherPhantom_RemoveEntity(class LevelPusherPhantom* phantom, void* body); // 0x82351458, takes it off
void LevelPusherPhantom_SetReferenceBody(class LevelPusherPhantom* phantom, void* body); // 0x82351370, sets referenceBody
void EntityNode_LateStepTree(EntityNode* node, GameWorld* world); // 0x82394418
void World_LateStepEntities(GameWorld** block);                  // 0x8221EFE8, the world's 0x7F8 block
// The Xbox passes world+0x7F8 to both.
void World_FreeLeavingObjects(GameWorld* world, bool force);                  // 0x821BE050
void World_RemoveObject(GameWorld* world, WorldEntityObject* object); // 0x82394530
void TreeNode_RemovePromoteChildren(EntityNode* node);                             // 0x822EE020
void Audio_StopEntitySoundsInWorkspace(const Entity* entity, uint32_t workspace);               // 0x82B48C00
void World_UpdateMusic(GameWorld* world);                      // 0x821E2D58
bool WorldMusic_UpdateTrack(GameWorld* world, WorldMusic* block, int32_t index); // 0x823A0410
void WorldMusic_UpdateTrackZone(GameWorld* world, WorldMusic* block, int32_t index); // 0x823A0138
void WorldMusic_DuckStacks(WorldMusic* block, bool duckA, bool duckB, int32_t index); // 0x823A0568
void WorldMusic_UnduckStacks(WorldMusic* block, bool a, bool b); // 0x823A0708
int32_t WorldMusic_PopTrack(WorldMusic* block, int32_t* stack, int32_t* depth); // 0x823A0040
int32_t WorldMusic_PushMusic(WorldMusic* block, const uint32_t* cue, float volume,
                           uint8_t duckA); // 0x821ECEB8
int32_t WorldMusic_PushBackground(WorldMusic* block, const uint32_t* cue, float volume); // 0x8239FF98
void WorldMusic_AddZoneCue(WorldMusic* block, const uint32_t* cue, uint32_t zoneId,
                                uint32_t source); // 0x823A0870
