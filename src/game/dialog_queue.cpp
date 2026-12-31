#include "game/ui.h"

#include <cstring>
#include <string>
#include <vector>

#include "core/array.h"
#include "core/asset_id.h"
#include "core/block_pool.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/anim_events.h"
#include "game/animation.h"
#include "game/camera.h"
#include "game/challenges.h"
#include "game/dialog_camera.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_elements.h"
#include "game/localization.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/worlds.h"

namespace
{
constexpr uint32_t kQueueCapacity = 8;
constexpr uint32_t kRecordEnd = 0;
constexpr uint32_t kRecordHeader = 1;
constexpr uint32_t kLineSpeech = 2;
constexpr uint32_t kLineCutscene = 3;
constexpr uint32_t kLineValue = 5;
constexpr uint32_t kLinePair = 7;
constexpr uint32_t kLineObjects = 8;
constexpr uint32_t kLineCapacity = 0x800;
constexpr uint32_t kHoldMessage = 10000;
constexpr uint32_t kSlotBanjo = 0;
constexpr uint32_t kSlotKazooie = 1;
constexpr uint32_t kSlotTrophyThomas = 5;
constexpr uint32_t kSlotBanjoFat = 26;
constexpr uint32_t kSlotKazooieFat = 28;
constexpr int32_t kTypeNone = 10;

DialogManager* QueueOf(RingQueueHolder* holder)
{
    return static_cast<DialogManager*>(holder);
}

// The Xbox's entries are 0x420 bytes.
RingQueue* CreateDialogRing()
{
    return RingQueue_Create(static_cast<uint16_t>(sizeof(Dialog)), kQueueCapacity);
}

Dialog* DialogAt(const RingQueue* ring, uint32_t index)
{
    return reinterpret_cast<Dialog*>(ring->data + ring->elementSize * index);
}

uint32_t CountOf(const RingQueue* ring)
{
    if (ring->tail == ring->capacity)
        return 0;
    return (ring->tail < ring->head ? ring->capacity - ring->head + ring->tail : ring->tail - ring->head) + 1u;
}

const DialogRecord* NextRecord(const DialogRecord* record)
{
    return reinterpret_cast<const DialogRecord*>(reinterpret_cast<const uint8_t*>(record) + record->size);
}

char16_t* CopyText(const char16_t* text)
{
    const size_t length = WString_Length(text);
    auto* const copy = static_cast<char16_t*>(Mem_Alloc(static_cast<uint32_t>(2 * (length + 1))));
    WString_CopyS(copy, length + 1, text);
    return copy;
}

// Each record but the header becomes a line, zeroed before Dialog_InitLine fills it.
void AddLines(RingQueueHolder* holder, Dialog* dialog, const DialogHeaderRecord* asset)
{
    for (const DialogRecord* record = asset; record && record->kind != kRecordEnd; record = NextRecord(record))
    {
        if (record->kind == kRecordHeader)
            continue;
        auto* const line = static_cast<DialogLine*>(Array_Push(&dialog->lines));
        std::memset(line, 0, dialog->lines->elementSize);
        Dialog_InitLine(line, dialog, holder, record);
    }
}

// Inlined on the Xbox: loads the slot's actor asset from the queue the first time a line needs it.
void LoadActor(Dialog* dialog, DialogManager* queue, uint32_t slot)
{
    if (dialog->actors[slot].loadedActor)
        return;
    const AssetId* const id = &queue->actorSlots[slot].actorId;
    if (*id)
        dialog->actors[slot].loadedActor = LoadedDialogActor_Create(id);
}

// Inlined on the Xbox: the queue's held entity stands in for a slot whose type it shares.
Entity* HeldActor(const DialogManager* queue, int32_t type)
{
    Entity* const held = queue->levelLoadEntity;
    if (!held)
        return nullptr;
    const int32_t heldType = held->tag;
    if (type >= 137 && type <= 142)
        return heldType >= 137 && heldType <= 142 ? held : nullptr;
    if ((type == 151 || type == 153 || type == 160) && heldType == type)
        return held;
    return nullptr;
}

// Inlined on the Xbox: an inserted object of the type that isn't being removed, else one waiting to be inserted.
Entity* WorldActor(GameWorld* world, int32_t type)
{
    if (type == kTypeNone)
        return nullptr;
    for (WorldObjectEntry* entry = InlineArray_Begin<WorldObjectEntry>(world->objects);
         entry < InlineArray_End<WorldObjectEntry>(world->objects); ++entry)
    {
        if (entry->type == type && !entry->object->removalLink.prev)
            return reinterpret_cast<Entity*>(entry->object);
    }
    for (WorldLink* link = world->arrivingObjects.next; link; link = link->next)
    {
        WorldEntityObject* const object = WorldEntityObject::FromLink(link);
        if (object->tag == type)
            return reinterpret_cast<Entity*>(object);
    }
    return nullptr;
}

// Inlined on the Xbox: whether a speech line after the playing one has the slot's speaker. A line being set up is
// already in the array, so it finds itself.
bool LaterLineSpeaks(const Dialog* dialog, uint32_t slot)
{
    const int32_t current = dialog->lineIndex;
    if (current < -1)
        return false;
    const Array* const lines = dialog->lines;
    if (current + 1 >= static_cast<int32_t>(Array_Count(lines)))
        return false;
    for (const uint8_t* entry = lines->begin + lines->elementSize * (current + 1); entry < lines->end;
         entry += lines->elementSize)
    {
        const auto* const line = reinterpret_cast<const DialogLine*>(entry);
        if (line->kind == static_cast<int32_t>(kLineSpeech) && line->speakerSlot == slot)
            return true;
    }
    return false;
}

// The slot's stand-in actor, spawned the first time it's needed.
Entity* StandInActor(Dialog* dialog, uint32_t slot)
{
    if (Entity* const actor = dialog->actors[slot].standIn)
        return actor;
    return Dialog_SpawnStandIn(dialog, slot);
}

// Inlined on the Xbox: the object of the first of the world's 0x89C entries with the id.
Entity* EntryOfType(const GameWorld* world, int32_t id)
{
    for (const WorldActorEntry* entry = world->actors; entry < world->actorsEnd; ++entry)
    {
        if (entry->type == id)
            return reinterpret_cast<Entity*>(entry->actor);
    }
    return nullptr;
}

// As _wcsupr_s in the C locale.
void UppercaseText(char16_t* text)
{
    for (; *text; ++text)
    {
        if (*text >= u'a' && *text <= u'z')
            *text = static_cast<char16_t>(*text - (u'a' - u'A'));
    }
}
} // namespace

// 0x823F1268. Walks from the front to the tail.
bool Dialog_IsAssetQueued(RingQueueHolder* holder, const AssetId* id)
{
    const RingQueue* const ring = holder->queue;
    if (ring->tail == ring->capacity)
        return false;
    for (uint32_t index = ring->head;;)
    {
        if (Movie_SameAsset(&DialogAt(ring, index)->assetId, id))
            return true;
        if (index == ring->tail)
            return false;
        index = index + 1 >= ring->capacity ? 0 : index + 1;
    }
}

// 0x821B4678. Whether the front dialog has a line playing.
bool Dialog_IsLinePlaying(const RingQueueHolder* holder)
{
    const RingQueue* const ring = holder->queue;
    if (!ring || ring->tail == ring->capacity)
        return false;
    const Dialog* const dialog = DialogAt(ring, ring->head);
    if (!dialog || !dialog->lines || dialog->lineIndex < 0)
        return false;
    const Array* const lines = dialog->lines;
    return dialog->lineIndex < static_cast<int32_t>((lines->end - lines->begin) / lines->elementSize);
}

// 0x823F0E98
void Dialog_RemoveByPriority(RingQueueHolder* holder, uint32_t priority)
{
    for (DialogQueueTimer& timer : QueueOf(holder)->timers)
    {
        if (timer.priority >= priority)
        {
            timer.timeLeft = 0.0f;
            timer.dialogId = 0;
        }
    }
    if (!holder->queue)
        return;
    RingQueue* const kept = CreateDialogRing();
    for (uint32_t count = CountOf(holder->queue); count; --count)
    {
        Dialog* const dialog = reinterpret_cast<Dialog*>(RingQueue_Front(holder->queue));
        if (dialog->priority >= priority)
        {
            Dialog_PopFront(holder);
        }
        else
        {
            std::memcpy(RingQueue_PushBack(kept), dialog, sizeof(Dialog));
            RingQueue_PopFront(holder->queue);
        }
    }
    Mem_Free(holder->queue);
    holder->queue = kept;
}

// 0x823EB758
bool Dialog_CanReplaceRemainingLines(const Dialog* dialog, const DialogHeaderRecord* asset)
{
    if (!dialog->holdsOpen || !asset->holdsOpen || (g_isOnline && asset->priority > dialog->priority))
        return false;
    const Array* const lines = dialog->lines;
    if (lines && dialog->lineIndex >= 0 && dialog->lineIndex < static_cast<int32_t>(Array_Count(lines)))
    {
        for (const DialogRecord* record = asset; record && record->kind != kRecordEnd; record = NextRecord(record))
        {
            const auto* const playing = static_cast<const DialogLine*>(Array_At(lines, dialog->lineIndex));
            if (record->kind != kRecordHeader &&
                static_cast<const DialogSpeechRecord*>(record)->speakerSlot != playing->speakerSlot)
                return false;
        }
    }
    return true;
}

// 0x823EB820. Without a playing line the Xbox empties the lines, which it reads even when there are none.
void Dialog_ReplaceRemainingLines(RingQueueHolder* holder, Dialog* dialog, const DialogHeaderRecord* asset,
                                  const char* suffix, const char16_t* text)
{
    Dialog_ClearLineMessage(dialog, kHoldMessage, false);
    Array* const lines = dialog->lines;
    if (lines && dialog->lineIndex >= 0 && dialog->lineIndex < static_cast<int32_t>(Array_Count(lines)))
    {
        const uint32_t current = static_cast<uint32_t>(dialog->lineIndex);
        while (current + 1 < Array_Count(lines))
            Array_RemoveElement(lines, Array_At(lines, current + 1));
        for (uint32_t i = 0; i < current; ++i)
            Array_RemoveElement(lines, lines->begin);
        dialog->lineIndex = 0;
    }
    else
    {
        lines->end = lines->begin;
    }
    String_CopyTruncated(dialog->textKeySuffix, sizeof(dialog->textKeySuffix), suffix);
    if (dialog->textValues)
    {
        Mem_Free(dialog->textValues);
        dialog->textValues = nullptr;
    }
    if (text)
        dialog->textValues = CopyText(text);
    if (dialog->locText.data)
    {
        Asset_Release(dialog->locText.data);
        dialog->locText.data = nullptr;
    }
    LocTextReader_Open(&dialog->locText, &asset->locText, "dialog");
    AddLines(holder, dialog, asset);
}

// 0x823EAB38
void Dialog_Init(RingQueueHolder* holder, Dialog* dialog, const AssetId* id, SceneListObject* object,
                 uint32_t slot, const char* suffix, int32_t popsWhenClosed, DialogCallback callback, uint8_t ownScene,
                 const char16_t* text, int32_t dialogId, int32_t holdsWorld, uint32_t scene, uint32_t scene2)
{
    dialog->waitTime = 0.0f;
    dialog->playerSlot = slot;
    dialog->id = dialogId;
    dialog->lines = nullptr;
    dialog->lineIndex = -1;
    dialog->assetId = *id;
    dialog->notifiedObject = object;
    dialog->mayStart = 1;
    dialog->popsWhenClosed = popsWhenClosed;
    dialog->cutscene = nullptr;
    dialog->holdsCutCamera = 0;
    dialog->queue = QueueOf(holder);
    dialog->savedTimeScale = 1.0f;
    dialog->world = static_cast<GameWorld*>(holder->owner);
    dialog->pad = nullptr;
    dialog->isHoldingWorld = 0;
    dialog->changedTimeScale = 0;
    dialog->closedReturnUi = 0;
    dialog->isInterruptible = 0;
    dialog->boxIsShown = 0;
    dialog->releaseCallback = callback;
    dialog->lineSound = nullptr;
    dialog->unkB8 = 0;
    dialog->hasStarted = 0;
    dialog->boxSceneParams[0] = scene;
    dialog->boxSceneParams[1] = scene2;
    dialog->skipDelayFrames = 0;
    dialog->textValues = text ? CopyText(text) : nullptr;
    dialog->speechBox.isShown = 0;
    dialog->speechBox.sceneId = 0xFFFFFFFF;
    dialog->speechBox.hasOwnScene = 0;
    dialog->opensOwnBox = ownScene;
    String_CopyTruncated(dialog->textKeySuffix, sizeof(dialog->textKeySuffix), suffix);
    for (DialogActorState& actor : dialog->actors)
    {
        actor.loadedActor = nullptr;
        actor.standIn = nullptr;
        actor.actor = nullptr;
    }

    if (const auto* const asset = static_cast<const DialogHeaderRecord*>(Asset_Get(id, 1)))
    {
        uint32_t count = 0;
        for (const DialogRecord* record = asset; record && record->kind != kRecordEnd; record = NextRecord(record))
        {
            if (record->kind != kRecordHeader)
                ++count;
        }
        dialog->lines = Array_Create(static_cast<uint16_t>(sizeof(DialogLine)), count);
        dialog->holdsWorld = asset->holdsWorld;
        dialog->slowsWorld = asset->slowsWorld;
        dialog->usesCamera = static_cast<int32_t>(asset->usesCamera);
        dialog->takesInput = asset->takesInput;
        dialog->replacesQueued = asset->replacesQueued && !asset->holdsOpen ? 1 : 0;
        dialog->priority = asset->priority;
        dialog->followUpDelay = asset->followUpDelay;
        dialog->playsTalkAnims = static_cast<int32_t>(asset->playsTalkAnims);
        dialog->isInterruptible = asset->isInterruptible != 0;
        dialog->holdsOpen = asset->holdsOpen;
        if (asset->holdsOpen)
        {
            dialog->replacesQueued = 0;
            dialog->takesInput = 0;
            dialog->usesCamera = 0;
        }
        dialog->followUpDialog = asset->followUpDialog;
        LocTextReader_Open(&dialog->locText, &asset->locText, "dialog");
        AddLines(holder, dialog, asset);
        Asset_Release(const_cast<DialogHeaderRecord*>(asset));
    }
    else
    {
        dialog->followUpDialog = 0;
    }
    if (holdsWorld)
        dialog->holdsWorld = 1;
    std::memset(&dialog->otherBoxMotion, 0, sizeof(dialog->otherBoxMotion));
    std::memset(&dialog->topRightBoxMotion, 0, sizeof(dialog->topRightBoxMotion));
    InlineArray_Init(&dialog->hiddenEntities, sizeof(Entity*), 0, 0);
    InlineArray_Init(&dialog->hiddenParts, sizeof(MovingPart*), 0, 0);
    dialog->delayedAnimTimer = 0.0f;
    dialog->talkAnimsStarted = 0;
    dialog->talkAnimSet = 0;
    dialog->talkAnimState = 2;
    dialog->delayedAnimPending = 0;
}

// 0x823ED128
void Dialog_InitLine(DialogLine* line, Dialog* dialog, RingQueueHolder* holder, const DialogRecord* record)
{
    const uint32_t kind = record->kind;
    line->state = 0;
    line->wasStarted = 0;
    line->stateChanged = 1;
    line->kind = static_cast<int32_t>(kind);
    line->startsTalkAnims = 1;
    if (kind == kLineSpeech)
        Dialog_InitSpeechLine(line, dialog, holder, static_cast<const DialogSpeechRecord*>(record));
    else if (kind == kLineCutscene)
        line->cutsceneId = static_cast<const DialogValueRecord*>(record)->kindValue;
    else if (kind == kLineValue)
        line->kindValue = static_cast<const DialogValueRecord*>(record)->kindValue;
    else if (kind == kLinePair)
        Dialog_InitActorPairLine(line, dialog, holder, static_cast<const DialogPairRecord*>(record));
    else if (kind == kLineObjects)
    {
        const auto* const objects = static_cast<const DialogObjectRecord*>(record);
        line->objectType = ObjType_FindByName(objects->typeName);
        line->showsObjects = objects->showsObjects;
    }
}

// 0x823ED588. Finds the line's two actors and its text; the text takes the dialog's textValues for its %s.
void Dialog_InitSpeechLine(DialogLine* line, Dialog* dialog, RingQueueHolder* holder, const DialogSpeechRecord* record)
{
    DialogManager* const queue = QueueOf(holder);
    line->cameraFraming = record->cameraFraming;
    line->cameraDistance = record->cameraDistance;
    line->cameraAngle = record->cameraAngle;
    line->typedLength = -1;
    line->speakerSlot = record->speakerSlot;
    line->pageOverflows = 0;
    line->listenerSlot = g_isOnline ? kSlotTrophyThomas : record->listenerSlot;
    line->unk105C = record->unk10;
    line->choiceButtons = record->choiceButtons;
    line->startMessage = record->messageId;
    line->endMessage = record->messageId;
    line->endMessageArrived = 0;
    line->speaker = nullptr;
    line->listener = nullptr;
    line->page = 0;
    if (dialog->holdsOpen)
        line->endMessage = kHoldMessage;
    LoadActor(dialog, queue, line->speakerSlot);
    LoadActor(dialog, queue, line->listenerSlot);

    const uint32_t speakerSlot = line->speakerSlot;
    const uint32_t listenerSlot = line->listenerSlot;
    const int32_t speakerType = queue->actorSlots[speakerSlot].objectType;
    const LoadedDialogActor* const speaker = dialog->actors[speakerSlot].loadedActor;
    const LoadedDialogActor* const listener = dialog->actors[listenerSlot].loadedActor;
    const int32_t listenerType = queue->actorSlots[listenerSlot].objectType;
    if (speakerType)
    {
        line->speaker = HeldActor(queue, speakerType);
        if (!line->speaker)
            line->speaker = WorldActor(dialog->world, speakerType);
        if (Entity* const actor = line->speaker)
        {
            uint32_t slot = speakerSlot == kSlotKazooie ? kSlotBanjo : speakerSlot;
            if (slot == kSlotKazooieFat)
                slot = kSlotBanjoFat;
            DialogActorState& entry = dialog->actors[slot];
            if (entry.actor != actor)
            {
                entry.actor = actor;
                entry.playsAnims = actor->world != nullptr;
            }
        }
        else if (LaterLineSpeaks(dialog, speakerSlot))
        {
            line->speaker = StandInActor(dialog, speakerSlot);
        }
    }
    if (listener)
    {
        Entity* actor = HeldActor(queue, listenerType);
        if (!actor)
            actor = WorldActor(dialog->world, listenerType);
        if (actor)
            line->listener = actor;
    }
    if (!line->listener && LaterLineSpeaks(dialog, line->listenerSlot))
        line->listener = StandInActor(dialog, line->listenerSlot);

    line->usesTopRightBox = static_cast<const DialogActorAsset*>(speaker->asset)->usesTopRightBox;
    char key[kLineCapacity];
    String_Printf(key, sizeof(key), "%s%s", record->textKey, dialog->textKeySuffix);
    if (!LocTextReader_Get(&dialog->locText, key, line->text, kLineCapacity, 1) &&
        !LocTextReader_Get(&dialog->locText, record->textKey, line->text, kLineCapacity, 1) && g_isOnline)
    {
        const std::string online = std::string("dialog__") + key;
        LocTextReader_Get(&g_liveChallengeText, online.c_str(), line->text, kLineCapacity, 1);
    }

    line->pageStart = 0;
    if (const char16_t* const values = dialog->textValues)
    {
        // A narrow %S becomes %s, which the parts fill as wide text.
        const size_t length = WString_Length(line->text);
        for (size_t i = 0; i < length; ++i)
        {
            if (i && line->text[i - 1] == u'%' && line->text[i] == u'S')
                line->text[i] = u's';
        }
        const std::vector<std::u16string> parts = WString_Split(values, u"|");
        char16_t formatted[kLineCapacity] = {};
        const auto part = [&parts](size_t index) { return parts[index].c_str(); };
        switch (parts.size())
        {
        case 1:
            WString_Printf(formatted, kLineCapacity, line->text, part(0));
            break;
        case 2:
            WString_Printf(formatted, kLineCapacity, line->text, part(0), part(1));
            break;
        case 3:
            WString_Printf(formatted, kLineCapacity, line->text, part(0), part(1), part(2));
            break;
        case 4:
            WString_Printf(formatted, kLineCapacity, line->text, part(0), part(1), part(2), part(3));
            break;
        case 5:
            WString_Printf(formatted, kLineCapacity, line->text, part(0), part(1), part(2), part(3), part(4));
            break;
        case 6:
            WString_Printf(formatted, kLineCapacity, line->text, part(0), part(1), part(2), part(3), part(4),
                           part(5));
            break;
        case 7:
            WString_Printf(formatted, kLineCapacity, line->text, part(0), part(1), part(2), part(3), part(4),
                           part(5), part(6));
            break;
        case 8:
            WString_Printf(formatted, kLineCapacity, line->text, part(0), part(1), part(2), part(3), part(4),
                           part(5), part(6), part(7));
            break;
        default:
            break;
        }
        WString_CopyS(line->text, kLineCapacity, formatted);
    }

    // Runs of spaces become one.
    char16_t* out = line->text;
    bool space = false;
    for (const char16_t* in = line->text; *in; ++in)
    {
        if (!space || *in != u' ')
        {
            *out++ = *in;
            space = *in == u' ';
        }
    }
    *out = 0;

    // The last page is the count of page breaks, matched without case.
    std::u16string text = line->text;
    std::u16string pageBreak = u"{PageBreak}";
    UppercaseText(text.data());
    UppercaseText(pageBreak.data());
    int32_t breaks = 0;
    for (size_t found = text.find(pageBreak); found != std::u16string::npos;
         found = text.find(pageBreak, found + pageBreak.size()))
        ++breaks;
    line->lastPage = breaks;
}

// 0x823EF748. Kind 7 reads the slot types of the line's speakerSlot and listenerSlot, which it leaves at 0; a name
// that isn't a dbCharData_Id gives slot 33, which the Xbox reads past the slot arrays with.
void Dialog_InitActorPairLine(DialogLine* line, Dialog* dialog, RingQueueHolder* holder, const DialogPairRecord* record)
{
    DialogManager* const queue = QueueOf(holder);
    line->settleTime = 0.0f;
    line->firstActor = nullptr;
    line->secondActor = nullptr;
    const auto first = static_cast<uint32_t>(DialogCharacter_IndexFromName(record->firstName));
    const uint32_t second = g_isOnline ? kSlotTrophyThomas : static_cast<uint32_t>(DialogCharacter_IndexFromName(record->secondName));
    LoadActor(dialog, queue, first);
    LoadActor(dialog, queue, second);
    const int32_t otherType = queue->actorSlots[line->listenerSlot].objectType;
    if (!dialog->actors[first].loadedActor || !dialog->actors[second].loadedActor)
        return;
    line->firstActor = EntryOfType(dialog->world, queue->actorSlots[line->speakerSlot].objectType);
    line->secondActor = EntryOfType(dialog->world, otherType);
    line->firstElementId = record->firstElementId;
    line->secondElementId = record->secondElementId;
    line->actorsMeet = record->actorsMeet;
}

// 0x823EBBC8. Spawns the slot's actor object at the origin and takes it out of the object set.
Entity* Dialog_SpawnStandIn(Dialog* dialog, uint32_t slot)
{
    static const Vec4 kOrigin = {}; // flt_82E2B730
    static constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // flt_82105ED0
    const auto* const asset = static_cast<const DialogActorAsset*>(dialog->actors[slot].loadedActor->asset);
    Object* const object =
        World_SpawnObjectFromAssetUnscaled(dialog->world, &kOrigin, kNoAngles, &asset->standInObject, nullptr, nullptr, 0, 0, 0);
    DialogActorState& actor = dialog->actors[slot];
    actor.standIn = reinterpret_cast<Entity*>(object);
    if (Object_IsNetworked(object))
        g_networkedObjects.erase(reinterpret_cast<Object*>(actor.standIn));
    Dialog_PlaceStandIn(dialog, slot);
    return actor.standIn;
}

// 0x823EC6D0. Puts the stand-in in the dialog's world, off the waiting list, playing its talk start anim.
void Dialog_PlaceStandIn(Dialog* dialog, uint32_t slot)
{
    GameWorld* const world = dialog->world;
    Entity* const entity = dialog->actors[slot].standIn;
    entity->world = world;
    entity->isDialogActor = 1;
    WorldLink& link = reinterpret_cast<WorldEntityObject*>(entity)->insertLink;
    if (link.prev)
        link.prev->next = link.next;
    if (link.next)
        link.next->prev = link.prev;
    link.prev = nullptr;
    link.next = nullptr;

    const auto* const asset = static_cast<const DialogActorAsset*>(dialog->actors[slot].loadedActor->asset);
    AnimMixParams params;
    params.speed = 0.0f;
    params.blendType = 34;
    params.layerFade = 0.5f;
    params.startTime = 0.0f;
    params.wrapMode = 0;
    params.endMode = 64;
    params.playFade = 0.5f;
    const AssetId* anim;
    switch (dialog->talkAnimSet)
    {
    case 1:
    case 3:
        anim = &asset->startAnimSets1And3;
        break;
    case 2:
        anim = &asset->startAnimSet2;
        break;
    default:
        anim = &asset->startAnim;
        break;
    }
    if (*anim)
        avatar_PlayAnimInSlot(entity, 0, &params, anim);
    const float frameTime = world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;
    entity->frameTime = entity->timeScale * frameTime;
    Entity_StepAnimPlayer(entity);
    Entity_PoseModel(entity, world);
}

// 0x823F0890. A dialog of lower priority than the new one, queued earlier, keeps its place; one at the front loses
// it to the new one. A full queue drops its last dialog when that one is less urgent, else refuses the new one.
int32_t Dialog_QueueAsset(RingQueueHolder* holder, const uint32_t* dialogId, SceneListObject* object,
                             Profile* profile, const char* suffix, int32_t popsWhenClosed, DialogCallback callback, int32_t ownScene,
                             const char16_t* text, int32_t holdsWorld, int32_t skipIfQueued, int32_t scene, int32_t scene2)
{
    DialogManager* const queue = QueueOf(holder);
    if (skipIfQueued && Dialog_IsAssetQueued(holder, dialogId))
        return ++queue->lastDialogId;
    auto* const asset = static_cast<DialogHeaderRecord*>(Asset_Get(dialogId, 1));
    if (!asset)
        return -1;
    const uint32_t priority = asset->priority;
    if (asset->replacesQueued && !asset->holdsOpen)
        Dialog_RemoveByPriority(holder, priority);
    if (RingQueue_Count(holder))
    {
        Dialog* const front = reinterpret_cast<Dialog*>(RingQueue_Front(holder->queue));
        if (Dialog_CanReplaceRemainingLines(front, asset))
        {
            Dialog_ReplaceRemainingLines(holder, front, asset, suffix, text);
            Asset_Release(asset);
            return front->id;
        }
        if (front->isInterruptible && priority <= front->priority)
            Dialog_PopFront(holder);
    }

    RingQueue* const ring = holder->queue;
    if (CountOf(ring) >= kQueueCapacity)
    {
        Dialog* const last = DialogAt(ring, ring->tail);
        if (last->priority <= priority)
        {
            Asset_Release(asset);
            return -1;
        }
        Dialog_Release(holder, last);
        ring->tail = static_cast<uint16_t>((ring->tail + ring->capacity - 1) % ring->capacity);
    }

    const uint32_t count = CountOf(holder->queue);
    RingQueue* const sorted = CreateDialogRing();
    Dialog* created = nullptr;
    for (uint32_t i = 0; i < count; ++i)
    {
        Dialog* const dialog = reinterpret_cast<Dialog*>(RingQueue_Front(holder->queue));
        bool placed = false;
        if (!created && priority < dialog->priority)
        {
            created = reinterpret_cast<Dialog*>(RingQueue_PushBack(sorted));
            placed = true;
        }
        if (placed && i == 0)
        {
            Dialog_PopFront(holder);
        }
        else
        {
            std::memcpy(RingQueue_PushBack(sorted), dialog, sizeof(Dialog));
            RingQueue_PopFront(holder->queue);
        }
    }
    if (!created)
        created = reinterpret_cast<Dialog*>(RingQueue_PushBack(sorted));
    Mem_Free(holder->queue);
    holder->queue = sorted;
    const int32_t id = ++queue->lastDialogId;
    Dialog_Init(holder, created, dialogId, object, Player_SlotFromController(profile), suffix, popsWhenClosed, callback,
                static_cast<uint8_t>(ownScene), text, id, holdsWorld, static_cast<uint32_t>(scene), static_cast<uint32_t>(scene2));
    Asset_Release(asset);
    return queue->lastDialogId;
}

namespace
{
// A "character_info_mapping" record, 132 bytes.
struct CharacterInfoRecord
{
    char characterName[0x40];  // 0x00, the dbCharData_Id name, giving the actor slot
    char objectTypeName[0x40]; // 0x40, the object type's name
    AssetId dialogActorAsset;  // 0x80, the slot's dialog actor asset
};
} // namespace

// 0x823F05B0. An empty queue with the actor slots from "character_info_mapping" and its two cameras.
DialogManager* Dialog_CreateManager(GameWorld* world)
{
    auto* const dialogs = static_cast<DialogManager*>(Mem_AllocZeroed(sizeof(DialogManager)));
    dialogs->queue = CreateDialogRing();
    dialogs->lastDialogId = 0;
    AssetId id;
    NamedAssets_Find("character_info_mapping", &id);
    void* const asset = Asset_Get(&id, 1);
    std::memset(dialogs->actorSlots, 0, sizeof(dialogs->actorSlots));
    if (asset)
    {
        const int32_t count = static_cast<int32_t>(Asset_GetSize(asset) / sizeof(CharacterInfoRecord));
        const auto* record = static_cast<const CharacterInfoRecord*>(asset);
        for (int32_t i = 0; i < count; ++i, ++record)
        {
            DialogActorSlot& slot = dialogs->actorSlots[DialogCharacter_IndexFromName(record->characterName)];
            slot.actorId = record->dialogActorAsset;
            slot.objectType = ObjType_FindByName(record->objectTypeName);
        }
        Asset_Release(asset);
    }
    dialogs->owner = world;
    for (DialogQueueTimer& timer : dialogs->timers)
    {
        timer.dialogId = 0;
        timer.opensOwnBox = 0;
    }
    Camera_Init(&dialogs->cutsceneCamera, "dialog_cutscene", 2);
    // The Xbox leaves r5 alone here, and Camera_Init doesn't change it.
    Camera_Init(&dialogs->camera, "dialog", 2);
    dialogs->cameraDialogId = -1;
    return dialogs;
}

// 0x823EBDD0. An inserted avatar wakes the actor slots it fills; a removed one leaves the dialog, stopping it when it
// was one of its actors.
void Dialog_OnAvatarInsertedOrRemoved(RingQueueHolder* queue, Dialog* dialog, const WorldMessage* message)
{
    void* const object = static_cast<const WorldMessageObject*>(message)->object;
    if (message->type == kObjMsgSceneAvatarInserted)
    {
        for (DialogActorState& slot : dialog->actors)
        {
            if (slot.actor == object)
                slot.playsAnims = 1;
        }
        return;
    }
    if (message->type != kObjMsgSceneAvatarRemoved)
        return;

    if (dialog->notifiedObject == object)
        dialog->notifiedObject = nullptr;
    if (dialog->talkingActor == object)
        dialog->talkingActor = nullptr;
    auto* const end = InlineArray_End<Entity*>(dialog->hiddenEntities);
    for (auto* it = InlineArray_Begin<Entity*>(dialog->hiddenEntities); it < end; ++it)
    {
        if (*it == object)
        {
            InlineArray_Remove(&dialog->hiddenEntities, it);
            break;
        }
    }
    auto* const lastPart = InlineArray_End<MovingPart*>(dialog->hiddenParts);
    for (auto* it = InlineArray_Begin<MovingPart*>(dialog->hiddenParts); it < lastPart; ++it)
    {
        if ((*it)->entity == object)
        {
            InlineArray_Remove(&dialog->hiddenParts, it);
            break;
        }
    }
    bool stop = false;
    for (DialogActorState& slot : dialog->actors)
    {
        if (slot.actor == object)
        {
            slot.actor = nullptr;
            slot.playsAnims = 0;
            slot.standIn = nullptr;
            stop = true;
        }
    }
    if (stop)
        Dialog_StopCurrent(queue, dialog->id);
}

// 0x823EBB20. The inserted entity, when taken out with an actor, goes back in and becomes the slot's actor; Kazooie's
// slots fill Banjo's.
void Dialog_OnStandInInserted(Dialog* dialog, Entity* entity)
{
    for (uint32_t i = 0; i < 33; ++i)
    {
        Entity* const actor = dialog->actors[i].standIn;
        if (actor != entity)
            continue;
        Entity_RemoveFromPhysicalList(actor, true);
        Entity_RemoveFromVisibleList(actor);
        actor->keepsGridBox = 1;
        uint32_t target = i == kSlotKazooie ? kSlotBanjo : i;
        if (target == kSlotKazooieFat)
            target = kSlotBanjoFat;
        DialogActorState& slot = dialog->actors[target];
        if (slot.actor != actor)
        {
            slot.actor = actor;
            slot.playsAnims = actor->world != nullptr;
        }
    }
}

// 0x823F06D8. Hands the message to each queued dialog from the front; when one leaves the queue the walk goes on
// after the last that stayed, or from the front. Then an inserted avatar may fill the front dialog's actors.
void Dialog_HandleMessage(DialogManager* dialogs, const WorldMessage* message)
{
    RingQueue* ring = dialogs->queue;
    Dialog* kept = nullptr;
    auto* dialog = reinterpret_cast<Dialog*>(RingQueue_Front(ring));
    while (dialog)
    {
        const uint32_t before = CountOf(ring);
        Dialog_OnAvatarInsertedOrRemoved(dialogs, dialog, message);
        ring = dialogs->queue;
        const Dialog* from;
        if (CountOf(ring) == before)
        {
            kept = dialog;
            from = dialog;
        }
        else if (kept)
        {
            from = kept;
        }
        else
        {
            dialog = reinterpret_cast<Dialog*>(RingQueue_Front(ring));
            continue;
        }
        const auto index =
            static_cast<uint32_t>((reinterpret_cast<const uint8_t*>(from) - ring->data) / ring->elementSize);
        if (index == ring->tail)
            break;
        dialog = DialogAt(ring, index + 1 >= ring->capacity ? 0 : index + 1);
    }

    if (message->type == kObjMsgSceneAvatarInserted)
    {
        if (auto* const front = reinterpret_cast<Dialog*>(RingQueue_Front(ring)))
            Dialog_OnStandInInserted(
                front, static_cast<Entity*>(static_cast<const WorldMessageObject*>(message)->object));
    }
    else if (message->type == kObjMsgSceneAvatarRemoved &&
             static_cast<const WorldMessageObject*>(message)->object == dialogs->levelLoadEntity)
    {
        dialogs->levelLoadEntity = nullptr;
    }
}
