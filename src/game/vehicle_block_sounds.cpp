#include "game/vehicle_block_sounds.h"

#include <algorithm>
#include <cstring>

#include "core/memory.h"
#include "core/string_util.h"
#include "game/audio_main.h"
#include "game/level_script.h"
#include "game/r1_audio.h"

namespace
{
constexpr uint32_t kFirstPlays = 1;
constexpr uint32_t kSecondPlays = 2;
constexpr uint32_t kFades = 0x10; // in a handle's kindFlags
constexpr int32_t kGroupSlots = 6;
constexpr int32_t kSlotBlocks = 25;

enum QueuedKind : uint32_t
{
    kQueuedPlay,
    kQueuedSlider,
    kQueuedVolume,
    kQueuedStop,
};

uint32_t Kind(const BlockSoundHandle* handle)
{
    return handle->kindFlags & ~kFades;
}

int32_t FindBlock(const BlockSoundSlot* slot, const VehicleBlock* block)
{
    const auto* const end = slot->blocks + slot->blockCount;
    const auto* const found = std::find(slot->blocks, end, block);
    return found == end ? -1 : static_cast<int32_t>(found - slot->blocks);
}

// The slot the handle plays through for the block, or null.
BlockSoundSlot* HeldSlot(const BlockSoundHandle* handle, const VehicleBlock* block)
{
    BlockSoundSlot* const slot = handle->maxSlots ? handle->slot : handle->group->sharedSlot;
    return slot && slot->handle == handle && FindBlock(slot, block) != -1 ? slot : nullptr;
}

void ClearSlot(BlockSoundSlot* slot)
{
    slot->playState = 0;
    slot->handle = nullptr;
    slot->firstSound = AudioEmitterHandle{nullptr, 0xFFFFFFFFu, -1};
    slot->secondSound = slot->firstSound;
    slot->playTime = 0.0f;
    slot->priority = 0.0f;
    slot->blockCount = 0;
}

void LinkFirst(BlockSoundLink* head, BlockSoundLink* link)
{
    link->previous = head;
    link->next = head->next;
    head->next = link;
    if (link->next)
        link->next->previous = link;
}

void Unlink(BlockSoundLink* link)
{
    if (link->previous)
        link->previous->next = link->next;
    if (link->next)
        link->next->previous = link->previous;
    link->previous = nullptr;
    link->next = nullptr;
}

template <typename T>
T* FindNamed(const BlockSoundLink& head, const char* name)
{
    for (auto* it = static_cast<T*>(head.next); it; it = static_cast<T*>(it->next))
    {
        if (!std::strcmp(it->name, name))
            return it;
    }
    return nullptr;
}

// Starts a cue in one of the slot's two sounds and marks it when it plays.
bool StartCue(const BlockSounds* sounds, BlockSoundSlot* slot, uint32_t which, const uint32_t* cue, bool own,
              const Vec4* position)
{
    AudioEmitterHandle* const sound = which == kFirstPlays ? &slot->firstSound : &slot->secondSound;
    AudioEmitter_PlayCue(&sounds->world->audioWorkspace, sound, cue, nullptr, own ? 4 : 0, position, nullptr, 1.0f);
    return AudioEmitter_IsPlaying(sound);
}

void StopCue(BlockSoundSlot* slot, uint32_t which)
{
    AudioEmitterHandle* const sound = which == kFirstPlays ? &slot->firstSound : &slot->secondSound;
    if (!AudioEmitter_IsPlaying(sound))
        return;
    AudioEmitter_Release(sound, true, 0);
    slot->playState &= ~which;
}

// Tells the slot's sounds how many blocks hold it.
void SetMultiplier(BlockSoundSlot* slot, const BlockSoundHandle* handle)
{
    if (!slot->handle)
        return;
    const auto count = static_cast<float>(slot->blockCount);
    const uint32_t kind = Kind(handle);
    if (kind == 1 || kind == 2)
        BlockSoundSlot_SetSlider(slot, "multiplier", std::min(std::max(count, handle->secondCueCount), handle->maxMultiplier));
    else if (kind == 3)
        BlockSoundSlot_SetSlider(slot, "interactive_multiplier", count >= handle->secondCueCount ? 1.0f : 0.0f);
}

void StopGroups(BlockSounds* sounds)
{
    for (BlockSoundLink* it = sounds->groups.next; it; it = it->next)
    {
        auto* const group = static_cast<BlockSoundGroup*>(it);
        BlockSounds_StopSlot(sounds, group->sharedSlot, false);
        for (int32_t i = 0; i < group->slotCount; ++i)
            BlockSounds_StopSlot(sounds, group->slots + i, false);
    }
}

// The one of the first count slots that has played longest, of those with a lower priority or, with same, its own.
BlockSoundSlot* LongestPlaying(BlockSoundSlot* slots, int32_t count, float priority, bool same)
{
    BlockSoundSlot* best = nullptr;
    int32_t time = 0;
    for (BlockSoundSlot* slot = slots; slot < slots + count; ++slot)
    {
        if (!same && !slot->blockCount)
            return slot;
        if (slot->playTime >= static_cast<float>(time) && (same ? slot->priority == priority : slot->priority < priority))
        {
            best = slot;
            time = static_cast<int32_t>(slot->playTime);
        }
    }
    return best;
}
} // namespace

// 0x823A1778
void BlockSounds_Destroy(BlockSounds* sounds)
{
    if (sounds->world)
    {
        StopGroups(sounds);
        sounds->tailCount = 0;
        for (int32_t i = 0; i < sounds->maxTails; ++i)
            sounds->tails[i] = BlockSoundTail{};
    }
    for (BlockSoundLink* it = sounds->groups.next; it;)
    {
        auto* const group = static_cast<BlockSoundGroup*>(it);
        it = it->next;
        for (BlockSoundLink* handle = group->handles.next; handle;)
        {
            BlockSoundLink* const next = handle->next;
            Unlink(handle);
            Mem_Free(static_cast<BlockSoundHandle*>(handle));
            handle = next;
        }
        Unlink(group);
        Mem_Free(group);
    }
    Mem_Free(sounds->queued);
    sounds->queued = nullptr;
    Mem_Free(sounds->tails);
    sounds->tails = nullptr;
}

// 0x823A18B8
BlockSoundGroup* BlockSounds_FindOrAddGroup(BlockSounds* sounds, const char* name)
{
    if (auto* const found = FindNamed<BlockSoundGroup>(sounds->groups, name))
        return found;
    if (sounds->groupCount >= sounds->maxGroups)
        return nullptr;
    auto* const group = static_cast<BlockSoundGroup*>(Mem_Alloc(sizeof(BlockSoundGroup)));
    if (!group)
        return nullptr;
    LinkFirst(&sounds->groups, group);
    ++sounds->groupCount;
    String_CopyTruncated(group->name, sizeof(group->name), name);
    group->handleCount = 0;
    group->handles = BlockSoundLink{};
    group->slotCount = kGroupSlots;
    group->playingCount = 0;
    group->sharedSlot = &group->sharedSlotStorage;
    group->slots = group->slotStorage;
    group->onSlotEmptied = nullptr;
    group->callbackContext = nullptr;
    ClearSlot(&group->sharedSlotStorage);
    for (BlockSoundSlot& slot : group->slotStorage)
        ClearSlot(&slot);
    return group;
}

// 0x823A1A58
BlockSoundHandle* BlockSounds_AcquireHandle(BlockSounds* sounds, const BlockSoundRecord* record,
                                         VehicleBlockSoundCallback callback)
{
    if (!record->name[0] || !record->groupName[0] || !record->cue)
        return nullptr;
    const uint32_t kind = record->kindFlags & ~kFades;
    if (kind != 0 && kind != 3 && !record->secondCue)
        return nullptr;
    BlockSoundGroup* const group = BlockSounds_FindOrAddGroup(sounds, record->groupName);
    if (!group)
        return nullptr;
    auto* handle = FindNamed<BlockSoundHandle>(group->handles, record->name);
    if (!handle)
    {
        handle = static_cast<BlockSoundHandle*>(Mem_Alloc(sizeof(BlockSoundHandle)));
        if (!handle)
            return nullptr;
        LinkFirst(&group->handles, handle);
        ++group->handleCount;
        String_CopyTruncated(handle->name, sizeof(handle->name), record->name);
        handle->kindFlags = record->kindFlags;
        handle->secondCueCount = record->secondCueCount;
        handle->maxMultiplier = record->maxMultiplier;
        handle->maxSlots = record->maxSlots;
        handle->priority = record->priority;
        handle->minPlayTime = record->minPlayTime;
        handle->cue = record->cue;
        handle->secondCue = record->secondCue;
        handle->group = group;
        handle->getPosition = callback;
        handle->slot = nullptr;
        handle->blockCount = 0;
    }
    ++handle->blockCount;
    return handle;
}

// 0x823A1C40
void BlockSounds_SetWorld(BlockSounds* sounds, GameWorld* world)
{
    if (world == sounds->world)
        return;
    if (sounds->world)
        StopGroups(sounds);
    sounds->world = world;
}

// 0x823A1CD8
void BlockSounds_FreeHandle(BlockSounds* sounds, BlockSoundHandle* handle)
{
    if (sounds->world)
    {
        if (BlockSoundGroup* const group = handle->group)
        {
            if (group->sharedSlot->handle == handle)
                BlockSounds_StopSlot(sounds, group->sharedSlot, false);
            for (int32_t i = 0; i < group->slotCount; ++i)
            {
                if (group->slots[i].handle == handle)
                    BlockSounds_StopSlot(sounds, group->slots + i, false);
            }
        }
        for (int32_t i = 0; i < sounds->queuedCount; ++i)
        {
            if (sounds->queued[i].handle == handle)
                sounds->queued[i].handle = nullptr;
        }
    }
    if (sounds->tailCount > 0)
    {
        for (int32_t i = 0; i < sounds->maxTails; ++i)
        {
            if (sounds->tails[i].handle == handle)
            {
                sounds->tails[i].handle = nullptr;
                --sounds->tailCount;
            }
        }
    }
    Unlink(handle);
    --handle->group->handleCount;
    Mem_Free(handle);
}

// 0x823A1E68. A handle without slots of its own shares its group's by priority; the others stop that one first.
BlockSoundSlot* BlockSounds_Play(BlockSounds* sounds, BlockSoundHandle* handle, VehicleBlock* block,
                                       const Vec4* position)
{
    BlockSoundGroup* const group = handle->group;
    if (!sounds->world)
        return nullptr;
    BlockSoundSlot* slot = nullptr;
    bool stop = true;
    if (!handle->maxSlots)
    {
        slot = group->sharedSlot;
        if (slot->handle == handle)
        {
            if (FindBlock(slot, block) != -1)
                return slot;
            stop = false;
        }
        else if (slot->handle && slot->priority >= handle->priority)
        {
            return nullptr;
        }
    }
    else
    {
        BlockSounds_StopSlot(sounds, group->sharedSlot, true);
        BlockSoundSlot* const last = handle->slot;
        if (last && last->handle == handle && last->playTime <= handle->minPlayTime)
        {
            if (FindBlock(last, block) != -1)
                return last;
            slot = last;
            stop = false;
        }
        else
        {
            const int32_t count = std::min(handle->maxSlots, group->slotCount);
            slot = LongestPlaying(group->slots, count, handle->priority, false);
            if (!slot)
                slot = LongestPlaying(group->slots, count, handle->priority, true);
            if (!slot)
                return nullptr;
        }
    }
    if (stop)
        BlockSounds_StopSlot(sounds, slot, true);
    BlockSounds_AddBlockToSlot(sounds, slot, handle, block, handle->maxSlots == 0, position);
    return slot;
}

// 0x823A2100
int32_t BlockSoundHandle_SetVolume(BlockSoundHandle* handle, VehicleBlock* block, float volume)
{
    const BlockSoundSlot* const slot = HeldSlot(handle, block);
    if (!slot)
        return 0;
    volume = std::min(std::max(volume, 0.0f), 1.0f);
    if (slot->playState & kFirstPlays)
        Audio_SetSoundVolume(slot->firstSound.emitter, volume);
    if (slot->playState & kSecondPlays)
        Audio_SetSoundVolume(slot->secondSound.emitter, volume);
    return 1;
}

// 0x823A21F8
int32_t BlockSounds_Stop(BlockSounds* sounds, BlockSoundHandle* handle, VehicleBlock* block)
{
    BlockSoundSlot* const slot = HeldSlot(handle, block);
    if (!sounds->world || !slot)
        return 0;
    slot->blocks[FindBlock(slot, block)] = slot->blocks[slot->blockCount - 1];
    --slot->blockCount;
    BlockSounds_OnBlockLeftSlot(sounds, slot, handle->maxSlots == 0);
    const BlockSoundGroup* const group = handle->group;
    if (!slot->blockCount && group->onSlotEmptied)
        group->onSlotEmptied(group->callbackContext);
    return 1;
}

// 0x823A2338. Adds the block to the slot, starting the first cue for the first of them and the second at
// secondCueCount.
void BlockSounds_AddBlockToSlot(BlockSounds* sounds, BlockSoundSlot* slot, BlockSoundHandle* handle,
                                    VehicleBlock* block, bool own, const Vec4* position)
{
    const uint32_t kind = Kind(handle);
    if (!slot->blockCount)
    {
        if (StartCue(sounds, slot, kFirstPlays, &handle->cue, own, position))
        {
            slot->playTime = 0.0f;
            slot->handle = handle;
            slot->playState |= kFirstPlays;
            slot->priority = handle->priority;
        }
    }
    else if (static_cast<float>(slot->blockCount + 1) == handle->secondCueCount)
    {
        if (kind == 1)
            StopCue(slot, kFirstPlays);
        if ((kind == 1 || kind == 2) && StartCue(sounds, slot, kSecondPlays, &handle->secondCue, own, position))
            slot->playState |= kSecondPlays;
    }
    if (!(slot->playState & (kFirstPlays | kSecondPlays)))
    {
        slot->playState = 0;
        slot->blockCount = 0;
        slot->handle = nullptr;
        return;
    }
    if (slot->blockCount >= kSlotBlocks)
        return;
    slot->blocks[slot->blockCount++] = block;
    handle->slot = slot;
    SetMultiplier(slot, handle);
}

// 0x823A25B8. After a block left the slot: goes back to the first cue below secondCueCount, or stops without any.
void BlockSounds_OnBlockLeftSlot(BlockSounds* sounds, BlockSoundSlot* slot, bool own)
{
    if (!slot->blockCount)
    {
        BlockSounds_StopSlot(sounds, slot, true);
        return;
    }
    const BlockSoundHandle* const handle = slot->handle;
    if (static_cast<float>(slot->blockCount) == handle->secondCueCount - 1.0f)
    {
        const uint32_t kind = Kind(handle);
        if (kind == 1 || kind == 2)
            StopCue(slot, kSecondPlays);
        if (kind == 1 && !AudioEmitter_IsPlaying(&slot->firstSound) &&
            StartCue(sounds, slot, kFirstPlays, &handle->cue, own, nullptr))
            slot->playState |= kFirstPlays;
    }
    if (slot->playState & (kFirstPlays | kSecondPlays))
        SetMultiplier(slot, handle);
}

// 0x823A2798
void BlockSounds_StopSlot(BlockSounds* sounds, BlockSoundSlot* slot, bool fade)
{
    if (BlockSoundHandle* const handle = slot->handle)
    {
        if (handle->slot == slot)
            handle->slot = nullptr;
        if (fade && (handle->kindFlags & kFades) && handle->getPosition && sounds->tailCount < sounds->maxTails)
        {
            for (int32_t i = 0; i < sounds->maxTails; ++i)
            {
                if (sounds->tails[i].handle)
                    continue;
                sounds->tails[i] = BlockSoundTail{slot->firstSound.emitter, slot->secondSound.emitter, handle, slot->blocks[0]};
                ++sounds->tailCount;
                break;
            }
        }
    }
    if (slot->playState & kFirstPlays)
        AudioEmitter_Release(&slot->firstSound, true, 0);
    if (slot->playState & kSecondPlays)
        AudioEmitter_Release(&slot->secondSound, true, 0);
    slot->playState = 0;
    slot->blockCount = 0;
    slot->handle = nullptr;
}

// 0x82204868
int32_t BlockSoundHandle_SetSlider(BlockSoundHandle* handle, VehicleBlock* block, const char* slider, float value)
{
    BlockSoundSlot* const slot = HeldSlot(handle, block);
    return slot ? BlockSoundSlot_SetSlider(slot, slider, value) : 0;
}

// 0x82204910
int32_t BlockSoundSlot_SetSlider(BlockSoundSlot* slot, const char* slider, float value)
{
    if (slot->playState & kFirstPlays)
    {
        AudioEmitter_SetSliderValue(slot->firstSound.emitter, slider, value);
        LevelScript_RecordCueSlider(slot->firstSound.emitter, slider);
    }
    if (slot->playState & kSecondPlays)
    {
        AudioEmitter_SetSliderValue(slot->secondSound.emitter, slider, value);
        LevelScript_RecordCueSlider(slot->secondSound.emitter, slider);
    }
    return 1;
}

// 0x82234E38
void BlockSounds_Update(BlockSounds* sounds, float dt)
{
    for (BlockSoundLink* it = sounds->groups.next; it; it = it->next)
    {
        auto* const group = static_cast<BlockSoundGroup*>(it);
        for (BlockSoundLink* link = group->handles.next; link;)
        {
            auto* const handle = static_cast<BlockSoundHandle*>(link);
            link = link->next;
            if (!handle->blockCount)
                BlockSounds_FreeHandle(sounds, handle);
        }
        if (!sounds->world)
            continue;
        if (group->sharedSlot->blockCount > 0)
            BlockSounds_UpdateSlot(sounds, group->sharedSlot, dt);
        group->playingCount = 0;
        for (int32_t i = 0; i < group->slotCount; ++i)
        {
            BlockSoundSlot* const slot = group->slots + i;
            if (slot->blockCount > 0 && BlockSounds_UpdateSlot(sounds, slot, dt))
                ++group->playingCount;
        }
    }
    BlockSounds_UpdateTails(sounds);
    for (int32_t i = 0; i < sounds->queuedCount; ++i)
    {
        const QueuedBlockSoundCall& queued = sounds->queued[i];
        if (!queued.handle)
            continue;
        switch (queued.action)
        {
        case kQueuedPlay:
            BlockSounds_Play(sounds, queued.handle, queued.block, &queued.position);
            break;
        case kQueuedSlider:
            BlockSoundHandle_SetSlider(queued.handle, queued.block, queued.slider, queued.sliderOrVolume);
            break;
        case kQueuedVolume:
            BlockSoundHandle_SetVolume(queued.handle, queued.block, queued.sliderOrVolume);
            break;
        case kQueuedStop:
            BlockSounds_Stop(sounds, queued.handle, queued.block);
            break;
        default:
            break;
        }
    }
    sounds->queuedCount = 0;
}

// 0x8222DA70. Moves the slot's sounds to where their handle's callback puts them; 0 once they are over.
int32_t BlockSounds_UpdateSlot(BlockSounds* sounds, BlockSoundSlot* slot, float dt)
{
    BlockSoundHandle* const handle = slot->handle;
    if (!handle)
        return 0;
    const bool plays = ((slot->playState & kFirstPlays) && AudioEmitter_IsPlaying(&slot->firstSound)) ||
                       ((slot->playState & kSecondPlays) && AudioEmitter_IsPlaying(&slot->secondSound));
    if (!plays)
    {
        BlockSounds_StopSlot(sounds, slot, true);
        return 0;
    }
    if (handle->getPosition)
    {
        Vec4 position{0.0f, 0.0f, 0.0f, 0.0f};
        for (int32_t i = 0; i < slot->blockCount; ++i)
            handle->getPosition(handle, i, slot->blocks[i], &position);
        if (slot->playState & kFirstPlays)
            AudioEmitter_SetPosition(&slot->firstSound, &position);
        if (slot->playState & kSecondPlays)
            AudioEmitter_SetPosition(&slot->secondSound, &position);
    }
    slot->playTime += dt;
    return 1;
}

// 0x821E6A30. Moves the fading sounds; one without its handle clears the first entry's, whichever it is.
void BlockSounds_UpdateTails(BlockSounds* sounds)
{
    if (!sounds->tails || sounds->tailCount <= 0)
        return;
    for (int32_t i = 0; i < sounds->maxTails; ++i)
    {
        BlockSoundTail& tail = sounds->tails[i];
        if (tail.firstSound && !AudioEmitter_IsHandlePlaying(tail.firstSound))
            tail.firstSound = nullptr;
        if (tail.secondSound && !AudioEmitter_IsHandlePlaying(tail.secondSound))
            tail.secondSound = nullptr;
        if (!tail.firstSound && !tail.secondSound)
        {
            if (tail.handle)
            {
                tail.handle = nullptr;
                --sounds->tailCount;
            }
        }
        else if (tail.handle)
        {
            Vec4 position{0.0f, 0.0f, 0.0f, 0.0f};
            tail.handle->getPosition(tail.handle, 0, tail.block, &position);
            if (tail.firstSound)
                Audio_SetSoundPosition(tail.firstSound, &position.x);
            if (tail.secondSound)
                Audio_SetSoundPosition(tail.secondSound, &position.x);
        }
        else
        {
            sounds->tails[0].firstSound = nullptr;
            sounds->tails[0].secondSound = nullptr;
        }
    }
}

// 0x825F96A0
void Vehicle_ReleaseBlockSound(Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle)
{
    if (!vehicle->blockSounds || !handle)
        return;
    BlockSounds_Stop(vehicle->blockSounds, handle, block);
    if (handle->blockCount > 0)
        --handle->blockCount;
}

// 0x825F9708
bool Vehicle_PlayBlockSound(Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle, bool now,
                          const Vec4* position)
{
    BlockSounds* const sounds = vehicle->blockSounds;
    if (!handle || !sounds || vehicle->cutscene)
        return false;
    if (now)
        return BlockSounds_Play(sounds, handle, block, position) != nullptr;
    if (sounds->queuedCount < sounds->maxQueued)
    {
        QueuedBlockSoundCall& queued = sounds->queued[sounds->queuedCount++];
        queued.action = kQueuedPlay;
        queued.handle = handle;
        queued.block = block;
        queued.position = *position;
    }
    return true;
}

// 0x825F97C8
int32_t Vehicle_SetBlockSoundSlider(Entity* vehicle, VehicleBlock* block, BlockSoundHandle* handle,
                                            const char* slider, float value, bool now)
{
    BlockSounds* const sounds = vehicle->blockSounds;
    if (!handle || !sounds)
        return 0;
    if (now)
        return BlockSoundHandle_SetSlider(handle, block, slider, value);
    if (sounds->queuedCount >= sounds->maxQueued)
        return 0;
    QueuedBlockSoundCall& queued = sounds->queued[sounds->queuedCount++];
    queued.action = kQueuedSlider;
    queued.handle = handle;
    queued.block = block;
    String_CopyTruncated(queued.slider, sizeof(queued.slider), slider);
    queued.sliderOrVolume = value;
    return 1;
}

// 0x821D15A0
bool Vehicle_IsBlockSoundPlaying(const Entity* vehicle, const VehicleBlock* block, const BlockSoundHandle* handle)
{
    if (!handle || !vehicle->blockSounds)
        return false;
    const BlockSoundSlot* const slot = handle->slot;
    return slot && slot->handle == handle && FindBlock(slot, block) != -1;
}

// 0x825F9878
void vehicleBlock_PlaceSoundAtVehicle(BlockSoundHandle*, int32_t, VehicleBlock* block, Vec4* position)
{
    *position = block->vehicle->position;
}

// 0x825F9890
void vehicleBlock_PlaceAndDuckSound(BlockSoundHandle* handle, int32_t, VehicleBlock* block, Vec4* position)
{
    const Entity* const vehicle = block->vehicle;
    if (handle && vehicle->blockSounds)
        BlockSoundHandle_SetSlider(handle, block, "editing_duck", vehicle->editingDuck);
    *position = vehicle->position;
}
