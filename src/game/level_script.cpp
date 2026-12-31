#include "game/level_script.h"

#include <cstddef>
#include <cstring>
#include <initializer_list>

#include "core/asset_id.h"
#include "core/memory.h"
#include "core/string_util.h"
#include "game/challenges.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/model_instance.h"
#include "game/mp_objectives.h"
#include "game/r1_audio.h"
#include "game/session.h"
#include "game/world_effects.h"
#include "game/worlds.h"

const uint32_t kScriptHandleKindIds[kScriptHandlePools] = { // 0x82D9F0DC
    0x8214A994, 0x8214A9C8, 0x82004CE0, 0x82004C70, 0x8200370C, 0x820044F8, 0x8214AA28, 0x82004B90,
    0x82004498, 0x82004258, 0x8214ABC8, 0x8214AC38, 0x820041F8, 0x8214AC98, 0x8214AB58, 0x8214AD60,
    0x8214AA88, 0x82004B20, 0x8214AAE8, 0x8214ACD0, 0x82004318, 0x8214AD2C, 0x8214ADC0, 0x8214AE30,
};

namespace
{
// A kind's flags: itself and the kinds it counts as.
constexpr ScriptHandleKind Kind(int word, std::initializer_list<int> kinds)
{
    ScriptHandleKind kind{&kScriptHandleKindIds[word], {}};
    for (int k : kinds)
        kind.countsAs[k] = 1;
    return kind;
}
} // namespace

const ScriptHandleKind kScriptHandleKinds[kScriptHandlePools] = { // 0x82D8C290
    Kind(0, {0}),
    Kind(4, {0, 1}),
    Kind(1, {0, 2}),
    Kind(2, {0, 2, 3}),
    Kind(3, {0, 2, 3, 4}),
    Kind(7, {0, 2, 3, 5}),
    Kind(6, {0, 2, 6}),
    Kind(5, {0, 2, 6, 7}),
    Kind(8, {0, 2, 6, 8}),
    Kind(11, {0, 2, 6, 8, 9}),
    Kind(9, {0, 2, 10}),
    Kind(10, {0, 2, 3, 11}),
    Kind(12, {0, 2, 12}),
    Kind(13, {0, 13}),
    Kind(14, {0, 2, 3, 14}),
    Kind(15, {0, 2, 15}),
    Kind(16, {0, 2, 6, 16}),
    Kind(17, {0, 2, 3, 17}),
    Kind(18, {0, 2, 3, 18}),
    Kind(19, {0, 2, 19}),
    Kind(20, {0, 2, 20}),
    Kind(21, {0, 13, 21}),
    Kind(22, {0, 2, 3, 22}),
    Kind(23, {0, 2, 23}),
};

namespace
{
constexpr Vec4 kNoVector{-1.0f, -1.0f, -1.0f, -1.0f}; // 0x821007B0
constexpr float kLoopingCueLife = 1000000000.0f;
constexpr float kCueLife = 5.0f;

bool TracksHandles(const LevelScript* script)
{
    return script && script->keepsHandles && !script->isReplay;
}
} // namespace

// 0x82217188
LevelScript* Level_CurrentScript()
{
    GameWorld* const level = g_currentWorldSlot ? g_currentWorldSlot->world : nullptr;
    if (!level || !level->level)
        return nullptr;
    return &level->level->script;
}

// 0x825285B8. Whether the script, or the current one when null, has both hasRecording and hasRecordingArena set.
bool LevelScript_CanSaveReplay(const LevelScript* script)
{
    if (!script)
        script = Level_CurrentScript();
    return script && script->hasRecording && script->hasRecordingArena;
}

// 0x82528E60
void LevelScript_SetRecordsEffects(uint8_t value)
{
    LevelScript* const script = Level_CurrentScript();
    if (TracksHandles(script))
        script->recordsEffectsAndDecals[0] = value;
}

// 0x82518548. While isReplay is set: pushes state 3 on the script's world and clears stickState and playsAtRest.
void Replay_Pause(LevelScript* script)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->isReplay)
        return;
    World_PushState(script->world, 3);
    script->playsAtRest = 0;
    script->stickState = 0;
}

// 0x825185F0. While isReplay is set: pushes state 1 on the script's world, sets playsAtRest and clears stickState.
void Replay_Play(LevelScript* script)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->isReplay)
        return;
    World_PushState(script->world, 1);
    Replay_SetSpeed(script, 1.0f);
    script->playsAtRest = 1;
    script->stickState = 0;
}

// 0x825184E0. Until hasNextSpeed is set: keeps a value of speed's sign in speed, else latches it in nextSpeed.
void Replay_SetSpeed(LevelScript* script, float value)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || script->hasNextSpeed)
        return;
    if (script->speed * value > 0.0f)
    {
        script->speed = value;
    }
    else
    {
        script->nextSpeed = value;
        script->hasNextSpeed = 1;
    }
}

// 0x822617F0. Records a playing cue in the level script's handle table, then passes the cue on to the script.
void LevelScript_RecordCue(void* handle, const uint32_t* cue, const Vec4* position, const Vec4* direction,
                          uint32_t workspace, bool tracksHandle, void* parentCue, float volume)
{
    if (!handle && tracksHandle)
        return;
    LevelScript* const script = Level_CurrentScript();
    if (!TracksHandles(script))
        return;

    ScriptHandles* const handles = &script->handles;
    ScriptHandle* entry = nullptr;
    if (tracksHandle && handle)
    {
        entry = ScriptHandles_Find(handles, handle, kScriptHandleCue);
        if (!entry)
            entry = ScriptHandles_Add(handles, handle, kScriptHandleCue, 12);
        entry->cue = *cue;
        entry->cuePosition = position ? *position : kNoVector;
        entry->cueDirection = direction ? *direction : kNoVector;
        entry->startVolume = volume;
        entry->workspace = workspace;
        entry->sliderCount = 0;
        entry->volume = volume;
        entry->parent = parentCue;
        entry->volumeChanged = 0;
        entry->hasPosition = position || parentCue;
        entry->volumeWasSet = 0;
        entry->parentHandleId = 0xFFFFFFFF;
        entry->volumeSentTime = -1.0f;
        entry->lifeLeft = Audio_IsCueLooping(*cue) ? kLoopingCueLife : kCueLife;
        if (parentCue)
        {
            if (const ScriptHandle* parent = ScriptHandles_Find(handles, parentCue, kScriptHandleCue))
                entry->parentHandleId = parent->id;
        }
    }

    if (script->isRecording && !script->isReplay)
    {
        const int32_t parentId = entry ? static_cast<int32_t>(entry->parentHandleId) : -1;
        const int32_t id = entry ? static_cast<int32_t>(entry->id) : -1;
        LevelScript_SendCueStarted(script, cue, position, direction, workspace, id, parentId, volume, parentCue);
    }
}

// 0x8252D370. Tells recorder a tracked cue started: event 41 with both vectors, 40 with a position, else 39.
// With a parent id the position is the parent's (+0x50) while it is tracked as type 0, else zero.
void LevelScript_SendCueStarted(LevelScript* script, const uint32_t* cue, const Vec4* position, const Vec4* direction,
                              uint32_t workspace, int32_t id, int32_t parentId, float volume, void* parent)
{
    if (parentId >= 0)
    {
        LevelScriptCueEventStartedAt event;
        event.cue = *cue;
        event.position = ScriptHandles_Find(&script->handles, parent, 0) ? static_cast<const Entity*>(parent)->position
                                                                          : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        event.volume = volume;
        event.workspace = workspace;
        event.id = id;
        script->recorder->RecordEvent(script, kLevelScriptEventCueStartedAt, &event);
    }
    else if (direction)
    {
        LevelScriptCueEventStartedBetween event;
        event.position = *position;
        event.cue = *cue;
        event.direction = *direction;
        event.volume = volume;
        event.workspace = workspace;
        event.id = id;
        script->recorder->RecordEvent(script, kLevelScriptEventCueStartedBetween, &event);
    }
    else if (position)
    {
        LevelScriptCueEventStartedAt event;
        event.position = *position;
        event.cue = *cue;
        event.workspace = workspace;
        event.volume = volume;
        event.id = id;
        script->recorder->RecordEvent(script, kLevelScriptEventCueStartedAt, &event);
    }
    else
    {
        LevelScriptCueEventStarted event;
        event.volume = volume;
        event.workspace = workspace;
        event.id = id;
        event.cue = *cue;
        script->recorder->RecordEvent(script, kLevelScriptEventCueStarted, &event);
    }
}

// 0x8220CF58
void LevelScript_ReleaseHandle(void* handle)
{
    if (!handle)
        return;
    LevelScript* const script = Level_CurrentScript();
    if (!TracksHandles(script))
        return;

    ScriptHandles* const handles = &script->handles;
    ScriptHandle* const entry = ScriptHandles_Find(handles, handle, kScriptHandleCue);
    if (!entry)
        return;
    if (script->isRecording)
    {
        uint32_t id = entry->id;
        script->recorder->RecordEvent(script, kLevelScriptEventCueReleased, &id);
    }
    ScriptHandles_Remove(handles, entry);
}

// 0x8220D080. A cue keeps up to six sliders; one past those is never recorded.
void LevelScript_RecordCueSlider(void* handle, const char* slider)
{
    constexpr int32_t kMaxSliders = 6;
    constexpr float kSliderInterval = 0.5f;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    ScriptHandle* const entry = ScriptHandles_Find(&script->handles, handle, kScriptHandleCue);
    if (!entry)
        return;
    int32_t index = -1;
    for (int32_t i = 0; i < entry->sliderCount; ++i)
    {
        if (!std::strcmp(entry->sliderNames[i], slider))
        {
            index = i;
            break;
        }
    }
    if (index < 0)
    {
        if (entry->sliderCount >= kMaxSliders)
            return;
        index = entry->sliderCount;
        String_CopyTruncated(entry->sliderNames[index], sizeof(entry->sliderNames[index]), slider);
        entry->sliderSentTimes[index] = -1.0f;
        ++entry->sliderCount;
        LevelScriptSliderNamedEvent event{entry->id, {}, index};
        String_CopyTruncated(event.name, sizeof(event.name), entry->sliderNames[index]);
        script->recorder->RecordEvent(script, kLevelScriptEventSliderNamed, &event);
    }
    const float now = script->world->clock.replayTime;
    if (entry->sliderSentTimes[index] < 0.0f || now - entry->sliderSentTimes[index] >= kSliderInterval)
    {
        LevelScriptSliderValueEvent event{entry->id, index,
                                          Audio_GetSoundSliderValue(entry->key, entry->sliderNames[index])};
        script->recorder->RecordEvent(script, kLevelScriptEventSliderValue, &event);
        entry->sliderSentTimes[index] = now;
    }
}

// 0x82232F98. Drops the key's type 0 handle, telling recorder when tracked, then destroys its replay object.
void LevelScript_ReleaseEffect(void* key)
{
    LevelScript* script = Level_CurrentScript();
    if (TracksHandles(script))
    {
        ScriptHandles* const handles = &script->handles;
        if (ScriptHandle* const entry = ScriptHandles_Find(handles, key, 0))
        {
            if (script->isRecording)
            {
                uint32_t id = entry->id;
                script->recorder->RecordEvent(script, kLevelScriptEventRemoveEffect, &id);
            }
            ScriptHandles_Remove(handles, entry);
        }
    }
    script = Level_CurrentScript();
    if (!script || !script->isReplay)
        return;
    if (const ReplayObject* const object = ReplayObjects_FindByKey(script, key))
        ReplayObjects_Destroy(script, object->id);
}

// 0x822B0CC0. Sets 4-bit value index of the entity's model instance and of secondModel's.
void Entity_SetModelValue(Entity* entity, uint8_t index, uint8_t value, bool skipsCallback)
{
    if (!skipsCallback && entity->onModelValue)
        entity->onModelValue(entity, index, value, skipsCallback);
    if (auto* const instance = reinterpret_cast<ModelInstance*>(entity->model))
    {
        LevelScript_RecordModelValue(entity, index, value, skipsCallback);
        ModelObjectValues_Set(&instance->objectValues, index, value);
    }
    if (entity->secondModel)
        ModelObjectValues_Set(&entity->secondModel->objectValues, index, value);
}

// 0x82529928. Before a tracked type 0 handle's value changes: sends its transform, then event 86 to recorder.
void LevelScript_RecordModelValue(Entity* entity, uint8_t index, uint8_t value, bool skipsCallback)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0);
    if (!entry || Entity_GetModelValue(entity, index) == value)
        return;
    entry->forcesSend = 1; // all that ScriptHandleKind_SendCurrentTransform does when called with 0
    LevelScriptEventSetModelValue event{entry->id, index, value, skipsCallback};
    script->recorder->RecordEvent(script, kLevelScriptEventSetModelValue, &event);
}

namespace
{
Vec4 EntityScale(const Entity* entity)
{
    return {entity->scaleX, entity->scaleY, entity->scaleZ, entity->scaleW};
}

bool SameXyz(const Vec4& a, const Vec4& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

// The level script that tracks the entity: its world's, else the current one. The Xbox reads null+0x1D0 for a
// world without a level; the port gives null.
LevelScript* EntityScript(Entity* entity)
{
    GameWorld* const world = reinterpret_cast<WorldEntityObject*>(entity)->world;
    if (!world)
        return Level_CurrentScript();
    return world->level ? &world->level->script : nullptr;
}
} // namespace

// 0x82529A80. Tells recorder about the entity's tracked type 0 handle, sending its transform before and after: event 88
// while the first player's slot holds it and hiddenCount is clear, else 87.
void LevelScript_RecordVisibility(Entity* entity)
{
    auto* const object = reinterpret_cast<WorldEntityObject*>(entity);
    if (!object->world || !object->world->level)
        return;
    LevelScript* const script = &object->world->level->script;
    if (!script->isRecording || script->isReplay || !g_session.hasFirstPlayer)
        return;
    const uint32_t slot = Player_SlotFromController(g_session.players[0]);
    ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0);
    if (!entry)
        return;
    ScriptHandleKind_SendCurrentTransform(entry->kindId, script, entry, true);
    uint32_t event[2] = {entry->id, 0}; // the Xbox leaves the second word unset for event 88
    int32_t type = kLevelScriptEventShowObject;
    if (entity->hiddenCount || !entity->isShownInSlot[slot])
    {
        event[1] = 1;
        type = kLevelScriptEventHideObject;
    }
    script->recorder->RecordEvent(script, type, event);
    ScriptHandleKind_SendCurrentTransform(entry->kindId, script, entry, true);
}

// 0x822619F0
void LevelScript_MarkTransformUnsent(Entity* entity)
{
    LevelScript* const script = EntityScript(entity);
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
        ScriptHandleKind_SendCurrentTransform(entry->kindId, script, entry, false);
}

// 0x825297B0. Tells recorder of the entity's tracked type 0 handle with event 116.
void LevelScript_RecordChameleon(Entity* entity, int32_t on, int32_t fades)
{
    LevelScript* const script = EntityScript(entity);
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
    {
        LevelScriptEventSetChameleon event{entry->id, on != 0, fades != 0};
        script->recorder->RecordEvent(script, kLevelScriptEventSetChameleon, &event);
    }
}

// 0x825E9FC8. Sets the vehicle block's chameleon state, telling the level script when it changes; off, the
// entity's pulseStartTime to pulseStrength are reset.
void Vehicle_SetChameleon(Entity* vehicle, int32_t on, uint32_t fades)
{
    if (on != vehicle->isChameleonOn)
        LevelScript_RecordChameleon(vehicle, on, static_cast<int32_t>(fades));
    vehicle->isChameleonOn = on;
    vehicle->isChameleonEnding = on == 0;
    if (fades)
    {
        vehicle->chameleonTime = 3.5f;
        return;
    }
    vehicle->chameleonTime = 0.0f;
    vehicle->pulseStartTime = reinterpret_cast<WorldEntityObject*>(vehicle)->world->clock.time;
    vehicle->pulseTimeLeft = 3.0f;
    vehicle->pulseStrength = 8.0f;
}

// 0x82529868. Records the entity's new isFadedFirst state with event 118.
void LevelScript_RecordFaded(Entity* entity, int32_t value)
{
    constexpr int32_t kEvent = 118;
    LevelScript* const script = EntityScript(entity);
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
    {
        const LevelScriptHandleFlagEvent event{entry->id, value != 0, {}};
        script->recorder->RecordEvent(script, kEvent, &event);
    }
}

// 0x8229D778. Sets the entity's isFadedFirst and isFadedSecond, recording a change.
void Entity_SetFaded(Entity* entity, int32_t value)
{
    if (value != entity->isFadedFirst)
        LevelScript_RecordFaded(entity, value);
    entity->isFadedFirst = value;
    entity->isFadedSecond = value;
}

// 0x82529638. Records the wantsShown of a world object in bucket 24 (a hologram) with event 114, while the current
// script keeps handles and records.
void LevelScript_RecordHologramShown(HologramEffect* hologram)
{
    constexpr int32_t kEvent = 114;
    constexpr int32_t kKind = 24;
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay)
        return;
    const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, hologram, 0);
    if (!entry || !script->isRecording)
        return;
    const auto* const object = static_cast<const WorldObject*>(entry->key);
    if (object->bucket != kKind)
        return;
    const auto* const target = static_cast<const HologramEffect*>(object);
    const LevelScriptHandleFlagEvent event{entry->id, target->wantsShown != 0, {}};
    script->recorder->RecordEvent(script, kEvent, &event);
}

// 0x82517158. The script's replayWasOnline while it ignores handles, else false; null means the current script.
bool LevelScript_IsOnlineReplay(const LevelScript* script)
{
    if (!script)
        script = Level_CurrentScript();
    return script && script->isReplay && script->replayWasOnline;
}

// 0x825299F8. Lets the entity's level script send its colour with event 19.
void LevelScript_RecordColour(Entity* entity)
{
    LevelScript* const script = EntityScript(entity);
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
        LevelScript_SendColour(script, entry, false);
}

// 0x822B0DA0. Tints the entity by the colour at the weight; a weight of 0 clears it to white.
void avatar_SetTintColor(Entity* entity, const Vec4* color, float weight, int32_t clearsItself)
{
    if (weight == 0.0f)
    {
        entity->colour = {1.0f, 1.0f, 1.0f, 1.0f};
        entity->colourWeight = 0.0f;
    }
    else
    {
        entity->colour = *color;
        entity->colourWeight = weight;
    }
    entity->tintFrames = clearsItself ? 2 : 0;
    LevelScript_RecordColour(entity);
}

// 0x8229D7C8. Tints and glows the entity's model with the colour scaled by scale, or clears both when off; sends
// event 20 at most every three seconds of world time.
void Entity_SetTintAndGlow(Entity* entity, int32_t on, uint32_t color, float strength, float seconds, float scale,
                          int32_t once, int32_t pulse)
{
    constexpr int32_t kEvent = 20;
    constexpr float kMinInterval = 3.0f; // flt_8210219C
    LevelScript* const script = EntityScript(entity);
    if (script && script->isRecording && !script->isReplay)
    {
        if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
        {
            const float now = script->world->clock.replayTime;
            if (now - entry->entity.glowSentTime >= kMinInterval)
            {
                const struct
                {
                    uint32_t id;
                    int32_t on;
                    uint32_t color;
                    float strength;
                    int32_t once;
                    int32_t pulse;
                    float seconds;
                    float scale;
                } event{entry->id, on, color, strength, once, pulse, seconds, scale};
                script->recorder->RecordEvent(script, kEvent, &event);
                entry->entity.glowSentTime = now;
            }
        }
    }
    auto* const instance = reinterpret_cast<ModelInstance*>(entity->model);
    if (!instance)
        return;
    if (on)
    {
        Vec4 tint;
        Color_UnpackArgb(color, &tint.x);
        tint.x *= scale;
        tint.y *= scale;
        tint.z *= scale;
        avatar_SetTintColor(entity, &tint, 1.0f, once);
        ModelInstance_SetGlow(instance, strength, seconds, once, pulse);
        return;
    }
    static const Vec4 kWhite = {1.0f, 1.0f, 1.0f, 1.0f}; // qword_821060A0
    avatar_SetTintColor(entity, &kWhite, 0.0f, 0);
    if (instance->pulseStrength == 0.0f)
        instance->pulsePosition = 0.0f;
    instance->pulseStrength = 0.0f;
    instance->pulsePeriod = 0.0f;
    instance->isPulsing = 0;
    instance->tintPulses = 0;
    instance->pulseUpdatesLeft = 1;
}

// 0x821B1588. Sends event 18 with the handle's entity's scale when forced, or when it changed and two seconds of
// world time passed since the last; a change still waiting sets the handle's flag.
void LevelScript_SendScale(LevelScript* script, ScriptHandle* entry, bool force)
{
    const Vec4 scale = EntityScale(static_cast<const Entity*>(entry->key));
    const float now = script->world->clock.replayTime;
    if (!force)
    {
        if (!(now - entry->entityRecord.scaleSentTime >= 2.0f))
        {
            entry->entity.scaleIsWaiting = 1;
            return;
        }
        if (SameXyz(scale, entry->entity.sentScale))
        {
            entry->entity.scaleIsWaiting = 0;
            return;
        }
    }
    LevelScriptEventSetScale event{{scale.x, scale.y, scale.z}, entry->id};
    script->recorder->RecordEvent(script, kLevelScriptEventSetScale, &event);
    entry->entityRecord.scaleSentTime = now;
    entry->entity.sentScale = scale;
    entry->entity.scaleIsWaiting = 0;
}

// 0x82530308. As LevelScript_SendScale, for the entity's colour with event 19.
void LevelScript_SendColour(LevelScript* script, ScriptHandle* entry, bool force)
{
    const Vec4 colour = Entity_GetColour(static_cast<const Entity*>(entry->key));
    const float now = script->world->clock.replayTime;
    if (!force)
    {
        const Vec4& last = entry->entity.sentColour;
        const bool same = colour.x == last.x && colour.y == last.y && colour.z == last.z && colour.w == last.w;
        const float elapsed = now - entry->entity.colourSentTime;
        if (elapsed < 2.0f || same)
        {
            entry->entity.colourIsWaiting = !(elapsed >= 2.0f);
            return;
        }
    }
    LevelScriptEventSetColour event{colour, entry->id};
    script->recorder->RecordEvent(script, kLevelScriptEventSetColour, &event);
    entry->entity.colourSentTime = now;
    entry->entity.sentColour = colour;
    entry->entity.colourIsWaiting = 0;
}

// 0x821B8AD0. Sets the entity's scale, rebuilding its transform unless keepTransform is set, then lets its level
// script hear of it.
void Entity_SetScaleVector(Entity* entity, const Vec4* scale, int32_t keepTransform)
{
    if (!SameXyz(*scale, EntityScale(entity)))
    {
        entity->scaleX = scale->x;
        entity->scaleY = scale->y;
        entity->scaleZ = scale->z;
        entity->scaleW = scale->w;
        entity->hasTransform = 0;
        if (!keepTransform)
            Entity_UpdateTransform(entity);
    }
    LevelScript* const script = EntityScript(entity);
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
        LevelScript_SendScale(script, entry, false);
}

// 0x8252FDE0. Sends a tracked type 0 handle's transform. Kinds 0, 4, 13 and 21 have no slot for it; the port sends it.
void LevelScript_RecordTransform(Entity* entity, bool sendsNow)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
        ScriptHandleKind_SendCurrentTransform(entry->kindId, script, entry, sendsNow);
}

// 0x825295C0. The above for the entity, then for its first child.
void LevelScript_RecordTransformWithChild(Entity* entity)
{
    const bool hasChild = entity->node.firstChild != nullptr;
    LevelScript_RecordTransform(entity, true);
    if (hasChild)
    {
        EntityNode* const child = entity->node.firstChild;
        LevelScript_RecordTransform(child ? Entity_FromNode(child) : nullptr, true);
    }
}

// 0x822B0D58. The 4-bit value index of the entity's model instance, 0 without one.
uint8_t Entity_GetModelValue(const Entity* entity, uint8_t index)
{
    const auto* const instance = reinterpret_cast<const ModelInstance*>(entity->model);
    if (!instance)
        return 0;
    return (instance->objectValues.firstSlotValues[index >> 1] >> ((index & 1) * 4)) & 0xF;
}

// 0x822BA9E0. Plays the cue on the entity's sound slot (0 to 8) at the position, keeping the node it follows in the
// slot; detached it plays without the entity. False while the entity is on the 0x8DC list, or without a cue or slot.
bool avatar_PlaySlotSound(Entity* entity, int32_t slot, const uint32_t* cue, const Vec4* position,
                          const ModelNode* node, int32_t detached)
{
    auto* const object = reinterpret_cast<WorldEntityObject*>(entity);
    if (entity->removalLink.prev)
        return false;
    GameWorld* const world = object->world;
    if (!cue || !*cue || slot < 0 || slot >= 9)
        return false;
    EntitySound& sound = object->soundSlots[slot];
    AudioEmitter_PlayCue(&world->audioWorkspace, &sound.handle, cue, detached ? nullptr : entity, slot, position, nullptr,
                         object->soundVolume);
    sound.node = node;
    return true;
}

// 0x822E8258. Sets 4-bit value index in both copies and marks them changed.
void ModelObjectValues_Set(ModelObjectValues* values, uint8_t index, uint8_t value)
{
    const int shift = (index & 1) * 4;
    uint8_t* const bytes[2] = {&values->firstSlotValues[index >> 1], &values->secondSlotValues[index >> 1]};
    for (uint8_t* const byte : bytes)
        *byte = static_cast<uint8_t>((*byte & ~(0xF << shift)) | (value << shift));
    values->firstSlotChanged = 1;
    values->secondSlotChanged = 1;
}

// 0x82519A50. The replay object the key maps to in the type 0 map, or null.
ReplayObject* ReplayObjects_FindByKey(LevelScript* script, void* key)
{
    const auto& map = script->objectsByKey[0];
    const auto found = map.find(key);
    return found == map.end() ? nullptr : found->second;
}

// 0x82519AE8. Makes a replay object of the kind under the id, also keyed in the type's map when key is set. The
// Xbox allocates the kind's own size, 0x14 to 0x270 bytes, which ReplayObject covers.
ReplayObject* ReplayObjects_Create(LevelScript* script, int32_t kind, uint32_t id, void* key, int32_t type)
{
    // 0x8252C5A8, some kinds' handle or object size, returns 112; the native sizes stand in for it.
    auto* const object = static_cast<ReplayObject*>(Mem_Alloc(sizeof(ReplayObject)));
    object->key = key;
    object->id = id;
    object->kind = kind;
    object->keyType = type;
    object->kindId = kScriptHandleKinds[kind].kindId;
    script->objectsById.emplace(id, object);
    script->objectsByKind[kind].insert(object);
    if (key)
        script->objectsByKey[type].emplace(key, object);
    return object;
}

// 0x8251B698. Gives the object room for dword_82E28D64's 7 keys and puts it at the identity rotation. The Xbox
// stores the unset v77 for the position; zero is taken here.
void ReplayObjects_InitKeyBuffer(ReplayObject* object)
{
    constexpr int32_t kKeys = 7; // dword_82E28D64, set by the static initialiser 0x82CF15D8
    object->keyCount = 0;
    object->keyCapacity = kKeys;
    object->keys = static_cast<ReplayKey*>(Mem_Alloc(sizeof(ReplayKey) * kKeys));
    object->lastRotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    object->lastPosition = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
}

// 0x82526340. Only a key later in both time and order is added.
void ReplayObject_AddLaterKey(ReplayObject* object, float time, const Vec4* position,
                                       const Vec4* rotation, uint32_t order)
{
    ReplayKey* const keys = object->keys;
    int32_t count = object->keyCount;
    if (count > 0 && !(time >= keys[count - 1].time && order > keys[count - 1].order))
        return;
    if (count >= object->keyCapacity)
    {
        for (int32_t i = 0; i < count - 1; ++i)
        {
            keys[i].position = keys[i + 1].position;
            keys[i].rotation = keys[i + 1].rotation;
            keys[i].time = keys[i + 1].time;
            keys[i].order = keys[i + 1].order;
        }
        --count;
    }
    keys[count].time = time;
    keys[count].rotation = *rotation;
    keys[count].position = *position;
    keys[count].order = order;
    object->keyCount = count + 1;
}

// 0x82526468. Only a key earlier in both time and order is added.
void ReplayObject_AddEarlierKey(ReplayObject* object, float time, const Vec4* position,
                                       const Vec4* rotation, uint32_t order)
{
    ReplayKey* const keys = object->keys;
    int32_t count = object->keyCount;
    if (count > 0 && !(time <= keys[0].time && order < keys[0].order))
        return;
    const int32_t last = count < object->keyCapacity - 1 ? count : object->keyCapacity - 1;
    for (int32_t i = last; i > 0; --i)
    {
        keys[i].position = keys[i - 1].position;
        keys[i].rotation = keys[i - 1].rotation;
        keys[i].time = keys[i - 1].time;
        keys[i].order = keys[i - 1].order;
    }
    keys[0].time = time;
    keys[0].rotation = *rotation;
    keys[0].position = *position;
    keys[0].order = order;
    object->keyCount = count + 1 < object->keyCapacity ? count + 1 : object->keyCapacity;
}

// 0x825199B8. The replay object with the id, or null.
ReplayObject* ReplayObjects_FindById(LevelScript* script, uint32_t id)
{
    const auto found = script->objectsById.find(id);
    return found == script->objectsById.end() ? nullptr : found->second;
}

// 0x82519BF0. Takes the object with the id out of the maps; then its kind frees it.
// The erases by key stand in for 0x82276D48 and StdHashMap_EraseKey.
void ReplayObjects_Destroy(LevelScript* script, uint32_t id)
{
    const auto found = script->objectsById.find(id);
    if (found == script->objectsById.end())
        return;
    ReplayObject* const object = found->second;
    const uint32_t* const kind = object->kindId;
    if (object->key)
        script->objectsByKey[object->keyType].erase(object->key);
    script->objectsById.erase(id);
    script->objectsByKind[object->kind].erase(object);
    ScriptHandleKind_Free(kind, object);
}

// 0x8251B850
void ReplayObject_FreeWithKeys(const void*, ReplayObject* object)
{
    if (!object)
        return;
    Mem_Free(object->keys);
    Mem_Free(object);
}

// The vtables at words 0, 4, 13 and 21 of kScriptHandleKindIds free only the object (0x8251B4D8).
void ScriptHandleKind_Free(const uint32_t* kind, ReplayObject* object)
{
    const ptrdiff_t word = kind - kScriptHandleKindIds;
    if (word == 0 || word == 4 || word == 13 || word == 21)
        Mem_Free(object);
    else
        ReplayObject_FreeWithKeys(kind, object);
}

// 0x8252BD08. The pool's first entry in use, or null.
ScriptHandle* ScriptHandles_IterFirstOfType(ScriptHandles* handles, ScriptHandleCursor* cursor, int32_t pool)
{
    cursor->pool = pool;
    FixedPool* const entries = &handles->pools[pool];
    cursor->entryCursor = {&entries->arena.first, entries->arena.first.start};
    ScriptHandle* entry = nullptr;
    if (entries->arena.first.start && entries->arena.first.start < entries->arena.first.cur)
    {
        cursor->entryCursor.element = entries->arena.first.start - entries->elementSize;
        entry = reinterpret_cast<ScriptHandle*>(FixedPool_NextUsedBlock(entries, &cursor->entryCursor));
    }
    while (entry && !entry->inUse)
        entry = reinterpret_cast<ScriptHandle*>(FixedPool_NextUsedBlock(entries, &cursor->entryCursor));
    return entry;
}

// 0x8252BDB0. The pool's next entry in use, or null.
ScriptHandle* ScriptHandles_IterNextOfType(ScriptHandles* handles, ScriptHandleCursor* cursor)
{
    FixedPool* const entries = &handles->pools[cursor->pool];
    ScriptHandle* entry;
    do
        entry = reinterpret_cast<ScriptHandle*>(FixedPool_NextUsedBlock(entries, &cursor->entryCursor));
    while (entry && !entry->inUse);
    return entry;
}

// 0x8252BE00. The first entry of the first type map that has one, or null.
ScriptHandle* ScriptHandles_MapIterFirst(ScriptHandles* handles, ScriptHandleMapCursor* cursor)
{
    for (cursor->type = 0; cursor->type < kScriptHandleTypes; ++cursor->type)
    {
        cursor->iterator = handles->handlesByKey[cursor->type].begin();
        if (cursor->iterator != handles->handlesByKey[cursor->type].end())
            return cursor->iterator->second;
    }
    return nullptr;
}

// 0x8252BEB0. The next entry, going on through the later type maps, or null.
ScriptHandle* ScriptHandles_MapIterNext(ScriptHandles* handles, ScriptHandleMapCursor* cursor)
{
    if (++cursor->iterator != handles->handlesByKey[cursor->type].end())
        return cursor->iterator->second;
    while (++cursor->type < kScriptHandleTypes)
    {
        cursor->iterator = handles->handlesByKey[cursor->type].begin();
        if (cursor->iterator != handles->handlesByKey[cursor->type].end())
            return cursor->iterator->second;
    }
    return nullptr;
}

// 0x8252C000. The entry the key maps to in the type's map, or null.
ScriptHandle* ScriptHandles_Find(ScriptHandles* handles, void* key, int32_t type)
{
    const auto& map = handles->handlesByKey[type];
    const auto found = map.find(key);
    return found == map.end() ? nullptr : found->second;
}

// 0x8252B978. The maps are built with the table; on the Xbox each pool's entries are its kind's handle size rounded
// up to 16, and every kind fits in a native ScriptHandle.
void ScriptHandles_Construct(ScriptHandles* handles)
{
    // 0x8252CD18, word 3 and 14's handle size, returns 0x290 bytes, which ScriptHandle covers.
    constexpr int32_t kEntrySize = (sizeof(ScriptHandle) + 15) & ~15;
    constexpr int32_t kPoolCount = 64;
    for (FixedPool& pool : handles->pools)
        FixedPool_Init(&pool, kEntrySize, kPoolCount);
    handles->nextId = 0;
}

// 0x8252BAC0. The Xbox frees each map's buckets and nodes by hand.
void ScriptHandles_Destroy(ScriptHandles* handles)
{
    for (auto& map : handles->handlesByKey)
        map.clear();
    for (FixedPool& pool : handles->pools)
        ChunkedArena_Free(&pool.arena);
}

// 0x8252BB68. Takes an entry from the kind's pool, gives it the next id and maps the key to it.
ScriptHandle* ScriptHandles_Add(ScriptHandles* handles, void* key, int32_t type, int32_t pool)
{
    auto* entry = static_cast<ScriptHandle*>(FixedPool_Alloc(&handles->pools[pool]));
    entry->pool = static_cast<uint32_t>(pool);
    entry->inUse = 1;
    entry->id = handles->nextId;
    entry->key = key;
    entry->type = type;
    entry->kindId = kScriptHandleKinds[pool].kindId;
    handles->handlesByKey[type].emplace(key, entry);
    ++handles->nextId;
    return entry;
}

// 0x8252BC10. Drops the entry's key from its map and gives the entry back to its pool.
void ScriptHandles_Remove(ScriptHandles* handles, ScriptHandle* entry)
{
    handles->handlesByKey[entry->type].erase(entry->key);
    FixedPool* const pool = &handles->pools[entry->pool];
    entry->inUse = 0;
    FixedPool_Free(pool, entry);
}

// 0x8252E940. Drops the block's tracked type 0 handle, telling recorder with event 33, then every pool 8 handle that
// poses one of its bones.
void LevelScript_ReleaseBlock(VehicleBlock* block)
{
    LevelScript* const script = Level_CurrentScript();
    if (!TracksHandles(script))
        return;
    ScriptHandles* const handles = &script->handles;
    if (ScriptHandle* const entry = ScriptHandles_Find(handles, block, 0))
    {
        if (script->isRecording)
        {
            uint32_t id = entry->id;
            script->recorder->RecordEvent(script, kLevelScriptEventDestroyBlock, &id);
        }
        ScriptHandles_Remove(handles, entry);
    }
    constexpr uint32_t kBonePool = 8;
    FixedPool found;
    FixedPool_Init(&found, 8, 100);
    ScriptHandleMapCursor at{};
    for (ScriptHandle* entry = ScriptHandles_MapIterFirst(handles, &at); entry;
         entry = ScriptHandles_MapIterNext(handles, &at))
    {
        if (entry->pool != kBonePool || entry->blockBone.block != block)
            continue;
        if (auto* const slot = static_cast<ScriptHandle**>(FixedPool_Alloc(&found)))
            *slot = entry;
    }
    ArenaCursor cursor = {&found.arena.first, nullptr};
    ScriptHandle* const* slot = nullptr;
    if (found.arena.first.start && found.arena.first.start < found.arena.first.cur)
    {
        cursor.element = found.arena.first.start - found.elementSize;
        slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&found, &cursor));
    }
    for (; slot; slot = reinterpret_cast<ScriptHandle* const*>(FixedPool_NextUsedBlock(&found, &cursor)))
        ScriptHandles_Remove(handles, *slot);
    ChunkedArena_Free(&found.arena);
}

ScriptEventNode* ScriptEvents_Find(const ScriptEventList* list, int32_t type)
{
    for (ScriptEventLink* link = list->next; link; link = link->next)
    {
        auto* const node = reinterpret_cast<ScriptEventNode*>(link);
        if (node->event.type == type)
            return node;
    }
    return nullptr;
}

ScriptEventNode* ScriptEvents_FindNext(const ScriptEventNode* node)
{
    return ScriptEvents_Find(&node->link, node->event.type);
}

void ScriptEvents_Remove(ScriptEventNode* node)
{
    if (node->link.prev)
        node->link.prev->next = node->link.next;
    if (node->link.next)
        node->link.next->prev = node->link.prev;
    node->link.prev = nullptr;
    node->link.next = nullptr;
    Mem_Free(node);
}

namespace
{
constexpr int32_t kScriptEventSceneBegin = 121;
constexpr int32_t kScriptEventInterceptableDialog = 265;
} // namespace

// 0x824F1DB0
int32_t Script_FilterEvent(void* list, const int32_t* event)
{
    const auto* const events = static_cast<const ScriptEventList*>(list);
    ScriptEventNode* node = nullptr;
    switch (event[0])
    {
    case kScriptEventSceneBegin:
        return 1;
    case kScriptEventPlayerTalkedToNpc:
        for (node = ScriptEvents_Find(events, kScriptEventPlayerTalkedToNpc); node; node = ScriptEvents_FindNext(node))
        {
            if (node->event.secondWord == static_cast<uint32_t>(event[2]))
                break;
        }
        break;
    case kScriptEventInterceptableDialog:
        for (node = ScriptEvents_Find(events, kScriptEventInterceptableDialog); node; node = ScriptEvents_FindNext(node))
        {
            if (Movie_SameAsset(&node->event.assetOrId, &event[1]))
                break;
        }
        break;
    default:
        return 0;
    }
    if (node)
        ScriptEvents_Remove(node);
    return 1;
}

// 0x824F3128. Drops the node's pair and takes one off its entry's count.
void LevelFillers_ForgetObject(void* world, void* node)
{
    InlineArray* const pairs = &static_cast<GameWorld*>(world)->level->fillers.placedFillers;
    for (auto* pair = InlineArray_Begin<PlacedFiller>(*pairs);
         pair < InlineArray_End<PlacedFiller>(*pairs); ++pair)
    {
        if (pair->object == node)
        {
            if (pair->region)
                --pair->region->placedCount;
            InlineArray_RemoveUnordered(pairs, pair);
            return;
        }
    }
}

// 0x824F3180. Calls each object's kind hook with the arguments swapped.
void LevelGame_DrawObjectives(void* world, uint32_t unk, uint32_t unk2)
{
    WorldLevel* const level = static_cast<GameWorld*>(world)->level;
    for (uint32_t i = 0; i < level->objectiveGroupCount; ++i)
    {
        ObjectiveGroup* const entry = &level->objectiveGroups[i];
        for (uint32_t j = 0; j < entry->objectiveCount; ++j)
        {
            MatchObjective* const object = entry->objectives[j];
            kObjectiveKinds[object->kind].draw(object, unk2, unk);
        }
    }
}
