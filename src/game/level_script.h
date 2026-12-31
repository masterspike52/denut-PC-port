#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>

#include "core/math.h"
#include "game/fixed_pool.h"
#include "game/replay_recorder.h"

struct LevelScript;
struct GameWorld;

// An event scripts wait for; 12 bytes on the Xbox.
struct ScriptEvent
{
    int32_t type;
    uint32_t assetOrId;  // 0x04
    uint32_t secondWord; // 0x08
};

// A link of a world's script event list. The list itself is a link whose next is the first node.
struct ScriptEventLink
{
    ScriptEventLink* prev;
    ScriptEventLink* next;
};
using ScriptEventList = ScriptEventLink;

// A node of a script event list, from Mem_Alloc; 144 bytes on the Xbox.
struct ScriptEventNode
{
    ScriptEventLink link;
    uint32_t unk08;
    uint32_t unk0C;
    ScriptEvent event;   // 0x10, the start of the message ScriptEvents_Add copies by its type's Xbox size
    uint8_t unk1C[0x54];
    Vec4 position;      // 0x70, the position it was posted with
    float lifeTime;     // 0x80
    float hearingRange; // 0x84
    uint8_t unk88[8];
};

constexpr int32_t kScriptEvent159 = 159; // the event types the conditions and Script_FilterEvent look for
constexpr int32_t kScriptEventPlayerTalkedToNpc = 160;
constexpr int32_t kScriptEventGhoulyTriggered = 161;

// The inlined searches and removal of the event list nodes.
ScriptEventNode* ScriptEvents_Find(const ScriptEventList* list, int32_t type);
ScriptEventNode* ScriptEvents_FindNext(const ScriptEventNode* node);
void ScriptEvents_Remove(ScriptEventNode* node);

constexpr int32_t kScriptHandleCue = 2; // the entry type audio cues use
constexpr int kScriptHandleTypes = 5;
constexpr int kScriptHandlePools = 24;
constexpr int32_t kScriptHandlePoolCamera = 20; // ScriptHandleKind_GetTransform gives the first player's camera

// An entry of kScriptHandleKinds, one per handle pool; 28 bytes on the Xbox.
struct ScriptHandleKind
{
    const uint32_t* kindId;               // 0x00, what ScriptHandles_Add stores in a new entry's kindId
    uint8_t countsAs[kScriptHandlePools]; // 0x04, set for this kind and the kinds it counts as
};

extern const uint32_t kScriptHandleKindIds[kScriptHandlePools]; // the Xbox vtable address each kind's kindId holds
extern const ScriptHandleKind kScriptHandleKinds[kScriptHandlePools];

// One entry of a level script's handle table; only the fields the decompiled code writes.
struct ScriptHandle
{
    uint32_t inUse;     // 0x00, set while the entry is in use
    uint32_t pool;      // 0x04, the pool it came from
    uint32_t id;        // 0x08, the id the script knows it by
    void* key;          // 0x0C, its key; 32 bits on the Xbox
    int32_t type;       // 0x10, its type: the map it is in
    const void* kindId; // 0x14, its pool's ScriptHandleKind::kindId
    union
    {
        struct
        {
            uint32_t sentVehicleHandleId; // 0x18, a block's: its vehicle's, as LevelScript_RecordBlockPlacement last sent it
            uint32_t sentDamageStage;     // 0x1C, a block's: its own, as vehicleBlock_RecordDamageStage last sent it
            Vec4 sentPosition; // 0x20, the position ScriptHandleKind_SendCurrentTransform last sent
            Vec4 sentRotation; // 0x30, the rotation it last sent
            uint8_t unk40[0x20];
            float sentTime; // 0x60, the world time it sent them at
        };
        struct
        {
            uint32_t effectType;        // 0x00, 0x18, the target's
            uint8_t packedValues[0x45]; // 0x04, 0x1C, the counts and values 8252FAA0 packed
        } named; // pools 13 and 21, which have no transform
    };
    union
    {
        struct
        {
            uint8_t forcesSend; // 0x64, set by ScriptHandleKind_SendCurrentTransform when called with 0
            uint8_t sendsOnce;  // 0x65, LevelScript_RecordTransforms sends the transform once while it's set
            uint8_t wasSent;    // 0x66, set once LevelScript_RecordTransforms sent the transform this frame
            uint8_t unk67[9];
        };
        struct
        {
            float sentValue;    // 0x00, 0x64, the target's secondFade last sent
            float sentTime;     // 0x04, 0x68, the world time it was sent at
            float sendInterval; // 0x08, 0x6C, the least time between sends
        } screenBlur; // pool 21's
    };
    union
    {
        struct // the cue kinds
        {
            uint32_t cue; // 0x70, the cue
            uint8_t unk74[0xC];
            Vec4 cuePosition;    // 0x80, (-1, -1, -1, -1) when not given
            Vec4 cueDirection;   // 0x90, likewise
            float startVolume;   // 0xA0, the volume
            uint32_t workspace;  // 0xA4, the audio workspace
            int32_t sliderCount; // 0xA8, the sliders named in sliderNames
            char sliderNames[6][0x40]; // 0xAC
            float sliderSentTimes[6];  // 0x22C, per slider: the world time LevelScript_RecordCueSlider last recorded it, or -1
        };
        struct
        {
            uint8_t isRecorded;     // 0x00, 0x70, a keyframe records it while set
            uint8_t unk01[3];
            uint32_t effectAsset;    // 0x04, 0x74
            uint8_t unk08[8];
            uint8_t spawnBlock[0x100]; // 0x10, 0x80
            uint8_t heldBySpawner;    // 0x110, 0x180
            uint8_t unk111[3];
            uint32_t effectFlags;      // 0x114, 0x184
            uint32_t colourAsset;      // 0x118, 0x188
            float duration;            // 0x11C, 0x18C
            int32_t attachmentPath[3]; // 0x120, 0x190, the path from the model to the effect's, -1 past its end
            float paramSentTimes[3];   // 0x12C, 0x19C, the world time each of spacedParams was last recorded, -1 never
            int32_t spacedParams[3];   // 0x138, 0x1A8, the parameters whose records are spaced out
            int32_t spacedParamCount;  // 0x144, 0x1B4, how many of spacedParams are used
            uint8_t wasForced;         // 0x148, 0x1B8
            uint8_t unk149[3];
            uint32_t ownEffectType;   // 0x14C, 0x1BC
        } effect; // pool 10's, an effect
        struct
        {
            uint32_t bone;    // 0x00, 0x70, its MovingPart's
            uint8_t unk04[0xC];
            uint8_t pathWasLookedFor; // 0x10, 0x80, set once attachmentPath was looked for
            uint8_t pathWasFound;     // 0x11, 0x81, set when it was found
            uint8_t unk12[2];
            int32_t attachmentPath[3]; // 0x14, 0x84, the path from the entity's model to its MovingPart's attachment
            uint8_t isAdded;           // 0x20, 0x90, set when it's added
            uint8_t unk21[0xF];
            Vec4 position; // 0x30, 0xA0, the position ScriptHandleKind_GetTransform gives
            Vec4 rotation; // 0x40, 0xB0, the rotation
        } movingPart; // kScriptHandleKindIds word 5's, pool 7's
        struct
        {
            uint32_t bone;   // 0x00, 0x70, its MovingPart's
            uint8_t unk04[0xC];
            uint8_t pathWasLookedFor; // 0x10, 0x80, set once attachmentPath was looked for
            uint8_t pathWasFound;     // 0x11, 0x81, set when it was found
            uint8_t unk12[2];
            int32_t attachmentPath[3]; // 0x14, 0x84, the attachment path, as movingPart's
        } movingPartBone; // word 16's
        struct
        {
            Vec4 position;         // 0x00, 0x70, the position ScriptHandleKind_GetTransform gives
            Vec4 rotation;         // 0x10, 0x80, the rotation
            uint32_t hasTransform; // 0x20, 0x90, cleared when a keyframe adds it; while clear it gives none
        } ragdollBody; // word 23's
        struct
        {
            uint32_t bone; // 0x00, 0x70, the bone ScriptHandleKind_GetTransform reads
            uint8_t unk04[0xC];
            struct Entity* entity; // 0x10, 0x80, word 11's entity
            float sentScale;       // 0x14, 0x84, the scale Entity_RecordBoneScale last sent
        } kindBone; // words 6, 11 and 16
        struct
        {
            uint32_t bone; // 0x00, 0x70, the bone
            uint8_t unk04[0xC];
            struct VehicleBlock* block; // 0x10, 0x80, the block
            uint8_t givesScale; // 0x14, 0x84, set when its transform holds the bone's scale for its position
        } blockBone; // word 8's
        struct
        {
            uint8_t hasPosition; // 0x00, 0x70, set while the key's position is there
        } effectPosition; // word 9's
        struct
        {
            uint32_t modelAsset; // 0x00, 0x70
            uint8_t unk04[0xC];
            Vec4 position; // 0x10, 0x80
            Vec4 rotation; // 0x20, 0x90
            uint8_t tintAndOpacity[0x20]; // 0x30, 0xA0
            uint32_t ownerHandleId;    // 0x50, 0xC0
        } objectPart; // pool 15's
        struct
        {
            uint32_t effectType;        // 0x00, 0x70, the target's
            uint8_t packedValues[0x45]; // 0x04, 0x74, the counts and values 8252FAA0 packed
        } windFunnel; // pool 19's
        struct
        {
            uint8_t spawnParams[0x1C0]; // 0x00
            uint32_t recordedTint;    // 0x1C0, 0x230, recorded with event 17
            uint8_t hasRecordedTint;  // 0x1C4, 0x234, a keyframe records recordedTint while set
            uint8_t unk1C5[3];
            float scaleSentTime; // 0x1C8, 0x238, the world time LevelScript_SendScale last sent event 18 at
        } entityRecord; // the entity kinds
    };
    union
    {
        struct // the cue kinds
        {
            float volume;          // 0x244, the volume again
            float volumeSentTime;  // 0x248
            uint8_t volumeChanged; // 0x24C
            uint8_t volumeWasSet;  // 0x24D
            uint8_t hasPosition; // 0x24E, set when a position or a parent handle was given
            void* parent;        // 0x250, the parent handle; 32 bits on the Xbox
            uint32_t parentHandleId; // 0x254, the parent's id, or -1
            float lifeLeft;          // 0x258
        };
        struct
        {
            Vec4 sentScale;         // 0x00, 0x240, the scale last sent
            uint8_t scaleIsWaiting; // 0x10, 0x250, set while a change waits out the two seconds
            uint8_t unk11[0xF];
            Vec4 sentColour;         // 0x20, 0x260, the colour last sent with event 19
            float colourSentTime;    // 0x30, 0x270, the world time it was sent at
            uint8_t colourIsWaiting; // 0x34, 0x274, set while a colour change waits out the two seconds
            uint8_t unk35[3];
            float glowSentTime; // 0x38, 0x278, the world time Entity_SetTintAndGlow last sent event 20 at
        } entity; // the entity kinds
    };
    // 0x280, after the union at 0x240; entity words 7, 10, 18 and 22 keep 0x1D8, 0x1E8, 0x1C4 and 0x214 bytes of
    // their own here. Their pools' elements are that much bigger on the Xbox.
    union
    {
        uint8_t spawnExtra[0x214]; // 0x280
        struct
        {
            int32_t gateParams;         // 0x280, the vehicle's damageStage Vehicle_RecordDamageStage last saw
            float quadPeriodStart; // 0x04, 0x284, -9999 when added
            uint32_t quadsInPeriod; // 0x08, 0x288
        } word3; // a vehicle's
        struct
        {
            uint8_t gateParams[0x1E8];
            uint32_t gateState; // 0x1E8, 0x468, recorded with event 90
        } word10;
    };
};

// The table at LevelScript +0x58, 0x70C bytes on the Xbox: a key map per entry type and a pool per kind.
struct ScriptHandles
{
    std::unordered_map<void*, ScriptHandle*> handlesByKey[kScriptHandleTypes]; // 0x00, 72 bytes each on the Xbox
    uint32_t nextId;                       // 0x168, the id the next entry gets
    FixedPool pools[kScriptHandlePools]; // 0x16C; ScriptHandles_Construct sets their element sizes
};

// A value a replay object eases between two times; it holds startValue while endTime and startTime are under 0.01
// apart.
struct ReplayCurve
{
    float startTime;  // 0x00, the start time
    float startValue; // 0x04, its value
    float endTime;    // 0x08, the end time
    float endValue;   // 0x0C, its value
};
float ReplayCurve_Sample(const ReplayCurve& curve, float time); // inlined on the Xbox

// A replay object's keyframes, at 0x18: 48 bytes each on the Xbox, a position, a rotation and a time.
struct ReplayKey
{
    Vec4 position; // 0x00, the position
    Vec4 rotation; // 0x10, the rotation quaternion
    float time; // 0x20, the time
    uint32_t order; // 0x24, the event 1 record's
    uint8_t unk28[8];
};

// An object a level script's replay keeps, from Mem_Alloc at its kind's size.
struct ReplayObject
{
    uint32_t id;            // 0x00, its id, the objectsById key
    void* key;              // 0x04, its objectsByKey key; 32 bits on the Xbox
    const uint32_t* kindId; // 0x08, its kind's ScriptHandleKind::kindId
    int32_t kind;           // 0x0C, its kind: the objectsByKind set it is in
    int32_t keyType;        // 0x10, the objectsByKey map it is in
    uint32_t damageStage;   // 0x14, set by event 28: a vehicle block's
    union
    {
        struct // the kinds with keyframes
        {
            int32_t keyCount;    // 0x18, the key count
            int32_t keyCapacity; // 0x1C, the keys keys has room for
            ReplayKey* keys; // 0x20, the keys; freed with it by most kinds
            uint8_t unk24[0xC];
            Vec4 lastPosition; // 0x30, the position last handed on
            Vec4 lastRotation; // 0x40, and rotation
            union
            {
                struct
                {
                    uint8_t isShown;      // 0x50, the entity kinds: shown; kind 10's: spawned by event 62
                    uint8_t shownChanged; // 0x51, set while isShown waits to be applied
                    uint8_t unk52[2];
                    int32_t objectType; // 0x54, the ObjType_FindByName type of the spawned entity's name
                    uint8_t unk58[8];
                    float bodyHeight; // 0x60, word 17's: from its spawn record
                    float bodyRadius; // 0x64, likewise
                };
                struct
                {
                    uint8_t unk00[0x10]; // 0x50, as the entity kinds'
                    uint32_t damageStage;      // 0x60, set by event 26: the entity's damageStage
                    uint8_t isWhole;     // 0x14, 0x64, set by event 24's spawn, and event 119 clears it for a wreck
                } vehicle;
                struct
                {
                    struct Entity* entity; // 0x00, 0x50, the entity whose ragdoll entry it is
                    int32_t bodyIndex;     // 0x04, 0x54, bodyBone through the list's replayNumbers, or -1 with no list
                    uint32_t bodyBone;     // 0x08, 0x58, the entry's entryNumber, from event 92
                } ragdollBody;
                struct
                {
                    uint32_t bone; // 0x00, 0x50, the bone
                    uint8_t unk04[0xC];
                    struct VehicleBlock* block; // 0x10, 0x60, the block it poses
                    uint8_t givesScale;         // 0x14, 0x64, set when the position is a scale
                } blockBone;
                struct
                {
                    uint32_t bone; // 0x00, 0x50, the bone
                    uint8_t unk04[0xC];
                    struct Entity* entity; // 0x10, 0x60, the entity it poses
                    float scale;           // 0x14, 0x64, above 0.001 the keys pose the bone, else it scales it
                } entityBone;
                struct
                {
                    uint8_t unk00[0x20];
                    uint32_t ownerId; // 0x20, 0x70, the id of the object it goes with; event 22 hides it with that one
                    uint8_t spins;    // 0x24, 0x74, set to turn by g_replaySpinRotation as well
                } objectPart;
                struct
                {
                    uint32_t bone; // 0x00, 0x50, the bone
                    uint8_t unk04[0xC];
                    struct Entity* entity;                      // 0x10, 0x60, the entity whose model it's in
                    struct ModelInstanceAttachment* attachment; // 0x14, 0x64, grown by the posed bounds when set
                    void** boneSlots;                           // 0x18, 0x68, the bone slots, by the world's frameIndex
                } movingPartBone; // events 2 and 3 make kinds 7 and 16
                struct
                {
                    uint32_t bone; // 0x00, 0x50, as movingPartBone's
                    uint8_t unk04[0xC];
                    struct Entity* entity;                      // 0x10
                    struct ModelInstanceAttachment* attachment; // 0x14
                    void** boneSlots;                           // 0x18
                    char partName[0x100];                       // 0x1C, 0x6C, the name event 2 recorded
                    struct MovingPart* part; // 0x11C, 0x16C, the movingParts entry ReplayObject_PlaceMovingPart found
                    uint8_t skipsPlacement;  // 0x120, 0x170, from event 2; set, the entry's isReplayed is set too
                    uint8_t offsetsByBody; // 0x121, 0x171, from event 120: set, its body's centre of mass places it
                } movingPart;
            };
        };
        struct
        {
            ReplayCurve curves[3]; // 0x00, 0x18
        } screenBlur; // kScriptHandleKindIds word 21's
        struct
        {
            uint8_t unk00[0x38];
            char sliderNames[6][0x40];  // 0x38, 0x50, the slider names
            ReplayCurve sliderCurves[6]; // 0x1B8, 0x1D0, their values
            float lastSliderValues[6];   // 0x218, 0x230, the values last set
            uint8_t sliderIsUsed[6];     // 0x230, 0x248, set for the sliders that are used
            uint8_t sliderHasCurve[6];   // 0x236, 0x24E, likewise
            ReplayCurve volumeCurve;     // 0x23C, 0x254, the volume
            float lastVolume;            // 0x24C, 0x264, the volume last set
            uint8_t volumeIsUsed;        // 0x250, 0x268, set while the volume is used
            uint8_t unk251[3];
            float lifeLeft;          // 0x254, 0x26C, the time left
        } sound; // word 12's, a sound
    };
};

// The inlined walks of a level script's replay objects, all of them or one kind's.
struct ReplayObjectCursor
{
    std::unordered_map<uint32_t, ReplayObject*>::iterator iterator; // 0x00
};
struct ReplayObjectKindCursor
{
    std::unordered_set<ReplayObject*>::iterator iterator; // 0x00
    int32_t kind;                                         // 0x08, the kind
};

constexpr int32_t kLevelScriptEventCueStarted = 39;
constexpr int32_t kLevelScriptEventCueStartedAt = 40;
constexpr int32_t kLevelScriptEventCueStartedBetween = 41;
constexpr int32_t kLevelScriptEventCueReleased = 43;
constexpr int32_t kLevelScriptEventSliderNamed = 44; // LevelScript_RecordCueSlider's, when a cue's slider is first recorded
constexpr int32_t kLevelScriptEventSliderValue = 45; // likewise, with its value
constexpr int32_t kLevelScriptEventDestroyBlock = 33; // LevelScript_ReleaseBlock's, for a block's released type 0 handle
constexpr int32_t kLevelScriptEventRemoveEffect = 65; // LevelScript_ReleaseEffect's, for a released type 0 handle
constexpr int32_t kLevelScriptEventPushWorldScript = 76; // WorldScriptRequests_NoteStartedScript's, with the asset id
constexpr int32_t kLevelScriptEventStopWorldEffect = 82; // LinkedWorldObject's destructor's, for its type 0 handle
constexpr int32_t kLevelScriptEventSetModelValue = 86; // LevelScript_RecordModelValue's
constexpr int32_t kLevelScriptEventHideObject = 87; // LevelScript_RecordVisibility's, with {id, 1}
constexpr int32_t kLevelScriptEventShowObject = 88; // likewise, while it's shown in the first player's slot
constexpr int32_t kLevelScriptEventSetChameleon = 116; // LevelScript_RecordChameleon's
constexpr int32_t kLevelScriptEventSetScale = 18;   // LevelScript_SendScale's
constexpr int32_t kLevelScriptEventSetColour = 19;   // LevelScript_SendColour's
constexpr int32_t kLevelScriptEventSetTransform = 1;     // ScriptHandleKind_SendTransform's, a handle's position and rotation

// What ScriptHandleKind_SendTransform hands with event 1: an 11-bit angle and the axis from WriteCompressedUnitVector.
struct LevelScriptEventSetTransform
{
    float position[3];
    uint32_t rotation; // 0x0C
    uint32_t id;       // 0x10, the handle's
};

// What LevelScript_SendScale hands with event 18: the entity's scale and its handle's id.
struct LevelScriptEventSetScale
{
    float scale[3];
    uint32_t id;
};

// What LevelScript_SendColour hands with event 19: the entity's colour and its handle's id.
struct LevelScriptEventSetColour
{
    Vec4 colour;
    uint32_t id; // 0x10
};

// What LevelScript_RecordChameleon hands with event 116; id is the handle's.
struct LevelScriptEventSetChameleon
{
    uint32_t id;
    bool on;
    bool unk;
};

// What events 114 and 118 record: a handle's id and a flag.
struct LevelScriptHandleFlagEvent
{
    uint32_t id;
    bool value;
    uint8_t unk05[3];
};

// What LevelScript_RecordCueSlider hands with events 44 and 45; id is the handle's, index the slider's in sliderNames.
struct LevelScriptSliderNamedEvent
{
    uint32_t id;
    char name[0x40]; // 0x04
    int32_t index;   // 0x44
};
struct LevelScriptSliderValueEvent
{
    uint32_t id;
    int32_t index; // 0x04
    float value;   // 0x08
};

// What LevelScript_RecordModelValue hands with event 86; id is the handle's.
struct LevelScriptEventSetModelValue
{
    uint32_t id;
    uint8_t index; // 0x04
    uint8_t value; // 0x05
    int32_t unk;   // 0x08
};

// What LevelScript_SendCueStarted hands with events 39 to 41; id is the handle's, or -1.
struct LevelScriptCueEventStarted
{
    uint32_t cue;
    float volume;
    int32_t id;
    uint32_t workspace;
};
// Event 40's.
struct LevelScriptCueEventStartedAt
{
    Vec4 position;
    uint32_t cue; // 0x10
    int32_t id;
    float volume;
    uint32_t workspace;
};
struct LevelScriptCueEventStartedBetween
{
    Vec4 position;
    Vec4 direction; // 0x10
    int32_t id;     // 0x20
    uint32_t cue;
    float volume;
    uint32_t workspace;
};

// 88 bytes on the Xbox: a score the replay display shows.
struct LevelScriptScoreRow
{
    struct Profile* profile; // 0x00, the profile Replay_SetUpScoreDisplay makes for the name; 32 bits on the Xbox
    uint8_t isUsed;  // 0x04, Replay_UpdateControls only stops on rows with it, entity and entityIsShown
    uint8_t unk05[3];
    uint32_t curveIndex; // 0x08, the scoreCurves entry that goes with it; above 1 for none
    int32_t score;       // 0x0C, the score
    uint32_t medal;      // 0x10, a medal, 0 to 3
    int32_t place;       // 0x14, the position
    struct Entity* entity; // 0x18, the row's entity; 32 bits on the Xbox
    uint8_t entityIsShown;  // 0x1C, set while entity shows; replay event 22 clears it as it hides entity
    uint8_t unk1D[3];
    uint32_t fillColour; // 0x20, the second colour of the row's fill, RGBA
    char16_t name[0x10]; // 0x24, the name
    uint8_t unk44[4];
    uint64_t xuid;      // 0x48, the XUID profile is made for; 0 makes a local profile
    uint32_t nameScene; // 0x50, the MPPlayerText scene shown while entity can be seen, or -1
    uint8_t unk54[4];
};

struct PlayerCamera; // game/player_camera.h

// A quad ScreenTextureQuad_Queue queues on the world's screenQuads list; 24 bytes on the Xbox.
struct ScreenTextureQuad
{
    const struct TextureRecord* texture; // 0x00, its texture; nothing is queued while it's null
    float x; // 0x04, its screen position
    float y; // 0x08
    float scaleX; // 0x0C, its scale; nothing is queued while this and scaleY are 0
    float scaleY; // 0x10
    uint32_t colour; // 0x14, nothing is queued while its low byte is 0
};
void ScreenTextureQuad_Queue(const ScreenTextureQuad* quad); // 0x823AEA80
// Makes a quad at the centre of the safe area at scale 1 with the asset's texture, when given one.
void ScreenTextureQuad_Create(ScreenTextureQuad** out, const AssetId* id, uint32_t colour); // 0x823AE9F8

// A recorded replay event: kReplayEventHandlers's handler for type plays payload when the replay reaches time.
struct ReplayRecord
{
    int32_t type;  // 0x00, the type
    float time;    // 0x04, the time
    void* payload; // 0x08, its data; 32 bits on the Xbox
    uint32_t payloadSize; // its data's size (0x0C on the Xbox)
};

// 52 bytes on the Xbox: a replay's records with the cursor playback is at.
struct ReplayRecordList
{
    struct Array* records;     // 0x00, ReplayRecord pointers in time order
    int32_t cursor;            // 0x04, the cursor; -1 before the first, the count past the last
    ChunkedArena payloadArena; // 0x08, the buffer the records' data sits in
};

// 280 bytes on the Xbox: a score the replay display takes from a curve over the replay's time.
struct LevelScriptScoreCurve
{
    ReplayCurve scoreCurve; // 0x00
    int32_t place;          // 0x10, the position
    uint32_t fillColour;    // 0x14, the second colour of the row's fill
    char16_t name[0x80];    // 0x18, the name
};

// 28 bytes on the Xbox; what replay event 102 sets per entry. The first gives the replay's end title.
struct LevelScriptEndEntry
{
    uint8_t hasResult; // 0x00, with scoreRows[0].isUsed the end opens menu state 4 once replayChallengeAsset is loaded
    uint8_t unk01[3];
    int32_t place;           // 0x04
    int32_t score;           // 0x08, the end title's value when replayChallengeAsset's section has ranksByScore at 1
    int32_t firstSideScore;  // 0x0C
    int32_t secondSideScore; // 0x10
    float time;              // 0x14, else this
    uint8_t hasFinished;           // 0x18
    uint8_t isInRound;           // 0x19
    uint8_t unk1A[2];
};
static_assert(sizeof(LevelScriptEndEntry) == 0x1C);

// At +0x1D0 in g_currentWorldSlot->world->level; only what the decompiled code reads.
struct LevelScript
{
    ChunkedArena handleArena;    // 0x00, 128 KB, set up by Replay_SetUpRecording while recording
    ChunkedArena recordingArena; // 0x2C, 128 KB, made the first time LevelScript_OnLoaded runs
    ScriptHandles handles; // 0x58
    uint8_t isRecording;   // 0x764
    uint8_t hasRecording;  // 0x765
    uint8_t keepsHandles;      // 0x766, handles are only kept while set
    uint8_t hasRecordingArena; // 0x767
    uint8_t screenWasGrabbed;  // 0x768, set once WorldLevel_OnFrameEnd has grabbed the screen
    uint8_t skipsNextGrab;     // 0x769, PauseMenu_Open clears it, or sets wantsScreenGrab when it's already clear
    uint8_t wantsScreenGrab;   // 0x76A, asks WorldLevel_OnFrameEnd to grab the screen
    uint8_t unk76B;
    struct AssetIdList* supportedScripts; // 0x76C, "replay_supportedscripts"'s ids, LevelScript_SupportsScript's too
    uint8_t scoreSceneIsShown; // 0x770, the score scene's shown state as recorded with event 111; while clear
                    // LevelScript_RecordScores records 0 for the value in a multiplayer game
    uint8_t unk771[3];
    float sentTimeValue;     // 0x774, the first player's value last recorded; LevelScript_OnLoaded clears it
    float timeValueSentTime; // 0x778, when; -9999999 from LevelScript_OnLoaded
    float timeValueInterval; // 0x77C, the least time between records; 1 from LevelScript_OnLoaded
    struct
    {
        float sentScore;     // 0x00, the player's score last recorded
        float scoreSentTime; // 0x04, when; -9999999 from LevelScript_OnLoaded
        float sendInterval;  // 0x08, the least time between records
        int32_t sentMedal;   // 0x0C
        uint32_t sentPlace;  // 0x10
    } playerScores[8]; // 0x780, per player
    struct
    {
        float sentScore;     // 0x00, the side's score last recorded
        float scoreSentTime; // 0x04, when; -9999999 from LevelScript_OnLoaded
        float sendInterval;  // 0x08, the least time between records
        uint32_t sentPlace;  // 0x0C
    } sideScores[2]; // 0x820, per side in a team game
    struct
    {
        uint8_t isShown; // 0x00, 0x840, a keyframe records the rest with event 93 while set
        uint8_t unk01[3];
        uint32_t scoreColour;     // 0x04, 0x844
        uint32_t score;           // 0x08, 0x848
        float time;               // 0x0C, 0x84C
        uint32_t timeUpKind;           // 0x850
        uint32_t showsTime;       // 0x14, 0x854
        uint32_t showsScore;      // 0x18, 0x858
        uint32_t scoreIsPosition; // 0x1C, 0x85C
        uint32_t showsHealth;     // 0x20, 0x860
        uint32_t showsRanking;    // 0x24, 0x864
        uint32_t rankMode;        // 0x28, 0x868
        uint32_t barValues[4]; // 0x2C, 0x86C
        uint32_t lowerIsBetter;        // 0x87C
    } scoreTimeAward;          // 0x840
    uint16_t forcedTimeRecords; // 0x880, records left that LevelScript_RecordScores makes even with the value unchanged
    uint8_t unk882[2];
    ReplaySave* replaySave;     // 0x884, its replay save
    ScriptHandle* cameraHandle; // 0x888, its type 0 handle of pool 20, keyed by this field
    uint8_t wasInGarage;    // 0x88C, whether the first player was in the garage, as last recorded
    uint8_t wasInCutscene;      // 0x88D, whether the world's cutscenePlayer had a current one, as last recorded
    uint8_t unk88E[2];
    struct Array* notedAssets;        // 0x890, the asset ids WorldScriptRequests_NoteStartedScript noted
    struct Array* notedBundles;       // 0x894, asset ids a keyframe records with event 77
    struct Array* notedStreamBundles; // 0x898, asset ids a keyframe records with event 78
    uint32_t digitModelIds[10];  // 0x89C, a keyframe records them with event 110 when none is 0
    uint8_t recordsEffects[4];        // 0x8C4, the first 1 from Replay_SetUpRecording
    uint8_t wasRiding; // 0x8C8, whether the first player rode something, as last recorded
    uint8_t unk8C9[3];
    struct Entity* lastRide;       // 0x8CC, and what
    ReplayRecordingBase* recorder; // 0x8D0, the recording events go to: replaySave's, or a keyframe while one is made
    uint32_t challengeAsset;       // 0x8D4, its level's gameId when that's set
    struct D3DTexture* unk8D8;     // 0x8D8, released when the recording stops
    float unk8DC; // 0x8DC, -1 from LevelScript_OnLoaded
    // 0x8E0, flags the splashes clear around what they spawn; 1 from Replay_SetUpRecording.
    uint8_t recordsEffectsAndDecals[2];
    uint8_t unk8E2[2];
    class D3DXBuffer* thumbnail; // 0x8E4, the thumbnail ReplaySave_Start copies
    float unk8E8;         // 0x8E8, -999999 from Replay_SetUpRecording
    uint32_t replayLevel; // 0x8EC, the played replay's word at 0x1C
    AssetId replayChallengeAsset; // 0x8F0, the asset Replay_SetMenuState's end title reads
    uint8_t replayWasOnline;      // 0x8F4, the replay's end offers a repeat while set with hasResults
    uint8_t unk8F5[3];
    int32_t replayRating;       // 0x8F8
    uint8_t isPlayingBack;      // 0x8FC, set while a replay plays
    uint8_t staysAfterPlayback; // 0x8FD
    uint8_t isReplay;           // 0x8FE, handles are ignored while set; set while g_isReplayPlaying is at the start
    uint8_t unk8FF;
    FixedPool recordPool; // 0x900, the blocks the replay's records come from
    ReplayRecordList* records;           // 0x93C, the replay's records, played from its cursor
    ReplayRecordList* backgroundRecords; // 0x940
    float replayTime; // 0x944, the replay's time
    uint8_t unk948[4];
    std::unordered_map<uint32_t, ReplayObject*> objectsById;                // 0x94C, the replay objects by id
    std::unordered_map<void*, ReplayObject*> objectsByKey[kScriptHandleTypes]; // 0x994, by their key
    std::unordered_set<ReplayObject*> objectsByKind[kScriptHandlePools];       // 0xAFC, per kind
    uint8_t isChangingEffect; // 0x11BC, set while a replay event changes an effect's isActive itself
    uint8_t unk11BD[3];
    struct Array* vehiclesToRemove; // 0x11C0, entities Replay_UpdateObjects takes out each frame
    PlayerCamera* replayCamera;     // 0x11C4, the replay's camera
    struct WorldPad* replayPads;  // 0x11C8, the pads Replay_UpdateControls samples; it reads the first
    int32_t menuState;    // 0x11CC, the replay menu state; the score display shows its rows only at 1
    int32_t stickState;   // 0x11D0, the stick as last read: 0 at rest, 1 forward, 2 back
    int32_t playsAtRest;  // 0x11D4, plays on with the stick at rest; Replay_Pause clears it, 41 sets it
    int32_t hasNextSpeed; // 0x11D8, set once nextSpeed is
    float nextSpeed;      // 0x11DC
    float speed;          // 0x11E0
    uint8_t isAtEnd;      // 0x11E4, the stick can't speed up while set
    uint8_t isAtStart;    // 0x11E5, nor slow down
    uint8_t wasAtEnd;     // 0x11E6, isAtEnd as the last step left it
    uint8_t unk11E7;
    int32_t playedBeforeQuitBox; // 0x11E8, playsAtRest as the quit message box opened
    uint8_t recordsWereParsed;   // 0x11EC, set once the copied replay's records parsed
    uint8_t unk11ED[3];
    struct Entity* followedEntity;  // 0x11F0, what the replay camera follows while no row is picked
    uint32_t unk11F4;               // 0x11F4, cleared by Replay_SetUpPlayback
    struct Entity* followedInstead; // 0x11F8, replay event 51 sets it
    int32_t pickedRow; // 0x11FC, the scoreRows row the shoulder buttons picked, -1 for none
    Vec4 cameraPosition;    // 0x1200, the position replay word 20's objects last handed
    Vec4 cameraRotation;    // 0x1210, and rotation
    uint8_t isInChallenges; // 0x1220
    uint8_t isInCutscene;  // 0x1221, the replay controls won't open photo mode or the blueprint menu while set
    uint8_t controlsAreOn; // 0x1222, they ignore the pad while clear
    uint8_t unk1223;
    float unk1224;            // 0x1224, cleared by Replay_SetUpPlayback
    uint8_t scoreSceneIsMade; // 0x1228, the replay score display needs this and scoresAreSetUp
    uint8_t scoresAreSetUp;   // 0x1229
    uint8_t hasGame;
    uint8_t showsSides;   // 0x122B, with showsTwoRows: its rows follow shownCurves's curves, else shownRows's scores
    uint8_t showsTwoRows; // 0x122C, set for two rows; else one score from ownRow
    uint8_t unk122D[3];
    int32_t ownRow;         // 0x1230, the scoreRows entry the single score shows
    ReplayCurve timeCurve;  // 0x1234, the time shown over the replay's time
    int32_t shownRows[2];   // 0x1244, per row: an scoreRows entry, or negative for none
    int32_t shownCurves[2]; // 0x124C, per row: an scoreCurves entry, or negative for none
    uint8_t unk1254[0x4];
    LevelScriptScoreRow scoreRows[8]; // 0x1258
    LevelScriptScoreCurve scoreCurves[2]; // 0x1518; the count isn't known
    uint8_t hasResults;  // 0x1748, with replayWasOnline the replay's end offers a repeat
    uint8_t skipsBlocks; // 0x1749, replay event 30 makes no blocks while set
    uint8_t unk174A[2];
    LevelScriptEndEntry results[8]; // 0x174C, replay event 102 sets them and 113 their side scores
    int32_t sidePlacesAndScores[4]; // 0x182C, replay event 102 copies them
    uint8_t isRiding;               // 0x183C, cleared by Replay_SetUpPlayback; event 52 sets it with ride
    uint8_t unk183D[3];
    struct Entity* ride; // 0x1840, likewise
    uint8_t restoresBodies; // 0x1844, set to put the world's Havok bodies back on the next step
    uint8_t unk1845[3];
    ScreenTextureQuad* speedQuads[7];  // 0x1848, Replay_QueueSpeedQuads queues one by speed
    ScreenTextureQuad* stickPauseQuad; // 0x1864, queued with showsButtonBar set while the world isn't in state 1
    ScreenTextureQuad* stickPlayQuad;  // 0x1868, else this; also queued in menu states 4 to 6
    int32_t transitionHoldCount;       // 0x186C, the replay controls leave the world's state alone while above 0
    uint8_t showsButtonBar;            // 0x1870, set while the replay controls' button bar shows
    uint8_t unk1871;
    char16_t blueprintName[0x40]; // 0x1872, the name typed for a blueprint
    uint8_t unk18F2[2];
    AssetId pickedBlueprint; // 0x18F4, the blueprint Replay_OnBlueprintVehicleSelected was handed
    GameWorld* world; // 0x18F8, the world Replay_Pause and Replay_Play push states on
};

LevelScript* Level_CurrentScript(); // 0x82217188
// Sets the current script's first recordsEffectsAndDecals flag while it keeps handles.
void LevelScript_SetRecordsEffects(uint8_t value); // 0x82528E60
bool LevelScript_CanSaveReplay(const LevelScript* script); // 0x825285B8, a replay can be saved
// The Xbox r7 slot is skipped: neither this nor LevelScript_SendCueStarted reads it.
void LevelScript_RecordCue(void* handle, const uint32_t* cue, const Vec4* position, const Vec4* direction,
                          uint32_t workspace, bool tracksHandle, void* parentCue, float volume); // 0x822617F0
void LevelScript_SendCueStarted(LevelScript* script, const uint32_t* cue, const Vec4* position, const Vec4* direction,
                              uint32_t workspace, int32_t id, int32_t parentId, float volume,
                              void* parent); // 0x8252D370
void LevelScript_ReleaseHandle(void* handle);                                      // 0x8220CF58
// Records the tracked cue's slider value, naming the slider the first time; a value at most every half second.
void LevelScript_RecordCueSlider(void* handle, const char* slider); // 0x8220D080

// A null script means Level_CurrentScript's.
void Replay_Pause(LevelScript* script);                        // 0x82518548
void Replay_Play(LevelScript* script);                        // 0x825185F0
void Replay_SetSpeed(LevelScript* script, float value); // 0x825184E0

// A walk over one pool's entries in use.
struct ScriptHandleCursor
{
    ArenaCursor entryCursor; // 0x00
    int32_t pool;            // 0x08, the pool
};
ScriptHandle* ScriptHandles_IterFirstOfType(ScriptHandles* handles, ScriptHandleCursor* cursor,
                                            int32_t pool);                                     // 0x8252BD08
ScriptHandle* ScriptHandles_IterNextOfType(ScriptHandles* handles, ScriptHandleCursor* cursor); // 0x8252BDB0

// A walk over every type map's entries.
struct ScriptHandleMapCursor
{
    std::unordered_map<void*, ScriptHandle*>::iterator iterator; // 0x00
    int32_t type;                                                // 0x08, the type map
};
ScriptHandle* ScriptHandles_MapIterFirst(ScriptHandles* handles, ScriptHandleMapCursor* cursor); // 0x8252BE00
ScriptHandle* ScriptHandles_MapIterNext(ScriptHandles* handles, ScriptHandleMapCursor* cursor);  // 0x8252BEB0
ScriptHandle* ScriptHandles_Find(ScriptHandles* handles, void* key, int32_t type);             // 0x8252C000
void ScriptHandles_Construct(ScriptHandles* handles);                                        // 0x8252B978
void ScriptHandles_Destroy(ScriptHandles* handles);                                          // 0x8252BAC0
ScriptHandle* ScriptHandles_Add(ScriptHandles* handles, void* key, int32_t type, int32_t pool); // 0x8252BB68
void ScriptHandles_Remove(ScriptHandles* handles, ScriptHandle* entry); // 0x8252BC10
void LevelScript_ReleaseBlock(struct VehicleBlock* block);            // 0x8252E940

struct Entity;
struct ModelObjectValues;
void Entity_SetModelValue(Entity* entity, uint8_t index, uint8_t value, bool skipsCallback);        // 0x822B0CC0
void LevelScript_RecordModelValue(Entity* entity, uint8_t index, uint8_t value, bool skipsCallback); // 0x82529928
void LevelScript_RecordTransform(Entity* entity, bool sendsNow);                          // 0x8252FDE0
void LevelScript_RecordTransformWithChild(Entity* entity);                                                         // 0x825295C0
void LevelScript_RecordVisibility(Entity* entity);                                                          // 0x82529A80
void LevelScript_MarkTransformUnsent(Entity* entity); // 0x822619F0, marks its tracked handle's transform unsent
void LevelScript_SendScale(LevelScript* script, ScriptHandle* entry, bool force);          // 0x821B1588
void LevelScript_SendColour(LevelScript* script, ScriptHandle* entry, bool force); // 0x82530308
void Entity_SetScaleVector(Entity* entity, const Vec4* scale, int32_t keepTransform); // 0x821B8AD0
void LevelScript_RecordChameleon(Entity* entity, int32_t on, int32_t fades);   // 0x825297B0
void Vehicle_SetChameleon(Entity* vehicle, int32_t on, uint32_t fades);              // 0x825E9FC8
void LevelScript_RecordFaded(Entity* entity, int32_t value); // 0x82529868
void Entity_SetFaded(Entity* entity, int32_t value);        // 0x8229D778
class HologramEffect;
void LevelScript_RecordHologramShown(HologramEffect* hologram);         // 0x82529638
void LevelScript_RecordColour(Entity* entity);                   // 0x825299F8
bool LevelScript_IsOnlineReplay(const LevelScript* script); // 0x82517158
void avatar_SetTintColor(Entity* entity, const Vec4* color, float weight, int32_t clearsItself); // 0x822B0DA0
void Entity_SetTintAndGlow(Entity* entity, int32_t on, uint32_t color, float strength, float seconds, float scale,
                          int32_t once, int32_t pulse); // 0x8229D7C8, the Xbox's r6 is unused
uint8_t Entity_GetModelValue(const Entity* entity, uint8_t index);                         // 0x822B0D58
struct ModelNode;
bool avatar_PlaySlotSound(Entity* entity, int32_t slot, const uint32_t* cue, const Vec4* position,
                          const ModelNode* node, int32_t detached); // 0x822BA9E0
void ModelObjectValues_Set(ModelObjectValues* values, uint8_t index, uint8_t value);          // 0x822E8258
void LevelScript_ReleaseEffect(void* key);                                                             // 0x82232F98
ReplayObject* ReplayObjects_FindByKey(LevelScript* script, void* key);           // 0x82519A50
void ReplayObjects_Destroy(LevelScript* script, uint32_t id);                           // 0x82519BF0
ReplayObject* ReplayObjects_FindById(LevelScript* script, uint32_t id);                 // 0x825199B8
ReplayObject* ReplayObjects_Create(LevelScript* script, int32_t kind, uint32_t id, void* key,
                                   int32_t type);                                       // 0x82519AE8
void ReplayObjects_InitKeyBuffer(ReplayObject* object);                                 // 0x8251B698
// Add a key after the last or before the first, dropping one at the other end when they're full. They take
// the address of the object's keyCount on the Xbox.
void ReplayObject_AddLaterKey(ReplayObject* object, float time, const Vec4* position,
                                       const Vec4* rotation, uint32_t order); // 0x82526340
void ReplayObject_AddEarlierKey(ReplayObject* object, float time, const Vec4* position,
                                       const Vec4* rotation, uint32_t order); // 0x82526468
void ReplayObject_FreeWithKeys(const void* kind, ReplayObject* object);                 // 0x8251B850, most kinds'
// The kind's own, from the vtable at its ScriptHandleKind::kindId.
void ScriptHandleKind_Free(const uint32_t* kind, ReplayObject* object);

// The kinds' transform functions, in script_handle_transform.cpp; words 0, 4, 13 and 21 have none to send it.
void ScriptHandleKind_SendCurrentTransform(const void* kind, LevelScript* script, ScriptHandle* entry, bool sendsNow); // 0x82271D10
void ScriptHandleKind_NoteSentTransform(ScriptHandle* entry, const Vec4* position, const Vec4* rotation, float time); // 0x82258D48
void ScriptHandleKind_SendTransform(LevelScript* script, const ScriptHandle* entry, const Vec4* position,
                      const Vec4* rotation); // 0x821DC7E8
// The position and rotation of what the handle tracks, false when there is none.
bool ScriptHandleKind_GetTransform(const void* kind, LevelScript* script, ScriptHandle* entry, Vec4* position,
                                   Vec4* rotation);
void ScriptHandleKind_SendWaitingScaleAndColour(LevelScript* script, ScriptHandle* entry);                // 0x8252C0A0
ScriptHandle* ScriptHandleKind_GetEntityParent(LevelScript* script, const ScriptHandle* entry); // 0x8221EA48
// By the kind: whether it has a transform (words 0, 4, 13 and 21 don't), the per-frame
// step, the parent's handle, and whether its transform is sent without a change (words 8 and 11 wait for one).
bool ScriptHandleKind_HasTransform(const void* kind);
void ScriptHandleKind_Update(const void* kind, LevelScript* script, ScriptHandle* entry);
ScriptHandle* ScriptHandleKind_GetParent(const void* kind, LevelScript* script, const ScriptHandle* entry);
bool ScriptHandleKind_AlwaysSend(const void* kind);
// Whether the kind's handles stay when the recording stops (words 2-4, 7, 9, 10, 12-14, 17, 18, 21, 22).
bool ScriptHandleKind_StaysAfterRecording(const void* kind);
// Records a keyframe of the handle's state; only the entity kinds have one.
void ScriptHandleKind_RecordKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry, int32_t force);
void ScriptHandleKind_RecordState(const void* kind, LevelScript* script, ScriptHandle* entry); // the kind's own
// Whether the handle's pool counts as the kind's; word 0's takes any handle from a pool.
bool ScriptHandleKind_IsA(const void* kind, const ScriptHandle* entry);
bool ScriptHandleKind_IsNull(const void* kind, const ScriptHandle* entry); // 0x82526ED0, every kind's
void ScriptHandle_SetSendsOnce(const void* kind, ScriptHandle* entry);       // 0x82208C40, most kinds'
struct Entity;
void ScriptHandleKind_InitEntity(ScriptHandle* entry, const Entity* entity, const void* params); // 0x8252C508
// The kind's own, which fills a new entity handle from its entity and the entity's params; only the entity kinds
// have one.
void ScriptHandleKind_Init(const void* kind, ScriptHandle* entry, const Entity* entity, const void* params);
struct RagdollBody;
void RagdollBody_GetPlacement(const RagdollBody* key, Vec4* position, Vec4* rotation); // 0x825278F0
void LevelScript_UpdateBodyHandlePoses(LevelScript* script); // 0x82528B90, takes the recorded parts' poses

// Takes the node an event cancels off the list; nonzero for the event types it handles (121, 160, 265).
int32_t Script_FilterEvent(void* list, const int32_t* event); // 0x824F1DB0
void LevelFillers_ForgetObject(void* world, void* node);                  // 0x824F3128
void LevelGame_DrawObjectives(void* world, uint32_t unk, uint32_t unk2); // 0x824F3180
