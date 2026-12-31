#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"

struct ReplayChunk;
struct Effect;
struct Entity;
struct MovingPart;
struct IoResult;
struct LevelScript;
struct Matrix44;
struct ModelInstance;
struct ModelInstanceAttachment;
struct ScriptHandle;
struct VehicleBlock;
struct CompressionArena;
struct Vec4;
class D3DXBuffer;
class WorldObject;

constexpr int kReplayRecordTypes = 122;
extern const uint32_t kReplayRecordDataSizes[kReplayRecordTypes]; // each record type's data size; type 1's is 20

// Vtable 0x8214AF84: a replay recording, its records in a list of ReplayChunk chunks. A level script's recorder.
class ReplayRecordingBase
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* block);

    virtual ~ReplayRecordingBase();
    // Adds the record, starting a chunk when the last one is full or already handed off.
    virtual bool RecordEventAtTime(LevelScript* script, int32_t event, const void* arg, float time);
    virtual bool CopyCompressedData(void* buffer, uint32_t* size); // the chunks' compressed data; sizes only with no buffer
    virtual void WaitForCompression();                              // waits for every chunk to be compressed
    virtual bool RecordEvent(LevelScript* script, int32_t event, const void* arg) = 0;

    ReplayChunk* firstChunk = nullptr; // 0x04, the first chunk
    ReplayChunk* lastChunk = nullptr;  // 0x08, the last
    uint32_t chunkSize = 0x40000;    // 0x0C, a chunk's size
    int32_t chunkCount = 0;          // 0x10, the chunks
    uint8_t isFilled = 0;            // 0x14, set once ReplayRecording_RecordKeyframe has filled it
    uint32_t unk18 = 0;
    uint32_t* byteCounter = nullptr; // 0x1C, the byte count its chunks add to
    float startTime = -1.0f;         // 0x20, the world time it started at
};

// Vtable 0x8214AF70: the keyframe at the start of a chunk.
class ReplayKeyframe : public ReplayRecordingBase
{
public:
    bool RecordEvent(LevelScript* script, int32_t event, const void* arg) override;
};

// Vtable 0x820012BC: a level script's recording; it drops its oldest chunks when out of room.
class ReplayRecording : public ReplayRecordingBase
{
public:
    ReplayRecording()
    {
        byteCounter = &byteCount;
    }
    bool CopyCompressedData(void* buffer, uint32_t* size) override; // firstSavedChunk's keyframe, then the chunks up to lastSavedChunk
    void WaitForCompression() override;
    bool RecordEvent(LevelScript* script, int32_t event, const void* arg) override;

    uint32_t byteCount = 0;         // 0x24, the bytes its chunks hold
    float lastKeyframeTime = -1.0f; // 0x28, the time of the last keyframe
    uint8_t unk2C = 0;
    uint8_t isSaving = 0;    // 0x2D, set while a save holds the chunks from firstSavedChunk to lastSavedChunk
    uint8_t unk2E = 0;
    ReplayChunk* lastSavedChunk = nullptr;  // 0x30, the last chunk the save takes
    ReplayChunk* firstSavedChunk = nullptr; // 0x34, the first: the first with a keyframe
};

// A replay save in the compression arena's list, 1224 bytes from Mem_Alloc on the Xbox.
struct ReplaySave
{
    uint8_t isReleased;         // 0x00, CompressionArena_UpdateReplaySaves frees it once set and recording isn't saving
    ReplayRecording* recording; // 0x04, the recording
    uint8_t isGameReplay;       // 0x08
    uint32_t rating;            // 0x0C
    uint32_t gameAsset;         // 0x10
    float result;               // 0x14
    AssetId level;              // 0x18, the level
    uint8_t isOnline;           // 0x1C, g_isOnline when the save was asked for
    uint64_t ownerXuid;         // 0x20, from the first player's profile
    uint8_t unk28;
    AssetId assetId;          // 0x2C, the asset the save writes
    char assetName[0x200];    // 0x30, its name
    char16_t storageTag[256]; // 0x230, the storage tag
    char16_t title[64];       // 0x430, the title
    int32_t state;            // 0x4B0, 1 asked, 2 writing, 3 written
    uint8_t succeeded;        // 0x4B4, set when the write succeeded
    void (*callback)(bool succeeded, void* arg); // 0x4B8, told when it's done
    void* callbackArg;     // 0x4BC, its arg
    D3DXBuffer* thumbnail; // 0x4C0, the thumbnail
};

// The 0x130 bytes ReplaySave_BuildSaveBuffer writes before the replay data.
struct ReplaySaveHeader
{
    uint8_t hasReplayData; // 0x00, set when the replay data follows
    uint8_t unk01[3];
    float version;          // 0x04, 39
    uint32_t sizesChecksum; // 0x08, Replay_CalcSizesChecksum's checksum of the record sizes
    uint32_t gameAsset;     // 0x0C, the save's, as the rest up to title
    float result;           // 0x10
    uint32_t rating;        // 0x14
    uint8_t isGameReplay;   // 0x18
    uint8_t unk19[3];
    AssetId level;    // 0x1C
    uint8_t isOnline; // 0x20
    uint8_t unk21[7];
    uint64_t ownerXuid;    // 0x28
    char16_t title[64];    // 0x30
    char signature[64];    // 0xB0, "Head.Of.Server"
    uint32_t needsDlc[16]; // 0xF0, the first set when the level is dlc_singleplayertesttrack
};
static_assert(sizeof(ReplaySaveHeader) == 0x130);

uint32_t Replay_CalcSizesChecksum(); // 0x825273F0
uint32_t Replay_CalcSizesChecksumUpTo(int32_t last); // 0x82527670

void ReplayChunk_StartCompression(ReplayChunk* chunk);         // 0x8252A330, hands the chunk to the I/O thread
void ReplayChunk_WaitForCompression(ReplayChunk* chunk);         // 0x8252A410
bool ReplayChunk_IsCompressed(ReplayChunk* chunk); // 0x8252A608, compressed with its keyframe's chunks
ReplayChunk* ReplayChunk_FreeContents(ReplayChunk* chunk);  // 0x8252A8E8, frees its data and keyframe
bool ReplayRecordingBase_StartChunk(ReplayRecordingBase* recording);    // 0x8252A9D0, starts a chunk
bool ReplayChunk_AppendRecord(ReplayChunk* chunk, float time, int32_t event, const void* arg); // 0x8224B010
bool Replay_AreChunksCompressed(const ReplayRecording* recording);                   // 0x8252ACC8
void ReplayRecording_DropChunksOlderThan(ReplayRecording* recording, float time);             // 0x8252AEC0
int32_t ReplayRecording_DropOldestChunks(ReplayRecording* recording, int32_t count);         // 0x8252AFD0
bool ReplayRecording_RecordKeyframe(ReplayRecording* recording, LevelScript* script);      // 0x8252B0F0, a keyframe

void LevelScript_OnLoaded(LevelScript* script); // 0x82527F38, null means the current script
void LevelScript_ReleaseRecording(LevelScript* script); // 0x82527D58, null means the current script
void LevelScript_StopRecording(LevelScript* script); // 0x82528500, likewise
void Replay_GetSavingTexts(char16_t* saving, char16_t* done, char16_t* failed, char16_t* notAllowed,
                           int32_t capacity); // 0x82528608
uint32_t Replay_CalcRecordingSize();          // 0x82528780, the bytes a save of the recording needs
bool Replay_SaveRecording(const AssetId* id, const char* name, const char16_t* tag, const char16_t* title, uint8_t isGameReplay,
                          uint32_t rating, const uint32_t* gameAsset, float result,
                          void (*callback)(bool succeeded, void* arg), void* arg); // 0x82528858
void LevelScript_TakeReplayThumbnail(LevelScript* script); // 0x82528AC0
bool Replay_TakeSavedReplayCopy(uintptr_t unk, void** data, uint32_t* size); // 0x8252D498
bool Replay_SaveDataAsAsset(const AssetId* id, const char* name, const char16_t* tag,
                                        const void* thumbnail, uint32_t thumbnailSize, const void* data,
                                        uint32_t size); // 0x825289C8
void LevelScript_RecordGameResults(LevelScript* script); // 0x82530B90
void LevelScript_ReleaseReplaySave(LevelScript* script); // 0x82530D80
void LevelScript_RecordScreenBlurs(LevelScript* script);              // 0x821B4DD8
void LevelScript_RecordIsInGarage(LevelScript* script, int32_t force); // 0x82530A30
void LevelScript_RecordPlayerRide(LevelScript* script, int32_t force); // 0x82530908
void LevelScript_RecordIsInCutscene(LevelScript* script, int32_t force); // 0x82530AF8
void LevelScript_RecordScores(LevelScript* script, int32_t force); // 0x8252FE70, the multiplayer scores
void LevelScript_RecordTransforms(LevelScript* script, int32_t force); // 0x8252E198, the handles' transforms
bool Replay_IsTransformDue(const Vec4& position, const Vec4& rotation, const Vec4& lastPosition,
                                     const Vec4& lastRotation, float distanceSq, float now, float lastTime,
                                     float minInterval, float minAngle); // 0x8252D500
void LevelScript_UpdateRecording(LevelScript* script); // 0x82238138
void LevelScript_RecordLevelState(LevelScript* script); // 0x82528188, records a keyframe of the level's state
void LevelScript_RecordNotedAssets(LevelScript* script); // 0x8252FC80
void LevelScript_RecordVehicleBlock(LevelScript* script, ScriptHandle* entry);  // 0x8252F100
void LevelScript_RecordModelEffects(LevelScript* script, ModelInstance* root, uint32_t id, bool isEntity,
                                 ModelInstance* instance, ModelInstanceAttachment* attachment); // 0x8252F538
bool ModelInstance_FindAttachmentPath(ModelInstance* instance, const ModelInstanceAttachment* attachment, int32_t* path,
                                 int32_t depth); // 0x82527348
void LevelScript_RecordEntities(LevelScript* script);                       // 0x8252DFE8
void LevelScript_NoteDigitModels(LevelScript* script, const uint32_t* ids); // 0x8252EE30, null: the current
// Notes a bundle id in notedBundles or a stream id in notedStreamBundles, recording it with event 77 or 78; null: the
// current script.
void LevelScript_NoteBundle(LevelScript* script, const AssetId* id); // 0x8252EBE0
void LevelScript_NoteStreamBundle(LevelScript* script, const AssetId* id); // 0x8252ED08
struct Profile;
void LevelScript_RecordScoreSceneShown(Profile* player, bool show); // 0x8252F050
void LevelScript_RecordObjectTint(LevelScript* script, ScriptHandle* entry); // 0x8252E0F8
void LevelScript_RecordWater(LevelScript* script);                       // 0x8252DD70
void LevelScript_RecordWaterLayer(LevelScript* script, int32_t index, int32_t layer, float value, float value2,
                                 int32_t mode); // 0x8252EF98
void LevelScript_OnHandleAdded(LevelScript* script, ScriptHandle* entry);        // 0x8252D278
// Gives the current script a pool 10 handle for a spawned effect; the Xbox's r9 is unused.
void LevelScript_AddEffect(Effect* effect, const AssetId* id, const void* params, bool heldBySpawner, int32_t flags,
                           const AssetId* colour, bool always, float duration, uint32_t effectType); // 0x8252F948
void Effect_RecordActivate(Effect* effect);                                              // 0x821DDA98
void Effect_Activate(Effect* effect);                                       // 0x821DDB40
void Effect_RecordDeactivate(Effect* effect);                     // 0x821DA818
void Effect_Deactivate(Effect* effect);                                       // 0x821DA768
class EffectInstance;
// Records a change of the effect's parameter: size bytes at value, none for 0, or value itself for -1.
void EffectInstance_RecordParameter(EffectInstance* target, int32_t param, uintptr_t value, int32_t size); // 0x8221BA90
void LevelScript_RecordWorldEffects(LevelScript* script);               // 0x8252CEB0
void LevelScript_RecordRegionWalls(LevelScript* script, ScriptHandle* entry); // 0x82530CE0
void LevelScript_RecordSounds(LevelScript* script);               // 0x8252D010
void LevelScript_RecordSpawnObject(LevelScript* script, ScriptHandle* entry); // 0x8252F8A8
void LevelScript_RecordGamePlayers(LevelScript* script);               // 0x82274C60
void LevelScript_RecordScoreTimeAward(LevelScript* script);                      // 0x8252D7D0
float vehicleBlock_GetAnimTime(const VehicleBlock* block);                  // 0x825FFD50

// The entity kinds' functions that record a keyframe of the handle's state; the other kinds' vtables are shorter.
void ScriptHandleKind_RecordEntityKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry); // 0x8252C188
void ScriptHandleKind_RecordVehicleKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry, int32_t force); // 0x8252CC80, word 3's
void ScriptHandleKind_RecordAirGateKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry); // 0x82529F18, word 10's
void ScriptHandleKind_RecordMrPatchKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry); // 0x8252A060, word 22's
// Those that record the entity's state and the handle's 0x1C0 bytes from 0x70.
void ScriptHandleKind_RecordEntityState(const void* kind, LevelScript* script, ScriptHandle* entry);      // 0x8252C118, words 2 and 14
void ScriptHandleKind_RecordVehicleState(const void* kind, LevelScript* script, ScriptHandle* entry); // 0x8252CD20, word 3's
void ScriptHandleKind_RecordBackgroundState(const void* kind, LevelScript* script, ScriptHandle* entry);   // 0x8252A2A0, word 7's
void ScriptHandleKind_RecordAirGateState(const void* kind, LevelScript* script, ScriptHandle* entry);   // 0x82529FD8, word 10's
void ScriptHandleKind_RecordActorState(const void* kind, LevelScript* script, ScriptHandle* entry);   // 0x8252CB80, word 17's
void ScriptHandleKind_RecordScoreboardState(const void* kind, LevelScript* script, ScriptHandle* entry);   // 0x8252CE30, word 18's
void ScriptHandleKind_RecordMrPatchState(const void* kind, LevelScript* script, ScriptHandle* entry);   // 0x8252A190, word 22's

// 0x1C4 bytes: what those functions record, the handle's id first.
struct LevelScriptEntityState
{
    uint32_t id;
    uint8_t unk04[0x98]; // with the rest, the handle's 0x1C0 bytes from 0x70
    float position[3];   // 0x9C, the entity's position
    float angles[3];     // 0xA8, its angles
    float scaleX;        // 0xB4, its scaleX
    float modelScale;    // 0xB8, its modelScale
    uint8_t unkBC[8];
    AssetId model;       // 0xC4, its model's id, or 0
    uint8_t unkC8[0xFC];
};
static_assert(sizeof(LevelScriptEntityState) == 0x1C4);
void LevelScriptEntityState_Fill(Entity* entity, LevelScriptEntityState* out, const void* state); // 0x8252F7C8
void LevelScript_RecordMovingPart(LevelScript* script, MovingPart* entry, bool isDartboardPlatform); // 0x8252D890
void LevelScript_RecordMovingPartBone(LevelScript* script, MovingPart* entry);                // 0x8252DC48
void LevelScript_RecordBlockPlacement(LevelScript* script, VehicleBlock* block, bool relative,
                                 bool force);                    // 0x8252F390
void LevelScript_RecordFollowedEntity(LevelScript* script, Entity* entity); // 0x8252DF40
Matrix44* MovingPart_GetFrameWithoutOffset(Matrix44* out, const MovingPart* entry); // 0x82349A98, boneFrame without offsetMatrix
// The name copy stops at 256 bytes; a null gameAsset means 0.
bool ReplaySave_Start(ReplaySave* save, LevelScript* script, const AssetId* id, const char* name,
                                    const char16_t* tag, const char16_t* title, uint8_t isGameReplay, uint32_t rating,
                                    const uint32_t* gameAsset, float result, void (*callback)(bool succeeded, void* arg),
                                    void* arg); // 0x8252B440

bool ReplaySave_BuildSaveBuffer(uintptr_t save, void** data, uint32_t* size); // 0x8252B1E0
struct GameWorld;
// The header and the recording in one Mem_Alloc'd buffer, for a leaderboard upload; a null game means 0.
bool ReplaySave_BuildUploadBuffer(ReplaySave* save, const GameWorld* world,
                                     const char16_t* title, int32_t place, const AssetId* game, float value,
                                     void** buffer, uint32_t* size); // 0x8252B628
void ReplaySave_OnWritten(IoResult* result, void* save); // 0x8252B388
void ReplaySave_Update(ReplaySave* save);               // 0x821B2A48
void CompressionArena_UpdateReplaySaves(CompressionArena* arena);               // 0x822692B8

// What a world effect's maker records with event 81, each kind after its count; the Xbox passes them one by one.
struct FxRecordValues
{
    int32_t objectCount;
    void* objects[2];         // recorded as their type 0 handles' ids, -1 for none
    int32_t vectorCount;
    const Vec4* vectors[3];   // null for (-1, -1, -1, -1); only FlameParticlesEffect_SetEmission gives a third
    int32_t assetCount;
    const AssetId* assets[3]; // null for 0; the makers give only the first
    int32_t floatCount;
    float floats[5];
    int32_t wordCount;
    uint32_t words[5];        // the makers give only the first four
};
// Writes the counts, then the values, to the record; the Xbox doesn't bound its 0x45 bytes.
void LevelScript_PackEffectValues(LevelScript* script, uint8_t* record,
                                                       const FxRecordValues& values); // 0x8252FAA0
// While handles are kept, adds the effect's handle and packs its values there; recording, also sends event 81.
// Null means the current script.
void LevelScript_AddWorldEffect(LevelScript* script, WorldObject* effect,
                                             const FxRecordValues& values); // 0x82529270
