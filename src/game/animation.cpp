#include "game/animation.h"

#include <cmath>
#include <cstddef>
#include <cstring>

#include "core/io/file_requests.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/model_instance.h"
#include "game/replay_recorder.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kLevelScriptEventPlayAnim = 4;

// Records the entity's layer event with the current level script while it records the entity.
template <typename Event>
void RecordLayerEvent(Entity* entity, int32_t type, Event event)
{
    LevelScript* const script = Level_CurrentScript();
    if (!script || !script->isRecording || script->isReplay)
        return;
    if (const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
    {
        event.id = entry->id;
        script->recorder->vf4(script, type, &event);
    }
}

struct LayerEvent
{
    uint32_t id;
    int32_t layer; // 0x04
};
struct LayerIntEvent
{
    uint32_t id;
    int32_t layer; // 0x04
    int32_t value; // 0x08
};
struct LayerFloatEvent
{
    uint32_t id;
    int32_t layer; // 0x04
    float value;   // 0x08
};
struct LayerFloatIntEvent
{
    uint32_t id;
    int32_t layer; // 0x04
    float value;   // 0x08
    int32_t unk;   // 0x0C
};

AnimSlot* Layer(const Entity* entity, int32_t layer)
{
    return entity->animSlots->slots[layer];
}
} // namespace

// 0x8229B078
void Avatar_ClearAnimLayer(Entity* entity, int32_t layer)
{
    RecordLayerEvent(entity, 5, LayerEvent{0, layer});
    if (entity->animSlots)
        EntityAnimSlots_ClearLayer(entity->animSlots, layer);
}

// 0x8229B380
void Avatar_SetAnimLayerSpeed(Entity* entity, int32_t layer, float speed)
{
    RecordLayerEvent(entity, 6, LayerFloatEvent{0, layer, speed});
    if (entity->animSlots)
    {
        if (Animation* const node = Layer(entity, layer)->eventAnimation)
            AnimClipNode_SetSpeed(node, speed);
    }
}

// 0x8229B1C8
void Common_util_8229B1C8(Entity* entity, int32_t layer, int32_t value)
{
    RecordLayerEvent(entity, 7, LayerIntEvent{0, layer, value});
    if (entity->animSlots)
    {
        if (Animation* const node = Layer(entity, layer)->eventAnimation)
            NetMessage_vf18_thisadj(&node->clip, value);
    }
}

// 0x8229B288. Keeps the layer's speed, run forwards, or backwards when backwards is 1.
void Avatar_SetAnimLayerDirection(Entity* entity, int32_t layer, int32_t backwards)
{
    RecordLayerEvent(entity, 8, LayerIntEvent{0, layer, backwards});
    if (!entity->animSlots)
        return;
    const AnimSlot* const slot = Layer(entity, layer);
    float speed = slot->animation ? GetF32_8_wrapper(&slot->animation->clip) : 1.0f;
    speed = std::fabs(speed);
    if (backwards == 1)
        speed = -speed;
    if (slot->eventAnimation)
        AnimClipNode_SetSpeed(slot->eventAnimation, speed);
}

// 0x8223AB78. A speed that isn't above 0 plays the layer at 1.
void Actor_SetAnimSlotSpeed(Entity* entity, int32_t layer, float speed)
{
    RecordLayerEvent(entity, 10, LayerFloatEvent{0, layer, speed});
    if (!entity->animSlots)
        return;
    Animation* const node = Layer(entity, layer)->eventAnimation;
    if (!node)
        return;
    if (speed > 0.0f)
        AnimClipNode_SetSignedSpeed(node, speed);
    else
        AnimClipNode_SetSpeed(node, 1.0f);
}

// 0x8229B440. The Xbox doesn't check that the entity has layers.
void entityStateKnockDown_util_8229B440(Entity* entity, int32_t layer, float value, int32_t unk)
{
    RecordLayerEvent(entity, 11, LayerFloatIntEvent{0, layer, value, unk});
    Layer(entity, layer)->playFade = value;
}

// 0x8229B4F0
void Avatar_FadeOutAnimLayer(Entity* entity, int32_t layer, float fade, int32_t clearsSlot)
{
    RecordLayerEvent(entity, 12, LayerFloatIntEvent{0, layer, fade, clearsSlot});
    if (entity->animSlots)
        EntityAnimSlots_FadeOutLayer(entity->animSlots, layer, fade, clearsSlot);
}

// 0x8229B5A8
void Common_util_8229B5A8(Entity* entity, int32_t layer)
{
    RecordLayerEvent(entity, 13, LayerEvent{0, layer});
    if (entity->animSlots)
        Layer(entity, layer)->isHeldStill = 1;
}

// 0x8229B650
void Common_util_8229B650(Entity* entity, int32_t layer)
{
    RecordLayerEvent(entity, 14, LayerEvent{0, layer});
    if (entity->animSlots)
        Layer(entity, layer)->isHeldStill = 0;
}

// 0x8224D330
float entityStateDizzy_util(const AnimClip* clip)
{
    return clip->asset->length;
}

// 0x822759D0
float GetF32_8(const AnimPlayhead* playhead)
{
    return playhead->speed;
}

// 0x8220FCF0
float AnimPlayhead_GetTime(const AnimPlayhead* playhead)
{
    return playhead->time;
}

// 0x822084C0
float GetF32_8_wrapper(const AnimClip* clip)
{
    return GetF32_8(&clip->playhead);
}

// 0x822086C0
float AnimPlayhead_GetTime_thisadj(const AnimClip* clip)
{
    return AnimPlayhead_GetTime(&clip->playhead);
}

// 0x8223DB08. The Xbox branches to its body at 0x82B6D850.
bool Animation_shared(const AnimClip* clip)
{
    return clip->playhead.timePerSecond < 0.0f;
}

// 0x822302C0. The Xbox branches to a getter folded with XuiAssetProtocol_GetTotalSize.
int32_t XuiAssetProtocol_GetTotalSize_thunk(const AnimClip* clip)
{
    return clip->playhead.wrapMode;
}

namespace
{
// The body the Xbox shares at 0x82B6D890: moves the playhead to time, then handles the ends it crossed.
void MovePlayhead(AnimPlayhead* playhead, float time)
{
    const int32_t mode = playhead->wrapMode;
    playhead->previousTime = playhead->time;
    playhead->time = time;
    playhead->laps = 0;
    if (mode == 0)
    {
        if (time < 1.0f)
        {
            if (time >= 0.0f)
                return;
            playhead->laps = static_cast<int16_t>(static_cast<int32_t>(time) - 1);
        }
        else
        {
            playhead->laps = static_cast<int16_t>(static_cast<int32_t>(time));
        }
        playhead->time = time - static_cast<float>(playhead->laps);
    }
    else if (mode == 1)
    {
        if (time <= 1.0f)
        {
            if (time >= 0.0f)
                return;
            playhead->laps = static_cast<int16_t>(static_cast<int32_t>(time) - 1);
            playhead->time = 0.0f;
        }
        else
        {
            playhead->laps = static_cast<int16_t>(static_cast<int32_t>(time));
            playhead->time = 1.0f;
        }
    }
    else if (mode == 2 && (time <= 0.0f || time >= 1.0f))
    {
        int16_t ends = static_cast<int16_t>(static_cast<int32_t>(time));
        if (time <= 0.0f)
            --ends;
        playhead->laps = ends;
        playhead->time = time - static_cast<float>(ends);
        if (ends % 2)
        {
            playhead->time = 1.0f - playhead->time;
            playhead->timePerSecond = -playhead->timePerSecond;
        }
    }
}

// The time a second moves a playhead, keeping the sign it had.
float KeepSign(const AnimPlayhead* playhead, float step)
{
    return playhead->timePerSecond < 0.0f ? -std::fabs(step) : std::fabs(step);
}
} // namespace

// 0x821E69C8
void AnimPlayhead_SetLength(AnimPlayhead* playhead, float rate, float length)
{
    playhead->speed = rate;
    playhead->timePerSecond = length == 0.0f ? 0.0f : KeepSign(playhead, rate / length);
}

// 0x821DDA18
void AnimPlayhead_SetLength_thunk(AnimClip* clip, float rate)
{
    AnimPlayhead_SetLength(&clip->playhead, rate, clip->asset->length);
}

// 0x82C68758
void AnimPlayhead_SetLength_thunk_82C68758(AnimEventCursor* cursor, float rate, float length)
{
    AnimPlayhead_SetLength(&cursor->playhead, rate, length);
}

// 0x8223B790. Nothing changes at a speed of 0.
void entityStateDriveVehicle_util_helper_8223B790(AnimPlayhead* playhead, float speed, float length)
{
    if (speed == 0.0f)
        return;
    const float step = 1.0f / speed;
    playhead->speed = step * length;
    playhead->timePerSecond = KeepSign(playhead, step);
}

// 0x8223C6E0
void entityStateDriveVehicle_util_helper(AnimClip* clip, float speed)
{
    entityStateDriveVehicle_util_helper_8223B790(&clip->playhead, speed, clip->asset->length);
}

// 0x82234C50. 0 runs it forwards and 1 backwards; other values change nothing.
void AnimPlayhead_SetReverse(AnimPlayhead* playhead, int32_t reverse)
{
    if (reverse == 0)
        playhead->timePerSecond = std::fabs(playhead->timePerSecond);
    else if (reverse == 1)
        playhead->timePerSecond = -std::fabs(playhead->timePerSecond);
}

// 0x8223C788
void AnimClip_SetReverse(AnimClip* clip, int32_t reverse)
{
    AnimPlayhead_SetReverse(&clip->playhead, reverse);
}

// 0x82207950. The Xbox sets the time first, so the last time matches it, then moves by no time.
void AnimPlayhead_SetPosition(AnimClip* clip, float time)
{
    AnimPlayhead* const playhead = &clip->playhead;
    playhead->time = time;
    MovePlayhead(playhead, playhead->timePerSecond * 0.0f + time);
}

// 0x82214918
void AnimPlayhead_Advance(AnimClip* clip, float dt)
{
    AnimPlayhead* const playhead = &clip->playhead;
    MovePlayhead(playhead, playhead->timePerSecond * dt + playhead->time);
}

// 0x82C68740
void AnimClip_SetPosition(AnimEventCursor* cursor, float time)
{
    MovePlayhead(&cursor->playhead, time);
}

// 0x82207958. Moves the event cursor's playhead too while it's in use.
void AnimClipNode_SetTime(AnimClipNode* node, float time, bool rootMotion)
{
    AnimPlayhead_SetPosition(&node->clip, time);
    if (node->eventCursor.asset)
        AnimClip_SetPosition(&node->eventCursor, time);
    if (rootMotion)
        AnimClip_UpdateRootMotion(&node->clip);
}

// 0x8223C790. The sign of the speed picks the direction.
void AnimClipNode_SetSpeed(AnimClipNode* node, float speed)
{
    AnimClip* const clip = &node->clip;
    AnimPlayhead_SetLength_thunk(clip, std::fabs(speed));
    AnimClip_SetReverse(clip, speed < 0.0f ? 1 : 0);
    if (node->eventCursor.asset)
        AnimPlayhead_SetLength_thunk_82C68758(&node->eventCursor, speed, entityStateDizzy_util(clip));
}

// 0x8223C6F0
void AnimClipNode_SetSignedSpeed(AnimClipNode* node, float speed)
{
    AnimClip* const clip = &node->clip;
    entityStateDriveVehicle_util_helper(clip, speed);
    AnimClip_SetReverse(clip, speed < 0.0f ? 1 : 0);
    if (node->eventCursor.asset)
    {
        const float length = entityStateDizzy_util(clip);
        AnimPlayhead_SetLength_thunk_82C68758(&node->eventCursor, GetF32_8_wrapper(clip), length);
    }
}

// 0x82205A08. Makes the last time the given one, so the next move starts from there.
void ModelAttachments_util(AnimClip* clip, float time)
{
    clip->playhead.previousTime = time;
}

// 0x822084C8. Seeks the slot's animation, then makes the move a jump.
void Common_util_822084C8(Entity* entity, int32_t slot, float time)
{
    if (!entity->animSlots)
        return;
    Animation* const animation = Layer(entity, slot)->eventAnimation;
    if (!animation)
        return;
    AnimClipNode_SetTime(animation, time, false);
    ModelAttachments_util(&animation->clip, AnimPlayhead_GetTime_thisadj(&animation->clip));
}

// 0x821D37A8. The Xbox branches to a setter folded at 0x82B6D880.
void NetMessage_vf18_thisadj(AnimClip* clip, int32_t value)
{
    clip->playhead.wrapMode = value;
}

// 0x82230210. A playing animation is finished at its start when it runs backwards, else at its end.
bool Animation_IsFinished(const Animation* animation)
{
    const AnimClip* const clip = &animation->clip;
    if (XuiAssetProtocol_GetTotalSize_thunk(clip) != 1)
        return false;
    if (GetF32_8_wrapper(clip) < 0.0f || Animation_shared(clip))
        return AnimPlayhead_GetTime_thisadj(clip) <= 0.0f;
    return AnimPlayhead_GetTime_thisadj(clip) >= 1.0f;
}

// 0x82257360
AnimRef* AnimRef_Init(AnimRef* ref, const AssetId* id)
{
    ref->id = id;
    ref->asset = nullptr;
    ref->asset = Asset_Get(id, 0);
    return ref;
}

// 0x8224B1C8. Records the play for a level script that tracks the entity, then mixes the animation into the slot.
int32_t avatar_PlayAnimInSlot(Entity* entity, int32_t slot, const AnimMixParams* params, const AssetId* animation)
{
    if (LevelScript* const script = Level_CurrentScript(); script && script->isRecording && !script->isReplay)
    {
        if (const ScriptHandle* const entry = ScriptHandles_Find(&script->handles, entity, 0))
        {
            LevelScriptEvent4 event;
            event.id = entry->id;
            event.anim = *animation;
            AnimMixParams_Pack(params, event.params);
            event.slot = slot;
            script->recorder->vf4(script, kLevelScriptEventPlayAnim, &event);
        }
    }
    EntityAnimSlots* const slots = avatar_util(entity, slot + 1);
    AnimRef ref;
    AnimRef_Init(&ref, animation);
    Animation* const anim = Animation_Create(&ref, 0.0f, 1.0f, 0);
    avatar_util_82249C80(slots, slot, anim, params);
    return 1;
}

// 0x8221AB58. Computes the anim player's pose, hands the slots' channels to the model, then poses its bones in the
// world's frame buffer.
void avatar_util_8221AB58(Entity* entity, GameWorld* world)
{
    constexpr uint32_t kPosedFlag = 0x40000;
    if (!entity->animPlayer || !(entity->isVisible || (entity->drawFlags & kPosedFlag)))
        return;
    AnimPlayer_ComputePose(entity->animPlayer);
    if (entity->animSlots)
        avatar_util_helper(entity->animSlots, reinterpret_cast<ModelInstance*>(entity->model));
    if (!entity->model || !Common_util_82210708(entity->model))
        return;
    const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
    auto* const bones = static_cast<EntityBones*>(model->boneSlots[world->frameIndex]);
    AnimPlayer_ApplyToModel(entity->animPlayer, bones->hasNoBones ? nullptr : bones->matrices);
}
