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

uint32_t Kind(const Entity_1390_Handle* handle)
{
    return handle->kindFlags & ~kFades;
}

int32_t FindBlock(const Entity_1390_Slot* slot, const VehicleBlock* block)
{
    const auto* const end = slot->blocks + slot->blockCount;
    const auto* const found = std::find(slot->blocks, end, block);
    return found == end ? -1 : static_cast<int32_t>(found - slot->blocks);
}

// The slot the handle plays through for the block, or null.
Entity_1390_Slot* HeldSlot(const Entity_1390_Handle* handle, const VehicleBlock* block)
{
    Entity_1390_Slot* const slot = handle->maxSlots ? handle->slot : handle->group->sharedSlot;
    return slot && slot->handle == handle && FindBlock(slot, block) != -1 ? slot : nullptr;
}

void ClearSlot(Entity_1390_Slot* slot)
{
    slot->playState = 0;
    slot->handle = nullptr;
    slot->firstSound = AudioEmitterHandle{nullptr, 0xFFFFFFFFu, -1};
    slot->secondSound = slot->firstSound;
    slot->playTime = 0.0f;
    slot->priority = 0.0f;
    slot->blockCount = 0;
}

void LinkFirst(Entity_1390_Link* head, Entity_1390_Link* link)
{
    link->previous = head;
    link->next = head->next;
    head->next = link;
    if (link->next)
        link->next->previous = link;
}

void Unlink(Entity_1390_Link* link)
{
    if (link->previous)
        link->previous->next = link->next;
    if (link->next)
        link->next->previous = link->previous;
    link->previous = nullptr;
    link->next = nullptr;
}

template <typename T>
T* FindNamed(const Entity_1390_Link& head, const char* name)
{
    for (auto* it = static_cast<T*>(head.next); it; it = static_cast<T*>(it->next))
    {
        if (!std::strcmp(it->name, name))
            return it;
    }
    return nullptr;
}

// Starts a cue in one of the slot's two sounds and marks it when it plays.
bool StartCue(const Entity_1390* sounds, Entity_1390_Slot* slot, uint32_t which, const uint32_t* cue, bool own,
              const Vec4* position)
{
    AudioEmitterHandle* const sound = which == kFirstPlays ? &slot->firstSound : &slot->secondSound;
    Common_util_82261608(&sounds->world->audioWorkspace, sound, cue, nullptr, own ? 4 : 0, position, nullptr, 1.0f);
    return AudioEmitter_IsPlaying(sound);
}

void StopCue(Entity_1390_Slot* slot, uint32_t which)
{
    AudioEmitterHandle* const sound = which == kFirstPlays ? &slot->firstSound : &slot->secondSound;
    if (!AudioEmitter_IsPlaying(sound))
        return;
    Common_util_8239F790(sound, true, 0);
    slot->playState &= ~which;
}

// Tells the slot's sounds how many blocks hold it.
void SetMultiplier(Entity_1390_Slot* slot, const Entity_1390_Handle* handle)
{
    if (!slot->handle)
        return;
    const auto count = static_cast<float>(slot->blockCount);
    const uint32_t kind = Kind(handle);
    if (kind == 1 || kind == 2)
        Group82204910(slot, "multiplier", std::min(std::max(count, handle->secondCueCount), handle->maxMultiplier));
    else if (kind == 3)
        Group82204910(slot, "interactive_multiplier", count >= handle->secondCueCount ? 1.0f : 0.0f);
}

void StopGroups(Entity_1390* sounds)
{
    for (Entity_1390_Link* it = sounds->groups.next; it; it = it->next)
    {
        auto* const group = static_cast<Entity_1390_Group*>(it);
        entityAvatarBuggy_util_823A2798(sounds, group->sharedSlot, false);
        for (int32_t i = 0; i < group->slotCount; ++i)
            entityAvatarBuggy_util_823A2798(sounds, group->slots + i, false);
    }
}

// The one of the first count slots that has played longest, of those with a lower priority or, with same, its own.
Entity_1390_Slot* LongestPlaying(Entity_1390_Slot* slots, int32_t count, float priority, bool same)
{
    Entity_1390_Slot* best = nullptr;
    int32_t time = 0;
    for (Entity_1390_Slot* slot = slots; slot < slots + count; ++slot)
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
void entityAvatarBuggy_util_823A1778(Entity_1390* sounds)
{
    if (sounds->world)
    {
        StopGroups(sounds);
        sounds->tailCount = 0;
        for (int32_t i = 0; i < sounds->maxTails; ++i)
            sounds->tails[i] = Entity_1390_Tail{};
    }
    for (Entity_1390_Link* it = sounds->groups.next; it;)
    {
        auto* const group = static_cast<Entity_1390_Group*>(it);
        it = it->next;
        for (Entity_1390_Link* handle = group->handles.next; handle;)
        {
            Entity_1390_Link* const next = handle->next;
            Unlink(handle);
            Mem_Free(static_cast<Entity_1390_Handle*>(handle));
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
Entity_1390_Group* Common_util_helper_823A18B8(Entity_1390* sounds, const char* name)
{
    if (auto* const found = FindNamed<Entity_1390_Group>(sounds->groups, name))
        return found;
    if (sounds->groupCount >= sounds->maxGroups)
        return nullptr;
    auto* const group = static_cast<Entity_1390_Group*>(Mem_Alloc(sizeof(Entity_1390_Group)));
    if (!group)
        return nullptr;
    LinkFirst(&sounds->groups, group);
    ++sounds->groupCount;
    String_CopyTruncated(group->name, sizeof(group->name), name);
    group->handleCount = 0;
    group->handles = Entity_1390_Link{};
    group->slotCount = kGroupSlots;
    group->playingCount = 0;
    group->sharedSlot = &group->sharedSlotStorage;
    group->slots = group->slotStorage;
    group->onSlotEmptied = nullptr;
    group->callbackContext = nullptr;
    ClearSlot(&group->sharedSlotStorage);
    for (Entity_1390_Slot& slot : group->slotStorage)
        ClearSlot(&slot);
    return group;
}

// 0x823A1A58
Entity_1390_Handle* Common_util_823A1A58(Entity_1390* sounds, const Entity_1390_Record* record,
                                         VehicleBlockSoundCallback callback)
{
    if (!record->name[0] || !record->groupName[0] || !record->cue)
        return nullptr;
    const uint32_t kind = record->kindFlags & ~kFades;
    if (kind != 0 && kind != 3 && !record->secondCue)
        return nullptr;
    Entity_1390_Group* const group = Common_util_helper_823A18B8(sounds, record->groupName);
    if (!group)
        return nullptr;
    auto* handle = FindNamed<Entity_1390_Handle>(group->handles, record->name);
    if (!handle)
    {
        handle = static_cast<Entity_1390_Handle*>(Mem_Alloc(sizeof(Entity_1390_Handle)));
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
void entityAvatarBuggy_util_823A1C40(Entity_1390* sounds, GameWorld* world)
{
    if (world == sounds->world)
        return;
    if (sounds->world)
        StopGroups(sounds);
    sounds->world = world;
}

// 0x823A1CD8
void entityAvatarBuggy_util_helper_823A1CD8(Entity_1390* sounds, Entity_1390_Handle* handle)
{
    if (sounds->world)
    {
        if (Entity_1390_Group* const group = handle->group)
        {
            if (group->sharedSlot->handle == handle)
                entityAvatarBuggy_util_823A2798(sounds, group->sharedSlot, false);
            for (int32_t i = 0; i < group->slotCount; ++i)
            {
                if (group->slots[i].handle == handle)
                    entityAvatarBuggy_util_823A2798(sounds, group->slots + i, false);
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
Entity_1390_Slot* Common_util_823A1E68(Entity_1390* sounds, Entity_1390_Handle* handle, VehicleBlock* block,
                                       const Vec4* position)
{
    Entity_1390_Group* const group = handle->group;
    if (!sounds->world)
        return nullptr;
    Entity_1390_Slot* slot = nullptr;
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
        entityAvatarBuggy_util_823A2798(sounds, group->sharedSlot, true);
        Entity_1390_Slot* const last = handle->slot;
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
        entityAvatarBuggy_util_823A2798(sounds, slot, true);
    UsesStr_interactive_multiplier(sounds, slot, handle, block, handle->maxSlots == 0, position);
    return slot;
}

// 0x823A2100
int32_t VehicleBlockSail_util(Entity_1390_Handle* handle, VehicleBlock* block, float volume)
{
    const Entity_1390_Slot* const slot = HeldSlot(handle, block);
    if (!slot)
        return 0;
    volume = std::min(std::max(volume, 0.0f), 1.0f);
    if (slot->playState & kFirstPlays)
        Common_util_821ED008(slot->firstSound.emitter, volume);
    if (slot->playState & kSecondPlays)
        Common_util_821ED008(slot->secondSound.emitter, volume);
    return 1;
}

// 0x823A21F8
int32_t Common_util_823A21F8(Entity_1390* sounds, Entity_1390_Handle* handle, VehicleBlock* block)
{
    Entity_1390_Slot* const slot = HeldSlot(handle, block);
    if (!sounds->world || !slot)
        return 0;
    slot->blocks[FindBlock(slot, block)] = slot->blocks[slot->blockCount - 1];
    --slot->blockCount;
    UsesStr_interactive_multiplier_823A25B8(sounds, slot, handle->maxSlots == 0);
    const Entity_1390_Group* const group = handle->group;
    if (!slot->blockCount && group->onSlotEmptied)
        group->onSlotEmptied(group->callbackContext);
    return 1;
}

// 0x823A2338. Adds the block to the slot, starting the first cue for the first of them and the second at
// secondCueCount.
void UsesStr_interactive_multiplier(Entity_1390* sounds, Entity_1390_Slot* slot, Entity_1390_Handle* handle,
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
void UsesStr_interactive_multiplier_823A25B8(Entity_1390* sounds, Entity_1390_Slot* slot, bool own)
{
    if (!slot->blockCount)
    {
        entityAvatarBuggy_util_823A2798(sounds, slot, true);
        return;
    }
    const Entity_1390_Handle* const handle = slot->handle;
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
void entityAvatarBuggy_util_823A2798(Entity_1390* sounds, Entity_1390_Slot* slot, bool fade)
{
    if (Entity_1390_Handle* const handle = slot->handle)
    {
        if (handle->slot == slot)
            handle->slot = nullptr;
        if (fade && (handle->kindFlags & kFades) && handle->getPosition && sounds->tailCount < sounds->maxTails)
        {
            for (int32_t i = 0; i < sounds->maxTails; ++i)
            {
                if (sounds->tails[i].handle)
                    continue;
                sounds->tails[i] = Entity_1390_Tail{slot->firstSound.emitter, slot->secondSound.emitter, handle, slot->blocks[0]};
                ++sounds->tailCount;
                break;
            }
        }
    }
    if (slot->playState & kFirstPlays)
        Common_util_8239F790(&slot->firstSound, true, 0);
    if (slot->playState & kSecondPlays)
        Common_util_8239F790(&slot->secondSound, true, 0);
    slot->playState = 0;
    slot->blockCount = 0;
    slot->handle = nullptr;
}

// 0x82204868
int32_t Common_util_82204868(Entity_1390_Handle* handle, VehicleBlock* block, const char* slider, float value)
{
    Entity_1390_Slot* const slot = HeldSlot(handle, block);
    return slot ? Group82204910(slot, slider, value) : 0;
}

// 0x82204910
int32_t Group82204910(Entity_1390_Slot* slot, const char* slider, float value)
{
    if (slot->playState & kFirstPlays)
    {
        AudioEmitter_SetSliderValue(slot->firstSound.emitter, slider, value);
        VehicleEngine_util(slot->firstSound.emitter, slider);
    }
    if (slot->playState & kSecondPlays)
    {
        AudioEmitter_SetSliderValue(slot->secondSound.emitter, slider, value);
        VehicleEngine_util(slot->secondSound.emitter, slider);
    }
    return 1;
}

// 0x82234E38
void entityAvatarBuggy_util_82234E38(Entity_1390* sounds, float dt)
{
    for (Entity_1390_Link* it = sounds->groups.next; it; it = it->next)
    {
        auto* const group = static_cast<Entity_1390_Group*>(it);
        for (Entity_1390_Link* link = group->handles.next; link;)
        {
            auto* const handle = static_cast<Entity_1390_Handle*>(link);
            link = link->next;
            if (!handle->blockCount)
                entityAvatarBuggy_util_helper_823A1CD8(sounds, handle);
        }
        if (!sounds->world)
            continue;
        if (group->sharedSlot->blockCount > 0)
            entityAvatarBuggy_util_helper_8222DA70(sounds, group->sharedSlot, dt);
        group->playingCount = 0;
        for (int32_t i = 0; i < group->slotCount; ++i)
        {
            Entity_1390_Slot* const slot = group->slots + i;
            if (slot->blockCount > 0 && entityAvatarBuggy_util_helper_8222DA70(sounds, slot, dt))
                ++group->playingCount;
        }
    }
    entityAvatarBuggy_util_helper(sounds);
    for (int32_t i = 0; i < sounds->queuedCount; ++i)
    {
        const Entity_1390_Queued& queued = sounds->queued[i];
        if (!queued.handle)
            continue;
        switch (queued.action)
        {
        case kQueuedPlay:
            Common_util_823A1E68(sounds, queued.handle, queued.block, &queued.position);
            break;
        case kQueuedSlider:
            Common_util_82204868(queued.handle, queued.block, queued.slider, queued.sliderOrVolume);
            break;
        case kQueuedVolume:
            VehicleBlockSail_util(queued.handle, queued.block, queued.sliderOrVolume);
            break;
        case kQueuedStop:
            Common_util_823A21F8(sounds, queued.handle, queued.block);
            break;
        default:
            break;
        }
    }
    sounds->queuedCount = 0;
}

// 0x8222DA70. Moves the slot's sounds to where their handle's callback puts them; 0 once they are over.
int32_t entityAvatarBuggy_util_helper_8222DA70(Entity_1390* sounds, Entity_1390_Slot* slot, float dt)
{
    Entity_1390_Handle* const handle = slot->handle;
    if (!handle)
        return 0;
    const bool plays = ((slot->playState & kFirstPlays) && AudioEmitter_IsPlaying(&slot->firstSound)) ||
                       ((slot->playState & kSecondPlays) && AudioEmitter_IsPlaying(&slot->secondSound));
    if (!plays)
    {
        entityAvatarBuggy_util_823A2798(sounds, slot, true);
        return 0;
    }
    if (handle->getPosition)
    {
        Vec4 position{0.0f, 0.0f, 0.0f, 0.0f};
        for (int32_t i = 0; i < slot->blockCount; ++i)
            handle->getPosition(handle, i, slot->blocks[i], &position);
        if (slot->playState & kFirstPlays)
            Common_util_82204B98(&slot->firstSound, &position);
        if (slot->playState & kSecondPlays)
            Common_util_82204B98(&slot->secondSound, &position);
    }
    slot->playTime += dt;
    return 1;
}

// 0x821E6A30. Moves the fading sounds; one without its handle clears the first entry's, whichever it is.
void entityAvatarBuggy_util_helper(Entity_1390* sounds)
{
    if (!sounds->tails || sounds->tailCount <= 0)
        return;
    for (int32_t i = 0; i < sounds->maxTails; ++i)
    {
        Entity_1390_Tail& tail = sounds->tails[i];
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
                entityAvatarBuggy_util_82205A78(tail.firstSound, &position.x);
            if (tail.secondSound)
                entityAvatarBuggy_util_82205A78(tail.secondSound, &position.x);
        }
        else
        {
            sounds->tails[0].firstSound = nullptr;
            sounds->tails[0].secondSound = nullptr;
        }
    }
}

// 0x825F96A0
void Common_util_825F96A0(Entity* vehicle, VehicleBlock* block, Entity_1390_Handle* handle)
{
    if (!vehicle->blockSounds || !handle)
        return;
    Common_util_823A21F8(vehicle->blockSounds, handle, block);
    if (handle->blockCount > 0)
        --handle->blockCount;
}

// 0x825F9708
bool Common_util_825F9708(Entity* vehicle, VehicleBlock* block, Entity_1390_Handle* handle, bool now,
                          const Vec4* position)
{
    Entity_1390* const sounds = vehicle->blockSounds;
    if (!handle || !sounds || vehicle->cutscene)
        return false;
    if (now)
        return Common_util_823A1E68(sounds, handle, block, position) != nullptr;
    if (sounds->queuedCount < sounds->maxQueued)
    {
        Entity_1390_Queued& queued = sounds->queued[sounds->queuedCount++];
        queued.action = kQueuedPlay;
        queued.handle = handle;
        queued.block = block;
        queued.position = *position;
    }
    return true;
}

// 0x825F97C8
int32_t vehicleBlockChameleon_util_825F97C8(Entity* vehicle, VehicleBlock* block, Entity_1390_Handle* handle,
                                            const char* slider, float value, bool now)
{
    Entity_1390* const sounds = vehicle->blockSounds;
    if (!handle || !sounds)
        return 0;
    if (now)
        return Common_util_82204868(handle, block, slider, value);
    if (sounds->queuedCount >= sounds->maxQueued)
        return 0;
    Entity_1390_Queued& queued = sounds->queued[sounds->queuedCount++];
    queued.action = kQueuedSlider;
    queued.handle = handle;
    queued.block = block;
    String_CopyTruncated(queued.slider, sizeof(queued.slider), slider);
    queued.sliderOrVolume = value;
    return 1;
}

// 0x821D15A0
bool Common_util_821D15A0(const Entity* vehicle, const VehicleBlock* block, const Entity_1390_Handle* handle)
{
    if (!handle || !vehicle->blockSounds)
        return false;
    const Entity_1390_Slot* const slot = handle->slot;
    return slot && slot->handle == handle && FindBlock(slot, block) != -1;
}

// 0x825F9878
void MultiRef_callback_825F9878(Entity_1390_Handle*, int32_t, VehicleBlock* block, Vec4* position)
{
    *position = block->vehicle->position;
}

// 0x825F9890
void MultiRef_callback_825F9890(Entity_1390_Handle* handle, int32_t, VehicleBlock* block, Vec4* position)
{
    const Entity* const vehicle = block->vehicle;
    if (handle && vehicle->blockSounds)
        Common_util_82204868(handle, block, "editing_duck", vehicle->editingDuck);
    *position = vehicle->position;
}
