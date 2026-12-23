#include <bit>
#include <cstdint>
#include <initializer_list>

#include "core/array.h"
#include "core/block_pool.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "core/vector_constants.h"
#include "game/effect_manager.h"
#include "game/model_instance.h"
#include "game/actor_drone.h"
#include "game/anim_events.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/asset_handlers.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/cutscene.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/loading_screen.h"
#include "game/profiles.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/speech_bubble.h"
#include "game/ui.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kLineWaiting = -1; // Dialog::lineIndex before it starts
constexpr int32_t kLineDone = -2;    // closes it
constexpr int32_t kLineClosed = -3;
constexpr int32_t kLineStateFinished = 6;
constexpr int32_t kDroneActionDialog = 22;
constexpr int32_t kDialogBoxScene = 95;
constexpr float kSlowTimeScale = 0.3f; // flt_821003F8
constexpr uint32_t kSkipButton = 0x8000;

struct DialogMessage : WorldMessage
{
    Dialog* dialog;
};

constexpr uint32_t kAdvanceButton = 0x1000;
constexpr int32_t kPageChars = 0x800; // Dialog_ShowPage's buffer, with its terminator

// The markup entities typing counts as one character, off_82D8F878.
constexpr const char16_t* kEntities[] = {u"&QUOT;", u"&AMP;",  u"&GT;",  u"&LT;", u"&NBSP;",
                                         u"&quot;", u"&amp;", u"&gt;", u"&lt;", u"&nbsp;"};

uint32_t PadPressed(const WorldPad* pad)
{
    return pad->state.samples[pad->state.latestIndex].pressed;
}

// The level's pause hold, gameId.
bool PauseHeld(const Dialog* dialog)
{
    return dialog->world->level->gameId != 0;
}

// Whether the text plays itself out: the dialog takes no pad, or a cutscene plays while the pause hold is on.
bool PlaysItself(const Dialog* dialog)
{
    return !dialog->takesInput || (dialog->cutscene && PauseHeld(dialog));
}

DialogScene* BoxScene(Dialog* dialog, const DialogLine* line)
{
    return DialogSpeechBox_Scene(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
}

int32_t TextLength(const DialogLine* line)
{
    return static_cast<int32_t>(WString_Length(line->text));
}

bool StartsWith(const char16_t* text, const char16_t* tag)
{
    return !WString_CompareN(text, tag, WString_Length(tag));
}

// Moves at and line->typedLength on to the closing character and past it, stopping at end.
void SkipMarkup(DialogLine* line, const char16_t*& at, const char16_t* end, char16_t close)
{
    char16_t c = *at;
    while (c != close)
    {
        if (at >= end)
            break;
        ++line->typedLength;
        c = *++at;
    }
    if (c == close)
    {
        ++at;
        ++line->typedLength;
    }
}

float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

float FrameTime(const GameWorld* world)
{
    return world->clock.stopTime > 0.0f ? 0.0f : world->clock.timeScale * g_frameTime;
}

int32_t LineCount(const Array* lines)
{
    return static_cast<int32_t>((lines->end - lines->begin) / lines->elementSize);
}

// Whether a kind 2 line with choiceButtons set is at or after the playing one; those keep the skip button off.
bool HoldsSkip(const Dialog* dialog)
{
    const Array* const lines = dialog->lines;
    const uint8_t* entry = lines->begin;
    if (dialog->lineIndex >= 0)
        entry += lines->elementSize * dialog->lineIndex;
    for (; entry < lines->end; entry += lines->elementSize)
    {
        const auto* const line = reinterpret_cast<const DialogLine*>(entry);
        if (line->kind == 2 && line->choiceButtons)
            return true;
    }
    return false;
}

void SendToObject(Dialog* dialog, int32_t type)
{
    DialogMessage message;
    WorldMessage_Init(&message, type);
    message.dialog = dialog;
    if (dialog->notifiedObject)
        dialog->notifiedObject->vf3(&message);
}
} // namespace

// 0x821BA310. Steps the dialog at the front, popping it once it's closed; with none, the per-player timers queue
// their dialog each frame once they've run out.
void WorldHook4_helper(DialogManager* dialogs)
{
    if (dialogs->isPaused || !dialogs->queue)
        return;
    const float frameTime = FrameTime(static_cast<GameWorld*>(dialogs->owner));
    if (auto* const front = reinterpret_cast<Dialog*>(RingQueue_Front(dialogs->queue)))
    {
        Dialog_Update(dialogs, front, frameTime);
        if (front->lineIndex == kLineClosed && front->popsWhenClosed)
            Dialog_PopFront(dialogs);
        return;
    }
    for (uint32_t slot = 0; slot < 2; ++slot)
    {
        DialogQueueTimer& timer = dialogs->timers[slot];
        if (!timer.dialogId)
            continue;
        Profile* const player = Session_GetLocalPlayerInSlot(slot, false);
        timer.timeLeft -= frameTime;
        if (timer.timeLeft > 0.0f)
            continue;
        const uint32_t id = timer.dialogId;
        Common_util_823F0890(dialogs, &id, 0, player, "", 1, nullptr, timer.unk0C, 0, 0, 0, 0, 0);
    }
}

// 0x823EB4D8. A waiting dialog starts once it may, asks its object while it has one, or gives up after five
// seconds; then the playing line steps, and a finished dialog closes.
bool Dialog_Update(RingQueueHolder* queue, Dialog* dialog, float frameTime)
{
    constexpr float kUnslow = 3.3333333f;    // undoes kSlowTimeScale
    constexpr float kWaitLimit = 5.0f;
    float step = frameTime;
    if (dialog->changedTimeScale)
    {
        dialog->world->clock.timeScale = kSlowTimeScale;
        step = frameTime * kUnslow * dialog->savedTimeScale;
    }
    if (dialog->lineIndex == kLineWaiting)
    {
        if (dialog->mayStart)
        {
            Dialog_Start(queue, dialog);
        }
        else if (dialog->notifiedObject)
        {
            SendToObject(dialog, kObjMsgBanjoDialogPending);
        }
        else
        {
            dialog->waitTime += step;
            if (dialog->waitTime > kWaitLimit)
                dialog->lineIndex = kLineDone;
        }
    }
    bool playing = false;
    if (dialog->lines && dialog->lineIndex >= 0 && dialog->lineIndex < LineCount(dialog->lines))
    {
        Dialog_UpdateCurrentLine(dialog, step);
        playing = true;
    }
    if (dialog->lineIndex == kLineDone)
        Dialog_Close(queue, dialog);
    return playing;
}

// 0x823EB138. Holds its actors and sets them to their dialog action, opens its speech boxes, sets the player's
// timer from it, holds or slows the world as its asset asks, and starts its first line.
void Dialog_Start(RingQueueHolder* queue, Dialog* dialog)
{
    constexpr float kTimerTimes[6] = {0.0f, 10.0f, 20.0f, 30.0f, 40.0f, 50.0f}; // flt_82102F8C
    dialog->hasStarted = 1;
    for (Dialog_100& slot : dialog->actors)
    {
        Entity* const actor = slot.actor;
        if (!actor)
            continue;
        actor->isDialogOver = 0;
        if (!dialog->playsTalkAnims)
            continue;
        GameWorld* const world = dialog->world;
        if (!actor->dialogCount)
        {
            while (actor->droneActions)
                Common_util_8227CE90(actor);
            WorldMessageDroneAction message;
            WorldMessage_Init(&message, kObjMsgActorSetDroneAction);
            message.position = actor->position;
            message.action = kDroneActionDialog;
            message.world = world;
            reinterpret_cast<WorldActorObject*>(actor)->vf3(&message);
            actor->unkBDD = 0;
        }
        ++actor->dialogCount;
    }

    Profile* const player = Session_GetLocalPlayerInSlot(dialog->playerSlot, false);
    DialogSpeechBox& box = dialog->speechBox;
    box.sceneId = kNoScene;
    box.isShown = 0;
    box.hasOwnScene = 0;
    if (dialog->opensOwnBox)
    {
        const DialogSceneParams params{0, dialog->takesInput, dialog->boxSceneParams[0], dialog->boxSceneParams[1]};
        box.sceneId = App_OpenScene(g_app, kDialogBoxScene, &params, static_cast<uint32_t>(player->padIndex), 0,
                                  0, 0, 0, 0);
        box.hasOwnScene = 1;
    }
    else
    {
        IngameView_ShowDialog(g_app->layoutStack, player, true, dialog->takesInput, dialog->boxSceneParams[0], dialog->boxSceneParams[1]);
        IngameView_ShowDialog(g_app->layoutStack, player, false, dialog->takesInput, dialog->boxSceneParams[0],
                              dialog->boxSceneParams[1]);
    }
    box.isShown = 1;
    dialog->boxIsShown = 1;
    if (dialog->takesInput && !HoldsSkip(dialog))
        dialog->closedReturnUi = UsesStr_skip(Session_GetLocalPlayerInSlot(dialog->playerSlot, false));

    if (Dialog* const found = Dialog_FindById(queue, dialog->id))
    {
        DialogQueueTimer& timer = static_cast<DialogManager*>(queue)->timers[found->playerSlot];
        timer.dialogId = found->followUpDelay ? found->followUpDialog : 0;
        timer.timeLeft = kTimerTimes[found->followUpDelay];
        timer.priority = found->priority;
        timer.unk0C = found->opensOwnBox;
    }
    dialog->chosenButton = 0;
    if (dialog->holdsWorld)
    {
        Common_util_82383B88(&dialog->world->holds, 0xFFFF, 0);
        dialog->isHoldingWorld = 1;
    }
    if (dialog->slowsWorld)
    {
        WorldClock& clock = dialog->world->clock;
        dialog->savedTimeScale = clock.timeScale;
        clock.timeScale = kSlowTimeScale;
        dialog->changedTimeScale = 1;
    }

    Array* const lines = dialog->lines;
    if (lines && LineCount(lines))
    {
        dialog->lineIndex = 0;
        reinterpret_cast<DialogLine*>(lines->begin)->wasStarted = 1;
        if (dialog->takesInput)
        {
            dialog->skipDelayFrames = 3;
            WorldPad_CreateMerged(&dialog->pad);
            World_AttachPad(static_cast<GameWorld*>(queue->owner), dialog->pad, "Dialog", 1, 1);
        }
        else
        {
            dialog->pad = nullptr;
        }
    }
    else
    {
        dialog->lineIndex = kLineDone;
        dialog->pad = nullptr;
    }
    SendToObject(dialog, kObjMsgBanjoDialogStarted);
}

// 0x823EC060. Steps the cutscene and the playing line; the skip button, once it counts and no line holds it, skips
// the dialog. A finished line moves on to the next, or finishes the dialog after the last.
void Dialog_UpdateCurrentLine(Dialog* dialog, float frameTime)
{
    Array* const lines = dialog->lines;
    auto* const line = reinterpret_cast<DialogLine*>(lines->begin + lines->elementSize * dialog->lineIndex);
    if (dialog->cutscene)
    {
        WorldHook4_util_82264F38(dialog->cutscene, &dialog->queue->cutsceneCamera, frameTime);
        const Cutscene* const cutscene = dialog->cutscene;
        if (dialog->endsCutscene && !cutscene->isHeldByDialog && (cutscene->isSkipped || cutscene->time >= cutscene->length))
            Dialog_EndCutscene(dialog);
    }
    Dialog_UpdateLine(line, dialog, frameTime);
    WorldHook4_helper_823EC858(line, dialog, frameTime);
    WorldHook4_helper_823ECF48(dialog, &dialog->topRightBoxMotion, frameTime);
    WorldHook4_helper_823ECF48(dialog, &dialog->otherBoxMotion, frameTime);

    if (g_storageBoxState != 1)
    {
        dialog->skipDelayFrames = dialog->skipDelayFrames ? dialog->skipDelayFrames - 1 : 0;
        const WorldPad* const pad = dialog->pad;
        if (pad && pad->state.samples[pad->state.latestIndex].pressed & kSkipButton && !dialog->skipDelayFrames && !HoldsSkip(dialog))
        {
            WorldHook4_helper_823EC378(dialog, line);
            dialog->lineIndex = kLineDone;
            return;
        }
    }
    if (line->state != kLineStateFinished)
        return;
    const int32_t next = dialog->lineIndex + 1;
    if (dialog->lineIndex >= -1 && next < LineCount(lines))
    {
        if (auto* const nextLine = reinterpret_cast<DialogLine*>(lines->begin + lines->elementSize * next))
        {
            nextLine->wasStarted = 1;
            dialog->lineIndex = next;
            return;
        }
    }
    dialog->lineIndex = kLineDone;
}

// 0x823ED208. Steps the line by its kind and records its state, flagging the step after a change; state 9 leaves
// the old one alone. The Xbox returns 1.
void Dialog_UpdateLine(DialogLine* line, Dialog* dialog, float frameTime)
{
    constexpr int32_t kStateUnknownKind = 10;
    constexpr int32_t kStateKeep = 9;
    line->delay -= frameTime;
    int32_t state = kStateUnknownKind;
    switch (line->kind)
    {
    case 2:
        state = Dialog_UpdateSpeechLine(line, dialog, frameTime);
        break;
    case 3:
        state = line->state;
        if (!state)
            state = line->stateChanged ? Dialog_StartCutscene(line, dialog) : kLineStateFinished;
        break;
    case 4:
        state = line->state;
        if (state)
            break;
        if (Cutscene* const cutscene = dialog->cutscene)
        {
            if (cutscene->isHeldByDialog || (!cutscene->isSkipped && cutscene->time < cutscene->length))
                break;
            Dialog_EndCutscene(dialog);
        }
        state = kLineStateFinished;
        break;
    case 5:
    case 6:
        state = line->state;
        if (!state)
            state = kLineStateFinished;
        break;
    case 7:
        state = WorldHook4_helper_823EF9B0(line, frameTime);
        break;
    case 8:
        state = line->state;
        if (state)
            break;
        if (line->stateChanged && line->objectType)
        {
            GameWorld* const world = dialog->world;
            for (WorldActorEntry* entry = world->actors; entry < world->actorsEnd; ++entry)
            {
                if (entry->type != line->objectType)
                    continue;
                Entity* const entity = reinterpret_cast<Entity*>(entry->actor);
                if (line->showsObjects)
                    avatar_Show(entity, dialog->world);
                else
                    avatar_Hide(entity, 0);
            }
        }
        state = kLineStateFinished;
        break;
    default:
        break;
    }
    if (state == kStateKeep)
        return;
    if (line->stateChanged)
        line->stateChanged = 0;
    if (state != line->state)
    {
        line->state = state;
        line->stateChanged = 1;
    }
}

// 0x823EF628. Starts the line's cutscene through the queue's camera and gives the box the focus. The cutscene ends
// by itself unless a later kind 4 line, before any kind 3 one, waits for it.
int32_t Dialog_StartCutscene(DialogLine* line, Dialog* dialog)
{
    constexpr int32_t kCameraPriority = 1;
    constexpr int32_t kStartCutsceneKind = 3;
    constexpr int32_t kWaitCutsceneKind = 4;
    if (dialog->cutscene)
        Dialog_EndCutscene(dialog);
    Camera* const camera = &dialog->queue->cutsceneCamera;
    CameraSystem_AddCamera(dialog->playerSlot, camera, kCameraPriority);
    dialog->cutscene = Cutscene_Begin(dialog->world->cutscenePlayer, &line->cutsceneId, 0, camera);
    WorldHook4_util_82554EB0(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), 1);
    bool waited = false;
    Array* const lines = dialog->lines;
    const int32_t next = dialog->lineIndex + 1;
    if (dialog->lineIndex >= -1 && next < LineCount(lines))
    {
        for (const uint8_t* entry = lines->begin + lines->elementSize * next; entry < lines->end;
             entry += lines->elementSize)
        {
            const int32_t kind = reinterpret_cast<const DialogLine*>(entry)->kind;
            if (kind == kStartCutsceneKind)
                break;
            if (kind == kWaitCutsceneKind)
            {
                waited = true;
                break;
            }
        }
    }
    dialog->endsCutscene = !waited;
    return kLineStateFinished;
}

namespace
{
constexpr int32_t kObjMsgActorDialogPrepare = 76; // objMsgId_Actor_DialogPrepare
constexpr int32_t kLineStateWaitActors = 7;

// objMsgId_Actor_DialogPrepare, 16 bytes on the Xbox.
struct DialogPrepareMessage : WorldMessage
{
    Entity* other;
    int16_t elementId;  // 0x08
    int32_t actorsMeet; // 0x0C
};
} // namespace

// 0x823EF9B0. Kind 7: tells both actors to prepare for dialog with each other, then waits on them.
int32_t WorldHook4_helper_823EF9B0(DialogLine* line, float frameTime)
{
    const int32_t state = line->state;
    if (state)
        return state == kLineStateWaitActors ? WorldHook4_helper_823EFF98(line, frameTime) : state;
    if (!line->firstActor || !line->secondActor)
        return kLineStateFinished;
    DialogPrepareMessage message;
    WorldMessage_Init(&message, kObjMsgActorDialogPrepare);
    message.other = line->secondActor;
    message.elementId = static_cast<int16_t>(line->firstElementId);
    message.actorsMeet = line->actorsMeet;
    reinterpret_cast<WorldEntityObject*>(line->firstActor)->vf3(&message);
    message.other = line->firstActor;
    message.elementId = static_cast<int16_t>(line->secondElementId);
    message.actorsMeet = line->actorsMeet;
    reinterpret_cast<WorldEntityObject*>(line->secondActor)->vf3(&message);
    return WorldHook4_helper_823EFF98(line, frameTime);
}

// 0x823EFF98. With actorsMeet set, waits while either actor has a drone action it hasn't started, then 0.6 s more.
int32_t WorldHook4_helper_823EFF98(DialogLine* line, float frameTime)
{
    constexpr float kSettleTime = 0.6f; // flt_82102F50
    if (!line->actorsMeet)
        return kLineStateFinished;
    for (const Entity* const actor : {line->firstActor, line->secondActor})
    {
        if (Common_util_821E1C48(actor) && !actor->isDroneDone)
            return kLineStateWaitActors;
    }
    line->settleTime += frameTime;
    return line->settleTime < kSettleTime ? kLineStateWaitActors : kLineStateFinished;
}

// 0x823EC378. Skipping a speech line takes its box down, and hides it too unless a later speech line in the same
// slot has the same speaker; then the cutscene and cut camera go.
void WorldHook4_helper_823EC378(Dialog* dialog, DialogLine* line)
{
    if (line->kind == 2)
    {
        WorldHook4_shared_82554DC0(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
        const DialogLine* match = nullptr;
        Array* const lines = dialog->lines;
        const int32_t next = dialog->lineIndex + 1;
        if (dialog->lineIndex >= -1 && next < LineCount(lines))
        {
            for (const uint8_t* entry = lines->begin + lines->elementSize * next; entry < lines->end;
                 entry += lines->elementSize)
            {
                const auto* const later = reinterpret_cast<const DialogLine*>(entry);
                if (later->kind != 2 || later->usesTopRightBox != line->usesTopRightBox)
                    continue;
                if (later->speakerSlot == line->speakerSlot)
                    match = later;
                break;
            }
        }
        if (!match)
            WorldHook4_shared_82554CF0(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false),
                                       line->usesTopRightBox);
    }
    Dialog_EndCutscene(dialog);
    if (dialog->holdsCutCamera)
    {
        CutCamQueue* const cutCams = dialog->world->cutCams;
        if (cutCams->queue && RingQueue_Front(cutCams->queue))
            CutCamQueue_PopFront(cutCams);
        dialog->holdsCutCamera = 0;
    }
}

// 0x823ECE18. Places the box by the speaker's side-on camera locator, numbered when index is positive: out is the
// locator's placedPosition plus its placedAxis times the scale, and the view looks from there. False without it.
bool Dialog_GetSideOnCamLocatorPos(Dialog* dialog, ModelInstance* model, int32_t index, DialogSceneView* view,
                                   Vec4* out, float scale)
{
    constexpr const char* kLocator = "DIALOGSIDEONCAMLOCATOR";
    constexpr uint32_t kNameSize = 24;
    Effect* locator;
    if (index > 0)
    {
        auto* const name = static_cast<char*>(Mem_Alloc(kNameSize));
        String_Printf(name, kNameSize, "%s%d", kLocator, index);
        locator = LocatorList_FindByName(&model->effects, name);
        Mem_Free(name);
    }
    else
    {
        locator = LocatorList_FindByName(&model->effects, kLocator);
    }
    if (!locator || !locator->instance)
        return false;
    locator->transformChanged = 1;
    locator->transform = *Matrix4_GetIdentity();
    Common_util_82220E40(locator->instance, dialog->world, true);
    const Vec4& axis = locator->placedAxis;
    const Vec4& origin = locator->placedPosition;
    const Vec4 position{axis.x * scale + origin.x, axis.y * scale + origin.y, axis.z * scale + origin.z,
                        axis.w * scale + origin.w};
    *out = position;
    const Vec4 up{kVecUnitY.x, kVecUnitY.y, kVecUnitY.z, kVecUnitY.w};
    UsesStr_DIALOGSIDEONCAMLOCATOR_helper(view, position, origin, up);
    return true;
}

// 0x823EBC80. Shows the actor's model in the side's box view, or clears the view without one.
void WorldHook4_shared_823EBC80(Dialog* dialog, bool first, Dialog_100_00* actor, ModelInstance* model)
{
    constexpr int kModelBoundsSlot = 5; // chunk 5: its centre at 0x04, its radius at 0x24
    constexpr int32_t kModelValues = 32;
    Profile* const player = Session_GetLocalPlayerInSlot(dialog->playerSlot, false);
    const DialogScene* const scene = DialogSpeechBox_Scene(&dialog->speechBox, player, first);
    DialogSceneView* const view = scene ? scene->modelView : nullptr;
    if (!model)
    {
        view->model = nullptr;
        Common_util_823B1100(view->target);
        return;
    }
    const auto* const asset = static_cast<const DialogActorAsset*>(actor->asset);
    const auto* const chunks = reinterpret_cast<const ModelChunks*>(Caff_Pointer(model->asset->parts));
    const auto* const bounds = static_cast<const float*>(chunks->chunks[kModelBoundsSlot]);
    const Vec4 center{bounds[1], bounds[2], bounds[3], 0.0f};
    const float offset[3] = {0.0f, asset->modelHeightOffset, 0.0f};
    WorldHook4_util_823B5200(view, model, offset, &center, &center, bounds[9]);
    for (int32_t i = 0; i < kModelValues; ++i)
    {
        if (asset->modelSwitchBits & (1u << i))
            Common_util_822E8258(&view->model->objectValues, static_cast<uint8_t>(i), 1);
    }
    WorldHook4_shared_helper_823ECC98(dialog, first, actor, model);
}

// 0x823ECC98. Places the side's box by the speaker's side-on camera locator, or where the actor's asset says, and
// sets its view's projection.
void WorldHook4_shared_helper_823ECC98(Dialog* dialog, bool first, Dialog_100_00* actor, ModelInstance* model)
{
    DialogBoxMotion* const motion = first ? &dialog->topRightBoxMotion : &dialog->otherBoxMotion;
    Profile* const player = Session_GetLocalPlayerInSlot(dialog->playerSlot, false);
    const DialogScene* const scene = DialogSpeechBox_Scene(&dialog->speechBox, player, first);
    DialogSceneView* const view = scene ? scene->modelView : nullptr;
    const auto* const asset = static_cast<const DialogActorAsset*>(actor->asset);
    motion->canMove = asset->boxCanMove;
    if (!model ||
        !Dialog_GetSideOnCamLocatorPos(dialog, model, asset->boxLocatorNumber, view, &motion->homePosition, asset->boxLocatorDistance))
    {
        motion->homePosition = Vec4{asset->boxPosition[0], asset->boxPosition[1], asset->boxPosition[2], 0.0f};
        view->view.r[3].x = -motion->homePosition.x;
        view->view.r[3].y = -motion->homePosition.y;
        view->view.r[3].z = -motion->homePosition.z;
    }
    motion->position = motion->homePosition;
    motion->targetPosition = motion->homePosition;
    WorldHook4_util_823B5530(view, asset->nearPlane, asset->farPlane, asset->horizontalFov, asset->verticalFov);
    motion->facesCamera = 0;
    motion->faceCameraPosition = Vec4{asset->faceCameraPosition[0], asset->faceCameraPosition[1], asset->faceCameraPosition[2], 0.0f};
}

// 0x823ECF48. Eases the speech box on the playing line's side (0x340 the top right one, 0x390 the other) towards
// its target, unless the speaker's side-on camera locator places it.
void WorldHook4_helper_823ECF48(Dialog* dialog, DialogBoxMotion* motion, float frameTime)
{
    constexpr float kEaseBase = 0.97f;         // flt_82109AF0, what's left after a 60th of a second
    constexpr float kFramesPerSecond = 60.0f;  // flt_820F6DA0
    Array* const lines = dialog->lines;
    auto* const line = reinterpret_cast<DialogLine*>(lines->begin + lines->elementSize * dialog->lineIndex);
    bool first;
    if (motion == &dialog->topRightBoxMotion && line->usesTopRightBox)
        first = true;
    else if (motion == &dialog->otherBoxMotion && !line->usesTopRightBox)
        first = false;
    else
        return;
    Profile* const player = Session_GetLocalPlayerInSlot(dialog->playerSlot, false);
    const DialogScene* const scene = DialogSpeechBox_Scene(&dialog->speechBox, player, first);
    DialogSceneView* const view = scene ? scene->modelView : nullptr;
    if (!view || !motion->canMove)
        return;
    if (Entity* const speaker = line->speaker)
    {
        const auto* const asset = static_cast<const DialogActorAsset*>(dialog->actors[line->speakerSlot].loadedActor->asset);
        if (speaker->model &&
            Dialog_GetSideOnCamLocatorPos(dialog, reinterpret_cast<ModelInstance*>(speaker->model), asset->boxLocatorNumber,
                                          view, &motion->homePosition, asset->boxLocatorDistance))
            return;
    }
    const float move = 1.0f - Math_PowFast(kEaseBase, frameTime * kFramesPerSecond);
    Vec4& at = motion->position;
    at.x = (motion->targetPosition.x - at.x) * move + at.x;
    at.y = (motion->targetPosition.y - at.y) * move + at.y;
    at.z = (motion->targetPosition.z - at.z) * move + at.z;
    view->view.r[3].x = -at.x;
    view->view.r[3].y = -at.y;
    view->view.r[3].z = -at.z;
}

// 0x823EC270. Hides its speech boxes, lets go of its pad, camera, cutscene and cut camera, and marks it closed.
void Dialog_Close(RingQueueHolder* queue, Dialog* dialog)
{
    if (dialog->boxIsShown)
    {
        WorldHook2_util_82554AA0(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false));
        dialog->boxIsShown = 0;
    }
    if (dialog->pad)
    {
        World_DetachPad(static_cast<GameWorld*>(queue->owner), dialog->pad);
        dialog->pad->destroy(dialog->pad);
        dialog->pad = nullptr;
    }
    if (dialog->usesCamera)
    {
        DialogManager* const owner = dialog->queue;
        if (owner->cameraDialogId == dialog->id)
        {
            CameraSystem_RemoveCamera(&owner->camera);
            owner->cameraDialogId = -1;
        }
    }
    Dialog_EndCutscene(dialog);
    if (dialog->holdsCutCamera)
    {
        CutCamQueue* const cutCams = dialog->world->cutCams;
        if (cutCams->queue && RingQueue_Front(cutCams->queue))
            CutCamQueue_PopFront(cutCams);
        dialog->holdsCutCamera = 0;
    }
    dialog->lineIndex = kLineClosed;
}

// 0x823E9708. Picks one of the actor's talk anims of the set at random, from set 0 when it has none of that set.
bool WorldHook4_helper_823E9708(const Dialog_100_00* actor, int32_t set, const AssetId** talk,
                                const AssetId** after)
{
    if (!actor->talkAnimCounts[set])
        set = 0;
    const int32_t count = actor->talkAnimCounts[set];
    if (!count)
    {
        *talk = nullptr;
        *after = nullptr;
        return false;
    }
    const Dialog_100_00_04* const entry =
        actor->talkAnims[set] + static_cast<int32_t>(RandomUnit() * static_cast<float>(count));
    *talk = &entry->talkAnim;
    *after = &entry->afterAnim;
    return true;
}

// 0x823ECBC8. Has the actor that played a talk anim play the one for after it.
void WorldHook4_shared_823ECBC8(Dialog* dialog)
{
    const AssetId* const after = dialog->afterAnim;
    if (!after || !*after || !dialog->talkingActor)
        return;
    AnimMixParams params;
    params.speed = 0.1f;
    params.blendType = 34;
    params.wrapMode = 1;
    params.endMode = 64;
    params.playFade = 0.05f;
    avatar_PlayAnimInSlot(dialog->talkingActor, dialog->talkAnimSlot, &params, after);
    dialog->talkAnimState = 1;
}

// 0x823EC4C8. Once per line: the speaker plays its start anim for the talk anim set and the one spoken to its own.
// Slot 1's speaker plays slot 0's other-actor anim instead.
void WorldHook4_helper_823EC4C8(DialogLine* line, Dialog* dialog)
{
    const Dialog_100_00* const actor = dialog->actors[line->speakerSlot].loadedActor;
    if (dialog->talkAnimsStarted)
        return;
    dialog->talkAnimsStarted = 1;
    dialog->delayedAnimPending = 1;
    dialog->delayedAnimTimer = 2.25f;
    if (dialog->playsTalkAnims)
    {
        AnimMixParams params;
        params.blendType = 34;
        params.layerFade = 0.5f;
        params.endMode = 64;
        params.playFade = 0.5f;
        Entity* const speaker = line->speaker;
        if (speaker && !Common_util_822179F0(speaker))
        {
            if (line->speakerSlot == 1)
            {
                const auto* const first = static_cast<const DialogActorAsset*>(dialog->actors[0].loadedActor->asset);
                if (line->listenerSlot && first->listenAnim)
                    avatar_PlayAnimInSlot(speaker, 0, &params, &first->listenAnim);
            }
            else
            {
                const auto* const asset = static_cast<const DialogActorAsset*>(actor->asset);
                const AssetId* start = &asset->startAnim;
                if (dialog->talkAnimSet == 1 || dialog->talkAnimSet == 3)
                    start = &asset->startAnimSets1And3;
                else if (dialog->talkAnimSet == 2)
                    start = &asset->startAnimSet2;
                if (*start)
                    avatar_PlayAnimInSlot(speaker, 0, &params, start);
            }
        }
        Entity* const listener = line->listener;
        if (listener && listener->dialogCount && line->listenerSlot != 1 && !Common_util_822179F0(listener))
        {
            const auto* const asset =
                static_cast<const DialogActorAsset*>(dialog->actors[line->listenerSlot].loadedActor->asset);
            if (asset->listenAnim)
                avatar_PlayAnimInSlot(listener, 0, &params, &asset->listenAnim); // the Xbox picks 2 for slot 1
        }
    }
    dialog->talkAnimState = 2;
}

// 0x823EC858. Steps the speaker's talk anims: a new one while its line's sound plays or the last one ended, the
// after-talk one once it ended without sound; then steps the actors' taken-out entities.
void WorldHook4_helper_823EC858(DialogLine* line, Dialog* dialog, float frameTime)
{
    GameWorld* const world = dialog->world;
    const Dialog_100_00* const actor = dialog->actors[line->speakerSlot].loadedActor;
    const int32_t slot = line->speakerSlot == 1 ? 3 : 1;
    bool animDone = false;
    if (Entity* const speaker = line->speaker)
    {
        // The Xbox reads the slot count before checking the slots.
        const EntityAnimSlots* const slots = speaker->animSlots;
        if (slots && slots->slotCount > 1)
        {
            const Animation* const anim = slots->slots[slot]->animation;
            if (anim && anim->assetId && Animation_IsFinished(anim))
                animDone = true;
        }
        if (dialog->delayedAnimPending)
        {
            dialog->delayedAnimTimer -= frameTime;
            if (dialog->delayedAnimTimer < 0.0f)
            {
                if (dialog->playsTalkAnims && !Common_util_822179F0(speaker))
                {
                    AnimMixParams params;
                    params.blendType = 32;
                    params.layerFade = 0.5f;
                    params.endMode = 64;
                    params.playFade = 0.5f;
                    const auto* const asset = static_cast<const DialogActorAsset*>(actor->asset);
                    if (asset->delayedAnim)
                        avatar_PlayAnimInSlot(speaker, 0, &params, &asset->delayedAnim);
                }
                dialog->delayedAnimPending = 0;
            }
        }
    }

    if (!dialog->talkAnimState)
    {
        if (animDone)
            WorldHook4_shared_823ECBC8(dialog);
    }
    else if (!dialog->talkAnimsStarted || !dialog->lineSound)
    {
        dialog->talkAnimState = 2;
    }
    else if (((AudioEmitter_IsHandlePlaying(dialog->lineSound) && dialog->talkAnimState == 2) || animDone) && line->speaker)
    {
        const AssetId* talk;
        if (WorldHook4_helper_823E9708(actor, dialog->talkAnimSet, &talk, &dialog->afterAnim) && talk && *talk)
        {
            AnimMixParams params;
            params.speed = 0.1f;
            params.blendType = 34;
            params.wrapMode = 1;
            params.endMode = 64;
            params.playFade = 0.05f;
            avatar_PlayAnimInSlot(line->speaker, slot, &params, talk);
            dialog->talkAnimState = 0;
            dialog->talkingActor = line->speaker;
            dialog->talkAnimSlot = slot;
        }
    }

    if (line->startsTalkAnims && line->typedLength > 0)
    {
        WorldHook4_helper_823EC4C8(line, dialog);
        line->startsTalkAnims = 0;
    }
    for (Dialog_100& entry : dialog->actors)
    {
        Entity* const entity = entry.standIn;
        if (!entity)
            continue;
        entity->frameTime = entity->timeScale * FrameTime(world);
        Common_util_82218BA0(entity);
        avatar_util_8221AB58(entity, world);
    }
}

// 0x823EE400. Steps a speech line by its state; one waiting on a message stops its box and keeps its state.
int32_t Dialog_UpdateSpeechLine(DialogLine* line, Dialog* dialog, float frameTime)
{
    constexpr int32_t kStateKeep = 9;
    if (line->startMessage)
    {
        (line->usesTopRightBox ? dialog->topRightBoxMotion : dialog->otherBoxMotion).canMove = 0;
        return kStateKeep;
    }
    switch (line->state)
    {
    case 0:
        return WorldHook4_helper_823EE4E8(line, dialog);
    case 1:
        return WorldHook4_helper_823EE6A0(line, dialog);
    case 2:
        return WorldHook4_helper_823EE760(line, dialog);
    case 3:
        return WorldHook4_helper_823EE820(line, dialog, frameTime);
    case 4:
        return WorldHook4_helper_823EF2B8(line, dialog);
    case 5:
        return WorldHook4_helper_823EF460(line, dialog);
    case 8:
        return line->stateChanged ? WorldHook4_helper_823EF530(line, dialog) : 2;
    default:
        return line->state;
    }
}

// 0x823EE4E8. Sets the speaker's box up and has the two actors face each other, then opens the box (state 1); once
// it's open, state 3 when the text shows already, else 2.
int32_t WorldHook4_helper_823EE4E8(DialogLine* line, Dialog* dialog)
{
    if (line->stateChanged)
    {
        Entity* const speaker = line->speaker;
        auto* const model = speaker ? reinterpret_cast<ModelInstance*>(speaker->model) : nullptr;
        WorldHook4_shared_823EBC80(dialog, line->usesTopRightBox, dialog->actors[line->speakerSlot].loadedActor, model);
        Entity* const listener = line->listener;
        if (speaker && listener && speaker != listener && !speaker->isDialogActor && !listener->isDialogActor)
        {
            if (speaker->dialogCount && speaker->mind)
                speaker->mind->focusEntity = listener;
            if (listener->dialogCount && listener->mind)
                listener->mind->focusEntity = speaker;
        }
    }
    Profile* const player = Session_GetLocalPlayerInSlot(dialog->playerSlot, false);
    const DialogScene* scene = DialogSpeechBox_Scene(&dialog->speechBox, player, line->usesTopRightBox);
    if (!scene || scene->boxState != 2)
        return 1;
    scene = DialogSpeechBox_Scene(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    return scene && scene->textState == 2 ? 3 : 2;
}

// 0x823EE6A0. Opens the box; state 2 once it's open.
int32_t WorldHook4_helper_823EE6A0(DialogLine* line, Dialog* dialog)
{
    const DialogScene* const scene =
        DialogSpeechBox_Scene(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    if (scene && scene->boxState == 2)
        return 2;
    if (line->stateChanged)
        WorldHook4_helper_82554B28(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    return line->state;
}

// 0x823EE760. Shows the box's text; state 3 once it's shown.
int32_t WorldHook4_helper_823EE760(DialogLine* line, Dialog* dialog)
{
    const DialogScene* const scene =
        DialogSpeechBox_Scene(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    if (scene && scene->textState == 2)
        return 3;
    if (line->stateChanged)
        WorldHook4_helper_82554C00(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    return line->state;
}

// 0x823EF2B8. Clears the text; once it's cleared, the next speech line on the same side takes the box over (state 2
// for the same speaker, else 8) and this one finishes, or with none it closes (state 5).
int32_t WorldHook4_helper_823EF2B8(DialogLine* line, Dialog* dialog)
{
    if (line->stateChanged)
        WorldHook4_shared_82554DC0(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    const DialogScene* const scene =
        DialogSpeechBox_Scene(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    if (!scene || scene->textState != 0)
        return line->state;

    DialogLine* next = nullptr;
    const Array* const lines = dialog->lines;
    if (dialog->lineIndex >= -1 && dialog->lineIndex + 1 < LineCount(lines))
    {
        for (uint8_t* entry = lines->begin + lines->elementSize * (dialog->lineIndex + 1); entry < lines->end;
             entry += lines->elementSize)
        {
            auto* const later = reinterpret_cast<DialogLine*>(entry);
            if (later->kind == 2 && later->usesTopRightBox == line->usesTopRightBox)
            {
                next = later;
                break;
            }
        }
    }
    // The Xbox looks the scene up again here and drops it.
    if (!next)
        return 5;
    next->stateChanged = 1;
    next->state = next->speakerSlot == line->speakerSlot ? 2 : 8;
    return kLineStateFinished;
}

// 0x823EF460. Closes the box; the line finishes once it's closed.
int32_t WorldHook4_helper_823EF460(DialogLine* line, Dialog* dialog)
{
    if (line->stateChanged)
        WorldHook4_shared_82554CF0(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    const DialogScene* const scene =
        DialogSpeechBox_Scene(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    return scene && scene->boxState == 0 ? kLineStateFinished : line->state;
}

// 0x823EF530. A new speaker takes the open box over: it stops, and a tenth of a second later the scene calls
// WorldHook4_callback to set it up for the speaker.
int32_t WorldHook4_helper_823EF530(DialogLine* line, Dialog* dialog)
{
    (line->usesTopRightBox ? dialog->topRightBoxMotion : dialog->otherBoxMotion).canMove = 0;
    DialogScene* const scene =
        DialogSpeechBox_Scene(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox);
    if (scene)
    {
        scene->dialog = dialog;
        scene->line = line;
        scene->callbackPending = 1;
        scene->onFadedOut = WorldHook4_callback;
        scene->fadeTime = 0.1f;
    }
    return 2;
}

// 0x823EF5F8
void WorldHook4_callback(Dialog* dialog, DialogLine* line)
{
    Entity* const speaker = line->speaker;
    auto* const model = speaker ? reinterpret_cast<ModelInstance*>(speaker->model) : nullptr;
    WorldHook4_shared_823EBC80(dialog, line->usesTopRightBox, dialog->actors[line->speakerSlot].loadedActor, model);
}

// 0x823EE820. Types the text and waits for the advance button (with a pad), a choice button, the message in
// endMessage or the page's hold time; then the next speech line takes over (state 6) or the text clears (state 4).
int32_t WorldHook4_helper_823EE820(DialogLine* line, Dialog* dialog, float frameTime)
{
    DialogLine* next = nullptr;
    const Array* const lines = dialog->lines;
    if (dialog->lineIndex >= -1 && dialog->lineIndex + 1 < LineCount(lines))
    {
        for (uint8_t* entry = lines->begin + lines->elementSize * (dialog->lineIndex + 1); entry < lines->end;
             entry += lines->elementSize)
        {
            auto* const later = reinterpret_cast<DialogLine*>(entry);
            if (later->kind == 2)
            {
                next = later;
                break;
            }
        }
    }
    const bool sameSpeaker = next && next->speakerSlot == line->speakerSlot;

    if (line->stateChanged)
    {
        line->typedLength = -1;
        line->delay = 0.05f;
        if (line->choiceButtons && dialog->takesInput && dialog->closedReturnUi)
        {
            Common_util_823B9450(g_app->layoutStack, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), 0);
            dialog->closedReturnUi = 0;
        }
    }
    if (line->endMessageArrived)
        return WorldHook4_helper_823F0030(dialog, line, sameSpeaker, next, false);
    if (line->atPageBreak)
        return WorldHook4_helper_823EEB68(line, dialog, frameTime);

    const bool usesPad = !PlaysItself(dialog);
    WorldHook4_shared_82554FA8(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox,
                               usesPad && !line->choiceButtons);
    if (usesPad && !line->choiceButtons && PadPressed(dialog->pad) & kAdvanceButton)
    {
        if (line->page < line->lastPage)
        {
            Dialog_SkipToNextPage(line, dialog);
            return line->state;
        }
        if (!dialog->talkAnimState)
        {
            WorldHook4_shared_823ECBC8(dialog);
            dialog->talkAnimsStarted = 0;
            dialog->talkAnimState = 2;
        }
        return WorldHook4_helper_823F0030(dialog, line, sameSpeaker, next, true);
    }
    if (line->choiceButtons)
    {
        if (const uint32_t button = Dialog_GetPressedChoiceButton(line, dialog))
        {
            dialog->chosenButton = button;
            return WorldHook4_helper_823F0030(dialog, line, sameSpeaker, next, false);
        }
    }
    if (line->delay >= 0.0f)
        return line->state;
    const int32_t typed = line->typedLength;
    if (typed < TextLength(line))
    {
        if (typed == -1)
        {
            line->charDelay = Dialog_GetCharDelay(dialog, u'A');
            line->typedLength = -1;
            line->pageCharsTyped = 0;
            Dialog_ShowPage(dialog, line);
        }
        Dialog_AdvanceText(line, dialog, frameTime);
        return line->state;
    }
    if (!line->choiceButtons && !line->endMessage && !dialog->isInterruptible && PlaysItself(dialog))
        return WorldHook4_helper_823F0030(dialog, line, sameSpeaker, next, true);
    return line->state;
}

// 0x823EEB68. At a page break: the next page comes after the hold time when the text plays itself, else on the
// advance button.
int32_t WorldHook4_helper_823EEB68(DialogLine* line, Dialog* dialog, float frameTime)
{
    bool advance;
    if (!dialog->isInterruptible && PlaysItself(dialog))
    {
        line->pageHoldTime -= frameTime;
        advance = line->pageHoldTime <= 0.0f;
    }
    else
    {
        WorldHook4_shared_82554FA8(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox,
                                   1);
        advance = (PadPressed(dialog->pad) & kAdvanceButton) != 0;
    }
    if (advance)
        Dialog_SkipToNextPage(line, dialog);
    return line->state;
}

// 0x823EEC58. Types the rest of the page and shows the next one.
void Dialog_SkipToNextPage(DialogLine* line, Dialog* dialog)
{
    constexpr float kTypeStep = 0.5f;
    if (!dialog->talkAnimState)
    {
        WorldHook4_shared_823ECBC8(dialog);
        dialog->talkAnimsStarted = 0;
        dialog->talkAnimState = 2;
    }
    while (!line->atPageBreak)
        Dialog_AdvanceText(line, dialog, kTypeStep);
    line->atPageBreak = 0;
    line->pageCharsTyped = 0;
    ++line->page;
    line->pageStart = line->typedLength;
    Dialog_ShowPage(dialog, line);
}

// 0x823EECF8. Types characters while their delays are used up; markup is skipped whole, and {..} tags set the talk
// anim set, where the box looks, or a page break.
void Dialog_AdvanceText(DialogLine* line, Dialog* dialog, float frameTime)
{
    const int32_t length = TextLength(line);
    if (!line->atPageBreak)
    {
        line->charDelay -= frameTime;
        if (line->typedLength == -1)
            line->typedLength = 0;
        while (line->charDelay <= 0.0f)
        {
            if (line->typedLength == length || line->atPageBreak)
                break;
            const char16_t* at = &line->text[line->typedLength];
            line->charDelay += Dialog_GetCharDelay(dialog, *at);
            const char16_t* const end = &line->text[length];
            const char16_t c = *at;
            if (c == u'[' || c == u'<' || c == u'{')
            {
                while ((*at == u'[' || *at == u'<' || *at == u'{') && at < end && !line->atPageBreak)
                {
                    if (*at == u'[')
                    {
                        ++line->pageCharsTyped;
                        SkipMarkup(line, at, end, u']');
                        continue;
                    }
                    if (*at == u'<')
                    {
                        SkipMarkup(line, at, end, u'>');
                        continue;
                    }
                    ++at;
                    ++line->typedLength;
                    DialogBoxMotion& motion = line->usesTopRightBox ? dialog->topRightBoxMotion : dialog->otherBoxMotion;
                    if (StartsWith(at, u"MOODDEFAULT"))
                        dialog->talkAnimSet = 0;
                    else if (StartsWith(at, u"MOODANGRY"))
                        dialog->talkAnimSet = 1;
                    else if (StartsWith(at, u"MOODHAPPY"))
                        dialog->talkAnimSet = 2;
                    else if (StartsWith(at, u"MOODSAD"))
                        dialog->talkAnimSet = 3;
                    else if (StartsWith(at, u"FACECAMERA"))
                    {
                        motion.facesCamera = 1;
                        motion.targetPosition = motion.faceCameraPosition;
                    }
                    else if (StartsWith(at, u"FACETEXT"))
                    {
                        motion.facesCamera = 0;
                        motion.targetPosition = motion.homePosition;
                    }
                    else if (StartsWith(at, u"PAGEBREAK"))
                    {
                        line->atPageBreak = 1;
                        line->pageHoldTime = Dialog_GetPageHoldTime(line);
                    }
                    SkipMarkup(line, at, end, u'}');
                }
                continue;
            }
            if (c == u'&')
            {
                int32_t step = 1;
                for (const char16_t* entity : kEntities)
                {
                    if (StartsWith(at, entity))
                    {
                        step = static_cast<int32_t>(WString_Length(entity));
                        break;
                    }
                }
                line->typedLength += step;
            }
            else
            {
                ++line->typedLength;
            }
            ++line->pageCharsTyped;
        }
        Dialog_RefreshRevealedText(dialog, line);
        if (line->typedLength == TextLength(line))
        {
            line->delay = Dialog_GetPageHoldTime(line);
            if (!dialog->takesInput)
                line->delay = Dialog_GetPageHoldTime(line);
        }
    }
    if ((line->typedLength >= TextLength(line) || line->atPageBreak || !dialog->lineSound) && dialog->talkAnimsStarted && line->speaker)
    {
        dialog->talkAnimsStarted = 0;
        if (dialog->playsTalkAnims)
            Common_util_822179F0(line->speaker); // the Xbox drops the result
    }
}

// 0x823EF1B8. Typing pauses after punctuation: longest while the pad holds 0x100, less with 0x200, briefly else.
float Dialog_GetCharDelay(const Dialog* dialog, char16_t c)
{
    bool slow = false;
    bool slower = false;
    if (dialog->takesInput)
    {
        const PadState& state = dialog->pad->state;
        const uint32_t held = state.samples[state.latestIndex].held;
        if (held & 0x100)
            slower = true;
        else
            slow = (held & 0x200) != 0;
    }
    if (c == u',' || c == u';')
        return slower ? 0.25f : slow ? 0.05f : 0.01f;
    if (c == u'!' || c == u'.' || c == u'?')
        return slower ? 0.5f : slow ? 0.1f : 0.01f;
    return slower ? 0.15f : 0.01f;
}

// 0x823EFA98. Counts the page's visible characters up to {PAGEBREAK}; an entity counts once at its '&' and again
// for each of its other characters.
int32_t Dialog_CountPageChars(const DialogLine* line)
{
    int32_t count = 0;
    const char16_t* at = &line->text[line->pageStart];
    const char16_t* const end = &line->text[TextLength(line)];
    if (at >= end)
        return 0;
    for (;;)
    {
        const char16_t c = *at;
        if (c == u'[' || c == u'<')
        {
            const char16_t close = c == u'[' ? u']' : u'>';
            do
            {
                if (at >= end)
                    return count;
            } while (*++at != close);
            if (at >= end)
                return count;
        }
        else if (c == u'&')
        {
            for (const char16_t* entity : kEntities)
            {
                if (StartsWith(at, entity))
                {
                    ++count;
                    break;
                }
            }
        }
        else if (c == u'{')
        {
            if (StartsWith(at, u"{PAGEBREAK"))
                return count;
            while (*at != u'}')
            {
                if (at >= end)
                    return count;
                ++at;
            }
            if (at >= end)
                return count;
        }
        else
        {
            ++count;
        }
        if (++at >= end)
            return count;
    }
}

// 0x823EFBF8. Tells the box how many of the page's characters are typed, and whether it's all typed.
void Dialog_RefreshRevealedText(Dialog* dialog, const DialogLine* line)
{
    const bool typing = line->typedLength < TextLength(line) && !line->atPageBreak;
    const int32_t shown = line->pageCharsTyped;
    if (DialogScene* const scene = BoxScene(dialog, line))
        WorldHook4_util_helper_825B3880(scene, shown, !typing);
}

// 0x823EFCA0. Shows the page without its markup, from pageStart to {PAGEBREAK}, and plays the speaker's voice cue
// for its length.
void Dialog_ShowPage(Dialog* dialog, DialogLine* line)
{
    char16_t page[kPageChars];
    char16_t* out = page;
    int32_t count = 0;
    const char16_t* at = &line->text[line->pageStart];
    const char16_t* const end = &line->text[TextLength(line)];
    while (at < end && count < kPageChars - 1)
    {
        const char16_t c = *at++;
        ++count;
        if (c != u'{')
        {
            *out++ = c;
            continue;
        }
        if (StartsWith(at, u"PAGEBREAK"))
            break;
        while (*at != u'}' && at < end)
        {
            ++at;
            ++count;
        }
        ++at;
        ++count;
    }
    *out = 0;

    DialogScene* scene = BoxScene(dialog, line);
    line->pageOverflows = scene ? DialogDisplay_ShowSpeechText(scene, page) : 0;
    scene = BoxScene(dialog, line);
    if (scene)
        WorldHook4_util_823B4020(scene->speechBubble->object, 0);
    line->startsTalkAnims = 1;
    const int32_t chars = Dialog_CountPageChars(line);
    const AssetId* const cues = dialog->actors[line->speakerSlot].loadedActor->voiceCues[dialog->talkAnimSet];
    if (!cues)
        return;
    const AssetId* const cue = chars < 10 ? &cues[0] : chars < 68 ? &cues[1] : &cues[2];
    if (Audio_CueExists(*cue))
        dialog->lineSound = Audio_PlayCueHash(cue, 0, 1.0f);
}

// 0x823EFEB8. The first offered choice button pressed on the pad, 0 for none.
uint32_t Dialog_GetPressedChoiceButton(const DialogLine* line, const Dialog* dialog)
{
    if (!dialog->takesInput)
        return 0;
    const uint32_t pressed = PadPressed(dialog->pad);
    for (uint32_t bit = 0; bit < 4; ++bit)
    {
        const uint32_t button = 0x1000u << bit;
        if (line->choiceButtons & (1u << bit) && pressed & button)
            return button;
    }
    return 0;
}

// 0x823F0030. Ends the line's typing, all of it when asked; the next speech line, by the same speaker, takes over
// (state 6) or the text clears (state 4).
int32_t WorldHook4_helper_823F0030(Dialog* dialog, DialogLine* line, bool sameSpeaker, DialogLine* next,
                                   bool typeAll)
{
    constexpr float kTypeStep = 0.5f;
    WorldHook4_shared_82554FA8(&dialog->speechBox, Session_GetLocalPlayerInSlot(dialog->playerSlot, false), line->usesTopRightBox, 0);
    if (typeAll)
    {
        while (line->typedLength < TextLength(line))
            Dialog_AdvanceText(line, dialog, kTypeStep);
    }
    Dialog_RefreshRevealedText(dialog, line);
    if (!sameSpeaker)
        return 4;
    next->stateChanged = 1;
    next->state = 3;
    return kLineStateFinished;
}

// 0x823F0100. 1.4 s for up to 20 characters, 2.8 s up to 90, else 4.2 s; 5 s more when the page didn't fit.
float Dialog_GetPageHoldTime(const DialogLine* line)
{
    const int32_t chars = Dialog_CountPageChars(line);
    float time = chars > 20 ? (chars > 90 ? 4.2f : 2.8f) : 1.4f;
    if (line->pageOverflows)
        time += 5.0f;
    return time;
}
