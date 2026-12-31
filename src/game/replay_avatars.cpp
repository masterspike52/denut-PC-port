#include "game/replay_avatars.h"

#include <vector>

#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/replay_playback.h"

namespace
{
constexpr int32_t kObjectHandle = 0; // the handle types
constexpr int32_t kBoneHandle = 1;
constexpr int32_t kPartHandle = 4;
constexpr int32_t kCuePool = 12;
constexpr int32_t kEventRemoved = 22;

void RemoveHandle(LevelScript* script, const void* key, int32_t type)
{
    if (ScriptHandle* const handle = ScriptHandles_Find(&script->handles, const_cast<void*>(key), type))
        ScriptHandles_Remove(&script->handles, handle);
}

// Notes the ids of the kind's objects that match, to destroy once the walks are over.
template <typename Match>
void CollectObjects(LevelScript* script, int32_t kind, std::vector<uint32_t>* ids, Match match)
{
    ReplayObjectKindCursor cursor;
    for (const ReplayObject* object = ReplayObjects_FirstOfType(script, &cursor, kind); object;
         object = ReplayObjects_NextOfType(script, &cursor))
    {
        if (match(*object))
            ids->push_back(object->id);
    }
}
} // namespace

// 0x8252F718
void Replay_UnregisterModelEffects(LevelScript* script, const ModelInstance* model)
{
    if (!model)
        return;
    if (model->effects.effects)
    {
        for (int32_t i = 0; i < static_cast<int32_t>(model->effects.effectCount); ++i)
            RemoveHandle(script, model->effects.effects[i], kObjectHandle);
    }
    for (int32_t i = 0; i < model->attachmentCount; ++i)
        Replay_UnregisterModelEffects(script, model->attachments[i].instance);
}

// 0x82528F70
void Replay_UnregisterAvatar(LevelScript* script, Entity* avatar)
{
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->keepsHandles || script->isReplay)
        return;

    ScriptHandle* const handle = ScriptHandles_Find(&script->handles, avatar, kObjectHandle);
    if (handle)
    {
        std::vector<ScriptHandle*> cues;
        ScriptHandleCursor cursor;
        for (ScriptHandle* cue = ScriptHandles_IterFirstOfType(&script->handles, &cursor, kCuePool); cue;
             cue = ScriptHandles_IterNextOfType(&script->handles, &cursor))
        {
            if (static_cast<int32_t>(cue->parentHandleId) >= 0 && cue->parentHandleId == handle->id)
                cues.push_back(cue);
        }
        for (ScriptHandle* const cue : cues)
            ScriptHandles_Remove(&script->handles, cue);
    }

    for (const MovingPart* part = avatar->movingParts; part < avatar->movingPartsEnd; ++part)
    {
        RemoveHandle(script, part, kObjectHandle);
        RemoveHandle(script, part, kPartHandle);
    }
    if (const EntityRagdoll* const ragdoll = avatar->ragdoll)
    {
        for (uint32_t i = 0; i < ragdoll->ragdoll->entryCount; ++i)
            RemoveHandle(script, &ragdoll->bodies[i], kObjectHandle);
    }
    Replay_UnregisterModelEffects(script, reinterpret_cast<const ModelInstance*>(avatar->model));
    if (handle && avatar->model)
    {
        // A bone's key is a number: its avatar's id, then the bone.
        const int32_t bones = ModelInstance_GetBoneCount(avatar->model);
        for (int32_t bone = 0; bone < bones; ++bone)
        {
            const uint32_t key = (handle->id << 8) + static_cast<uint32_t>(bone);
            RemoveHandle(script, reinterpret_cast<const void*>(static_cast<uintptr_t>(key)), kBoneHandle);
        }
    }

    if (!handle)
        return;
    if (script->isRecording)
    {
        const uint32_t id = handle->id;
        script->recorder->RecordEvent(script, kEventRemoved, &id);
    }
    ScriptHandles_Remove(&script->handles, handle);
}

// 0x825186A8
void ReplayObjects_RemoveForAvatar(LevelScript* script, Entity* avatar)
{
    constexpr int32_t kPartKind = 7;
    constexpr int32_t kRagdollKind = 23;
    constexpr int32_t kAttachmentKind = 16;
    constexpr int32_t kGoesWithKind = 15;
    if (!script)
        script = Level_CurrentScript();
    if (!script || !script->isReplay)
        return;

    std::vector<uint32_t> ids;
    const ReplayObject* const own = ReplayObjects_FindByKey(script, avatar);
    CollectObjects(script, kPartKind, &ids, [&](const ReplayObject& object) { return object.movingPart.entity == avatar; });
    CollectObjects(script, kRagdollKind, &ids,
                   [&](const ReplayObject& object) { return object.ragdollBody.entity == avatar; });
    CollectObjects(script, kAttachmentKind, &ids,
                   [&](const ReplayObject& object) { return object.movingPartBone.entity == avatar; });
    if (own)
    {
        CollectObjects(script, kGoesWithKind, &ids,
                       [&](const ReplayObject& object) { return object.objectPart.ownerId == own->id; });
    }
    for (const uint32_t id : ids)
        ReplayObjects_Destroy(script, id);
    if (const ReplayObject* const left = ReplayObjects_FindByKey(script, avatar))
        ReplayObjects_Destroy(script, left->id);
}
