#include "game/anim_events.h"

#include "core/array.h"
#include "core/block_pool.h"
#include "game/entity.h"
#include "game/session.h"
#include "game/ui.h"

namespace
{
constexpr int32_t kNoDialog = -1;

RingQueueHolder* DialogQueue(const Cutscene* cutscene)
{
    return cutscene->player->world->level->dialogQueue;
}
} // namespace

// 0x823E9070. Phase 0 starts the event's dialog; phase 1 seeks a cutscene the dialog holds.
void AnimEvent_OnCameraEvent(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* eventData, Entity*,
                             int32_t phase)
{
    const auto* event = reinterpret_cast<const AnimEventData*>(eventData);
    if (phase == 1)
    {
        if (!event->holdsCutscene)
            return;
        if (cutscene->isHeldByDialog)
        {
            const float time = event->seekTime > 0.0f ? event->seekTime : event->startTime;
            Cutscene_SeekNormalized(cutscene, time / cutscene->length, false);
            return;
        }
        cutscene->seekTime = -1.0f;
        return;
    }
    if (phase != 0)
        return;

    if (!event->dialogOrMessage || cutscene->isHeldByDialog || !g_session.hasFirstPlayer)
        return;
    const DialogCallback callback = (event->holdsCutscene || event->endsCutscene) ? AnimEvent_OnCameraEvent_callback : nullptr;
    const int32_t dialog = Common_util_823F0890(DialogQueue(cutscene), &event->dialogOrMessage, 0, g_session.players[0], "", 1,
                                                callback, 0, 0, 0, 0, 0, 1);
    if (dialog == kNoDialog)
        return;
    cutscene->dialogId = dialog;
    cutscene->stopDialog = AnimEvent_OnCameraEvent_callback_823E92C8;
    cutscene->seeksToEnd = event->endsCutscene;
    if (event->holdsCutscene)
    {
        cutscene->isHeldByDialog = 1;
        cutscene->seekTime = event->endTime;
    }
}

// 0x823E91C8. Hands the message to the front entry of the world's dialog queue: 1 on phase 0, 0 on phase 1.
void AnimEvent_OnMessageEvent(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* eventData, Entity*,
                              int32_t phase)
{
    if (phase != 0 && phase != 1)
        return;
    const auto* event = reinterpret_cast<const AnimEventData*>(eventData);
    const RingQueue* queue = DialogQueue(cutscene)->queue;
    if (!queue || queue->tail == queue->capacity)
        return;
    if (void* front = queue->data + queue->head * queue->elementSize)
        WorldHook4_util_823EB620(static_cast<Dialog*>(front), event->dialogOrMessage, phase == 0);
}

// 0x823EB620. Clears the message from the playing line and the lines after it: startMessage when atStart is set, else
// endMessage. Only the playing line notes the arrival in endMessageArrived.
void WorldHook4_util_823EB620(Dialog* dialog, uint32_t message, bool atStart)
{
    Array* const lines = dialog->lines;
    if (!lines)
        return;
    const int32_t index = dialog->lineIndex;
    if (index < 0 || index >= static_cast<int32_t>(Array_Count(lines)))
        return;

    auto* line = static_cast<DialogLine*>(Array_At(lines, static_cast<uint32_t>(index)));
    if (line && line->kind == 2)
    {
        if (atStart)
        {
            if (line->startMessage == message)
                line->startMessage = 0;
        }
        else if (line->endMessage == message)
        {
            line->endMessage = 0;
            line->endMessageArrived = 1;
        }
    }

    if (index + 1 >= static_cast<int32_t>(Array_Count(lines)))
        return;
    for (uint8_t* entry = static_cast<uint8_t*>(Array_At(lines, static_cast<uint32_t>(index + 1)));
         entry < lines->end; entry += lines->elementSize)
    {
        line = reinterpret_cast<DialogLine*>(entry);
        if (line->kind != 2)
            continue;
        if (atStart)
        {
            if (line->startMessage == message)
                line->startMessage = 0;
        }
        else if (line->endMessage == message)
        {
            line->endMessage = 0;
        }
    }
}

// 0x823E9278. Lets go of the held cutscene once the dialog is done and seeks it to the end or to seekTime.
// The Xbox passes on Dialog_Release's dialog pointer as dispatchEvents, which only walks the events.
void AnimEvent_OnCameraEvent_callback(void* dialog)
{
    Cutscene* const cutscene = static_cast<Dialog*>(dialog)->world->cutscenePlayer->current;
    if (!cutscene)
        return;
    cutscene->isHeldByDialog = 0;
    const float time = cutscene->seeksToEnd ? cutscene->length : cutscene->seekTime;
    Cutscene_SeekNormalized(cutscene, time / cutscene->length, false);
}

// 0x823E92C8
void AnimEvent_OnCameraEvent_callback_823E92C8(Cutscene* cutscene)
{
    if (cutscene->dialogId == kNoDialog)
        return;
    Dialog_StopCurrent(DialogQueue(cutscene), cutscene->dialogId);
    cutscene->dialogId = kNoDialog;
    cutscene->stopDialog = nullptr;
}
