#include "game/replay_recorder.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <unordered_set>

#include "core/array.h"
#include "core/asset_names.h"
#include "core/async_load.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/io/io_command.h"
#include "core/jobs.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/thread_registry.h"
#include "game/animation.h"
#include "game/asset_handlers.h"
#include "game/audio_main.h"
#include "game/challenges.h"
#include "game/content_albums.h"
#include "game/display.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/mp_level_game.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/photo_mode.h"
#include "game/post_process.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/vehicle_block_grid.h"
#include "game/world_effects.h"
#include "game/worlds.h"
#include "libraries/d3d.h"
#include "libraries/havok.h"
#include "platform/platform.h"

const uint32_t kReplayRecordDataSizes[kReplayRecordTypes] = { // 0x82D8C080
    1,   20,  284, 24,  64,  8,   12,  12,  12,  12,  12,  16,  16,  8,   8,   8,   8,   8,   16,  32,  32,
    452, 4,   460, 452, 128, 8,   8,   8,   8,   8,   24,  8,   4,   8,   12,  24,  8,   64,  16,  32,  48,
    20,  4,   72,  12,  8,   284, 304, 8,   4,   4,   8,   1,   1,   1,   1,   4,   904, 924, 924, 8,   304,
    24,  24,  4,   4,   4,   12,  40,  8,   12,  12,  16,  8,   128, 4,   4,   4,   20,  112, 80,  4,   80,
    1072, 16, 12,  8,   4,   940, 8,   984, 12,  68,  4,   8,   912, 4,   8,   8,   8,   12,  176, 1,   1,
    96,  4,   1,   1,   1,   40,  1,   976, 64,  8,   8,   8,   8,   8,   8,   4,   1,
};

namespace
{
constexpr int32_t kIoThreadSlot = 1;
constexpr int32_t kMainThreadSlot = 0;
constexpr uint32_t kRecordHeaderSize = 8; // {event, time}
constexpr uint32_t kMaxThumbnailSize = 0x3D00;
constexpr float kReplaySaveVersion = 39.0f;

int32_t CurrentSlot()
{
    return ThreadRegistry_GetSlot(platform::CurrentThreadId());
}

bool IsCompressing(const ReplayChunk* chunk)
{
    return chunk->state == kReplayChunkQueued || chunk->state == kReplayChunkCompressing ||
           chunk->state == kReplayChunkCompressed;
}

// Takes the first chunk off the recording's list.
ReplayChunk* PopFirstChunk(ReplayRecordingBase* recording)
{
    ReplayChunk* const first = recording->firstChunk;
    if (first == recording->lastChunk)
        recording->lastChunk = nullptr;
    if (first)
    {
        recording->firstChunk = first->next;
        first->next = nullptr;
    }
    return first;
}

// Copies the chunk's compressed data to out when there is an out, and returns its size.
uint32_t CopyChunk(const ReplayChunk* chunk, uint8_t* out)
{
    std::atomic_thread_fence(std::memory_order_acquire);
    if (out && chunk->compressedSize)
        std::memcpy(out, chunk->compressedData, chunk->compressedSize);
    return chunk->compressedSize;
}

// Drops chunks from the front up to the keyframe chunk keep, stopping at one still being compressed.
int32_t DropChunksBefore(ReplayRecording* recording, const ReplayChunk* keep, int32_t count)
{
    int32_t dropped = 0;
    ReplayChunk* chunk = recording->firstChunk;
    while (keep != chunk && dropped < count && chunk)
    {
        std::atomic_thread_fence(std::memory_order_acquire);
        if (IsCompressing(chunk))
            break;
        ReplayChunk* const first = PopFirstChunk(recording);
        --recording->chunkCount;
        ReplayChunk_FreeContents(first);
        Mem_Free(first);
        chunk = recording->firstChunk;
        ++dropped;
    }
    return dropped;
}
} // namespace

void* ReplayRecordingBase::operator new(size_t size) noexcept
{
    return Mem_Alloc(static_cast<uint32_t>(size));
}

void ReplayRecordingBase::operator delete(void* block)
{
    Mem_Free(block);
}

// 0x8252A820. Waits for each chunk, then frees it.
ReplayRecordingBase::~ReplayRecordingBase()
{
    for (ReplayChunk* chunk = PopFirstChunk(this); chunk; chunk = PopFirstChunk(this))
    {
        ReplayChunk_WaitForCompression(chunk);
        ReplayChunk_FreeContents(chunk);
        Mem_Free(chunk);
    }
}
// 0x8252A7C8, the deleting destructor: the body above, then operator delete
// 0x8252AC68, ReplayRecording's deleting destructor

// 0x8224B0B8
bool ReplayRecordingBase::RecordEventAtTime(LevelScript*, int32_t event, const void* arg, float time)
{
    ReplayChunk* chunk = lastChunk;
    if (!chunk || (std::atomic_thread_fence(std::memory_order_acquire), chunk->state != kReplayChunkIdle))
    {
        ReplayRecordingBase_StartChunk(this);
        chunk = lastChunk;
    }
    if (ReplayChunk_AppendRecord(chunk, time, event, arg))
        return true;
    ReplayRecordingBase_StartChunk(this);
    return ReplayChunk_AppendRecord(lastChunk, time, event, arg);
}

// 0x8252ABC8
bool ReplayRecordingBase::CopyCompressedData(void* buffer, uint32_t* size)
{
    auto* out = static_cast<uint8_t*>(buffer);
    if (!buffer)
        *size = 0;
    uint32_t total = 0;
    for (const ReplayChunk* chunk = firstChunk; chunk; chunk = chunk->next)
    {
        const uint32_t copied = CopyChunk(chunk, out);
        if (buffer)
            out += copied;
        total += copied;
    }
    *size = total;
    return true;
}

// 0x8252A980
void ReplayRecordingBase::WaitForCompression()
{
    for (ReplayChunk* chunk = firstChunk; chunk; chunk = chunk->next)
        ReplayChunk_WaitForCompression(chunk);
}

// 0x8252AC50. Records at the time since the recording started.
bool ReplayKeyframe::RecordEvent(LevelScript* script, int32_t event, const void* arg)
{
    return ReplayRecordingBase::RecordEventAtTime(script, event, arg, script->world->clock.replayTime - startTime);
}

// 0x8252AD80
bool ReplayRecording::CopyCompressedData(void* buffer, uint32_t* size)
{
    uint32_t keyframeSize = 0;
    if (buffer)
        keyframeSize = *size;
    else
        *size = 0;
    if (!firstSavedChunk->keyframe->CopyCompressedData(buffer, &keyframeSize))
        return false;
    uint8_t* out = buffer ? static_cast<uint8_t*>(buffer) + keyframeSize : nullptr;
    const uint32_t first = CopyChunk(firstSavedChunk, out);
    if (buffer)
        out += first;
    uint32_t total = first + keyframeSize;
    if (lastSavedChunk != firstSavedChunk)
    {
        const ReplayChunk* chunk = firstSavedChunk->next;
        const ReplayChunk* current;
        do
        {
            current = chunk;
            if (!chunk)
                break;
            const uint32_t copied = CopyChunk(chunk, out);
            if (buffer)
                out += copied;
            total += copied;
            chunk = chunk->next;
        } while (current != lastSavedChunk);
    }
    *size = total;
    return true;
}

// 0x8252ACC0
void ReplayRecording::WaitForCompression()
{
}

// 0x8224B148. Out of room, it drops its oldest chunk and tries again.
bool ReplayRecording::RecordEvent(LevelScript* script, int32_t event, const void* arg)
{
    if (ReplayRecordingBase::RecordEventAtTime(script, event, arg, script->world->clock.replayTime - startTime))
        return true;
    ReplayRecording_DropOldestChunks(this, 1);
    return ReplayRecordingBase::RecordEventAtTime(script, event, arg, script->world->clock.replayTime - startTime);
}

namespace
{
// The checksum of the first count record sizes as the Xbox stores them, big-endian.
uint32_t RecordSizesChecksum(int32_t count)
{
    uint8_t bytes[sizeof(kReplayRecordDataSizes)];
    for (int i = 0; i < count; ++i)
    {
        const uint32_t size = kReplayRecordDataSizes[i];
        bytes[i * 4 + 0] = static_cast<uint8_t>(size >> 24);
        bytes[i * 4 + 1] = static_cast<uint8_t>(size >> 16);
        bytes[i * 4 + 2] = static_cast<uint8_t>(size >> 8);
        bytes[i * 4 + 3] = static_cast<uint8_t>(size);
    }
    return Caff_Checksum(bytes, static_cast<uint32_t>(count) * 4);
}
} // namespace

// 0x825273F0. The checksum of the record sizes as the Xbox stores them, big-endian.
uint32_t Replay_CalcSizesChecksum()
{
    return RecordSizesChecksum(kReplayRecordTypes);
}

// 0x82527670. Likewise for types 0 to last only, as an older replay version knew them; the Xbox builds the
// table on the stack.
uint32_t Replay_CalcSizesChecksumUpTo(int32_t last)
{
    return RecordSizesChecksum(last + 1);
}

// 0x8224B010. Appends {event, time} and the event's data, if they fit.
bool ReplayChunk_AppendRecord(ReplayChunk* chunk, float time, int32_t event, const void* arg)
{
    const uint32_t size = kReplayRecordDataSizes[event];
    if (chunk->dataSize + size + kRecordHeaderSize > chunk->dataCapacity)
        return false;
    struct
    {
        int32_t event;
        float time;
    } header{event, time};
    std::memcpy(chunk->rawData + chunk->dataSize, &header, kRecordHeaderSize);
    chunk->dataSize += kRecordHeaderSize;
    std::memcpy(chunk->rawData + chunk->dataSize, arg, size);
    chunk->lastRecordTime = time;
    chunk->dataSize += size;
    return true;
}

// 0x8252A330. The I/O thread compresses it in place; the main thread posts it there; other threads leave it queued.
void ReplayChunk_StartCompression(ReplayChunk* chunk)
{
    std::atomic_thread_fence(std::memory_order_acquire);
    if (chunk->state == kReplayChunkIdle)
    {
        chunk->state = kReplayChunkQueued;
        if (!chunk->dataSize)
        {
            chunk->compressedData = nullptr;
            chunk->compressedSize = 0;
            chunk->state = kReplayChunkDone;
            std::atomic_thread_fence(std::memory_order_release);
        }
        else if (CurrentSlot() == kIoThreadSlot)
        {
            ReplayChunk_Compress(chunk);
            chunk->state = kReplayChunkDone;
            std::atomic_thread_fence(std::memory_order_release);
        }
        else if (CurrentSlot() == kMainThreadSlot)
        {
            std::atomic_thread_fence(std::memory_order_release);
            Job_Post(kJobCompressReplayChunk, kIoThreadSlot, reinterpret_cast<uintptr_t>(chunk));
        }
    }
    std::atomic_thread_fence(std::memory_order_release);
}

// 0x8252A410. Waits out the keyframe's chunks, then the chunk's own compression.
void ReplayChunk_WaitForCompression(ReplayChunk* chunk)
{
    if (chunk->keyframe)
        chunk->keyframe->WaitForCompression();
    for (;;)
    {
        std::atomic_thread_fence(std::memory_order_acquire);
        if (!IsCompressing(chunk))
            break;
        JobWorker_Loop();
    }
}

// 0x8252A608
bool ReplayChunk_IsCompressed(ReplayChunk* chunk)
{
    std::atomic_thread_fence(std::memory_order_acquire);
    if (chunk->state != kReplayChunkDone)
        return false;
    if (!chunk->keyframe)
        return true;
    for (ReplayChunk* inner = chunk->keyframe->firstChunk; inner; inner = inner->next)
    {
        if (!ReplayChunk_IsCompressed(inner))
            return false;
    }
    return true;
}

// 0x8252A8E8
ReplayChunk* ReplayChunk_FreeContents(ReplayChunk* chunk)
{
    if (chunk->rawData)
    {
        Mem_Free(chunk->rawData);
        *chunk->byteCount -= chunk->dataCapacity;
    }
    if (chunk->compressedData)
    {
        Mem_Free(chunk->compressedData);
        *chunk->byteCount -= chunk->compressedSize;
    }
    delete chunk->keyframe;
    return chunk;
}

// 0x8252A9D0. Hands the last chunk off and appends a new one; false when its data can't be had.
// With a last chunk, the Xbox doesn't free the failed one.
bool ReplayRecordingBase_StartChunk(ReplayRecordingBase* recording)
{
    ReplayChunk* const last = recording->lastChunk;
    if (last)
        ReplayChunk_StartCompression(last);
    auto* const chunk = static_cast<ReplayChunk*>(Mem_Alloc(sizeof(ReplayChunk)));
    const uint32_t size = recording->chunkSize;
    chunk->keyframe = nullptr;
    chunk->dataSize = 0;
    chunk->keyframeOffset = 0;
    chunk->byteCount = recording->byteCounter;
    chunk->rawData = nullptr;
    chunk->lastRecordTime = -1.0f;
    chunk->keyframeTime = -1.0f;
    chunk->rawData = static_cast<uint8_t*>(Mem_Alloc(size));
    *chunk->byteCount += size;
    chunk->dataCapacity = size;
    chunk->compressedData = nullptr;
    chunk->compressedSize = 0;
    chunk->state = kReplayChunkIdle;
    std::atomic_thread_fence(std::memory_order_release);
    if (!chunk->rawData)
    {
        ReplayChunk_WaitForCompression(chunk);
        ReplayChunk_FreeContents(chunk);
        if (!last)
            Mem_Free(chunk);
        return false;
    }
    if (!recording->firstChunk)
        recording->firstChunk = chunk;
    if (recording->lastChunk)
        recording->lastChunk->next = chunk;
    recording->lastChunk = chunk;
    chunk->next = nullptr;
    ++recording->chunkCount;
    return true;
}

// 0x8252ACC8. Whether every chunk from firstSavedChunk to lastSavedChunk is compressed, with its keyframe's chunks.
bool Replay_AreChunksCompressed(const ReplayRecording* recording)
{
    for (const ReplayChunk* chunk = recording->firstSavedChunk; chunk; chunk = chunk->next)
    {
        std::atomic_thread_fence(std::memory_order_acquire);
        bool done = chunk->state == kReplayChunkDone;
        if (done && chunk->keyframe)
        {
            for (ReplayChunk* inner = chunk->keyframe->firstChunk; inner; inner = inner->next)
            {
                if (!ReplayChunk_IsCompressed(inner))
                {
                    done = false;
                    break;
                }
            }
        }
        if (!done)
            return false;
        if (chunk == recording->lastSavedChunk)
            return true;
    }
    return true;
}

// 0x8252AEC0. Drops the chunks before the last keyframe at or before the time, unless a save holds them.
void ReplayRecording_DropChunksOlderThan(ReplayRecording* recording, float time)
{
    if (recording->isSaving)
        return;
    const ReplayChunk* keep = nullptr;
    for (const ReplayChunk* chunk = recording->firstChunk; chunk; chunk = chunk->next)
    {
        if (chunk->keyframe && chunk->keyframeTime <= time)
            keep = chunk;
    }
    if (keep)
        DropChunksBefore(recording, keep, INT32_MAX);
}

// 0x8252AFD0. Drops up to count chunks before the last keyframe, unless a save holds them.
int32_t ReplayRecording_DropOldestChunks(ReplayRecording* recording, int32_t count)
{
    if (recording->isSaving)
        return 0;
    const ReplayChunk* keep = nullptr;
    for (const ReplayChunk* chunk = recording->firstChunk; chunk; chunk = chunk->next)
    {
        if (chunk->keyframe)
            keep = chunk;
    }
    return keep ? DropChunksBefore(recording, keep, count) : 0;
}

// 0x8252B0F0. Starts a chunk and records the level's state into a keyframe at its start.
bool ReplayRecording_RecordKeyframe(ReplayRecording* recording, LevelScript* script)
{
    const float time = script->world->clock.replayTime - recording->startTime;
    ReplayRecordingBase_StartChunk(recording);
    ReplayChunk* const chunk = recording->lastChunk;
    ReplayRecordingBase* const saved = script->recorder;
    auto* const keyframe = new ReplayKeyframe;
    chunk->keyframe = keyframe;
    keyframe->byteCounter = chunk->byteCount;
    chunk->keyframeTime = time;
    chunk->keyframeOffset = chunk->dataSize;
    keyframe->startTime = recording->startTime;
    script->recorder = keyframe;
    LevelScript_RecordLevelState(script);
    script->recorder = saved;
    if (keyframe->lastChunk)
        ReplayChunk_StartCompression(keyframe->lastChunk);
    keyframe->isFilled = 1;
    recording->lastKeyframeTime = time;
    return true;
}

// 0x82527F38. Once per level while it keeps handles: resets the script's replay state and starts recording.
void LevelScript_OnLoaded(LevelScript* script)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay || script->hasRecording)
        return;
    script->isRecording = 1;
    script->hasRecording = 1;
    if (!script->hasRecordingArena)
    {
        FixedBuffer_Init(&script->recordingArena, 0x20000);
        script->hasRecordingArena = 1;
    }
    script->timeValueSentTime = -9999999.0f;
    script->sentTimeValue = 0.0f;
    script->timeValueInterval = 1.0f;
    for (auto& entry : script->playerScores)
    {
        entry.scoreSentTime = -9999999.0f;
        entry.sentScore = 0.0f;
        entry.sendInterval = 0.0f;
        entry.sentMedal = 0;
        entry.sentPlace = 0;
    }
    for (auto& entry : script->sideScores)
    {
        entry.scoreSentTime = -9999999.0f;
        entry.sentScore = 0.0f;
        entry.sendInterval = 0;
    }
    script->wasRiding = 0;
    script->lastRide = 0;
    script->wasInGarage = 0;
    script->wasInCutscene = 0;
    if (const uint32_t gameAsset = script->world->level->gameId)
        script->challengeAsset = gameAsset;
    script->cameraHandle = ScriptHandles_Add(&script->handles, &script->cameraHandle, 0, kScriptHandlePoolCamera);

    auto** const slot = static_cast<ReplaySave**>(Array_Push(&CompressionArena_GetInstance()->replaySaves));
    auto* const save = static_cast<ReplaySave*>(Mem_Alloc(sizeof(ReplaySave)));
    if (save)
    {
        save->recording = new ReplayRecording;
        save->isReleased = 0;
        save->thumbnail = nullptr;
        save->level = 0;
    }
    *slot = save;
    script->replaySave = save;
    script->recorder = save->recording;
    save->recording->startTime = script->world->clock.replayTime;
    ReplayRecording_RecordKeyframe(script->replaySave->recording, script);
    script->unk8DC = -1.0f;
}

// 0x82528500. While the script records, sends the handles' transforms and the scores once more, then the end
// entries, and stops recording.
void LevelScript_StopRecording(LevelScript* script)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    LevelScript_RecordTransforms(script, 1);
    LevelScript_RecordScores(script, 1);
    LevelScript_RecordGameResults(script);
    script->isRecording = 0;
}

// 0x82528608. Any of the buffers may be null.
void Replay_GetSavingTexts(char16_t* saving, char16_t* done, char16_t* failed, char16_t* notAllowed,
                           int32_t capacity)
{
    if (saving)
        GameText_GetIngame("saving_title", saving, capacity, 1);
    if (done)
        GameText_GetIngame("saving_done_title", done, capacity, 1);
    if (failed)
        GameText_GetIngame("saving_failed_title", failed, capacity, 1);
    if (notAllowed)
        GameText_GetIngame("replay_saving_notallow", notAllowed, capacity, 1);
}

// 0x82528780. The header and the chunks from the first with a keyframe, that keyframe's own chunks included; 0
// unless the current script records and keeps its handles.
uint32_t Replay_CalcRecordingSize()
{
    const LevelScript* const script = Level_CurrentScript();
    if (!script || !script->keepsHandles || !script->hasRecordingArena)
        return 0;
    const auto size = [](const ReplayChunk* chunk) { return chunk->dataCapacity ? chunk->dataCapacity : chunk->compressedSize; };
    bool started = false;
    uint32_t total = 0;
    for (const ReplayChunk* chunk = script->replaySave->recording->firstChunk; chunk; chunk = chunk->next)
    {
        if (chunk->keyframe && !started)
        {
            started = true;
            for (const ReplayChunk* keyframe = chunk->keyframe->firstChunk; keyframe; keyframe = keyframe->next)
                total += size(keyframe);
        }
        if (started)
            total += size(chunk);
    }
    return total + static_cast<uint32_t>(sizeof(ReplaySaveHeader));
}

namespace
{
// Makes the screen WorldLevel_OnFrameEnd grabbed the script's thumbnail.
void TakeThumbnail(LevelScript* script)
{
    if (script->thumbnail)
    {
        script->thumbnail->Release();
        script->thumbnail = nullptr;
    }
    Photo_EncodeJpegAndThumbnail(&g_photoTexture, nullptr, &script->thumbnail);
    script->screenWasGrabbed = 0;
}
} // namespace

// 0x82528858. Stops the current script's recording and hands it to its save; false when the first player isn't
// signed in to Live or the script doesn't record.
bool Replay_SaveRecording(const AssetId* id, const char* name, const char16_t* tag, const char16_t* title, uint8_t isGameReplay,
                          uint32_t rating, const uint32_t* gameAsset, float result,
                          void (*callback)(bool succeeded, void* arg), void* arg)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script || !g_session.hasFirstPlayer || !script->hasRecording || !script->hasRecordingArena)
        return false;
    if (script->isRecording)
    {
        LevelScript_RecordTransforms(script, 1);
        LevelScript_RecordScores(script, 1);
        LevelScript_RecordGameResults(script);
    }
    if (script->screenWasGrabbed)
        TakeThumbnail(script);
    if (isGameReplay && (!gameAsset || !*gameAsset))
        gameAsset = &script->challengeAsset;
    char16_t text[128];
    WString_CopyN(text, 128, tag, 127);
    ReplaySave_Start(script->replaySave, script, id, name, text, title, isGameReplay, rating, gameAsset, result, callback,
                                   arg);
    return true;
}

// 0x82528AC0. Once WorldLevel_OnFrameEnd has grabbed the screen while recording, makes it the replay's thumbnail; null means
// the current script.
void LevelScript_TakeReplayThumbnail(LevelScript* script)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay || !script->screenWasGrabbed)
        return;
    TakeThumbnail(script);
}

namespace
{
void* g_savedReplay;        // 0x82D8C278, the copy of the replay Replay_SaveDataAsAsset saves, and its size
uint32_t g_savedReplaySize; // 0x82D8C27C
} // namespace

// 0x8252D498. Storage_SaveAssetSync's fetch: hands over a copy of the saved replay and frees the held one.
bool Replay_TakeSavedReplayCopy(uintptr_t, void** data, uint32_t* size)
{
    const uint32_t length = g_savedReplaySize;
    *data = Mem_Alloc(length);
    *size = length;
    std::memcpy(*data, g_savedReplay, length);
    Mem_Free(g_savedReplay);
    g_savedReplay = nullptr;
    g_savedReplaySize = 0;
    return true;
}

// 0x825289C8. Saves a copy of the replay data under the id and gives the album the thumbnail, cut to 0x3D00
// bytes; false while the first player isn't signed in to Live.
bool Replay_SaveDataAsAsset(const AssetId* id, const char* name, const char16_t* tag,
                                        const void* thumbnail, uint32_t thumbnailSize, const void* data,
                                        uint32_t size)
{
    if (!g_session.hasFirstPlayer)
        return false;
    AssetNames_Register(name);
    char16_t text[128];
    WString_CopyN(text, 128, tag, 127);
    if (g_savedReplay)
    {
        Mem_Free(g_savedReplay);
        g_savedReplay = nullptr;
        g_savedReplaySize = 0;
    }
    g_savedReplay = Mem_Alloc(size);
    std::memcpy(g_savedReplay, data, size);
    g_savedReplaySize = size;
    Storage_SaveAssetSync(id, text, 0, Replay_TakeSavedReplayCopy, g_session.players[0]);
    if (thumbnail)
        Storage_SetAssetThumbnail(id, thumbnail, std::min(thumbnailSize, kMaxThumbnailSize), g_session.players[0]);
    return true;
}

// 0x82527D58. Ends what LevelScript_OnLoaded started: the camera handle, the arena, the save and the screen grab, then
// removes the handles whose kind doesn't keep them.
void LevelScript_ReleaseRecording(LevelScript* script)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay)
        return;
    LevelScript_StopRecording(script);
    if (!script->hasRecording)
        return;
    script->hasRecording = 0;
    script->isRecording = 0;
    ScriptHandles_Remove(&script->handles, script->cameraHandle);
    script->cameraHandle = nullptr;
    if (script->hasRecordingArena)
    {
        ChunkedArena_Free(&script->recordingArena);
        script->hasRecordingArena = 0;
    }
    if (script->replaySave)
        LevelScript_ReleaseReplaySave(script);
    if (script->unk8D8)
    {
        Resource_UnbindAndRelease(&script->unk8D8);
        script->unk8DC = -1.0f;
    }

    FixedPool dropped;
    FixedPool_Init(&dropped, 8, 100);
    ScriptHandleMapCursor handles;
    for (ScriptHandle* entry = ScriptHandles_MapIterFirst(&script->handles, &handles); entry;
         entry = ScriptHandles_MapIterNext(&script->handles, &handles))
    {
        if (ScriptHandleKind_StaysAfterRecording(entry->kindId))
            continue;
        if (auto** const slot = static_cast<ScriptHandle**>(FixedPool_Alloc(&dropped)))
            *slot = entry;
    }
    ArenaCursor cursor = {&dropped.arena.first, nullptr};
    ScriptHandle* const* slot = nullptr;
    if (dropped.arena.first.start && dropped.arena.first.start < dropped.arena.first.cur)
    {
        cursor.element = dropped.arena.first.start - dropped.elementSize;
        slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&dropped, &cursor));
    }
    for (; slot; slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&dropped, &cursor)))
        ScriptHandles_Remove(&script->handles, *slot);
    ChunkedArena_Free(&dropped.arena);
}

namespace
{
// Event 102's data: per player value its end entry, then two words per side in a team game.
struct LevelScriptEventGameResults
{
    struct
    {
        bool hasResult; // 0x00
        uint8_t unk01[3];
        int32_t place; // 0x04
        int32_t score; // 0x08, the score
        float time;    // 0x0C
        bool hasFinished;
        bool isInRound;
        uint8_t unk12[2];
    } entries[8];
    int32_t sideResults[4]; // 0xA0
};
static_assert(sizeof(LevelScriptEventGameResults) == 0xB0);
} // namespace

// 0x82530B90. Records each player value's end entry with event 102 and their word pairs with event 113, while the
// level's multiplayer game has gameId set.
void LevelScript_RecordGameResults(LevelScript* script)
{
    constexpr int32_t kEventEnd = 102;
    constexpr int32_t kEventPairs = 113;
    WorldLevel* const level = script->world->level;
    if (!level->gameId)
        return;
    LevelScriptEventGameResults end = {};
    int32_t pairs[8][2] = {};
    for (int32_t i = 0; i < 8; ++i)
    {
        auto& entry = end.entries[i];
        WorldLevel_GetPlayerResult(level, i, &entry.hasResult, &entry.place, &entry.score, pairs[i], &entry.time,
                                        &entry.hasFinished, &entry.isInRound);
    }
    for (int32_t side = 0; side < 2; ++side)
    {
        int32_t* const words = &end.sideResults[side * 2];
        if (g_isOnline && Multiplayer_IsTeamGame())
        {
            if (level->gameId && level->netGame)
                LevelGameObject_ReadTeamResult(level->netGame, side, &words[0], &words[1]);
        }
        else
        {
            words[0] = 0;
            words[1] = 0;
        }
    }
    script->recorder->RecordEvent(script, kEventEnd, &end);
    script->recorder->RecordEvent(script, kEventPairs, pairs);
}

// 0x82530D80. Marks the script's replay save done and lets the compression arena free it. Offline, or online in the
// multiplayer frontend, it first runs the arena until the save is gone, finishing its recording each pass.
void LevelScript_ReleaseReplaySave(LevelScript* script)
{
    if (!script)
        return;
    ReplaySave* const save = script->replaySave;
    if (!save)
        return;
    // The Xbox compares the world's first word with the asset id.
    if (g_isOnline && !Movie_SameAsset(&g_mpFrontendLevelId, script->world))
    {
        CompressionArena_GetInstance();
        save->isReleased = 1;
    }
    else
    {
        CompressionArena_GetInstance();
        save->isReleased = 1;
        CompressionArena* const arena = CompressionArena_GetInstance();
        for (;;)
        {
            const Array* const saves = arena->replaySaves;
            const auto* const begin = reinterpret_cast<ReplaySave* const*>(saves->begin);
            const auto* const end = reinterpret_cast<ReplaySave* const*>(saves->end);
            if (std::find(begin, end, save) == end)
                break;
            save->recording->WaitForCompression();
            CompressionArena_UpdateReplaySaves(arena);
        }
    }
    CompressionArena_UpdateReplaySaves(CompressionArena_GetInstance());
    script->replaySave = nullptr;
}

// 0x8252B440. Fills in the save, copies the script's thumbnail and holds the recording from its first keyframe on.
bool ReplaySave_Start(ReplaySave* save, LevelScript* script, const AssetId* id, const char* name,
                                    const char16_t* tag, const char16_t* title, uint8_t isGameReplay, uint32_t rating,
                                    const uint32_t* gameAsset, float result, void (*callback)(bool succeeded, void* arg),
                                    void* arg)
{
    static const uint32_t kNoGameAsset = 0; // dword_82108278
    if (!gameAsset)
        gameAsset = &kNoGameAsset;
    save->rating = rating;
    save->result = result;
    save->isGameReplay = isGameReplay;
    save->gameAsset = *gameAsset;
    save->callback = callback;
    save->callbackArg = arg;
    save->isOnline = g_isOnline;
    save->ownerXuid = g_session.players[0]->xuid;
    save->unk28 = 0;
    save->assetId = *id;
    char* out = save->assetName;
    char* const end = save->assetName + 0x100;
    const ptrdiff_t from = name - save->assetName;
    while (out < end)
    {
        const char c = out[from];
        *out++ = c;
        if (!c)
            break;
    }
    if (out == end)
        out[-1] = 0;
    WString_CopyS(save->storageTag, 256, tag);
    WString_CopyN(save->title, 64, title, 63);
    if (save->thumbnail)
    {
        save->thumbnail->Release();
        save->thumbnail = nullptr;
    }
    if (script->thumbnail)
    {
        if (D3DXCreateBuffer(script->thumbnail->GetBufferSize(), &save->thumbnail) < 0)
        {
            save->thumbnail = nullptr;
        }
        else
        {
            const uint32_t size = script->thumbnail->GetBufferSize();
            const void* const source = script->thumbnail->GetBufferPointer();
            std::memcpy(save->thumbnail->GetBufferPointer(), source, size);
        }
    }

    ReplayRecording* const recording = save->recording;
    recording->firstSavedChunk = nullptr;
    for (ReplayChunk* chunk = recording->firstChunk; chunk; chunk = chunk->next)
    {
        if (chunk->keyframe)
        {
            recording->firstSavedChunk = chunk;
            break;
        }
    }
    recording->unk2E = 0;
    recording->isSaving = 1;
    recording->lastSavedChunk = recording->lastChunk;
    ReplayRecordingBase_StartChunk(recording);
    save->state = 1;
    return true;
}

// 0x8252B628. Builds a ReplaySaveHeader and the recording from its first keyframe on into a new buffer, waiting
// for the chunks' compression; false, with size 0, when the recording can't be had.
bool ReplaySave_BuildUploadBuffer(ReplaySave* save, const GameWorld* world,
                                     const char16_t* title, int32_t place, const AssetId* game, float value,
                                     void** buffer, uint32_t* size)
{
    static const AssetId kNoGame = 0; // dword_82108278
    ReplaySaveHeader header{}; // the Xbox leaves the padding unset
    header.hasReplayData = 1;
    header.version = kReplaySaveVersion;
    String_CopyTruncated(header.signature, sizeof(header.signature), "Head.Of.Server");
    header.sizesChecksum = Replay_CalcSizesChecksum();
    if (!game)
        game = &kNoGame;
    header.gameAsset = *game;
    header.result = value;
    header.rating = static_cast<uint32_t>(place);
    header.isGameReplay = 1;
    header.level = world->assetId;
    header.isOnline = g_isOnline;
    header.ownerXuid = g_session.players[0]->xuid;
    WString_CopyN(header.title, 64, title, 63);
    for (int i = 0; i < 16; ++i)
        header.needsDlc[i] = i == 0 ? Movie_SameAsset(&g_dlcTestTrackLevelId, &save->level) : 0;

    uint32_t replaySize = 0;
    header.hasReplayData = 0;
    *size = 0;
    ReplayRecording* const recording = save->recording;
    recording->firstSavedChunk = nullptr;
    for (ReplayChunk* chunk = recording->firstChunk; chunk; chunk = chunk->next)
    {
        if (chunk->keyframe)
        {
            recording->firstSavedChunk = chunk;
            break;
        }
    }
    recording->isSaving = 1;
    recording->unk2E = 0;
    recording->lastSavedChunk = recording->lastChunk;
    ReplayRecordingBase_StartChunk(recording);
    while (!Replay_AreChunksCompressed(recording))
        JobWorker_Loop();

    bool built = false;
    if (recording->CopyCompressedData(nullptr, &replaySize))
    {
        *buffer = Mem_Alloc(replaySize + sizeof(ReplaySaveHeader));
        *size = replaySize + sizeof(ReplaySaveHeader);
        uint32_t written = replaySize;
        if (recording->CopyCompressedData(static_cast<uint8_t*>(*buffer) + sizeof(ReplaySaveHeader), &written))
        {
            header.hasReplayData = 1;
            std::memcpy(*buffer, &header, sizeof(ReplaySaveHeader));
            built = true;
        }
        else
        {
            *size = 0;
            Mem_Free(*buffer);
        }
    }
    else
    {
        *size = 0;
    }
    recording->firstSavedChunk = nullptr;
    recording->lastSavedChunk = nullptr;
    recording->isSaving = 0;
    return built;
}

// 0x8252B1E0. Storage_SaveAssetAsync's fetch: a ReplaySaveHeader, then the recording when it can be had.
bool ReplaySave_BuildSaveBuffer(uintptr_t context, void** data, uint32_t* size)
{
    auto* const save = reinterpret_cast<ReplaySave*>(context);
    std::atomic_thread_fence(std::memory_order_acquire);
    ReplaySaveHeader header{}; // the Xbox leaves the padding unset
    header.hasReplayData = 1;
    header.version = kReplaySaveVersion;
    String_CopyTruncated(header.signature, sizeof(header.signature), "Head.Of.Server");
    header.sizesChecksum = Replay_CalcSizesChecksum();
    header.gameAsset = save->gameAsset;
    header.isGameReplay = save->isGameReplay;
    header.result = save->result;
    header.rating = save->rating;
    header.isOnline = save->isOnline;
    header.level = save->level;
    header.ownerXuid = save->ownerXuid;
    WString_CopyN(header.title, 64, save->title, 63);
    for (int i = 0; i < 16; ++i)
        header.needsDlc[i] = i == 0 ? Movie_SameAsset(&g_dlcTestTrackLevelId, &save->level) : 0;

    uint32_t replaySize = 0;
    header.hasReplayData = 0;
    if (save->recording->CopyCompressedData(nullptr, &replaySize))
    {
        const uint32_t total = replaySize + sizeof(ReplaySaveHeader);
        *data = Mem_Alloc(total);
        *size = total;
        if (save->recording->CopyCompressedData(static_cast<uint8_t*>(*data) + sizeof(ReplaySaveHeader), &replaySize))
            header.hasReplayData = 1;
    }
    else
    {
        *data = Mem_Alloc(sizeof(ReplaySaveHeader));
        *size = sizeof(ReplaySaveHeader);
    }
    std::memcpy(*data, &header, sizeof(ReplaySaveHeader));
    std::atomic_thread_fence(std::memory_order_release);
    return true;
}

// 0x8252B388. Notes the result, and gives the replay album the thumbnail when it's small enough.
void ReplaySave_OnWritten(IoResult* result, void* userData)
{
    auto* const save = static_cast<ReplaySave*>(userData);
    std::atomic_thread_fence(std::memory_order_acquire);
    save->succeeded = result->status == 0;
    if (save->thumbnail && g_session.hasFirstPlayer && save->thumbnail->GetBufferSize() <= kMaxThumbnailSize)
    {
        D3DXBuffer* const thumbnail = save->thumbnail;
        Profile* const profile = g_session.players[0];
        const uint32_t thumbnailSize = thumbnail->GetBufferSize();
        Storage_SetAssetThumbnail(&save->assetId, thumbnail->GetBufferPointer(), thumbnailSize, profile);
    }
    save->state = 3;
    std::atomic_thread_fence(std::memory_order_release);
}

// 0x821B2A48. Starts the write once the recording's chunks are compressed, and ends the save once it's written.
void ReplaySave_Update(ReplaySave* save)
{
    ReplayRecording* const recording = save->recording;
    if (!recording->isSaving)
        return;
    std::atomic_thread_fence(std::memory_order_acquire);
    if (!g_session.hasFirstPlayer)
        save->state = 0;
    if (save->state == 1)
    {
        if (!Replay_AreChunksCompressed(recording))
            return;
        AssetNames_Register(save->assetName);
        std::atomic_thread_fence(std::memory_order_release);
        const bool started =
            Storage_SaveAssetAsync(&save->assetId, save->storageTag, reinterpret_cast<uintptr_t>(save), ReplaySave_BuildSaveBuffer,
                                   ReplaySave_OnWritten, save, g_session.players[0], false);
        save->state = 2;
        std::atomic_thread_fence(std::memory_order_release);
        if (started)
            return;
        recording->isSaving = 0;
        recording->lastSavedChunk = nullptr;
        recording->firstSavedChunk = nullptr;
        if (save->callback)
            save->callback(false, save->callbackArg);
    }
    else if (save->state == 3)
    {
        recording->isSaving = 0;
        recording->firstSavedChunk = nullptr;
        recording->lastSavedChunk = nullptr;
        if (save->callback)
            save->callback(save->succeeded != 0, save->callbackArg);
        save->state = 0;
    }
}

// 0x822692B8. Steps each save, freeing the finished ones that no save holds.
void CompressionArena_UpdateReplaySaves(CompressionArena* arena)
{
    auto** entry = reinterpret_cast<ReplaySave**>(arena->replaySaves->begin);
    auto** end = reinterpret_cast<ReplaySave**>(arena->replaySaves->end);
    for (; entry < end; ++entry)
    {
        ReplaySave_Update(*entry);
        ReplaySave* const save = *entry;
        if (!save->isReleased || save->recording->isSaving)
            continue;
        if (save->thumbnail)
        {
            save->thumbnail->Release();
            save->thumbnail = nullptr;
        }
        delete save->recording;
        Mem_Free(save);
        *entry = nullptr;
        Array_RemoveElement(arena->replaySaves, entry);
        --entry;
        --end;
    }
}

// What LevelScript_UpdateRecording records with event 46: a sound handle's id and volume.
struct LevelScriptEventCueVolume
{
    uint32_t id;
    float volume;
};

// What LevelScript_RecordScreenBlurs records with event 85: a pool 21 handle's id and its target's floats.
struct LevelScriptEventScreenBlur
{
    uint32_t id;
    float unk50;
    float unk5C;
    float unk60;
};

// What LevelScript_RecordPlayerRide records with event 52: the ride's handle id, or -1, and whether there is one.
struct LevelScriptEventPlayerRide
{
    int32_t id;
    bool riding;
};

// 0x821B4DD8. Records the pool 21 handles whose target's secondFade changed, at most once per sendInterval seconds.
void LevelScript_RecordScreenBlurs(LevelScript* script)
{
    constexpr int32_t kPool = 21;
    constexpr int32_t kEvent = 85;
    const float now = script->world->clock.replayTime;
    ScriptHandleCursor cursor;
    for (ScriptHandle* entry = ScriptHandles_IterFirstOfType(&script->handles, &cursor, kPool); entry;
         entry = ScriptHandles_IterNextOfType(&script->handles, &cursor))
    {
        const auto* const target = static_cast<const ScreenBlurEffect*>(entry->key);
        if (target->secondFade == entry->screenBlur.sentValue || std::fabs(now - entry->screenBlur.sentTime) < entry->screenBlur.sendInterval)
            continue;
        entry->screenBlur.sentValue = target->secondFade;
        entry->screenBlur.sentTime = now;
        const LevelScriptEventScreenBlur event = {entry->id, target->fade, target->scale, target->secondFade};
        script->recorder->RecordEvent(script, kEvent, &event);
    }
}

// 0x82530A30. Records whether the first player is in the world's garage (event 53) or not (54) when that
// changes, or always when force is set. The Xbox hands an unset buffer with them.
void LevelScript_RecordIsInGarage(LevelScript* script, int32_t force)
{
    constexpr int32_t kEventIn = 53;
    constexpr int32_t kEventOut = 54;
    if (!g_session.hasFirstPlayer)
        return;
    PitStopGarage* const garage = script->world->level->garage;
    const bool in = garage && Garage_IncludesPlayer(garage, g_session.players[0]);
    if (!force && in == (script->wasInGarage != 0))
        return;
    uint8_t unused[8] = {};
    script->recorder->RecordEvent(script, in ? kEventIn : kEventOut, unused);
    script->wasInGarage = in;
}

// 0x82530908. Records what the first player rides, by its handle id, when that changes, or always when force is set.
// The Xbox reads the handle without checking that it was found.
void LevelScript_RecordPlayerRide(LevelScript* script, int32_t force)
{
    constexpr int32_t kEvent = 52;
    constexpr uint32_t kPads = 4;
    if (!g_session.hasFirstPlayer)
        return;
    Profile* const player = g_session.players[0];
    Entity* ride = nullptr;
    bool riding = false;
    if (player && !player->isAI && static_cast<uint32_t>(player->padIndex) < kPads)
    {
        if (Entity* const entity = script->world->players[player->padIndex].entity)
        {
            ride = entity->ride ? entity->ride : entity;
            riding = entity->ride != nullptr;
        }
    }
    if (!force && riding == (script->wasRiding != 0) && (!riding || ride == script->lastRide))
        return;
    ScriptHandle* const handle = ScriptHandles_Find(&script->handles, ride, 0);
    const LevelScriptEventPlayerRide event = {riding ? static_cast<int32_t>(handle->id) : -1, riding};
    script->recorder->RecordEvent(script, kEvent, &event);
    script->wasRiding = riding;
    script->lastRide = riding ? ride : nullptr;
}

// 0x82530AF8. Records whether the world's cutscene player has a cutscene (event 55) or not (56) when that changes, or
// always when force is set. The Xbox hands an unset buffer with them.
void LevelScript_RecordIsInCutscene(LevelScript* script, int32_t force)
{
    constexpr int32_t kEventPlaying = 55;
    constexpr int32_t kEventStopped = 56;
    const bool playing = script->world->cutscenePlayer->current != nullptr;
    if (!force && playing == (script->wasInCutscene != 0))
        return;
    uint8_t unused[8] = {};
    script->recorder->RecordEvent(script, playing ? kEventPlaying : kEventStopped, unused);
    script->wasInCutscene = playing;
}

// 0x8252D500. Whether the handle moved or turned enough since its last send, once minInterval has passed.
bool Replay_IsTransformDue(const Vec4& position, const Vec4& rotation, const Vec4& lastPosition,
                                     const Vec4& lastRotation, float distanceSq, float now, float lastTime,
                                     float minInterval, float minAngle)
{
    constexpr float kSame = 1e-5f;            // 0x82109B08
    constexpr float kIdentityBound = 0.001f;  // 0x820FEFEC
    const Vec4 identity{0.0f, 0.0f, 0.0f, 1.0f}; // 0x82105F10
    const auto within = [](const Vec4& v, float bound) {
        return std::fabs(v.x) <= bound && std::fabs(v.y) <= bound && std::fabs(v.z) <= bound &&
               std::fabs(v.w) <= bound;
    };
    const auto negated = [](const Vec4& v) { return Vec4{-v.x, -v.y, -v.z, -v.w}; };
    const auto sub = [](const Vec4& a, const Vec4& b) { return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; };
    const auto add = [](const Vec4& a, const Vec4& b) { return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; };

    const float dot = rotation.x * lastRotation.x + rotation.y * lastRotation.y + rotation.z * lastRotation.z +
                      rotation.w * lastRotation.w;
    const Vec4 last = dot >= 0.0f ? lastRotation : negated(lastRotation);
    Vec4 delta = identity;
    if (!within(sub(rotation, last), kSame) && !within(add(rotation, last), kSame))
    {
        delta = Quat_Normalize(Quat_Multiply(rotation, Vec4{-last.x, -last.y, -last.z, last.w}));
        if (!(delta.w >= 0.0f))
            delta = negated(delta);
    }
    float angle = 0.0f;
    if (!within(sub(delta, identity), kIdentityBound) && !within(add(delta, identity), kIdentityBound))
        angle = Math_Acos(delta.w) * 2.0f;

    const Vec4 d = sub(position, lastPosition);
    const bool moved = !(distanceSq >= d.x * d.x + d.y * d.y + d.z * d.z);
    const bool turned = std::fabs(angle) > minAngle;
    return (moved || turned) && now - lastTime > minInterval;
}

// 0x8252E198. Sends the transform of each handle that moved or turned enough (all of them when forced), then of
// the parents of those sent, then of the handles waiting on a parent that was sent.
void LevelScript_RecordTransforms(LevelScript* script, int32_t force)
{
    // Set by the static initialiser 0x82CF15D8 and never changed.
    constexpr float kMinInterval = 0.2f;  // flt_82E28D24
    constexpr float kMinDistance = 0.01f; // flt_82E28D2C
    constexpr float kMinAngle = 0.05f;    // flt_82E28D34

    const float now = script->world->clock.replayTime;
    const auto sendTransform = [&](ScriptHandle* entry) {
        Vec4 position;
        Vec4 rotation;
        if (ScriptHandleKind_GetTransform(entry->kindId, script, entry, &position, &rotation))
        {
            ScriptHandleKind_SendTransform(script, entry, &position, &rotation);
            ScriptHandleKind_NoteSentTransform(entry, &position, &rotation, now);
        }
        entry->wasSent = 1;
    };

    std::unordered_set<ScriptHandle*> waiting;     // handles with a parent, not sent
    std::unordered_set<ScriptHandle*> sentParents; // the parents of handles sent
    ScriptHandleMapCursor cursor;
    for (ScriptHandle* entry = ScriptHandles_MapIterFirst(&script->handles, &cursor); entry;
         entry = ScriptHandles_MapIterNext(&script->handles, &cursor))
    {
        const void* const kind = entry->kindId;
        ScriptHandleKind_Update(kind, script, entry);
        if (!entry->key || !ScriptHandleKind_HasTransform(kind))
            continue;
        ScriptHandle* const parent = ScriptHandleKind_GetParent(kind, script, entry);
        entry->wasSent = 0;
        if (!ScriptHandleKind_AlwaysSend(kind) && !entry->forcesSend && !entry->sendsOnce && !force)
        {
            if (parent)
                waiting.insert(entry);
            continue;
        }
        entry->sendsOnce = 0;
        Vec4 position;
        Vec4 rotation;
        if (!ScriptHandleKind_GetTransform(kind, script, entry, &position, &rotation))
            continue;
        if (!entry->forcesSend && !force && entry->sentTime != 0.0f &&
            !Replay_IsTransformDue(position, rotation, entry->sentPosition, entry->sentRotation,
                                             kMinDistance * kMinDistance, now, entry->sentTime, kMinInterval,
                                             kMinAngle))
        {
            if (parent)
                waiting.insert(entry);
            continue;
        }
        if (parent)
            sentParents.insert(parent);
        ScriptHandleKind_SendTransform(script, entry, &position, &rotation);
        ScriptHandleKind_NoteSentTransform(entry, &position, &rotation, now);
        entry->wasSent = 1;
    }

    for (ScriptHandle* parent : sentParents)
    {
        if (!parent->wasSent)
            sendTransform(parent);
    }
    for (ScriptHandle* entry : waiting)
    {
        const ScriptHandle* const parent = ScriptHandleKind_GetParent(entry->kindId, script, entry);
        if (parent && parent->wasSent && !entry->wasSent)
            sendTransform(entry);
    }
}

// 0x8252FE70. A changed score is sent twice: first with the value last recorded, then with the new one.
void LevelScript_RecordScores(LevelScript* script, int32_t force)
{
    constexpr int32_t kEventFirstValue = 97;
    constexpr int32_t kEventSideScore = 98;
    constexpr int32_t kEventSidePlace = 99;
    constexpr int32_t kEventPlayerScore = 100;
    constexpr int32_t kEventPlayerMedalAndPlace = 101;
    constexpr size_t kNameSize = 60;

    if (!g_session.hasFirstPlayer)
        return;
    const GameWorld* const world = script->world;
    const WorldLevel* const level = world->level;
    if (!level->gameId)
        return;
    char16_t name[kNameSize] = {};
    Profile* const first = g_session.players[0];
    if (!first)
        return;
    const float now = world->clock.replayTime;

    float value = level->playerScores[Session_LookupPlayerValue(first)].shownTime;
    if (g_isOnline && !script->scoreSceneIsShown)
        value = 0.0f;
    // The Xbox shares this slot with the value sent, which offline the player query leaves as it was.
    uint32_t rank = 0;
    if (script->forcedTimeRecords || (value != script->sentTimeValue && std::fabs(now - script->timeValueSentTime) >= script->timeValueInterval))
    {
        script->sentTimeValue = value;
        script->timeValueSentTime = now;
        std::memcpy(&rank, &value, sizeof(rank));
        script->recorder->RecordEvent(script, kEventFirstValue, &value);
    }
    if (script->forcedTimeRecords)
        --script->forcedTimeRecords;

    struct
    {
        int32_t index;
        int32_t value;
    } score;
    if (Multiplayer_IsTeamGame() && g_isOnline)
    {
        for (int32_t i = 0; i < 2; ++i)
        {
            auto& entry = script->sideScores[i];
            int32_t sideScore;
            int32_t unk;
            uint32_t colour;
            LevelGame_GetSideInfo(level, i, &sideScore, &unk, &colour, name, kNameSize);
            rank = static_cast<uint32_t>(unk);
            const float f = static_cast<float>(sideScore);
            const bool changed = f != entry.sentScore && std::fabs(now - entry.scoreSentTime) >= entry.sendInterval;
            if (changed)
            {
                score = {i, static_cast<int32_t>(entry.sentScore)};
                script->recorder->RecordEvent(script, kEventSideScore, &score);
            }
            if (force || changed)
            {
                entry.sentScore = f;
                entry.scoreSentTime = now;
                score = {i, sideScore};
                script->recorder->RecordEvent(script, kEventSideScore, &score);
            }
            if (force || entry.sentPlace != rank)
            {
                entry.sentPlace = rank;
                const struct
                {
                    int32_t index;
                    uint32_t value;
                } event = {i, rank};
                script->recorder->RecordEvent(script, kEventSidePlace, &event);
            }
        }
        return;
    }

    for (int32_t i = 0; i < 8; ++i)
    {
        auto& entry = script->playerScores[i];
        bool valid;
        bool local;
        int32_t playerScore;
        int32_t unk;
        int32_t side;
        int32_t playerColour;
        uint64_t xuid;
        LevelGame_GetPlayerInfo(level, i, &valid, &local, nullptr, &playerScore, &unk, &rank, &side, &playerColour, name,
                                   kNameSize, &xuid);
        if (!valid)
            continue;
        const float f = static_cast<float>(playerScore);
        const bool changed = f != entry.sentScore && std::fabs(now - entry.scoreSentTime) >= entry.sendInterval;
        if (changed)
        {
            score = {i, static_cast<int32_t>(entry.sentScore)};
            script->recorder->RecordEvent(script, kEventPlayerScore, &score);
        }
        if (force || changed)
        {
            entry.sentScore = f;
            entry.scoreSentTime = now;
            score = {i, playerScore};
            script->recorder->RecordEvent(script, kEventPlayerScore, &score);
        }
        if (force || entry.sentMedal != unk || entry.sentPlace != rank)
        {
            entry.sentPlace = rank;
            entry.sentMedal = unk;
            const struct
            {
                int32_t index;
                int32_t value;
                uint32_t value2;
            } event = {i, unk, rank};
            script->recorder->RecordEvent(script, kEventPlayerMedalAndPlace, &event);
        }
    }
}

// 0x82238138. While recording: drops what's over 600 s old, keyframes every 30 s and trims past 6 MB, records the
// state, then the sound handles' volume changes at most every half second, and releases the sounds that stopped.
void LevelScript_UpdateRecording(LevelScript* script)
{
    constexpr float kKeep = 600.0f;         // flt_82102300
    constexpr float kKeyframeEvery = 30.0f; // flt_821024E0
    constexpr uint32_t kMaxBytes = 0x600000;
    constexpr int32_t kSoundPool = 12;
    constexpr int32_t kEventVolume = 46;

    LevelScript* const current = script ? script : Level_CurrentScript();
    if (!current || !current->isRecording)
        return;
    LevelScript* const state = script ? script : Level_CurrentScript();
    if (state && state->isReplay)
        return;

    ReplayRecording* const recording = script->replaySave->recording;
    const GameWorld* const world = script->world;
    const float elapsed = world->clock.replayTime - recording->startTime;
    ReplayRecording_DropChunksOlderThan(recording, elapsed - kKeep);
    if (elapsed - recording->lastKeyframeTime >= kKeyframeEvery)
        ReplayRecording_RecordKeyframe(recording, script);
    if (recording->byteCount > kMaxBytes)
        ReplayRecording_DropOldestChunks(recording, 10);
    LevelScript_RecordTransforms(script, 0);
    LevelScript_RecordScreenBlurs(script);

    // The handles to release, kept until the walk is over.
    FixedPool stopped;
    FixedPool_Init(&stopped, 8, 100);
    ScriptHandleCursor sounds;
    for (ScriptHandle* entry = ScriptHandles_IterFirstOfType(&script->handles, &sounds, kSoundPool); entry;
         entry = ScriptHandles_IterNextOfType(&script->handles, &sounds))
    {
        const GameWorld* const owner = script->world;
        entry->lifeLeft -= owner->clock.stopTime > 0.0f ? 0.0f : owner->clock.timeScale * g_frameTime;
        if (!AudioEmitter_IsHandlePlaying(entry->key) || entry->lifeLeft < 0.0f)
        {
            if (auto** const slot = static_cast<ScriptHandle**>(FixedPool_Alloc(&stopped)))
                *slot = entry;
            continue;
        }
        if (!entry->volumeChanged)
            continue;
        const float now = script->world->clock.replayTime;
        if (now - entry->volumeSentTime < 0.5f)
            continue;
        entry->volumeSentTime = now;
        entry->volumeChanged = 0;
        const LevelScriptEventCueVolume event = {entry->id, entry->volume};
        script->recorder->RecordEvent(script, kEventVolume, &event);
    }

    ArenaCursor cursor = {&stopped.arena.first, nullptr};
    ScriptHandle* const* slot = nullptr;
    if (stopped.arena.first.start && stopped.arena.first.start < stopped.arena.first.cur)
    {
        cursor.element = stopped.arena.first.start - stopped.elementSize;
        slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&stopped, &cursor));
    }
    for (; slot; slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&stopped, &cursor)))
        ScriptHandles_Remove(&script->handles, *slot);
    ChunkedArena_Free(&stopped.arena);

    for (int i = 0; i < 2; ++i)
    {
        LevelScript* const level = Level_CurrentScript();
        if (level && level->keepsHandles && !level->isReplay)
            level->recordsEffectsAndDecals[i] = 1;
    }
    LevelScript_RecordIsInGarage(script, 0);
    LevelScript_RecordScores(script, 0);
    LevelScript_RecordPlayerRide(script, 0);
    LevelScript_RecordIsInCutscene(script, 0);
}

namespace
{
// The ids of an Array, read as 4-byte asset ids whatever its element size.
template <typename F>
void ForEachAssetId(const Array* ids, F&& f)
{
    for (auto* id = reinterpret_cast<const AssetId*>(ids->begin); id < reinterpret_cast<const AssetId*>(ids->end); ++id)
        f(*id);
}

// The level's handle for an effect: the effect's id and where it hangs in the model; events 63 and 64.
struct LevelScriptEventModelEffect
{
    uint32_t id;
    int32_t path[3];
    int32_t index; // 0x10, the effect's place in its model's effects
    uint32_t handle;
};

// What a record of a sound's slider holds; event 44.
struct LevelScriptEventSliderName
{
    uint32_t id;
    char name[0x40];
    int32_t index; // 0x44
};

// Event 81, for pools 13, 19 and 21: the handle's id, its target's effect type and the values it was made with.
struct LevelScriptEventEffectCreated
{
    uint32_t id;
    uint32_t type;
    uint8_t values[0x45]; // the counts and values 8252FAA0 packed
    uint8_t unused[3];
};

// Event 112: the multiplayer game's players and sides.
struct LevelScriptEventGamePlayers
{
    uint8_t game;   // set while the level has a multiplayer game
    uint8_t online; // g_isOnline
    uint8_t teamGame;
    uint8_t unused;
    int32_t first; // 0x04, the local player's entry, else the first valid one, else -1
    struct
    {
        int32_t id; // the handle id of its entity, or -1
        bool valid;
        uint8_t unused[3];
        int32_t side; // 0x08
        int32_t colour;
        char16_t name[16]; // 0x10
        uint64_t xuid;     // 0x30
    } players[8]; // 0x08
    struct
    {
        uint32_t colour;
        char16_t name[128];
    } sides[2]; // 0x1C8
};
static_assert(sizeof(LevelScriptEventGamePlayers) == 976);
} // namespace

// 0x825FFD50. The animation's time, or without one animStateTimeLeft taken from 2..0 to 0..1 in states 1 and 3 to 9.
float vehicleBlock_GetAnimTime(const VehicleBlock* block)
{
    if (block->animation)
        return AnimPlayhead_GetTime_thisadj(&block->animation->clip);
    const int32_t state = block->animState;
    if (state == 1 || state == 3 || (state > 3 && state <= 9))
        return Math_Remap(block->animStateTimeLeft, 2.0f, 0.0f, 0.0f, 1.0f);
    return 0.0f;
}

// 0x82527348. Fills path with the attachment indices from the instance down to the attachment, depth at most.
bool ModelInstance_FindAttachmentPath(ModelInstance* instance, const ModelInstanceAttachment* attachment, int32_t* path,
                                 int32_t depth)
{
    if (depth <= 0 || !instance || !attachment)
        return false;
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        ModelInstanceAttachment* const entry = &instance->attachments[i];
        if (attachment == entry || ModelInstance_FindAttachmentPath(entry->instance, attachment, path + 1, depth - 1))
        {
            *path = i;
            return true;
        }
    }
    return false;
}

// 0x8252F538. Records the effects of the instance and its attachments' instances, adding handles for new ones;
// event 63 with isEntity set, else 64, then 66 or 67 by the effect's isActive.
void LevelScript_RecordModelEffects(LevelScript* script, ModelInstance* root, uint32_t id, bool isEntity,
                                 ModelInstance* instance, ModelInstanceAttachment* attachment)
{
    constexpr int32_t kEffectPool = 10;
    constexpr int32_t kPathDepth = 3;
    const Vec4 identity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    if (!instance)
        return;
    Effect** const effects = instance->effects.effects;
    const int32_t count = static_cast<int32_t>(instance->effects.effectCount);
    for (int32_t i = 0; effects && i < count; ++i)
    {
        Effect* const effect = effects[i];
        ScriptHandle* entry = ScriptHandles_Find(&script->handles, effect, 0);
        if (!entry)
        {
            int32_t path[kPathDepth] = {-1, -1, -1};
            const bool found = ModelInstance_FindAttachmentPath(root, attachment, path, kPathDepth);
            if (attachment && !found)
                continue;
            entry = ScriptHandles_Add(&script->handles, effect, 0, kEffectPool);
            entry->effect.heldBySpawner = 0;
            entry->sentRotation = identity;
            entry->effect.isRecorded = 0;
            entry->effect.spacedParamCount = 0;
            std::memcpy(entry->effect.attachmentPath, path, sizeof(path));
        }
        LevelScriptEventModelEffect event{};
        event.id = id;
        std::memcpy(event.path, entry->effect.attachmentPath, sizeof(event.path));
        event.index = i;
        event.handle = entry->id;
        script->recorder->RecordEvent(script, isEntity ? 63 : 64, &event);
        const uint32_t handle = entry->id;
        script->recorder->RecordEvent(script, effect->isActive ? 66 : 67, &handle);
    }
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        ModelInstanceAttachment* const child = &instance->attachments[i];
        LevelScript_RecordModelEffects(script, root, id, isEntity, child->instance, child);
    }
}

// 0x8252F948. Only while the script keeps handles and the effect has an id, or always is set; the handle is
// recorded when the script's isRecording is set.
void LevelScript_AddEffect(Effect* effect, const AssetId* id, const void* params, bool heldBySpawner, int32_t flags,
                           const AssetId* colour, bool always, float duration, uint32_t effectType)
{
    constexpr int32_t kEffectPool = 10;
    constexpr AssetId kNoAsset = 232133;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay || !script->recordsEffects[0])
        return;
    if (!(id && *id) && !always)
        return;
    if (!effect || !script->recordsEffectsAndDecals[0])
        return;
    ScriptHandle* const entry = ScriptHandles_Add(&script->handles, effect, 0, kEffectPool);
    if (!entry)
        return;
    entry->effect.heldBySpawner = heldBySpawner;
    entry->effect.isRecorded = 1;
    entry->sentRotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    entry->effect.spacedParamCount = 0;
    entry->effect.effectAsset = id ? *id : 0;
    EffectSpawnBlockXbox block;
    EffectSpawnBlock_ToXbox(static_cast<const EffectSpawnBlock*>(params), &block);
    static_assert(sizeof(entry->effect.spawnBlock) == sizeof(block));
    std::memcpy(entry->effect.spawnBlock, &block, sizeof(block));
    entry->effect.duration = duration;
    entry->effect.effectFlags = static_cast<uint32_t>(flags);
    entry->effect.wasForced = always;
    entry->effect.ownEffectType = effectType;
    entry->effect.colourAsset = colour ? *colour : kNoAsset;
    if (script->isRecording && !script->isReplay)
        LevelScript_OnHandleAdded(script, entry);
}

// 0x8252F100. Records a vehicle block's state: events 30, 28 and 36, its effects, its bones' handles (73) and the
// model values its model asset marks (34).
void LevelScript_RecordVehicleBlock(LevelScript* script, ScriptHandle* entry)
{
    constexpr int kModelValueBitsSlot = 11; // chunk 27: a count, then a bit per value from byte 4
    constexpr int32_t kModelValues = 64;
    auto* const block = static_cast<VehicleBlock*>(entry->key);
    const uint32_t id = entry->id;
    ReplayRecordingBase* const recording = script->recorder;

    const uint32_t event30[2] = {id, block->asset};
    recording->RecordEvent(script, 30, event30);
    ModelInstance* const instance = block->model;
    if (instance)
        LevelScript_RecordModelEffects(script, instance, id, false, instance, nullptr);
    if (block->model)
    {
        const int32_t bones = ModelInstance_GetBoneCount(reinterpret_cast<void**>(block->model));
        for (int32_t i = 0; i < bones; ++i)
        {
            void* const key = reinterpret_cast<void*>(static_cast<uintptr_t>((id << 8) + i));
            const ScriptHandle* const bone = ScriptHandles_Find(&script->handles, key, 1);
            if (!bone)
                continue;
            const struct
            {
                uint32_t handle;
                uint32_t id;
                uint32_t bone;
                uint8_t scaled;
                uint8_t unused[3];
            } event{bone->id, id, bone->blockBone.bone, bone->blockBone.givesScale, {}};
            recording->RecordEvent(script, 73, &event);
        }
    }
    const uint32_t event28[2] = {id, block->damageStage};
    recording->RecordEvent(script, 28, event28);

    // Without an animation the stopped flag is 0; with one it's set while the animation's state is 0.
    const struct
    {
        uint32_t id;
        int32_t state;
        float time;
        float one;
        uint32_t stopped;
        uint32_t one2;
    } event36{id, block->animState, vehicleBlock_GetAnimTime(block), 1.0f,
              block->animation && AnimClip_GetWrapMode(&block->animation->clip) == 0 ? 1u : 0u, 1};
    recording->RecordEvent(script, 36, &event36);

    for (int32_t j = 0; j < kModelValues; ++j)
    {
        ModelInstance* const model = block->model;
        if (!model)
            continue;
        const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
        const auto* const bits = static_cast<const uint8_t*>(chunks->chunks[kModelValueBitsSlot]);
        if (!bits || j >= bits[0] || !((bits[4 + (j >> 3)] >> (j & 7)) & 1))
            continue;
        // The Xbox leaves the last two bytes as event 36's state left them.
        const struct
        {
            uint32_t id;
            uint8_t index;
            uint8_t value;
            uint8_t unused[2];
        } event{id, static_cast<uint8_t>(j),
                static_cast<uint8_t>((model->objectValues.firstSlotValues[j >> 1] >> ((j & 1) * 4)) & 0xF), {}};
        recording->RecordEvent(script, 34, &event);
    }
}

// 0x8252E0F8. Records the tint the handle keeps with event 17 while the script records. The Xbox reads
// recorder through the script given, even when it's null.
void LevelScript_RecordObjectTint(LevelScript* script, ScriptHandle* entry)
{
    const LevelScript* const current = script ? script : Level_CurrentScript();
    if (!current || !current->isRecording)
        return;
    const LevelScript* const state = script ? script : Level_CurrentScript();
    if (state && state->isReplay)
        return;
    const uint32_t event[2] = {entry->id, entry->entityRecord.recordedTint};
    script->recorder->RecordEvent(script, 17, event);
}

// 0x8252EE30. Keeps the non-zero ids of the ten digit models, then records all with event 110 once none is 0.
void LevelScript_NoteDigitModels(LevelScript* script, const uint32_t* ids)
{
    constexpr int32_t kEvent = 110;
    constexpr int kCount = 10;
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay)
        return;
    for (int i = 0; i < kCount; ++i)
    {
        if (ids[i])
            script->digitModelIds[i] = ids[i];
    }
    if (!script->isRecording)
        return;
    uint32_t event[kCount];
    for (int i = 0; i < kCount; ++i)
    {
        if (!script->digitModelIds[i])
            return;
        event[i] = script->digitModelIds[i];
    }
    script->recorder->RecordEvent(script, kEvent, event);
}

namespace
{
void NoteAssetId(LevelScript* script, Array** ids, const AssetId* id, int32_t event)
{
    *static_cast<AssetId*>(Array_Push(ids)) = *id;
    if (!script->isRecording || script->isReplay)
        return;
    AssetId value = *id;
    script->recorder->RecordEvent(script, event, &value);
}
} // namespace

// 0x8252EBE0
void LevelScript_NoteBundle(LevelScript* script, const AssetId* id)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay)
        return;
    NoteAssetId(script, &script->notedBundles, id, 77);
}

// 0x8252ED08
void LevelScript_NoteStreamBundle(LevelScript* script, const AssetId* id)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay)
        return;
    NoteAssetId(script, &script->notedStreamBundles, id, 78);
}

// 0x8252F050. For the first player, records event 111 when the score scene's shown state changes and keeps it in
// scoreSceneIsShown.
void LevelScript_RecordScoreSceneShown(Profile* player, bool show)
{
    constexpr int32_t kEvent = 111;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay || !g_session.hasFirstPlayer || g_session.players[0] != player)
        return;
    if (show != (script->scoreSceneIsShown != 0))
    {
        // The Xbox leaves the second word, the start record's pointer when played back, unset.
        const struct
        {
            uint8_t show;
            uint8_t unk01[3];
            uint32_t unk04;
        } event{show, {}, 0};
        script->recorder->RecordEvent(script, kEvent, &event);
    }
    script->scoreSceneIsShown = show;
}

// 0x8252DFE8. Records the state of the world's 0x7FC objects that have handles.
void LevelScript_RecordEntities(LevelScript* script)
{
    GameWorld* const world = script->world;
    for (WorldObjectEntry* it = InlineArray_Begin<WorldObjectEntry>(world->objects);
         it < InlineArray_End<WorldObjectEntry>(world->objects); ++it)
    {
        if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, it->object, 0))
        {
            ScriptHandleKind_RecordKeyframe(entry->kindId, script, entry, 1);
            LevelScript_SendScale(script, entry, true);
            LevelScript_SendColour(script, entry, true);
        }
        ScriptHandle* const entry = ScriptHandles_Find(&script->handles, it->object, 0);
        if (!entry)
            continue;
        const auto* const entity = reinterpret_cast<const Entity*>(it->object);
        if (!entity->isShownInSlot[0] || entity->hiddenCount)
        {
            const uint32_t event[2] = {entry->id, 1};
            script->recorder->RecordEvent(script, kLevelScriptEventHideObject, event);
        }
        if (entry->entityRecord.hasRecordedTint)
            LevelScript_RecordObjectTint(script, entry);
    }
}

// 0x8252EF98. Records a water layer change with event 48; a null script means Level_CurrentScript's. The Xbox
// leaves the entry bytes as the stack held them.
void LevelScript_RecordWaterLayer(LevelScript* script, int32_t index, int32_t layer, float value, float value2,
                                 int32_t mode)
{
    constexpr int32_t kEvent = 48;
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    struct
    {
        uint8_t entry[0x11C];
        int32_t index; // 0x11C
        int32_t layer;
        float value;
        float value2;
        int32_t mode; // 0x12C
    } event{};
    event.index = index;
    event.layer = layer;
    event.value = value;
    event.value2 = value2;
    event.mode = mode;
    script->recorder->RecordEvent(script, kEvent, &event);
}

// 0x8252DD70. Records the water's sheets entries (event 47) and each entry's body's two layers (event 48).
void LevelScript_RecordWater(LevelScript* script)
{
    constexpr size_t kEntrySize = 0x11C; // the settings, from swellScale on
    LevelWater* const water = script->world->water;
    if (water->bodyCount <= 0)
        return;
    struct
    {
        uint8_t entry[kEntrySize];
        int32_t index; // 0x11C
        int32_t layer;
        float height;
        float speed;
        int32_t mode; // 0x12C
    } event{};
    for (int32_t i = 0; i < static_cast<int32_t>(Array_Count(water->sheets)); ++i)
    {
        const auto* const sheet = static_cast<const LevelWaterSheet*>(Array_At(water->sheets, static_cast<uint32_t>(i)));
        std::memcpy(event.entry, &sheet->swellScale, kEntrySize);
        script->recorder->RecordEvent(script, 47, &event);
        for (int32_t layer = 0; layer < 2; ++layer)
        {
            const int32_t slot = LevelWater_FindBodyForSheet(water, i);
            if (slot < 0)
                continue;
            const LevelWaterBody* const body = water->bodies[slot];
            const auto& bodyLayer = body->layers[layer];
            const bool high = (bodyLayer.flags & 0x80000000u) != 0;
            event.layer = layer;
            event.index = i;
            event.height = high ? bodyLayer.targetHeight : bodyLayer.height;
            event.speed = high ? bodyLayer.speed : 1.0f;
            if (!body->layerEnabled[layer])
                event.mode = 6;
            else
                event.mode = high && (bodyLayer.flags & 0x40000000u) ? 2 : 0;
            script->recorder->RecordEvent(script, 48, &event);
        }
    }
}

// 0x8252D278. Records an effect handle that has its isRecorded set while the script's recordsEffectsAndDecals[0] is,
// then 66 or 67 by its effect's isActive.
void LevelScript_OnHandleAdded(LevelScript* script, ScriptHandle* entry)
{
    if (!entry->effect.isRecorded || !script->recordsEffectsAndDecals[0])
        return;
    // The Xbox leaves the gaps unset.
    struct
    {
        uint32_t id;
        uint32_t asset; // 0x04
        uint8_t unused[8];
        uint8_t params[0x100]; // 0x10
        uint32_t flags;        // 0x110
        uint32_t colour;       // 0x114
        float duration;        // 0x118
        uint8_t ofType;        // 0x11C
        uint8_t unused2[3];
        uint32_t type; // 0x120
        uint8_t unused3[0xC];
    } event{};
    event.id = entry->id;
    event.asset = entry->effect.effectAsset;
    std::memcpy(event.params, entry->effect.spawnBlock, sizeof(event.params));
    event.flags = entry->effect.effectFlags;
    event.colour = entry->effect.colourAsset;
    event.duration = entry->effect.duration;
    event.ofType = entry->effect.wasForced;
    event.type = entry->effect.ownEffectType;
    static_assert(sizeof(event) == 304);
    script->recorder->RecordEvent(script, 62, &event);
    if (const auto* const effect = static_cast<const Effect*>(entry->key))
    {
        const uint32_t handle = entry->id;
        script->recorder->RecordEvent(script, effect->isActive ? 66 : 67, &handle);
    }
}

namespace
{
// Records the effect's handle with the event while the script records and the effect's isActive is as given.
void RecordEffectFlag(Effect* effect, int32_t event, bool set)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, effect, 0);
    if (!entry || !effect || (effect->isActive != 0) != set)
        return;
    const uint32_t handle = entry->id;
    script->recorder->RecordEvent(script, event, &handle);
}

// Whether playback keeps the effect's isActive as it is: it's a replay object of an effect kind that event 62
// didn't spawn, and no replay event is changing it.
bool PlaybackOwnsEffect(Effect* effect)
{
    constexpr int kEffectPool = 10;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isReplay || script->isChangingEffect)
        return false;
    const ReplayObject* const object = ReplayObjects_FindByKey(script, effect);
    return object && kScriptHandleKinds[object->kind].countsAs[kEffectPool] && !object->isShown;
}
} // namespace

// 0x821DDA98. Records event 66 for the effect when its isActive is clear.
void Effect_RecordActivate(Effect* effect)
{
    RecordEffectFlag(effect, 66, false);
}

// 0x821DDB40. Sets the effect's isActive, recording event 66 first.
void Effect_Activate(Effect* effect)
{
    if (PlaybackOwnsEffect(effect))
        return;
    Effect_RecordActivate(effect);
    if (effect)
        effect->isActive = 1;
}

// 0x821DA818. Records event 67 for the effect when its isActive is set.
void Effect_RecordDeactivate(Effect* effect)
{
    RecordEffectFlag(effect, 67, true);
}

// 0x821DA768. Clears the effect's isActive, recording event 67 first.
void Effect_Deactivate(Effect* effect)
{
    if (PlaybackOwnsEffect(effect))
        return;
    Effect_RecordDeactivate(effect);
    if (effect)
        effect->isActive = 0;
}

// 0x8221BA90. Records the parameter's change with event 68 to 71; parameters 2, 3 and 9 to 11 at most every half
// time unit, with the first three seen tracked.
void EffectInstance_RecordParameter(EffectInstance* target, int32_t param, uintptr_t value, int32_t size)
{
    constexpr int32_t kMaxSpaced = 3;
    constexpr float kSpacing = 0.5f; // flt_82000B88
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    ScriptHandle* const entry = ScriptHandles_Find(&script->handles, target->ownerEffect, 0);
    if (!entry)
        return;
    if (param == 2 || param == 3 || param == 9 || param == 10 || param == 11)
    {
        auto& kind = entry->effect;
        int32_t index = -1;
        const int32_t count = kind.spacedParamCount;
        for (int32_t i = 0; i < count; ++i)
        {
            if (kind.spacedParams[i] == param)
            {
                index = i;
                break;
            }
        }
        if (index < 0 && count < kMaxSpaced)
        {
            index = count;
            kind.spacedParams[count] = param;
            kind.paramSentTimes[count] = -1.0f;
            ++kind.spacedParamCount;
        }
        if (index < 0)
            return;
        const float now = script->world->clock.replayTime;
        if (kind.paramSentTimes[index] >= 0.0f && now - kind.paramSentTimes[index] < kSpacing)
            return;
        kind.paramSentTimes[index] = now;
    }
    struct
    {
        uint32_t handle;
        int32_t param;
        uint8_t value[0x20]; // as many bytes as the size, up to event 69's 32
    } event{entry->id, param, {}};
    int32_t type;
    if (size > 4)
    {
        std::memcpy(event.value, reinterpret_cast<const void*>(value), static_cast<size_t>(size));
        type = 69;
    }
    else if (size == 0)
    {
        type = 70;
    }
    else if (size == -1)
    {
        const auto word = static_cast<uint32_t>(value);
        std::memcpy(event.value, &word, sizeof(word));
        type = 71;
    }
    else
    {
        std::memcpy(event.value, reinterpret_cast<const void*>(value), static_cast<size_t>(size));
        type = 68;
    }
    script->recorder->RecordEvent(script, type, &event);
}

// 0x82530CE0. Records a type 10 pool 13 target's points, position and floats with event 84.
void LevelScript_RecordRegionWalls(LevelScript* script, ScriptHandle* entry)
{
    const auto* const target = static_cast<const RegionWalls*>(entry->key);
    // The Xbox leaves the gap and the points past the count unset, and copies count points unchecked.
    struct
    {
        uint32_t id;
        uint8_t unused[0xC];
        Vec4 points[64]; // 0x10
        Vec4 position;   // 0x410
        int32_t count;
        float unk[3];
    } event{};
    static_assert(sizeof(event) == 1072);
    event.id = entry->id;
    event.count = target->cornerCount;
    event.position = target->center;
    event.unk[0] = target->cylinderRadius;
    event.unk[1] = target->wallHeight;
    event.unk[2] = target->alpha;
    std::memcpy(event.points, target->polygonCorners, static_cast<size_t>(event.count) * sizeof(Vec4));
    script->recorder->RecordEvent(script, 84, &event);
}

// 0x8252CEB0. Records pool 13's handles (event 81, then 84 or 114 by their target's type) and pool 19's (81).
void LevelScript_RecordWorldEffects(LevelScript* script)
{
    ScriptHandleCursor cursor;
    for (ScriptHandle* entry = ScriptHandles_IterFirstOfType(&script->handles, &cursor, 13); entry;
         entry = ScriptHandles_IterNextOfType(&script->handles, &cursor))
    {
        LevelScriptEventEffectCreated event{};
        event.id = entry->id;
        event.type = entry->named.effectType;
        std::memcpy(event.values, entry->named.packedValues, sizeof(event.values));
        script->recorder->RecordEvent(script, 81, &event);
        const auto* const target = static_cast<const WorldObject*>(entry->key);
        if (target->bucket == 10)
            LevelScript_RecordRegionWalls(script, entry);
        if (target->bucket == 24)
        {
            const struct
            {
                uint32_t id;
                bool on;
                uint8_t unused[3];
            } event114{entry->id, static_cast<const HologramEffect*>(target)->wantsShown != 0, {}};
            script->recorder->RecordEvent(script, 114, &event114);
        }
    }
    for (ScriptHandle* entry = ScriptHandles_IterFirstOfType(&script->handles, &cursor, 19); entry;
         entry = ScriptHandles_IterNextOfType(&script->handles, &cursor))
    {
        LevelScriptEventEffectCreated event{};
        event.id = entry->id;
        event.type = entry->windFunnel.effectType;
        std::memcpy(event.values, entry->windFunnel.packedValues, sizeof(event.values));
        script->recorder->RecordEvent(script, 81, &event);
    }
}

// 0x8252FAA0
void LevelScript_PackEffectValues(LevelScript* script, uint8_t* record,
                                                       const FxRecordValues& values)
{
    constexpr Vec4 kUnset{-1.0f, -1.0f, -1.0f, -1.0f}; // unk_821007B0
    constexpr AssetId kNone = 0;                       // dword_82108278
    constexpr uint32_t kNoHandle = 0xFFFFFFFFu;
    record[0] = static_cast<uint8_t>(values.objectCount);
    record[1] = static_cast<uint8_t>(values.vectorCount);
    record[2] = static_cast<uint8_t>(values.assetCount);
    record[3] = static_cast<uint8_t>(values.floatCount);
    record[4] = static_cast<uint8_t>(values.wordCount);
    uint8_t* at = record + 5;
    for (int32_t i = 0; i < values.objectCount; ++i, at += sizeof(uint32_t))
    {
        const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, values.objects[i], 0);
        const uint32_t id = entry ? entry->id : kNoHandle;
        std::memcpy(at, &id, sizeof(id));
    }
    for (int32_t i = 0; i < values.vectorCount; ++i, at += sizeof(Vec4))
        std::memcpy(at, values.vectors[i] ? values.vectors[i] : &kUnset, sizeof(Vec4));
    for (int32_t i = 0; i < values.assetCount; ++i, at += sizeof(AssetId))
        std::memcpy(at, values.assets[i] ? values.assets[i] : &kNone, sizeof(AssetId));
    if (values.floatCount > 0)
    {
        std::memcpy(at, values.floats, values.floatCount * sizeof(float));
        at += values.floatCount * sizeof(float);
    }
    if (values.wordCount > 0)
        std::memcpy(at, values.words, values.wordCount * sizeof(uint32_t));
}

// 0x82529270. Effect type 16 gets a pool 19 handle, 30 a pool 21 one that sends its values at most every target's
// secondFade seconds, the rest pool 13.
void LevelScript_AddWorldEffect(LevelScript* script, WorldObject* effect, const FxRecordValues& values)
{
    constexpr int32_t kKeyedType = 16;
    constexpr int32_t kValuesType = 30;
    constexpr float kNeverSent = -9999999.0f; // flt_82109890
    if (!script && !(script = Level_CurrentScript()))
        return;
    if (!script->keepsHandles || script->isReplay)
        return;
    const int32_t type = effect->bucket;
    ScriptHandle* entry;
    const uint8_t* packed;
    if (type == kKeyedType)
    {
        entry = ScriptHandles_Add(&script->handles, effect, 0, 19);
        LevelScript_PackEffectValues(script, entry->windFunnel.packedValues, values);
        entry->windFunnel.effectType = type;
        packed = entry->windFunnel.packedValues;
    }
    else
    {
        entry = ScriptHandles_Add(&script->handles, effect, 0, type == kValuesType ? 21 : 13);
        LevelScript_PackEffectValues(script, entry->named.packedValues, values);
        entry->named.effectType = type;
        packed = entry->named.packedValues;
        if (type == kValuesType)
        {
            entry->screenBlur.sentValue = 0.0f;
            entry->screenBlur.sentTime = kNeverSent;
            entry->screenBlur.sendInterval = static_cast<const ScreenBlurEffect*>(effect)->secondFade;
        }
    }
    if (!script->isRecording)
        return;
    LevelScriptEventEffectCreated event{};
    event.id = entry->id;
    event.type = static_cast<uint32_t>(type);
    std::memcpy(event.values, packed, sizeof(event.values));
    script->recorder->RecordEvent(script, 81, &event);
}

// 0x8252D010. Records each playing sound handle's cue, sliders and volume, and releases those that stopped.
void LevelScript_RecordSounds(LevelScript* script)
{
    constexpr int32_t kSoundPool = 12;
    constexpr float kNoVectorBound = 0.1f; // flt_820FF3BC
    // A vector is not given while x, y and z are within 0.1 of -1 (unk_821007B0).
    const auto given = [](const Vec4& v) {
        return std::fabs(v.x + 1.0f) > kNoVectorBound || std::fabs(v.y + 1.0f) > kNoVectorBound ||
               std::fabs(v.z + 1.0f) > kNoVectorBound;
    };

    FixedPool stopped;
    FixedPool_Init(&stopped, 8, 100);
    ScriptHandleCursor sounds;
    for (ScriptHandle* entry = ScriptHandles_IterFirstOfType(&script->handles, &sounds, kSoundPool); entry;
         entry = ScriptHandles_IterNextOfType(&script->handles, &sounds))
    {
        if (!AudioEmitter_IsHandlePlaying(entry->key))
        {
            if (auto** const slot = static_cast<ScriptHandle**>(FixedPool_Alloc(&stopped)))
                *slot = entry;
            continue;
        }
        LevelScript_SendCueStarted(script, &entry->cue, given(entry->cuePosition) ? &entry->cuePosition : nullptr,
                                 given(entry->cueDirection) ? &entry->cueDirection : nullptr, entry->workspace,
                                 static_cast<int32_t>(entry->id), static_cast<int32_t>(entry->parentHandleId),
                                 entry->startVolume, entry->parent);
        for (int32_t i = 0; i < entry->sliderCount; ++i)
        {
            LevelScriptEventSliderName name{};
            name.id = entry->id;
            name.index = i;
            String_CopyTruncated(name.name, sizeof(name.name), entry->sliderNames[i]);
            script->recorder->RecordEvent(script, 44, &name);
            const struct
            {
                uint32_t id;
                int32_t index;
                float value;
            } value{entry->id, i, Audio_GetSoundSliderValue(entry->key, entry->sliderNames[i])};
            script->recorder->RecordEvent(script, 45, &value);
        }
        if (entry->volumeWasSet)
        {
            const LevelScriptEventCueVolume event = {entry->id, entry->volume};
            script->recorder->RecordEvent(script, 46, &event);
        }
    }

    ArenaCursor cursor = {&stopped.arena.first, nullptr};
    ScriptHandle* const* slot = nullptr;
    if (stopped.arena.first.start && stopped.arena.first.start < stopped.arena.first.cur)
    {
        cursor.element = stopped.arena.first.start - stopped.elementSize;
        slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&stopped, &cursor));
    }
    for (; slot; slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&stopped, &cursor)))
        ScriptHandles_Remove(&script->handles, *slot);
    ChunkedArena_Free(&stopped.arena);
}

// 0x8252F8A8. Records a pool 15 handle with event 105.
void LevelScript_RecordSpawnObject(LevelScript* script, ScriptHandle* entry)
{
    // The Xbox leaves the gaps unset.
    struct
    {
        uint32_t id;
        uint32_t model; // 0x04
        uint8_t unused[8];
        Vec4 position; // 0x10
        Vec4 rotation; // 0x20
        uint8_t tintAndOpacity[0x20];
        uint32_t owner; // 0x50
        uint8_t unused2[0xC];
    } event{};
    static_assert(sizeof(event) == 96);
    event.id = entry->id;
    event.model = entry->objectPart.modelAsset;
    event.position = entry->objectPart.position;
    event.rotation = entry->objectPart.rotation;
    std::memcpy(event.tintAndOpacity, entry->objectPart.tintAndOpacity, sizeof(event.tintAndOpacity));
    event.owner = entry->objectPart.ownerHandleId;
    script->recorder->RecordEvent(script, 105, &event);
}

// 0x82274C60. Records the multiplayer game's players and sides with event 112, then the scores.
void LevelScript_RecordGamePlayers(LevelScript* script)
{
    constexpr uint32_t kPlayers = 8;
    constexpr uint32_t kSides = 2;
    const WorldLevel* const level = script->world->level;
    LevelScriptEventGamePlayers event{};
    event.online = g_isOnline;
    event.teamGame = Multiplayer_IsTeamGame();
    event.game = level->gameId != 0;
    event.first = -1;
    for (uint32_t i = 0; i < kPlayers; ++i)
    {
        auto& player = event.players[i];
        bool local = false;
        uintptr_t key = 0;
        int32_t score = 0;
        int32_t unk = 0;
        uint32_t rank = 0;
        LevelGame_GetPlayerInfo(level, static_cast<int32_t>(i), &player.valid, &local, &key, &score, &unk, &rank,
                                   &player.side, &player.colour, player.name, 16, &player.xuid);
        player.id = -1;
        if (player.valid && key)
        {
            if (const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, reinterpret_cast<void*>(key), 0))
                player.id = static_cast<int32_t>(entry->id);
        }
        if (player.valid && event.first == -1)
            event.first = static_cast<int32_t>(i);
        if (local && player.valid)
            event.first = static_cast<int32_t>(i);
    }
    for (uint32_t i = 0; i < kSides; ++i)
    {
        int32_t score = 0;
        int32_t unk = 0;
        LevelGame_GetSideInfo(level, static_cast<int32_t>(i), &score, &unk, &event.sides[i].colour,
                                   event.sides[i].name, 128);
    }
    script->recorder->RecordEvent(script, 112, &event);
    LevelScript_RecordScores(script, 1);
}

// 0x8252D7D0. Records the script's scoreTimeAward with event 93. The Xbox leaves the second word unset.
void LevelScript_RecordScoreTimeAward(LevelScript* script)
{
    const auto& block = script->scoreTimeAward;
    const struct
    {
        uint32_t unk00;
        uint32_t unused;
        uint32_t unk08;
        float unk0C;
        uint32_t unk10;
        uint32_t unk14;
        uint32_t unk18;
        uint32_t unk1C;
        uint32_t unk20;
        uint32_t unk24;
        uint32_t unk28;
        uint32_t unk2C[4];
        uint32_t unk3C;
        uint32_t online;
    } event{block.scoreColour, 0, block.score, block.time, block.timeUpKind, block.showsTime, block.showsScore, block.showsRanking,
            block.scoreIsPosition, block.showsHealth, block.rankMode, {block.barValues[0], block.barValues[1], block.barValues[2], block.barValues[3]},
            block.lowerIsBetter, g_isOnline};
    static_assert(sizeof(event) == 68);
    script->recorder->RecordEvent(script, 93, &event);
}

// 0x8252FC80. Records the asset ids the script noted: the multiplayer frontend bundles online, then notedBundles's
// (event 77), notedStreamBundles's (78) and notedAssets's (76).
void LevelScript_RecordNotedAssets(LevelScript* script)
{
    ReplayRecordingBase* const recording = script->recorder;
    if (g_isOnline)
    {
        AssetId id = AssetId_FromName("aid_bundle_banjox_ui_frontend_multiplayer", 0);
        recording->RecordEvent(script, 77, &id);
        id = AssetId_FromName("aid_streambundle_banjox_ui_frontend_multiplayer", 0);
        recording->RecordEvent(script, 78, &id);
    }
    ForEachAssetId(script->notedBundles, [&](AssetId id) { script->recorder->RecordEvent(script, 77, &id); });
    ForEachAssetId(script->notedStreamBundles, [&](AssetId id) { script->recorder->RecordEvent(script, 78, &id); });
    ForEachAssetId(script->notedAssets, [&](AssetId id) { script->recorder->RecordEvent(script, 76, &id); });
}

// 0x82528188. Records the whole state of the level into the recording recorder points at.
void LevelScript_RecordLevelState(LevelScript* script)
{
    constexpr int32_t kBlockPool = 1;
    constexpr int32_t kEffectPool = 10;
    constexpr int32_t kPartPool = 15;
    GameWorld* const world = script->world;
    script->replaySave->level = world->assetId;
    LevelScript_RecordNotedAssets(script);

    bool all = true;
    for (const uint32_t value : script->digitModelIds)
        all = all && value != 0;
    if (all)
    {
        uint32_t event[10];
        std::memcpy(event, script->digitModelIds, sizeof(event));
        script->recorder->RecordEvent(script, 110, event);
    }

    const SkyModels* const sky = script->world->skyModels;
    if (sky->models[0].model)
    {
        struct
        {
            AssetId model;
            float scale;
            float angleRates[3]; // 0x14
            uint32_t staysAtOrigin;
            uint32_t unk28;
            int32_t marksStencil;
        } event[4]{};
        for (int i = 0; i < 4; ++i)
        {
            const SkyModel& entry = sky->models[i];
            if (!entry.model)
                continue;
            event[i].model = entry.model->assetId;
            event[i].scale = entry.scale;
            event[i].staysAtOrigin = entry.staysAtOrigin;
            event[i].unk28 = entry.unk28;
            event[i].marksStencil = entry.marksStencil;
            std::memcpy(event[i].angleRates, entry.spinRates, sizeof(event[i].angleRates));
        }
        static_assert(sizeof(event) == 128);
        script->recorder->RecordEvent(script, 75, event);
    }

    const GameWorld* const current = script->world;
    const Vec4 bounds[4] = {current->bounds.lowCorner, current->bounds.highCorner, current->lowCorner, current->highCorner};
    script->recorder->RecordEvent(script, 38, bounds);

    ScriptHandleCursor cursor;
    for (ScriptHandle* entry = ScriptHandles_IterFirstOfType(&script->handles, &cursor, kBlockPool); entry;
         entry = ScriptHandles_IterNextOfType(&script->handles, &cursor))
        LevelScript_RecordVehicleBlock(script, entry);
    LevelScript_RecordEntities(script);
    LevelScript_RecordWater(script);
    LevelScript_RecordTransforms(script, 1);
    for (ScriptHandle* entry = ScriptHandles_IterFirstOfType(&script->handles, &cursor, kEffectPool); entry;
         entry = ScriptHandles_IterNextOfType(&script->handles, &cursor))
        LevelScript_OnHandleAdded(script, entry);
    LevelScript_RecordWorldEffects(script);
    LevelScript_RecordSounds(script);
    for (ScriptHandle* entry = ScriptHandles_IterFirstOfType(&script->handles, &cursor, kPartPool); entry;
         entry = ScriptHandles_IterNextOfType(&script->handles, &cursor))
        LevelScript_RecordSpawnObject(script, entry);

    const WorldEnvironment* const environment = script->world->environment;
    for (int32_t i = 0; i < environment->lightCount; ++i)
    {
        const int32_t event[2] = {environment->lights[i].lightId, environment->lights[i].isOn};
        script->recorder->RecordEvent(script, 49, event);
    }
    LevelScript_RecordGamePlayers(script);
    if (script->scoreTimeAward.isShown)
        LevelScript_RecordScoreTimeAward(script);
    LevelScript_RecordPlayerRide(script, 1);
    const uint32_t camera = script->cameraHandle->id;
    script->recorder->RecordEvent(script, 57, &camera);
    LevelScript_RecordIsInGarage(script, 1);
    LevelScript_RecordIsInCutscene(script, 1);
    uint8_t unused[8] = {}; // the Xbox hands an unset buffer
    script->recorder->RecordEvent(script, 107, unused);
}

namespace
{
// The inlined point transform, row vectors.
Vec4 TransformPoint(const Vec4& v, const Matrix44& m)
{
    return Vec4{v.x * m.r[0].x + v.y * m.r[1].x + v.z * m.r[2].x + m.r[3].x,
                v.x * m.r[0].y + v.y * m.r[1].y + v.z * m.r[2].y + m.r[3].y,
                v.x * m.r[0].z + v.y * m.r[1].z + v.z * m.r[2].z + m.r[3].z,
                v.x * m.r[0].w + v.y * m.r[1].w + v.z * m.r[2].w + m.r[3].w};
}

// The state, then the bytes the kind keeps of its own at 0x280.
template <size_t Extra>
void RecordStateWithExtra(LevelScript* script, ScriptHandle* entry, int32_t event)
{
    struct
    {
        LevelScriptEntityState state;
        uint8_t extra[Extra];
    } record;
    static_assert(sizeof(record) == sizeof(LevelScriptEntityState) + Extra);
    LevelScriptEntityState_Fill(static_cast<Entity*>(entry->key), &record.state, &entry->entityRecord);
    record.state.id = entry->id;
    std::memcpy(record.extra, entry->spawnExtra, Extra);
    script->recorder->RecordEvent(script, event, &record);
}

// Copies the name as far as 255 bytes and ends it.
void CopyName(char (&out)[0x100], const char* name)
{
    size_t i = 0;
    for (; i + 1 < sizeof(out) && name[i]; ++i)
        out[i] = name[i];
    out[i] = '\0';
}
} // namespace

// 0x82349A98
Matrix44* MovingPart_GetFrameWithoutOffset(Matrix44* out, const MovingPart* entry)
{
    *out = Matrix44_Multiply(entry->boneFrame, Matrix_Inverse(entry->offsetMatrix));
    return out;
}

// 0x8252F7C8. The handle's 0x1C0 bytes from 0x70, with the entity's position, angles, scaleX, modelScale and model id
// written over parts of them.
void LevelScriptEntityState_Fill(Entity* entity, LevelScriptEntityState* out, const void* state)
{
    std::memcpy(reinterpret_cast<uint8_t*>(out) + offsetof(LevelScriptEntityState, unk04), state, 0x1C0);
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    Vector3_Store(out->position, entity->position);
    std::memcpy(out->angles, angles, sizeof(angles));
    const auto* const instance = reinterpret_cast<const ModelInstance*>(entity->model);
    out->model = instance ? instance->assetId : 0;
    out->modelScale = entity->modelScale;
    out->scaleX = entity->scaleX;
}

// 0x8252C118. Words 2 and 14: the state, with event 21.
// 0x8252A328: word 14's, a branch to it
void ScriptHandleKind_RecordEntityState(const void*, LevelScript* script, ScriptHandle* entry)
{
    LevelScriptEntityState state;
    LevelScriptEntityState_Fill(static_cast<Entity*>(entry->key), &state, &entry->entityRecord);
    state.id = entry->id;
    script->recorder->RecordEvent(script, 21, &state);
}

// 0x8252CD20. Word 3's: the state, with event 24.
void ScriptHandleKind_RecordVehicleState(const void*, LevelScript* script, ScriptHandle* entry)
{
    LevelScriptEntityState state;
    LevelScriptEntityState_Fill(static_cast<Entity*>(entry->key), &state, &entry->entityRecord);
    state.id = entry->id;
    script->recorder->RecordEvent(script, 24, &state);
}

// 0x8252A2A0. Word 7's: the state and its 0x1D8 bytes, with event 59.
void ScriptHandleKind_RecordBackgroundState(const void*, LevelScript* script, ScriptHandle* entry)
{
    RecordStateWithExtra<0x1D8>(script, entry, 59);
}

// 0x82529FD8. Word 10's: the state and its 0x1E8 bytes, with event 89.
void ScriptHandleKind_RecordAirGateState(const void*, LevelScript* script, ScriptHandle* entry)
{
    RecordStateWithExtra<0x1E8>(script, entry, 89);
}

// 0x8252CE30. Word 18's: the state and its 0x1C4 bytes, with event 58.
void ScriptHandleKind_RecordScoreboardState(const void*, LevelScript* script, ScriptHandle* entry)
{
    RecordStateWithExtra<0x1C4>(script, entry, 58);
}

// 0x8252A190. Word 22's: the state and its 0x214 bytes, with event 91.
void ScriptHandleKind_RecordMrPatchState(const void*, LevelScript* script, ScriptHandle* entry)
{
    RecordStateWithExtra<0x214>(script, entry, 91);
}

// 0x8252CB80. Word 17's: the state with its capsule's height and radius (event 23), else as word 2's; then event 50
// for a local entity whose player isn't skipped and is in slot 0.
void ScriptHandleKind_RecordActorState(const void* kind, LevelScript* script, ScriptHandle* entry)
{
    auto* const entity = static_cast<Entity*>(entry->key);
    const ActorCapsule* const body = entity->body ? entity->body->capsule : nullptr;
    if (body)
    {
        struct
        {
            LevelScriptEntityState state;
            float height; // 0x58
            float radius; // 0x5C
        } event;
        static_assert(sizeof(event) == 0x1CC);
        LevelScriptEntityState_Fill(entity, &event.state, &entry->entityRecord);
        event.state.id = entry->id;
        event.height = body->height;
        event.radius = body->radius;
        script->recorder->RecordEvent(script, 23, &event);
    }
    else
    {
        ScriptHandleKind_RecordEntityState(kind, script, entry);
    }
    const bool local = entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
    if (!local)
        return;
    Profile* const player = entity->player;
    if (player && !player->isAI && Player_SlotFromController(player) == 0)
        LevelScript_RecordFollowedEntity(script, entity);
}

// 0x8252DF40. Records the entity's handle id, or -1, with event 50; without an entity, the first of the world's
// actors entries Entity_PassesQueryFlags passes with flag 0x2000.
void LevelScript_RecordFollowedEntity(LevelScript* script, Entity* entity)
{
    if (!entity)
    {
        GameWorld* const world = script->world;
        for (WorldActorEntry* it = world->actors; it < world->actorsEnd; ++it)
        {
            auto* const candidate = reinterpret_cast<Entity*>(it->actor);
            if (Entity_PassesQueryFlags(nullptr, candidate, 0x2000))
            {
                entity = candidate;
                break;
            }
        }
    }
    const ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0);
    const int32_t id = handle ? static_cast<int32_t>(handle->id) : -1;
    script->recorder->RecordEvent(script, 50, &id);
}

// 0x8252F390. Records where a vehicle's block sits (event 31) when its vehicle's handle changed or when forced:
// relative to another block with a handle when asked and the vehicle has more than one, else as stored.
void LevelScript_RecordBlockPlacement(LevelScript* script, VehicleBlock* block, bool relative, bool force)
{
    const ScriptHandle* const vehicleHandle = ScriptHandles_Find(&script->handles, block->vehicle, 0);
    ScriptHandle* const handle = ScriptHandles_Find(&script->handles, block, 0);
    if (!vehicleHandle || !handle || (handle->sentVehicleHandleId == vehicleHandle->id && !force))
        return;
    auto* const vehicle = static_cast<Entity*>(vehicleHandle->key);
    handle->sentVehicleHandleId = vehicleHandle->id;
    struct
    {
        uint32_t vehicle;
        uint32_t block;
        int32_t other;     // 0x08, the other block's handle id, or -1
        uint32_t position; // 0x0C, packed
        uint32_t unkF0;
        uint32_t unk388;
    } event{vehicleHandle->id, handle->id, -1, block->cell, block->turn, block->colour};
    if (relative)
    {
        if (vehicle->blockGrid.sizesAreStale)
            VehicleBlockGrid_UpdateBounds(&vehicle->blockGrid);
        // The Xbox reads a null block when no other has a handle; that's taken here as not relative.
        for (VehicleBlockEntry* it = vehicle->blocks; vehicle->blockGrid.blockCount > 1 && it < vehicle->blocksEnd; ++it)
        {
            if (it->block == block)
                continue;
            if (const ScriptHandle* const other = ScriptHandles_Find(&script->handles, it->block, 0))
            {
                event.other = static_cast<int32_t>(other->id);
                event.position = PackedGridPos_Sub(block->cell, it->block->cell);
                break;
            }
        }
    }
    script->recorder->RecordEvent(script, 31, &event);
}

// 0x8252D890. Adds a pool 7 handle for the entry posed by its matrices, then records it (events 2 and 120) once the
// path to its attachment is found. The Xbox moves the unset v76 for the position and reads a null body's name.
void LevelScript_RecordMovingPart(LevelScript* script, MovingPart* entry, bool isDartboardPlatform)
{
    constexpr int32_t kPool = 7;
    constexpr int32_t kPathDepth = 3;
    if (!entry)
        return;
    ModelInstanceAttachment* const attachment = entry->attachment;
    ScriptHandle* handle = ScriptHandles_Find(&script->handles, entry, 0);
    if (!handle)
    {
        handle = ScriptHandles_Add(&script->handles, entry, 0, kPool);
        handle->movingPart.bone = entry->bone;
        handle->movingPart.pathWasLookedFor = 0;
        handle->movingPart.pathWasFound = 0;
        handle->movingPart.isAdded = 1;
        handle->movingPart.attachmentPath[0] = handle->movingPart.attachmentPath[1] = handle->movingPart.attachmentPath[2] = -1;
        Matrix44 m;
        MovingPart_GetFrameWithoutOffset(&m, entry);
        handle->movingPart.position = m.r[3];
        handle->movingPart.rotation = Quat_Normalize(Quat_FromMatrix(m));
        if (entry->body)
            handle->movingPart.position = TransformPoint(HavokRigidBody_CenterOfMassLocal(entry->body), m);
    }
    if (!handle->movingPart.pathWasLookedFor)
    {
        handle->movingPart.pathWasLookedFor = 1;
        handle->movingPart.pathWasFound = ModelInstance_FindAttachmentPath(reinterpret_cast<ModelInstance*>(entry->entity->model),
                                                          attachment, handle->movingPart.attachmentPath, kPathDepth);
    }
    if (attachment && !handle->movingPart.pathWasFound)
        return;
    const ScriptHandle* const owner = ScriptHandles_Find(&script->handles, entry->entity, 0);
    if (!owner)
        return;
    struct
    {
        uint32_t owner;
        int32_t path[3];
        uint32_t bone;    // 0x10
        uint32_t handle;  // 0x14
        uint8_t isDartboardPlatform; // 0x18
        char name[0x100];
        uint8_t unused[3];
    } event{};
    static_assert(sizeof(event) == 0x11C);
    event.owner = owner->id;
    event.isDartboardPlatform = isDartboardPlatform;
    event.bone = entry->bone;
    std::memcpy(event.path, handle->movingPart.attachmentPath, sizeof(event.path));
    CopyName(event.name, entry->body ? HavokEntity_Name(entry->body) : "");
    event.handle = handle->id;
    script->recorder->RecordEvent(script, 2, &event);
    const uint32_t id = handle->id;
    script->recorder->RecordEvent(script, 120, &id);
}

// 0x8252DC48. As 8252D890 for a pool 16 handle of type 4, recorded with event 3.
void LevelScript_RecordMovingPartBone(LevelScript* script, MovingPart* entry)
{
    constexpr int32_t kPool = 16;
    constexpr int32_t kType = 4;
    constexpr int32_t kPathDepth = 3;
    if (!entry)
        return;
    ModelInstanceAttachment* const attachment = entry->attachment;
    ScriptHandle* handle = ScriptHandles_Find(&script->handles, entry, kType);
    if (!handle)
    {
        handle = ScriptHandles_Add(&script->handles, entry, kType, kPool);
        handle->movingPartBone.pathWasLookedFor = 0;
        handle->movingPartBone.pathWasFound = 0;
        handle->movingPartBone.bone = entry->bone;
        handle->movingPartBone.attachmentPath[0] = handle->movingPartBone.attachmentPath[1] = handle->movingPartBone.attachmentPath[2] = -1;
    }
    if (!handle->movingPartBone.pathWasLookedFor)
    {
        handle->movingPartBone.pathWasLookedFor = 1;
        handle->movingPartBone.pathWasFound = ModelInstance_FindAttachmentPath(reinterpret_cast<ModelInstance*>(entry->entity->model),
                                                           attachment, handle->movingPartBone.attachmentPath, kPathDepth);
    }
    if (attachment && !handle->movingPartBone.pathWasFound)
        return;
    const ScriptHandle* const owner = ScriptHandles_Find(&script->handles, entry->entity, 0);
    if (!owner)
        return;
    struct
    {
        uint32_t owner;
        int32_t path[3];
        uint32_t bone;   // 0x10
        uint32_t handle; // 0x14
    } event{owner->id, {}, entry->bone, handle->id};
    std::memcpy(event.path, handle->movingPartBone.attachmentPath, sizeof(event.path));
    script->recorder->RecordEvent(script, 3, &event);
}

// 0x8252C188. The entity kinds' keyframe: the kind's state, the entity's movingParts entries, its effects, its
// bones' handles (event 72), its model values (86) and its playing animations (4).
void ScriptHandleKind_RecordEntityKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry)
{
    constexpr int32_t kDartboardPlatformType = 122;
    constexpr int kModelValueBitsSlot = 11; // chunk 27: a count, then a bit per value from byte 4
    constexpr int32_t kModelValues = 64;
    auto* const entity = static_cast<Entity*>(entry->key);
    const uint32_t id = entry->id;
    ScriptHandleKind_RecordState(kind, script, entry);
    const bool isDartboardPlatform = entity->type == kDartboardPlatformType;
    for (MovingPart* it = entity->movingParts; it < entity->movingPartsEnd; ++it)
    {
        LevelScript_RecordMovingPart(script, it, isDartboardPlatform);
        if (isDartboardPlatform)
            LevelScript_RecordMovingPartBone(script, it);
    }

    auto* const instance = reinterpret_cast<ModelInstance*>(entity->model);
    LevelScript_RecordModelEffects(script, instance, id, true, instance, nullptr);
    if (instance)
    {
        const int32_t bones = ModelInstance_GetBoneCount(entity->model);
        for (int32_t i = 0; i < bones; ++i)
        {
            void* const key = reinterpret_cast<void*>(static_cast<uintptr_t>((id << 8) + i));
            const ScriptHandle* const bone = ScriptHandles_Find(&script->handles, key, 1);
            if (!bone)
                continue;
            const uint32_t event[3] = {bone->id, id, bone->kindBone.bone};
            script->recorder->RecordEvent(script, 72, event);
        }
    }

    for (int32_t j = 0; j < kModelValues; ++j)
    {
        const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
        if (!model)
            continue;
        const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
        const auto* const bits = static_cast<const uint8_t*>(chunks->chunks[kModelValueBitsSlot]);
        if (!bits || j >= bits[0] || !((bits[4 + (j >> 3)] >> (j & 7)) & 1))
            continue;
        const uint8_t index = static_cast<uint8_t>(j);
        const LevelScriptEventSetModelValue event{id, index, Entity_GetModelValue(entity, index), 0};
        script->recorder->RecordEvent(script, kLevelScriptEventSetModelValue, &event);
    }

    const EntityAnimSlots* const slots = entity->animSlots;
    if (!slots)
        return;
    for (uint32_t i = 0; i < slots->slotCount; ++i)
    {
        const Animation* const anim = slots->slots[i]->animation;
        if (!anim || !anim->assetId)
            continue;
        AnimMixParams params;
        params.speed = AnimClip_GetLength(&anim->clip);
        params.blendType = 34;
        params.layerFade = 0.5f;
        params.startTime = AnimPlayhead_GetTime_thisadj(&anim->clip);
        const int32_t state = AnimClip_GetWrapMode(&anim->clip);
        params.wrapMode = static_cast<uint32_t>(state) <= 2 ? state : 0;
        params.endMode = 65;
        params.playFade = 0.5f;
        LevelScriptEventAnimPlayed event;
        event.id = id;
        event.slot = static_cast<int32_t>(i);
        event.anim = anim->assetId;
        AnimMixParams_Pack(&params, event.params);
        script->recorder->RecordEvent(script, 4, &event);
    }
}

// 0x8252CC80. Word 3's: the keyframe, the entity's damageStage (event 26), then where each of its blocks sits, the
// first as stored and the rest relative to another.
void ScriptHandleKind_RecordVehicleKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry, int32_t force)
{
    ScriptHandleKind_RecordEntityKeyframe(kind, script, entry);
    auto* const entity = static_cast<Entity*>(entry->key);
    const uint32_t event[2] = {entry->id, entity->damageStage};
    script->recorder->RecordEvent(script, 26, event);
    bool first = true;
    for (VehicleBlockEntry* it = entity->blocks; it < entity->blocksEnd; ++it)
    {
        LevelScript_RecordBlockPlacement(script, it->block, !first, static_cast<uint8_t>(force) != 0);
        first = false;
    }
}

// 0x82529F18. Word 10's: the keyframe, its 0x468 (event 90), then LevelScript_RecordVisibility.
void ScriptHandleKind_RecordAirGateKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry)
{
    ScriptHandleKind_RecordEntityKeyframe(kind, script, entry);
    const uint32_t event[2] = {entry->id, entry->word10.gateState};
    script->recorder->RecordEvent(script, 90, event);
    LevelScript_RecordVisibility(static_cast<Entity*>(entry->key));
}

// 0x8252A060. Word 22's: the keyframe, then a pool 23 handle per entry of its entity's ragdoll, with event 92.
void ScriptHandleKind_RecordMrPatchKeyframe(const void* kind, LevelScript* script, ScriptHandle* entry)
{
    constexpr int32_t kPool = 23;
    ScriptHandleKind_RecordEntityKeyframe(kind, script, entry);
    const EntityRagdoll* const list = static_cast<Entity*>(entry->key)->ragdoll;
    if (!list)
        return;
    for (uint32_t i = 0; i < list->ragdoll->entryCount; ++i)
    {
        RagdollBody* const key = &list->bodies[i];
        ScriptHandle* handle = ScriptHandles_Find(&script->handles, key, 0);
        if (!handle)
        {
            handle = ScriptHandles_Add(&script->handles, key, 0, kPool);
            handle->ragdollBody.hasTransform = 0;
        }
        const uint32_t event[3] = {handle->id, entry->id, list->ragdoll->entries[i].entryNumber};
        script->recorder->RecordEvent(script, 92, event);
    }
}
