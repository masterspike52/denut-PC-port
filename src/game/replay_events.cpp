#include "game/replay_events.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>

#include "core/array.h"
#include "core/string_util.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/io/asset_database.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/memory.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/asset_bundle.h"
#include "game/audio_main.h"
#include "game/chal_score_time.h"
#include "game/challenges.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/ingame_view.h"
#include "game/level_script.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/mp_player_text.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/replay_controls.h"
#include "game/replay_playback.h"
#include "game/replay_recorder.h"
#include "game/script_commands.h"
#include "game/session.h"
#include "game/transitions.h"
#include "game/ui.h"
#include "game/fixed_pool.h"
#include "game/vehicle_block.h"
#include "game/vehicle_block_grid.h"
#include "game/vehicle_spawn.h"
#include "game/world_effects.h"
#include "game/world_part_fe8.h"
#include "game/worlds.h"

namespace
{
constexpr int32_t kSoundKind = 12;
constexpr int32_t kCameraKind = 20;

// The empty slots hold 0x826B9BC8, which returns 0.
int32_t NoEvent(LevelScript*, const ReplayRecord*, void*, int32_t)
{
    return 0;
}

bool Reversing(const LevelScript* script)
{
    return script->speed < 0.0f;
}

// What record types 39 to 41 carry: a cue started plain, at a position, or between two.
struct CueEventStarted
{
    uint32_t cue;
    float volume; // 0x04
    int32_t id;   // 0x08, the replay object it's kept as, or negative
};
// Record type 40's.
struct CueEventStartedAt
{
    Vec4 position;
    uint32_t cue; // 0x10
    int32_t id;   // 0x14
    float volume; // 0x18
};
struct CueEventStartedBetween
{
    Vec4 position;
    Vec4 direction; // 0x10
    int32_t id;     // 0x20
    uint32_t cue;   // 0x24
    float volume;   // 0x28
};

// Record type 43's: the cue's object and the record that started it.
struct CueStopEvent
{
    int32_t id;
    const ReplayRecord* start; // 0x04, 32 bits on the Xbox
};

// Record type 100's.
struct ScoreEvent
{
    uint32_t row;
    int32_t score; // 0x04
};
} // namespace

namespace
{
constexpr uint32_t kReplaySpawnHidden = 0x8000; // the entity flag the spawns clear

// Word 18's params: the avatar's and one more word.
struct ReplayScoreboardParams : AvatarParams
{
    uint32_t lightTexture; // 0x1C0
};
static_assert(sizeof(ReplayScoreboardParams) == 0x1C4);

// Word 22's params, copied whole.
struct ReplayMrPatchParams : AvatarParams
{
    uint8_t unk1C0[0x54];
};
static_assert(sizeof(ReplayMrPatchParams) == 0x214);

bool AssetPresent(AssetId id)
{
    const AssetKey key(id);
    return FileManager_Contains(&key, kAssetDatabaseAny);
}

// Whether a replay asks for what isn't in this copy of the game, as another player's can. What needs it is left out.
bool AssetMissing(AssetId id)
{
    return id && !AssetPresent(id);
}
} // namespace

// 0x8251C060. Fresh avatar params with the stored ones' placement, assets and a few settings.
void Replay_BuildSpawnParams(AvatarParams* params, const AvatarParams* stored)
{
    AvatarParams_InitDefaults(params);
    params->position[0] = stored->position[0];
    params->position[1] = stored->position[1];
    params->position[2] = stored->position[2];
    params->anglesAndScale[0] = stored->anglesAndScale[0];
    params->anglesAndScale[1] = stored->anglesAndScale[1];
    params->anglesAndScale[2] = stored->anglesAndScale[2];
    params->modelId = stored->modelId;
    params->animationId = stored->animationId;
    params->animSetId = stored->animSetId;
    params->unkE8 = stored->unkE8;
    params->anglesAndScale[3] = stored->anglesAndScale[3];
    params->modelScale = stored->modelScale;
    params->tintIndex = stored->tintIndex;
    params->hasCollisionSound = 0;
    params->takesBodyFromAsset = 1;
}

// 0x82524160. False while one of the params' three assets isn't in a database.
bool AvatarParams_HasAllAssets(const AvatarParams* params)
{
    if (params->modelId && !AssetPresent(params->modelId))
        return false;
    if (params->animationId && !AssetPresent(params->animationId))
        return false;
    return !params->animSetId || AssetPresent(params->animSetId);
}

// 0x821EF490. Sets whether root motion moves the entity, recording it with event 16 while the script records.
void Entity_SetUsesRootMotion(Entity* entity, int32_t value)
{
    constexpr int32_t kEvent = 16;
    if (LevelScript* const script = Level_CurrentScript(); script && script->isRecording && !script->isReplay)
    {
        if (const ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0))
        {
            const uint32_t event[2] = {handle->id, static_cast<uint32_t>(value)};
            script->recorder->RecordEvent(script, kEvent, event);
        }
    }
    entity->usesRootMotion = value;
}

// 0x8251A650. For words 2 and 17: spawns an avatar from the stored params. The Xbox doesn't check that one was
// made before touching it.
Entity* Replay_SpawnAvatar(LevelScript* script, const AvatarParams* stored)
{
    constexpr int32_t kScaledType = 69;
    constexpr int32_t kCountedType = 40;
    AvatarParams params;
    Replay_BuildSpawnParams(&params, stored);
    params.worldAddress = Caff_Address(script->world);
    if (!AvatarParams_HasAllAssets(&params))
        return nullptr;
    auto* const entity = reinterpret_cast<Entity*>(
        Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, nullptr));
    const char* const storedClass = ObjCreateParams_ClassName(stored);
    if (ObjectTypes_Find(storedClass) == kScaledType)
        entity->sphereRadius = entity->modelScale * entity->scaleZ * entity->sphereRadius + 100.0f;
    if (ObjectTypes_Find(storedClass) == kCountedType)
    {
        ++entity->hiddenCount;
        LevelScript_RecordVisibility(entity);
    }
    entity->typeBits &= ~kReplaySpawnHidden;
    return entity;
}

// 0x8251A590. For word 18: as for words 2 and 17, as a type 129 object tagged 414 with the stored lightTexture.
// The Xbox doesn't check that one was made.
Entity* Replay_SpawnScoreboard(LevelScript* script, const AvatarParams* stored)
{
    constexpr uint16_t kSize = sizeof(ReplayScoreboardParams);
    constexpr int32_t kTag = 414;
    constexpr int32_t kType = 129;
    ReplayScoreboardParams params;
    Replay_BuildSpawnParams(&params, stored);
    params.worldAddress = Caff_Address(script->world);
    if (!AvatarParams_HasAllAssets(&params) || !AssetPresent(static_cast<const ReplayScoreboardParams*>(stored)->lightTexture))
        return nullptr;
    params.size = kSize;
    ObjCreateParams_SetTag(&params, kTag);
    std::snprintf(params.definitionName, sizeof(params.definitionName), "objDefId_%s", ObjectType_Name(kType));
    params.lightTexture = static_cast<const ReplayScoreboardParams*>(stored)->lightTexture;
    auto* const entity = reinterpret_cast<Entity*>(
        Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, nullptr));
    entity->typeBits &= ~kReplaySpawnHidden;
    return entity;
}

// 0x8251A4F8. For word 22: spawns from a copy of the stored params.
Entity* Replay_SpawnMrPatch(LevelScript* script, const AvatarParams* stored)
{
    ReplayMrPatchParams params;
    std::memcpy(&params, stored, sizeof(params));
    params.takesBodyFromAsset = 0;
    params.hasCollisionSound = 0;
    params.worldAddress = Caff_Address(script->world);
    if (!AvatarParams_HasAllAssets(&params))
        return nullptr;
    auto* const entity = reinterpret_cast<Entity*>(
        Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, nullptr));
    if (entity)
    {
        entity->unkA7C = 1;
        entity->unkC3C_u32 = 1;
        entity->typeBits &= ~kReplaySpawnHidden;
    }
    return entity;
}

// 0x8251C110. Brings back the entity object with the id: shows it, or hides it going back; else spawns one by
// its kind when the stored class derives from type 2.
ReplayObject* Replay_ShowOrSpawnAvatar(LevelScript* script, uint32_t id, const AvatarParams* stored, int32_t kind)
{
    constexpr int32_t kEntityType = 2;
    if (Reversing(script))
    {
        ReplayObject* const object = ReplayObjects_FindById(script, id);
        if (object)
            avatar_Hide(static_cast<Entity*>(object->key), 1);
        return object;
    }
    if (ReplayObject* const object = ReplayObjects_FindById(script, id))
    {
        avatar_Show(static_cast<Entity*>(object->key), script->world);
        return object;
    }
    int32_t type = ObjectTypes_Find(ObjCreateParams_ClassName(stored));
    while (type && type != kEntityType)
        type = ObjectType_Parent(type);
    if (!type)
        return nullptr;
    Entity* entity = nullptr;
    switch (kind)
    {
    case 3:
    case 17:
        entity = Replay_SpawnAvatar(script, stored);
        break;
    case 18:
        entity = Replay_SpawnScoreboard(script, stored);
        break;
    case 22:
        entity = Replay_SpawnMrPatch(script, stored);
        break;
    default:
        return nullptr; // no record spawns the other kinds
    }
    if (!entity)
        return nullptr;
    ReplayObject* const object = ReplayObjects_Create(script, kind, id, entity, 0);
    ReplayObjects_InitKeyBuffer(object);
    object->isShown = 1;
    object->shownChanged = 0;
    object->objectType = ObjType_FindByName(stored->tagName);
    Entity_SetUsesRootMotion(entity, 0);
    return object;
}

namespace
{
// Record types 2 and 3's: an entity's movingParts entry as LevelScript_RecordMovingPart and 8252DC48 send it.
struct PartRecord
{
    uint32_t owner;
    int32_t path[3];  // 0x04, the path to the entry's attachment
    uint32_t bone;    // 0x10
    uint32_t id;      // 0x14
    uint8_t isDartboardPlatform; // 0x18, type 2's
    char name[0x100]; // 0x19, type 2's
};

// The world's bone set of the model at the end of the record's path, the path's last attachment and the
// owner's entity; false when there is none or the bone isn't in it.
bool FindPart(LevelScript* script, const PartRecord* event, Entity** entity, void*** slots,
              ModelInstanceAttachment** attachment)
{
    if (ReplayObjects_FindById(script, event->id))
        return false;
    const ReplayObject* const owner = ReplayObjects_FindById(script, event->owner);
    if (!owner)
        return false;
    *entity = static_cast<Entity*>(owner->key);
    auto* const root = reinterpret_cast<ModelInstance*>((*entity)->model);
    ModelInstance* model = nullptr;
    if (!root || !ModelInstance_FollowAttachmentPath(root, event->path, &model, attachment) || !model)
        return false;
    *slots = model->boneSlots;
    const auto* const bones = static_cast<const EntityBones*>((*slots)[script->world->frameIndex]);
    return bones && bones->boneCount > event->bone;
}
} // namespace

// 0x825272B0. Follows the attachment path from the model, giving the model it ends at and its last attachment;
// false when an attachment or model on the way is missing.
bool ModelInstance_FollowAttachmentPath(ModelInstance* model, const int32_t* path, ModelInstance** end,
                                     ModelInstanceAttachment** attachment)
{
    *end = nullptr;
    *attachment = nullptr;
    if (path[0] >= 0)
    {
        ModelInstanceAttachment* last = nullptr;
        for (int32_t depth = 0;;)
        {
            if (model->attachmentCount <= 0)
                return false;
            last = &model->attachments[path[depth]];
            model = last->instance;
            if (!model)
                return false;
            if (++depth >= 3 || path[depth] < 0)
                break;
        }
        *attachment = last;
    }
    *end = model;
    return true;
}

// 0x8251BEB8. Adds the record's key and the next four the object has (the previous ones, reversing); an object
// that already has keys takes only the fifth.
int32_t ReplayEvent_AddKeys(LevelScript* script, const ReplayRecord* record, void* data, int32_t)
{
    constexpr uint32_t kAhead = 4; // dword_82E28D68, set by the static initialiser 0x82CF15D8
    ReplayObject* const object = ReplayObjects_FindById(script, static_cast<const KeyRecord*>(data)->id);
    if (!object)
        return 0;
    const bool hasKeys = object->keyCount != 0;
    for (uint32_t i = 0; record && i <= kAhead; ++i)
    {
        const auto* const key = static_cast<const KeyRecord*>(record->payload);
        if (!hasKeys || i == kAhead)
        {
            // The Xbox takes w from a vector register this function doesn't set.
            const Vec4 position{key->position[0], key->position[1], key->position[2], 0.0f};
            Vec4 rotation;
            Quaternion_DecompressAxisAngle(key->rotation, &rotation);
            if (Reversing(script))
                ReplayObject_AddEarlierKey(object, record->time, &position, &rotation, key->order);
            else
                ReplayObject_AddLaterKey(object, record->time, &position, &rotation, key->order);
        }
        record = Reversing(script) ? key->previous : key->next;
    }
    return 0;
}

// 0x82519E90. Keeps the owner's bone as a kind 7 object, with the recorded name and the movingParts entry it matches.
int32_t ReplayEvent_AddMovingPart(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kKind = 7;
    const auto* const event = static_cast<const PartRecord*>(data);
    Entity* entity = nullptr;
    void** slots = nullptr;
    ModelInstanceAttachment* attachment = nullptr;
    if (!FindPart(script, event, &entity, &slots, &attachment))
        return 0;
    ReplayObject* const object = ReplayObjects_Create(script, kKind, event->id, nullptr, 0);
    ReplayObjects_InitKeyBuffer(object);
    object->movingPart.boneSlots = slots;
    object->movingPart.entity = entity;
    object->movingPart.part = nullptr;
    object->movingPart.bone = event->bone;
    object->movingPart.attachment = attachment;
    object->movingPart.skipsPlacement = event->isDartboardPlatform;
    object->movingPart.offsetsByBody = 0;
    std::strncpy(object->movingPart.partName, event->name, sizeof(object->movingPart.partName));
    object->movingPart.partName[sizeof(object->movingPart.partName) - 1] = '\0';
    if (entity->world)
    {
        for (MovingPart* it = entity->movingParts; it < entity->movingPartsEnd; ++it)
        {
            if (it->boneSets != slots || it->bone != event->bone)
                continue;
            object->movingPart.part = it;
            if (event->isDartboardPlatform)
                it->isReplayed = 1;
        }
    }
    if (attachment)
        attachment->flags |= 0x80000000;
    return 0;
}

// 0x8251A100. As event 2 for a kind 16 object of type 4.
int32_t ReplayEvent_AddMovingPartBone(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kKind = 16;
    constexpr int32_t kType = 4;
    const auto* const event = static_cast<const PartRecord*>(data);
    Entity* entity = nullptr;
    void** slots = nullptr;
    ModelInstanceAttachment* attachment = nullptr;
    if (!FindPart(script, event, &entity, &slots, &attachment))
        return 0;
    ReplayObject* const object = ReplayObjects_Create(script, kKind, event->id, nullptr, kType);
    ReplayObjects_InitKeyBuffer(object);
    object->movingPartBone.boneSlots = slots;
    object->movingPartBone.entity = entity;
    object->movingPartBone.bone = event->bone;
    object->movingPartBone.attachment = attachment;
    if (attachment)
        attachment->flags |= 0x80000000;
    return 0;
}

namespace
{
// Record type 60's: the world's background settings.
struct BackgroundEvent
{
    uint8_t unk000[0x284];
    uint32_t model; // 0x284
    uint8_t unk288[4];
    uint32_t animationId; // 0x28C
    uint8_t unk290[0xF8];
    float boundsAndTint[5]; // 0x388
};
} // namespace

// 0x8251C368. Keeps the world's avatar as a kind 5 object under the id, raising its two counts.
int32_t ReplayEvent_AddBackground(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kKind = 5;
    const uint32_t id = *static_cast<const uint32_t*>(data);
    if (Reversing(script) || ReplayObjects_FindById(script, id))
        return 0;
    auto* const avatar = static_cast<Entity*>(script->world->background);
    if (!avatar)
        return 0;
    ++avatar->collisionInfo.sounds.silenceCount;
    ++avatar->collisionInfo.effects.holdCount;
    ReplayObject* const object = ReplayObjects_Create(script, kKind, id, avatar, 0);
    ReplayObjects_InitKeyBuffer(object);
    object->isShown = 1;
    object->objectType = 3;
    object->shownChanged = 0;
    return 0;
}

// 0x8251C2A0. Copies the record's background settings into the world's.
int32_t ReplayEvent_CopyBackgroundSettings(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const BackgroundEvent*>(data);
    GameWorld* const world = script->world;
    WorldBackground* const background = world->setup.background;
    for (int i = 0; i < 5; ++i)
        background->boundsAndTint[i] = event->boundsAndTint[i];
    background->modelId = event->model;
    background->animationEventsId = 0;
    background->animationId = event->animationId;
    if (!background->paramsId)
        NamedAssets_Find("background_params", &background->paramsId);
    world->textureGrid.grid.wantedCellSizeX = 20;
    world->textureGrid.grid.wantedCellSizeY = 4000;
    world->textureGrid.grid.wantedCellSizeZ = 20;
    return 0;
}

// 0x8251C440. Asks the kind 1 object with the first id for its sticky ball's rope, kept as a kind 14 object
// under the second id; 2 when there's none.
int32_t ReplayEvent_AddStickyBallRope(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kOwnerKind = 1;
    constexpr int32_t kKind = 14;
    const auto* const ids = static_cast<const uint32_t*>(data);
    if (Reversing(script) || ReplayObjects_FindById(script, ids[1]))
        return 0;
    const ReplayObject* const owner = ReplayObjects_FindById(script, ids[0]);
    if (!owner || owner->kind != kOwnerKind)
        return 0;
    WorldMessageObject message;
    WorldMessage_Init(&message, kObjMsgBanjoVehicleBlockGetStickyballRope);
    static_cast<WorldActorObject*>(owner->key)->HandleMessage(&message);
    if (!message.object)
        return 2;
    ReplayObject* const object = ReplayObjects_Create(script, kKind, ids[1], message.object, 0);
    ReplayObjects_InitKeyBuffer(object);
    object->isShown = 1;
    object->objectType = 3;
    object->shownChanged = 0;
    return 0;
}

// 0x8251C240
int32_t ReplayEvent_SpawnAvatar(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const words = static_cast<const uint32_t*>(data);
    Replay_ShowOrSpawnAvatar(script, words[0], reinterpret_cast<const AvatarParams*>(words + 1), 3);
    return 0;
}

// 0x825215A8. Also sets the spawned object's bodyHeight and bodyRadius from the record.
int32_t ReplayEvent_SpawnAvatarWithBody(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const words = static_cast<const uint32_t*>(data);
    const auto* const params = reinterpret_cast<const AvatarParams*>(words + 1);
    if (ReplayObject* const object = Replay_ShowOrSpawnAvatar(script, words[0], params, 17))
    {
        const auto* const extra = reinterpret_cast<const float*>(words + 0x71);
        object->bodyHeight = extra[0];
        object->bodyRadius = extra[1];
    }
    return 0;
}

// 0x8251C270
int32_t ReplayEvent_SpawnScoreboard(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const words = static_cast<const uint32_t*>(data);
    Replay_ShowOrSpawnAvatar(script, words[0], reinterpret_cast<const AvatarParams*>(words + 0x71), 18);
    return 0;
}

// 0x82521578
int32_t ReplayEvent_SpawnMrPatch(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const words = static_cast<const uint32_t*>(data);
    Replay_ShowOrSpawnAvatar(script, words[0], reinterpret_cast<const AvatarParams*>(words + 0x71), 22);
    return 0;
}

// 0x8251DBE8. Keeps the playing cue as a sound object under the id, unless one already has it.
void Replay_TrackPlayingCue(LevelScript* script, void* sound, const uint32_t* cue, int32_t id)
{
    constexpr float kLoopingLife = 1.0e9f;
    constexpr float kLife = 5.0f;
    constexpr float kUnsetSlider = -1323.0f;
    if (ReplayObjects_FindById(script, static_cast<uint32_t>(id)) || !sound)
        return;
    ReplayObject* const object = ReplayObjects_Create(script, kSoundKind, static_cast<uint32_t>(id), sound,
                                                      kScriptHandleCue);
    ReplayObjects_InitKeyBuffer(object);
    object->sound.lifeLeft = Audio_IsCueLooping(*cue) ? kLoopingLife : kLife;
    for (int i = 0; i < 6; ++i)
    {
        object->sound.sliderNames[i][0] = '\0';
        object->sound.sliderHasCurve[i] = 0;
        object->sound.sliderIsUsed[i] = 0;
        object->sound.lastSliderValues[i] = kUnsetSlider;
    }
    object->sound.volumeIsUsed = 0;
    object->sound.lastVolume = -1.0f;
}

// 0x8251DDC8. Plays the cue, kept under the id when it's not negative; going back it stops the kept one instead.
void Replay_ApplyPlayCueEvent(LevelScript* script, const uint32_t* cue, int32_t id, const Vec4* position,
                              const Vec4* direction, float volume)
{
    if (Reversing(script))
    {
        if (id < 0)
        {
            World_PlayCue(script->world, cue, position, direction, volume);
            return;
        }
        if (ReplayObject* const object = ReplayObjects_FindById(script, static_cast<uint32_t>(id)))
        {
            Audio_StopCue(object->key, 1);
            ReplayObjects_Destroy(script, object->id);
        }
        return;
    }
    void* const sound = World_PlayCue(script->world, cue, position, direction, volume);
    if (sound && id >= 0)
        Replay_TrackPlayingCue(script, sound, cue, id);
}

namespace
{
constexpr int32_t kSoundSliders = 6;

// Type 44's: names a sound object's slider.
struct SliderNameRecord
{
    uint32_t id;
    char name[0x40]; // 0x04
    int32_t slider;  // 0x44
};

// Type 45's: a slider's value, linked to the slider's previous and next records.
struct SliderValueRecord
{
    uint32_t id;
    int32_t slider;               // 0x04
    float value;                  // 0x08
    const ReplayRecord* previous; // 0x0C, 32 bits on the Xbox
    const ReplayRecord* next;     // 0x10
};

// Type 46's: the volume, likewise.
struct VolumeRecord
{
    uint32_t id;
    float value;                  // 0x04
    const ReplayRecord* previous; // 0x08, 32 bits on the Xbox
    const ReplayRecord* next;     // 0x0C
};

// The curve held at the record's value, then eased from the previous record going back or to the next going on.
template <typename Record>
void SetCurve(const LevelScript* script, ReplayCurve* curve, const ReplayRecord* record, const Record* event)
{
    curve->startTime = record->time;
    curve->startValue = event->value;
    curve->endTime = record->time;
    curve->endValue = event->value;
    if (Reversing(script))
    {
        if (event->previous)
        {
            curve->startTime = event->previous->time;
            curve->startValue = static_cast<const Record*>(event->previous->payload)->value;
        }
    }
    else if (event->next)
    {
        curve->endTime = event->next->time;
        curve->endValue = static_cast<const Record*>(event->next->payload)->value;
    }
}
} // namespace

// 0x8251DF28. Names the sound object's slider and clears its curve.
int32_t ReplayEvent_NameCueSlider(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    if (Reversing(script))
        return 0;
    const auto* const event = static_cast<const SliderNameRecord*>(data);
    ReplayObject* const object = ReplayObjects_FindById(script, event->id);
    if (!object || event->slider >= kSoundSliders)
        return 0;
    char* const name = object->sound.sliderNames[event->slider];
    std::strncpy(name, event->name, sizeof(object->sound.sliderNames[0]) - 1);
    name[sizeof(object->sound.sliderNames[0]) - 1] = '\0';
    object->sound.sliderCurves[event->slider] = ReplayCurve{0.0f, 0.0f, 0.0f, 0.0f};
    return 0;
}

// 0x8251DFF0. Marks the slider used and sets its curve.
int32_t ReplayEvent_SetCueSlider(LevelScript* script, const ReplayRecord* record, void* data, int32_t)
{
    const auto* const event = static_cast<const SliderValueRecord*>(data);
    ReplayObject* const object = ReplayObjects_FindById(script, event->id);
    if (!object || event->slider >= kSoundSliders)
        return 0;
    object->sound.sliderHasCurve[event->slider] = 1;
    object->sound.sliderIsUsed[event->slider] = 1;
    SetCurve(script, &object->sound.sliderCurves[event->slider], record, event);
    return 0;
}

// 0x8251E130. Marks the volume used and sets its curve.
int32_t ReplayEvent_SetCueVolume(LevelScript* script, const ReplayRecord* record, void* data, int32_t)
{
    const auto* const event = static_cast<const VolumeRecord*>(data);
    ReplayObject* const object = ReplayObjects_FindById(script, event->id);
    if (!object)
        return 0;
    object->sound.volumeIsUsed = 1;
    SetCurve(script, &object->sound.volumeCurve, record, event);
    return 0;
}

namespace
{
// Types 4 to 14's: an entity object's id and its animation layer, then the values.
struct LayerRecord
{
    uint32_t id;
    int32_t layer; // 0x04
    int32_t value; // 0x08
};
struct LayerFloatRecord
{
    uint32_t id;
    int32_t layer; // 0x04
    float value;   // 0x08
    int32_t unk;   // 0x0C
};

// Type 4's: the play as recorded, and the record that played the layer before.
struct PlayAnimRecord : LevelScriptEventAnimPlayed
{
    const ReplayRecord* previous; // 0x40, 32 bits on the Xbox
};

// The object's entity, when it has one and the layer is in range of its layers.
Entity* LayerEntity(LevelScript* script, uint32_t id, int32_t layer)
{
    const ReplayObject* const object = ReplayObjects_FindById(script, id);
    if (!object || !object->key)
        return nullptr;
    auto* const entity = static_cast<Entity*>(object->key);
    const EntityAnimSlots* const slots = entity->animSlots;
    if (slots && static_cast<uint32_t>(layer) >= slots->slotCount)
        return nullptr;
    return entity;
}

// Going back, turns the layer to run backwards when its animation runs forwards.
void TurnLayerBack(Entity* entity, int32_t layer)
{
    if (!entity->animSlots)
        return;
    const Animation* const animation = entity->animSlots->slots[layer]->animation;
    const float speed = animation ? AnimClip_GetSpeed(&animation->clip) : 1.0f;
    Avatar_SetAnimLayerDirection(entity, layer, speed >= 0.0f);
}
} // namespace

// 0x8251D0F0. Plays the recorded animation in the layer, from its end going back, at the replay's speed.
void Replay_ApplyAvatarPlayAnim(LevelScript* script, const LevelScriptEventAnimPlayed* event)
{
    constexpr float kReversedStart = 0.99f;
    Entity* const entity = LayerEntity(script, event->id, event->slot);
    if (!entity || AssetMissing(event->anim))
        return;
    AnimMixParams params;
    AnimMixParams_Unpack(event->params, &params);
    params.unk24 = 0;
    params.events = nullptr;
    params.eventsId = 0;
    if (Reversing(script))
        params.startTime = kReversedStart;
    avatar_PlayAnimInSlot(entity, event->slot, &params, &event->anim);
    float speed = 0.0f;
    if (entity->animSlots)
    {
        const Animation* const animation = entity->animSlots->slots[event->slot]->animation;
        speed = animation ? AnimClip_GetSpeed(&animation->clip) : 1.0f;
    }
    Avatar_SetAnimLayerSpeed(entity, event->slot, script->speed * speed);
}

// 0x8251D200. Going back, plays what the layer played before.
int32_t ReplayEvent_AvatarPlayAnim(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const PlayAnimRecord*>(data);
    if (!ReplayObjects_FindById(script, event->id))
        return 0;
    if (!Reversing(script))
        Replay_ApplyAvatarPlayAnim(script, event);
    else if (event->previous)
        Replay_ApplyAvatarPlayAnim(script, static_cast<const LevelScriptEventAnimPlayed*>(event->previous->payload));
    return 0;
}

// 0x8251D280
int32_t ReplayEvent_AvatarClearAnimLayer(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerRecord*>(data);
    if (Entity* const entity = LayerEntity(script, event->id, event->layer))
        Avatar_ClearAnimLayer(entity, event->layer);
    return 0;
}

// 0x8251D360. Scaled by the replay's speed; going back, the layer is turned around.
int32_t ReplayEvent_AvatarSetAnimLayerSpeed(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerFloatRecord*>(data);
    Entity* const entity = LayerEntity(script, event->id, event->layer);
    if (!entity)
        return 0;
    Avatar_SetAnimLayerSpeed(entity, event->layer, std::fabs(script->speed) * event->value);
    if (Reversing(script))
        TurnLayerBack(entity, event->layer);
    return 0;
}

// 0x8251D2F0
int32_t ReplayEvent_AvatarSetAnimLayerWrapMode(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerRecord*>(data);
    if (Entity* const entity = LayerEntity(script, event->id, event->layer))
        Avatar_SetAnimLayerWrapMode(entity, event->layer, event->value);
    return 0;
}

// 0x8251D450. Going back, the other way.
int32_t ReplayEvent_AvatarSetAnimLayerDirection(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerRecord*>(data);
    Entity* const entity = LayerEntity(script, event->id, event->layer);
    if (!entity)
        return 0;
    const int32_t backwards = Reversing(script) ? event->value == 0 : event->value;
    Avatar_SetAnimLayerDirection(entity, event->layer, backwards);
    return 0;
}

// 0x8251D4F0
int32_t ReplayEvent_AvatarSetAnimLayerTime(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerFloatRecord*>(data);
    if (Entity* const entity = LayerEntity(script, event->id, event->layer))
        Avatar_SetAnimLayerTime(entity, event->layer, event->value);
    return 0;
}

// 0x8251D560. Divided by the replay's speed when it isn't 0; going back, the layer is turned around.
int32_t ReplayEvent_AvatarSetAnimSlotDuration(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerFloatRecord*>(data);
    Entity* const entity = LayerEntity(script, event->id, event->layer);
    if (!entity)
        return 0;
    const float rate = script->speed;
    Actor_SetAnimSlotDuration(entity, event->layer, rate == 0.0f ? event->value : event->value / std::fabs(rate));
    if (Reversing(script))
        TurnLayerBack(entity, event->layer);
    return 0;
}

// 0x8251D660
int32_t ReplayEvent_AvatarSetAnimLayerPlayFade(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerFloatRecord*>(data);
    if (Entity* const entity = LayerEntity(script, event->id, event->layer))
        Avatar_SetAnimLayerPlayFade(entity, event->layer, event->value, event->unk);
    return 0;
}

// 0x8251D6D8
int32_t ReplayEvent_AvatarFadeOutAnimLayer(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerFloatRecord*>(data);
    if (Entity* const entity = LayerEntity(script, event->id, event->layer))
        Avatar_FadeOutAnimLayer(entity, event->layer, event->value, event->unk);
    return 0;
}

// 0x8251D750. Going back, clears the layer's isHeldStill instead.
int32_t ReplayEvent_AvatarHoldAnimLayer(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerRecord*>(data);
    Entity* const entity = LayerEntity(script, event->id, event->layer);
    if (!entity)
        return 0;
    if (Reversing(script))
        Avatar_ReleaseAnimLayer(entity, event->layer);
    else
        Avatar_HoldAnimLayer(entity, event->layer);
    return 0;
}

// 0x8251D7E8
int32_t ReplayEvent_AvatarReleaseAnimLayer(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const LayerRecord*>(data);
    if (Entity* const entity = LayerEntity(script, event->id, event->layer))
        Avatar_ReleaseAnimLayer(entity, event->layer);
    return 0;
}

// 0x8251D858. Looks the object up and does nothing with it.
int32_t ReplayEvent_SkipUnrecorded(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    ReplayObjects_FindById(script, *static_cast<const uint32_t*>(data));
    return 0;
}

namespace
{
// Type 17's.
struct TintRecord
{
    uint32_t id;
    uint32_t color; // 0x04, ARGB
};

// Type 18's: the scale, then the id and the record with the scale before.
struct ScaleRecord
{
    float scale[3];
    uint32_t id;                  // 0x0C
    const ReplayRecord* previous; // 0x10, 32 bits on the Xbox
};

// Type 19's.
struct ColorRecord
{
    Vec4 color;
    uint32_t id; // 0x10
    uint8_t unk14[0xC];
    const ReplayRecord* previous; // 0x20, 32 bits on the Xbox
};

// Type 20's, as Entity_SetTintAndGlow records it.
struct GlowRecord
{
    uint32_t id;
    int32_t on;     // 0x04
    uint32_t color; // 0x08
    float strength; // 0x0C
    int32_t once;   // 0x10
    int32_t pulse;  // 0x14
    float seconds;  // 0x18
    float scale;    // 0x1C
    const ReplayRecord* previous; // 0x20, 32 bits on the Xbox
};

Entity* ObjectEntity(LevelScript* script, uint32_t id)
{
    const ReplayObject* const object = ReplayObjects_FindById(script, id);
    return object ? static_cast<Entity*>(object->key) : nullptr;
}
} // namespace

// 0x8251D8E0. The Xbox unpacks the colour with vector ops to what Color_UnpackArgb gives.
int32_t ReplayEvent_SetObjectTint(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const TintRecord*>(data);
    Entity* const entity = ObjectEntity(script, event->id);
    if (!entity || !entity->model)
        return 0;
    float color[4];
    Color_UnpackArgb(event->color, color);
    const auto* const instance = reinterpret_cast<const ModelInstance*>(entity->model);
    RenderGraphInstance_SetTint(reinterpret_cast<RenderGraphInstance*>(instance->renderGraph), 0, color[0], color[1],
                                color[2]);
    return 0;
}

// 0x8251D988. Sets the entity's scale; going back, the scale before.
int32_t ReplayEvent_SetObjectScale(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* event = static_cast<const ScaleRecord*>(data);
    Entity* const entity = ObjectEntity(script, event->id);
    if (!entity)
        return 0;
    if (Reversing(script))
    {
        if (!event->previous)
            return 0;
        event = static_cast<const ScaleRecord*>(event->previous->payload);
    }
    // The Xbox's w is a register the function never sets; the port keeps the entity's.
    const Vec4 scale{event->scale[0], event->scale[1], event->scale[2], entity->scaleW};
    Entity_SetScaleVector(entity, &scale, 0);
    return 0;
}

// 0x8251DA60. Sets the entity's colour at full weight; going back, the colour before.
int32_t ReplayEvent_SetObjectColour(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* event = static_cast<const ColorRecord*>(data);
    Entity* const entity = ObjectEntity(script, event->id);
    if (!entity)
        return 0;
    if (Reversing(script))
    {
        if (!event->previous)
            return 0;
        event = static_cast<const ColorRecord*>(event->previous->payload);
    }
    entity->colour = event->color;
    LevelScript_RecordColour(entity);
    entity->colourWeight = 1.0f;
    return 0;
}

// 0x8251DB00. Sets the entity's glow; going back, the glow before, or off.
int32_t ReplayEvent_SetObjectGlow(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* event = static_cast<const GlowRecord*>(data);
    Entity* const entity = ObjectEntity(script, event->id);
    if (!entity)
        return 0;
    if (Reversing(script))
    {
        if (!event->previous)
        {
            Entity_SetTintAndGlow(entity, 0, 0xFFFFFFFFu, 0.0f, 1.0f, 4.0f, 1, 1);
            return 0;
        }
        event = static_cast<const GlowRecord*>(event->previous->payload);
    }
    Entity_SetTintAndGlow(entity, event->on, event->color, event->strength, event->seconds, event->scale, event->once,
                         event->pulse);
    return 0;
}

// 0x8251FE20. Hides the object's entity and the kind 15 objects that go with it, or going back shows them; a
// replay that ignores handles updates the score rows of that entity.
int32_t ReplayEvent_RemoveAvatar(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kAvatarKind = 5;
    constexpr int32_t kPartKind = 15;
    const bool reversing = Reversing(script);
    Entity* entity = nullptr;
    const ReplayObject* const object = ReplayObjects_FindById(script, *static_cast<const uint32_t*>(data));
    if (object && object->kind != kAvatarKind)
    {
        entity = static_cast<Entity*>(object->key);
        auto apply = [&](void* target) {
            if (reversing)
                avatar_Show(static_cast<Entity*>(target), script->world);
            else
                avatar_Hide(static_cast<Entity*>(target), 1);
        };
        apply(entity);
        ReplayObjectKindCursor cursor{};
        for (ReplayObject* part = ReplayObjects_FirstOfType(script, &cursor, kPartKind); part;
             part = ReplayObjects_NextOfType(script, &cursor))
        {
            if (part->objectPart.ownerId == object->id)
                apply(part->key);
        }
    }
    if (!LevelScript_IsOnlineReplay(script) || !entity)
        return 0;
    for (int32_t i = 0; i < 8; ++i)
    {
        LevelScriptScoreRow& row = script->scoreRows[i];
        if (row.entity != entity)
            continue;
        row.entityIsShown = reversing;
        if (!reversing && script->pickedRow == i)
            script->pickedRow = -1;
    }
    return 0;
}

// 0x8251D8B8. Types 16 and 37: looks the object up and does nothing with it.
int32_t ReplayEvent_SkipObjectValue(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    ReplayObjects_FindById(script, *static_cast<const uint32_t*>(data));
    return 0;
}

// 0x8251DE78
int32_t ReplayEvent_PlayCue(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const CueEventStarted*>(data);
    Replay_ApplyPlayCueEvent(script, &event->cue, event->id, nullptr, nullptr, event->volume);
    return 0;
}

// 0x8251DEB8
int32_t ReplayEvent_PlayCueAt(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const CueEventStartedAt*>(data);
    Replay_ApplyPlayCueEvent(script, &event->cue, event->id, &event->position, nullptr, event->volume);
    return 0;
}

// 0x8251DEF0
int32_t ReplayEvent_PlayCueWithDirection(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const CueEventStartedBetween*>(data);
    Replay_ApplyPlayCueEvent(script, &event->cue, event->id, &event->position, &event->direction, event->volume);
    return 0;
}

// 0x8251DCC0. Stops the cue's object; going back it plays the cue again as its start record did.
int32_t ReplayEvent_StopCue(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const CueStopEvent*>(data);
    if (!Reversing(script))
    {
        if (ReplayObject* const object = ReplayObjects_FindById(script, static_cast<uint32_t>(event->id)))
        {
            Audio_StopCue(object->key, 1);
            ReplayObjects_Destroy(script, object->id);
        }
        return 0;
    }
    if (event->id < 0 || !event->start)
        return 0;
    const uint32_t* cue = nullptr;
    const Vec4* position = nullptr;
    const Vec4* direction = nullptr;
    float volume = 0.0f;
    switch (event->start->type)
    {
    case 39:
    {
        const auto* const start = static_cast<const CueEventStarted*>(event->start->payload);
        cue = &start->cue;
        volume = start->volume;
        break;
    }
    case 40:
    {
        const auto* const start = static_cast<const CueEventStartedAt*>(event->start->payload);
        cue = &start->cue;
        position = &start->position;
        volume = start->volume;
        break;
    }
    case 41:
    {
        const auto* const start = static_cast<const CueEventStartedBetween*>(event->start->payload);
        cue = &start->cue;
        position = &start->position;
        direction = &start->direction;
        volume = start->volume;
        break;
    }
    default:
        // The Xbox plays a null cue here.
        return 0;
    }
    if (void* const sound = World_PlayCue(script->world, cue, position, direction, volume))
        Replay_TrackPlayingCue(script, sound, cue, event->id);
    return 0;
}

// 0x8251F0C8
int32_t ReplayEvent_EnterChallenges(LevelScript* script, const ReplayRecord*, void*, int32_t)
{
    script->isInChallenges = !Reversing(script);
    return 0;
}

// 0x8251F0F0
int32_t ReplayEvent_LeaveChallenges(LevelScript* script, const ReplayRecord*, void*, int32_t)
{
    script->isInChallenges = Reversing(script);
    return 0;
}

// 0x8251F118
int32_t ReplayEvent_EnterCutscene(LevelScript* script, const ReplayRecord*, void*, int32_t)
{
    script->isInCutscene = !Reversing(script);
    return 0;
}

// 0x8251F140
int32_t ReplayEvent_LeaveCutscene(LevelScript* script, const ReplayRecord*, void*, int32_t)
{
    script->isInCutscene = Reversing(script);
    return 0;
}

// 0x8251EFE0. Makes the camera object, keyed by cameraPosition.
int32_t ReplayEvent_AddCamera(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    ReplayObjects_InitKeyBuffer(
        ReplayObjects_Create(script, kCameraKind, *static_cast<const uint32_t*>(data), &script->cameraPosition, 0));
    return 0;
}

// 0x82521F88. Sets a score row's score while the display is on.
int32_t ReplayEvent_SetPlayerScore(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const ScoreEvent*>(data);
    if (script->scoresAreSetUp)
        script->scoreRows[event->row].score = event->score;
    return 0;
}

// 0x82522730. Lets the replay controls read the pad.
int32_t ReplayEvent_EnableControls(LevelScript* script, const ReplayRecord*, void*, int32_t)
{
    script->controlsAreOn = 1;
    return 0;
}

// 0x82519DC8. Makes the world's ten model instances from the record's ids, unless it has any already.
int32_t ReplayEvent_CreateDigitModels(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    WorldObjectHolder* const objects = script->world->objectHolder;
    for (const ModelInstance* instance : objects->digitModels)
    {
        if (instance)
            return 0;
    }
    const auto* const ids = static_cast<const AssetId*>(data);
    if (std::any_of(ids, ids + std::size(objects->digitModels), AssetMissing))
        return 0;
    WorldObjectHolder_CreateDigitModels(objects, ids);
    return 0;
}

namespace
{
// Record type 111's: whether the score scene shows, and the record that set it before.
struct ScoreShowEvent
{
    uint8_t show;
    uint8_t unk01[3];
    const ReplayRecord* previous; // 0x04, 32 bits on the Xbox
};
} // namespace

// 0x82519E18. Shows or hides the first player's score scene; going back, as the previous record had it.
int32_t ReplayEvent_ShowScoreScene(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    if (!g_session.hasFirstPlayer)
        return 0;
    const auto* const event = static_cast<const ScoreShowEvent*>(data);
    bool show = event->show != 0;
    if (Reversing(script))
        show = !event->previous || static_cast<const ScoreShowEvent*>(event->previous->payload)->show;
    ChalScoreTime_c_ShowTimeForPlayer(g_session.players[0], show);
    return 0;
}

// 0x82522070. Sets the end entries' firstSideScore and secondSideScore.
int32_t ReplayEvent_SetResultSideScores(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const words = static_cast<const int32_t*>(data);
    for (int i = 0; i < 8; ++i)
    {
        script->results[i].firstSideScore = words[i * 2];
        script->results[i].secondSideScore = words[i * 2 + 1];
    }
    return 0;
}

namespace
{
// Types 114, 116, 118 and 119's: an object's id, its flags, and the record with the object's state before.
struct FlagEvent
{
    uint32_t id;
    uint8_t value;  // 0x04
    uint8_t value2; // 0x05
    uint8_t unk06[2];
    const ReplayRecord* previous; // 0x08, 32 bits on the Xbox
};

// Type 115's.
struct FloatEvent
{
    uint32_t id;
    float value;                  // 0x04
    const ReplayRecord* previous; // 0x08, 32 bits on the Xbox
};

// Types 26 and 28's.
struct WordEvent
{
    uint32_t id;
    uint32_t value;               // 0x04
    const ReplayRecord* previous; // 0x08, 32 bits on the Xbox
};

// The record that holds the state to apply: this one, or going back the one before; null when there's none.
template <typename Event>
const Event* StateToApply(const LevelScript* script, const void* data)
{
    const auto* const event = static_cast<const Event*>(data);
    if (!Reversing(script))
        return event;
    return event->previous ? static_cast<const Event*>(event->previous->payload) : nullptr;
}
} // namespace

// 0x8251CD38. Sets the vehicle's damage stage to the recorded one, or going back to the one before.
int32_t ReplayEvent_SetVehicleDamageStage(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    ReplayObject* const object = ReplayObjects_FindById(script, static_cast<const WordEvent*>(data)->id);
    if (!object)
        return 0;
    const WordEvent* const state = StateToApply<WordEvent>(script, data);
    object->vehicle.damageStage = state ? state->value : 0;
    return 0;
}

// 0x8251CCF0
int32_t ReplayEvent_SetVehicleFlashTime(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const FloatEvent*>(data);
    if (const ReplayObject* const object = ReplayObjects_FindById(script, event->id))
        static_cast<Entity*>(object->key)->flashTime = event->value;
    return 0;
}

// 0x8251CC68. As event 26 for the object's damageStage, a vehicle block's.
int32_t ReplayEvent_SetBlockDamageStage(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    ReplayObject* const object = ReplayObjects_FindById(script, static_cast<const WordEvent*>(data)->id);
    if (!object)
        return 0;
    const WordEvent* const state = StateToApply<WordEvent>(script, data);
    object->damageStage = state ? state->value : 0;
    return 0;
}

// 0x8251CC20
int32_t ReplayEvent_SetBlockFlashTime(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const FloatEvent*>(data);
    if (const ReplayObject* const object = ReplayObjects_FindById(script, event->id))
        static_cast<VehicleBlock*>(object->key)->flashTime = event->value;
    return 0;
}

// 0x825212C0. Sets the block's model value, keeping the one it replaces in the record to put back going back.
int32_t ReplayEvent_SetBlockModelValue(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    struct ModelValueEvent
    {
        uint32_t id;
        uint8_t index; // 0x04
        uint8_t value; // 0x05
        uint8_t unk06[2];
        uint8_t previous; // 0x08, written here
    };
    auto* const event = static_cast<ModelValueEvent*>(data);
    const ReplayObject* const object = ReplayObjects_FindById(script, event->id);
    if (!object)
        return 0;
    auto* const block = static_cast<VehicleBlock*>(object->key);
    uint8_t value = event->previous;
    if (!Reversing(script))
    {
        const ModelInstance* const model = block->model;
        event->previous =
            model ? (model->objectValues.firstSlotValues[event->index >> 1] >> ((event->index & 1) * 4)) & 0xF : 0;
        value = event->value;
    }
    vehicleBlock_SetModelValue(block, event->index, value);
    return 0;
}

// 0x8251EB70. Type 35's record sets the block's state and plays its animation from the start; type 36's plays it
// as recorded.
void Replay_ApplyBlockAnimState(VehicleBlock* block, const ReplayRecord* record, const void* data)
{
    constexpr int32_t kStateEvent = 35;
    constexpr float kStoppedTime = 2.0f; // flt_820FF0B0
    const auto* const words = static_cast<const uint32_t*>(data);
    const auto state = static_cast<int32_t>(words[1]);
    vehicleBlock_SetAnimMode(block, 0);
    if (record->type != kStateEvent)
    {
        float time;
        float speed;
        std::memcpy(&time, &words[2], sizeof(time));
        std::memcpy(&speed, &words[3], sizeof(speed));
        vehicleBlock_PlayAnimStateWithSpeed(block, state, time, speed, static_cast<int32_t>(words[4]),
                                         static_cast<int32_t>(words[5]), 1);
    }
    else if (block->animMode != 3 && block->animMode != 1)
    {
        block->animState = state;
        block->holdsAnimState = 1;
        if (block->stateAnimations[state].animation)
        {
            const int32_t mode = state == 0 ? 0 : state == 2 ? block->closesBackwards != 0 : 1;
            vehicleBlock_PlayAnimation(block, &block->stateAnimations[state].animation, &block->stateAnimations[state].heldAsset, mode, 0.0f, 1.0f,
                                 0);
            LevelScript* const current = Level_CurrentScript();
            if (current && current->isRecording && !current->isReplay)
            {
                if (const ScriptHandle* const entry = ScriptHandles_Find(&current->handles, block, 0))
                {
                    const uint32_t event[3] = {entry->id, static_cast<uint32_t>(state), 1};
                    current->recorder->RecordEvent(current, kStateEvent, event);
                }
            }
        }
        else
        {
            if (block->animPlayer)
            {
                if (block->ownsAnimPlayer)
                {
                    delete block->animPlayer;
                    block->animPlayer = nullptr;
                }
                block->animation = nullptr;
            }
            if (state == 1 || state == 3 || (state > 3 && state <= 9))
                block->animStateTimeLeft = kStoppedTime;
        }
    }
    vehicleBlock_SetAnimMode(block, 3);
}

// 0x8251ED48. Type 35: going back, the previous record's state.
int32_t ReplayEvent_SetBlockAnimState(LevelScript* script, const ReplayRecord* record, void* data, int32_t)
{
    struct StateEvent
    {
        uint32_t id;
        int32_t state;                // 0x04
        uint32_t unk08;               // 0x08
        const ReplayRecord* previous; // 0x0C, 32 bits on the Xbox
    };
    const auto* const event = static_cast<const StateEvent*>(data);
    const ReplayObject* const object = ReplayObjects_FindById(script, event->id);
    if (!object)
        return 0;
    auto* const block = static_cast<VehicleBlock*>(object->key);
    if (!Reversing(script))
        Replay_ApplyBlockAnimState(block, record, data);
    else if (event->previous)
        Replay_ApplyBlockAnimState(block, event->previous, event->previous->payload);
    return 0;
}

// 0x8251EDB8. Type 36, as 35.
int32_t ReplayEvent_PlayBlockAnim(LevelScript* script, const ReplayRecord* record, void* data, int32_t)
{
    struct AnimEvent
    {
        uint32_t id;
        int32_t state;    // 0x04
        float time;       // 0x08
        float speed;      // 0x0C
        int32_t stopped;  // 0x10
        int32_t setTime;  // 0x14
        const ReplayRecord* previous; // 0x18, 32 bits on the Xbox
    };
    const auto* const event = static_cast<const AnimEvent*>(data);
    const ReplayObject* const object = ReplayObjects_FindById(script, event->id);
    if (!object)
        return 0;
    auto* const block = static_cast<VehicleBlock*>(object->key);
    if (!Reversing(script))
        Replay_ApplyBlockAnimState(block, record, data);
    else if (event->previous)
        Replay_ApplyBlockAnimState(block, event->previous, event->previous->payload);
    return 0;
}

namespace
{
// Types 47 and 48's: a water entry's settings from swellScale on, then a body layer as LevelWater_SetLayerLevel takes it.
struct WaterRecord
{
    uint8_t entry[0x11C];
    int32_t index; // 0x11C, the water's sheets entry
    int32_t layer; // 0x120
    float value;   // 0x124
    float value2;  // 0x128
    int32_t mode;  // 0x12C
};
} // namespace

// 0x8251EE28. Adds a water entry with the recorded settings, what it builds itself cleared. One without its textures,
// as denut's first replays have it, stays out.
int32_t ReplayEvent_AddWaterSheet(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr size_t kTextures = offsetof(LevelWaterSheet, textureAssets) - offsetof(LevelWaterSheet, swellScale);
    AssetId swell = 0;
    std::memcpy(&swell, static_cast<const uint8_t*>(data) + kTextures, sizeof(swell));
    const AssetKey key(swell);
    if (!swell || !FileManager_Contains(&key, 0xFF))
        return 0;
    LevelWater* const water = script->world->water;
    auto* const entry = static_cast<LevelWaterSheet*>(Array_Push(&water->sheets));
    std::memcpy(&entry->swellScale, data, sizeof(WaterRecord::entry));
    auto* const built = reinterpret_cast<uint8_t*>(&entry->isBuilt);
    std::memset(built, 0, reinterpret_cast<uint8_t*>(&entry->swellScale) - built);
    entry->index = static_cast<int32_t>(Array_Count(water->sheets)) - 1;
    return 0;
}

// 0x8251EF00. Sets the entry's body's layer.
int32_t ReplayEvent_SetWaterLayerLevel(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const event = static_cast<const WaterRecord*>(data);
    LevelWater* const water = script->world->water;
    if (event->index < 0 || event->index >= static_cast<int32_t>(Array_Count(water->sheets)))
        return 0;
    LevelWater_SetLayerLevel(water, LevelWater_FindBodyForSheet(water, event->index), event->layer, event->value,
                         event->value2, event->mode);
    return 0;
}

// 0x8251EE98. Sets the environment's lights with the id; going back, as the previous record had them.
int32_t ReplayEvent_SwitchLights(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    struct LightRecord
    {
        int32_t id;
        int32_t value;                // 0x04
        const ReplayRecord* previous; // 0x08, 32 bits on the Xbox
    };
    WorldEnvironment* const environment = script->world->environment;
    if (!environment)
        return 0;
    const auto* event = static_cast<const LightRecord*>(data);
    if (Reversing(script))
    {
        if (!event->previous)
            return 0;
        event = static_cast<const LightRecord*>(event->previous->payload);
    }
    WorldEnvironment_SwitchLights(environment, event->id, event->value);
    return 0;
}

// 0x8251EF80. Points the replay camera at the object's entity, or at none.
int32_t ReplayEvent_SetFollowedEntity(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    if (Reversing(script))
        return 0;
    const ReplayObject* const object = ReplayObjects_FindById(script, *static_cast<const uint32_t*>(data));
    script->followedEntity = object ? static_cast<Entity*>(object->key) : nullptr;
    return 0;
}

namespace
{
// Replay event 51's data.
struct IdEvent
{
    uint32_t id;
    const ReplayRecord* previous; // 0x04, 32 bits on the Xbox
};
} // namespace

// 0x8251F168. Sets followedInstead to the object's entity; going back to the first record, to none.
int32_t ReplayEvent_SetCameraTarget(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const IdEvent* const state = StateToApply<IdEvent>(script, data);
    if (!state)
    {
        script->followedInstead = nullptr;
        return 0;
    }
    if (const ReplayObject* const object = ReplayObjects_FindById(script, state->id))
        script->followedInstead = static_cast<Entity*>(object->key);
    return 0;
}

// 0x8251F028. Points ride at the object's entity while the record's flag is set.
int32_t ReplayEvent_SetRide(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    script->isRiding = 0;
    script->ride = nullptr;
    const FlagEvent* const state = StateToApply<FlagEvent>(script, data);
    if (!state || !state->value)
        return 0;
    if (const ReplayObject* const object = ReplayObjects_FindById(script, state->id))
    {
        script->isRiding = 1;
        script->ride = static_cast<Entity*>(object->key);
    }
    return 0;
}

namespace
{
constexpr int32_t kEffectKind = 10;
constexpr AssetId kNoEffectAsset = 232133; // what LevelScript_AddEffect records for no asset

// Record type 62's, as LevelScript_OnHandleAdded sends it.
struct EffectSpawnRecord
{
    uint32_t id;
    AssetId asset; // 0x04, the effect's asset, or 0 for one of the manager's own types
    uint8_t unk08[8];
    EffectSpawnBlockXbox params; // 0x10
    int32_t flags;  // 0x110
    AssetId colour; // 0x114, kNoEffectAsset for none
    float duration; // 0x118, 0 or less for none
    uint8_t ofType; // 0x11C, with no asset: spawn one of the manager's own, by type
    uint8_t unk11D[3];
    uint32_t type;    // 0x120
};

// Record types 63 and 64's: an effect of a model's, as LevelScript_RecordModelEffects sends it.
struct ModelEffectRecord
{
    uint32_t owner;
    int32_t path[3]; // 0x04, the attachment path from the owner's model to the effect's
    int32_t index;   // 0x10, the effect's place in its model's effects
    uint32_t id;     // 0x14
};

// Record type 65's.
struct RemoveEffectRecord
{
    uint32_t id;
    const ReplayRecord* previous; // 0x04, the spawn record; 32 bits on the Xbox
    uint8_t flagged;              // 0x08, whether the effect's isActive was set; the loader starts it at 1
};

// Runs the effect function with isChangingEffect set, so playback doesn't hold the effect's isActive.
void SetEffectFlag(LevelScript* script, void (*fn)(Effect*), void* effect)
{
    script->isChangingEffect = 1;
    fn(static_cast<Effect*>(effect));
    script->isChangingEffect = 0;
}
} // namespace

// 0x8251F678. Spawns the effect a type 62 record describes: from its asset, else of its type when ofType is set.
Effect* Replay_SpawnEventEffect(LevelScript* script, void* data)
{
    constexpr float kNoDuration = -1.0f; // flt_820FF2E8
    auto* const record = static_cast<EffectSpawnRecord*>(data);
    GameWorld* const world = script->world;
    EffectManager* const manager = world->effectManager;
    if (!manager)
        return nullptr;
    const float time = world->clock.time;
    EffectSpawnBlock params;
    if (!record->asset)
    {
        if (!record->ofType)
            return nullptr;
        EffectSpawnBlock_FromXbox(&record->params, &params);
        return EffectManager_CreateEffectOfType(manager, record->type, nullptr, &params, false, true, record->flags,
                                                time, nullptr, nullptr);
    }
    if (AssetMissing(record->asset))
        return nullptr;
    record->params.boneIndex = 0xFFFFFFFFu;
    EffectSpawnBlock_FromXbox(&record->params, &params);
    const bool hasColour = record->colour != kNoEffectAsset && !AssetMissing(record->colour);
    const AssetId* const colour = hasColour ? &record->colour : nullptr;
    if (record->duration > 0.0f)
        return Effect_Spawn(manager, &record->asset, &params, false, record->flags, colour, time, record->duration, 0, 0);
    return Effect_Spawn(manager, &record->asset, &params, true, record->flags, colour, time, kNoDuration, 0, 0);
}

// 0x8251F7A8. Spawns the record's effect as a replay object; going back, removes it.
int32_t ReplayEvent_SpawnEffect(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const uint32_t id = static_cast<const EffectSpawnRecord*>(data)->id;
    if (Reversing(script))
    {
        const ReplayObject* const object = ReplayObjects_FindById(script, id);
        if (!object)
            return 0;
        auto* const effect = static_cast<Effect*>(object->key);
        ReplayObjects_Destroy(script, id);
        if (EffectManager* const manager = script->world->effectManager)
            EffectManager_RemoveEffect(manager, effect);
        return 0;
    }
    Effect* const effect = Replay_SpawnEventEffect(script, data);
    if (!effect)
        return 0;
    if (ReplayObject* const object = ReplayObjects_Create(script, kEffectKind, id, effect, 0))
    {
        ReplayObjects_InitKeyBuffer(object);
        object->isShown = 1;
    }
    return 0;
}

// 0x8251F4F8. Makes a replay object of an effect of the owner's model, an entity's when entity is set, else a
// vehicle block's; only going forward, and only once per id.
void Replay_AddModelEffect(LevelScript* script, uint32_t id, uint32_t ownerId, bool entity, int32_t index,
                                     const int32_t* path)
{
    if (Reversing(script) || ReplayObjects_FindById(script, id))
        return;
    const ReplayObject* const owner = ReplayObjects_FindById(script, ownerId);
    if (!owner)
        return;
    ModelInstance* const root = entity ? reinterpret_cast<ModelInstance*>(static_cast<Entity*>(owner->key)->model)
                                       : static_cast<VehicleBlock*>(owner->key)->model;
    ModelInstance* model = nullptr;
    ModelInstanceAttachment* attachment = nullptr;
    if (!root || !ModelInstance_FollowAttachmentPath(root, path, &model, &attachment))
        return;
    Effect** const effects = model->effects.effects;
    if (!effects || index >= static_cast<int32_t>(model->effects.effectCount) || !effects[index])
        return;
    // The Xbox initialises the key buffer of a null object when Create fails.
    if (ReplayObject* const object = ReplayObjects_Create(script, kEffectKind, id, effects[index], 0))
    {
        ReplayObjects_InitKeyBuffer(object);
        object->isShown = 0;
    }
}

// 0x8251F5F8
int32_t ReplayEvent_AddEntityEffect(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const ModelEffectRecord*>(data);
    Replay_AddModelEffect(script, record->id, record->owner, true, record->index, record->path);
    return 0;
}

// 0x8251F638
int32_t ReplayEvent_AddBlockEffect(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const ModelEffectRecord*>(data);
    Replay_AddModelEffect(script, record->id, record->owner, false, record->index, record->path);
    return 0;
}

// 0x8251F858. Removes an effect event 62 spawned, keeping whether its isActive was set; going back, spawns it again
// from the spawn record.
int32_t ReplayEvent_RemoveEffect(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    auto* const record = static_cast<RemoveEffectRecord*>(data);
    if (!Reversing(script))
    {
        const ReplayObject* const object = ReplayObjects_FindById(script, record->id);
        if (!object || !object->isShown)
            return 0;
        auto* const effect = static_cast<Effect*>(object->key);
        record->flagged = effect->isActive != 0;
        ReplayObjects_Destroy(script, record->id);
        if (EffectManager* const manager = script->world->effectManager)
            EffectManager_RemoveEffect(manager, effect);
        return 0;
    }
    if (!record->previous)
        return 0;
    void* const spawn = record->previous->payload;
    Effect* const effect = Replay_SpawnEventEffect(script, spawn);
    if (!effect)
        return 0;
    ReplayObject* const object =
        ReplayObjects_Create(script, kEffectKind, static_cast<const EffectSpawnRecord*>(spawn)->id, effect, 0);
    if (!object)
        return 0;
    ReplayObjects_InitKeyBuffer(object);
    object->isShown = 1;
    if (record->flagged && script->world->effectManager)
        SetEffectFlag(script, Effect_Activate, object->key);
    return 0;
}

// 0x8251F968. Sets the effect's isActive; going back, clears it.
int32_t ReplayEvent_ActivateEffect(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const ReplayObject* const object = ReplayObjects_FindById(script, *static_cast<const uint32_t*>(data));
    if (object)
        SetEffectFlag(script, Reversing(script) ? Effect_Deactivate : Effect_Activate, object->key);
    return 0;
}

// 0x8251FA70. Hands the effect's instance the parameter's value. Going back, only parameters 4, 7, 9, 10, 11, 14
// and 20, and 7 only with a value between 0 and 3.
void Replay_ApplyEffectParam(LevelScript* script, uint32_t id, int32_t param, uintptr_t value)
{
    constexpr int32_t kTimedParam = 7;
    constexpr float kTimedMax = 3.0f;
    const bool reversing = Reversing(script);
    if (reversing && param != 4 && param != 9 && param != 10 && param != 11 && param != 14 && param != 20 &&
        param != kTimedParam)
        return;
    const ReplayObject* const object = ReplayObjects_FindById(script, id);
    if (!object || !script->world->effectManager)
        return;
    EffectInstance* const target = static_cast<Effect*>(object->key)->instance;
    if (!target)
        return;
    if (param == kTimedParam && reversing)
    {
        float time;
        const auto bits = static_cast<uint32_t>(value);
        std::memcpy(&time, &bits, sizeof(time));
        if (!(time > 0.0f && time < kTimedMax))
            return;
    }
    target->SetParameter(param, value);
}

namespace
{
// Record types 68 to 71's: an effect's id, a parameter, and the value's bytes.
struct EffectParamRecord
{
    uint32_t id;
    int32_t param;     // 0x04
    uint8_t value[32]; // 0x08, as long as the type's record
};

// Hands the parameter a pointer to a copy of the record's first bytes; the Xbox copies 16 for type 68's 4.
template <size_t Size>
void SetEffectParamBlock(LevelScript* script, const void* data)
{
    const auto* const record = static_cast<const EffectParamRecord*>(data);
    alignas(16) uint8_t block[Size];
    std::memcpy(block, record->value, Size);
    Replay_ApplyEffectParam(script, record->id, record->param, reinterpret_cast<uintptr_t>(block));
}
} // namespace

// 0x8251FB68
int32_t ReplayEvent_SetEffectParamToShortBlock(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    SetEffectParamBlock<0x10>(script, data);
    return 0;
}

// 0x8251FC58
int32_t ReplayEvent_SetEffectParamToLongBlock(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    SetEffectParamBlock<0x20>(script, data);
    return 0;
}

// 0x8251FBC8
int32_t ReplayEvent_SetEffectParamToNull(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const EffectParamRecord*>(data);
    Replay_ApplyEffectParam(script, record->id, record->param, 0);
    return 0;
}

// 0x8251FC00. Hands the parameter the record's word, read a byte at a time.
int32_t ReplayEvent_SetEffectParamToWord(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const EffectParamRecord*>(data);
    uint32_t word;
    std::memcpy(&word, record->value, sizeof(word));
    Replay_ApplyEffectParam(script, record->id, record->param, word);
    return 0;
}

namespace
{
// Record types 72 and 73's: a bone of the owner's model to pose as a replay object.
struct BoneRecord
{
    uint32_t id;
    uint32_t owner; // 0x04
    int32_t bone;   // 0x08
    uint8_t scale;  // 0x0C, type 73's: the keys' position is a scale
};

// Record type 74's.
struct BoneBlendRecord
{
    uint32_t id;
    float value;    // 0x04
    float previous; // 0x08, the value it replaced; the loader starts it at -1
};

void* BoneKey(const ReplayObject* owner, int32_t bone)
{
    return reinterpret_cast<void*>(static_cast<uintptr_t>((owner->id << 8) + bone));
}
} // namespace

// 0x8251F308. Makes a replay object posing a bone of the owner entity's model, once per id.
int32_t ReplayEvent_AddEntityBone(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kKind = 9;
    constexpr float kBlend = 0.0001f; // under kind11's 0.001: the keys scale the bone
    const auto* const record = static_cast<const BoneRecord*>(data);
    if (ReplayObjects_FindById(script, record->id))
        return 0;
    const ReplayObject* const owner = ReplayObjects_FindById(script, record->owner);
    if (!owner)
        return 0;
    auto* const entity = static_cast<Entity*>(owner->key);
    if (!entity->model || record->bone >= ModelInstance_GetBoneCount(entity->model))
        return 0;
    ReplayObject* const object = ReplayObjects_Create(script, kKind, record->id, BoneKey(owner, record->bone), 1);
    if (!object)
        return 0;
    ReplayObjects_InitKeyBuffer(object);
    object->entityBone.bone = static_cast<uint32_t>(record->bone);
    object->entityBone.scale = kBlend;
    object->entityBone.entity = entity;
    return 0;
}

// 0x8251F1E0. Makes a replay object posing a bone of the owner vehicle block's model, once per id. The Xbox's
// check of the block's model tests the address of its boneSlots, which is never null.
int32_t ReplayEvent_AddBlockBone(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kKind = 8;
    const auto* const record = static_cast<const BoneRecord*>(data);
    if (ReplayObjects_FindById(script, record->id))
        return 0;
    const ReplayObject* const owner = ReplayObjects_FindById(script, record->owner);
    if (!owner)
        return 0;
    ReplayObject* const object = ReplayObjects_Create(script, kKind, record->id, BoneKey(owner, record->bone), 1);
    if (!object)
        return 0;
    ReplayObjects_InitKeyBuffer(object);
    object->blockBone.bone = static_cast<uint32_t>(record->bone);
    object->blockBone.block = static_cast<VehicleBlock*>(owner->key);
    object->blockBone.givesScale = record->scale;
    return 0;
}

// 0x8251F280. Sets a posed bone's blend, keeping the one it replaces to put back going back.
int32_t ReplayEvent_SetEntityBoneScale(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    auto* const record = static_cast<BoneBlendRecord*>(data);
    ReplayObject* const object = ReplayObjects_FindById(script, record->id);
    if (!object)
        return 0;
    if (Reversing(script))
    {
        object->entityBone.scale = record->previous < 0.0f ? record->value : record->previous;
        return 0;
    }
    record->previous = object->entityBone.scale;
    object->entityBone.scale = record->value;
    return 0;
}

// 0x8251F3B8. Sets the world's sky entries as a keyframe recorded them, skipping those with no model.
int32_t ReplayEvent_SetSkyModels(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    // As a keyframe records them.
    struct SkyRecord
    {
        AssetId model;
        float scale;
        float angleRates[3]; // 0x14, 0x08
        uint32_t staysAtOrigin;      // 0x14
        uint32_t unk28;      // 0x18
        int32_t marksStencil;       // 0x1C
    };
    const auto* const entries = static_cast<const SkyRecord*>(data);
    SkyModels* const sky = script->world->skyModels;
    for (int32_t i = 0; i < 4; ++i)
    {
        const SkyRecord& entry = entries[i];
        if (!entry.model || AssetMissing(entry.model))
            continue;
        SkyModels_SetModel(sky, i, &entry.model, entry.scale, entry.marksStencil);
        SkyModels_SetSpinRates(sky, i, entry.angleRates);
        sky->models[i].staysAtOrigin = entry.staysAtOrigin;
        sky->models[i].unk28 = entry.unk28;
    }
    return 0;
}

// 0x8251FCB8. Loads the script asset and pushes it on the world's script stack.
int32_t ReplayEvent_PushWorldScript(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const id = static_cast<const AssetId*>(data);
    if (!*id)
        return 0;
    void* const asset = Asset_Get(id, 0);
    if (!asset)
        return 0;
    GameWorld* const world = script->world;
    World_PushScript(world, asset, 1);
    WorldScriptRequests_NoteStartedScript(&world->scriptRequests, asset, id);
    return 0;
}

// 0x8251FD30. Loads the bundle, from storage when it's one of the two DLC bundles.
int32_t ReplayEvent_LoadAssetBundle(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const id = static_cast<const AssetId*>(data);
    if (!*id)
        return 0;
    const AssetId garage = AssetId_FromName("aid_bundle_banjoxdlc_garage", 0);
    const AssetId sdtdlc = AssetId_FromName("aid_bundle_banjoxdlc_sdtdlc", 0);
    const bool fromStorage = Movie_SameAsset(id, &garage) || Movie_SameAsset(id, &sdtdlc);
    AssetBundle_Load(&script->world->bundles, id, true, fromStorage, false);
    return 0;
}

// 0x8251FDE0
int32_t ReplayEvent_LoadAssetBundleStream(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const id = static_cast<const AssetId*>(data);
    if (*id)
        AssetBundle_LoadStream(&script->world->bundles, id, true);
    return 0;
}

// 0x82520308. Makes the world's decal shader entry of the record's type unless it has one.
int32_t ReplayEvent_CreateDecalSet(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    // As VolumetricDecals_CreateSet records it.
    const auto* const record = static_cast<const AssetId*>(data);
    GameWorld* const world = script->world;
    const uint32_t type = record[0];
    for (const VolumetricDecalSet* entry = world->decalEntries; entry; entry = entry->next)
    {
        if (entry->type == type)
            return 0;
    }
    if (!AssetPresent(record[1]) || !AssetPresent(record[2]) || AssetMissing(record[3]) || AssetMissing(record[4]))
        return 0;
    VolumetricDecals_CreateSet(world, &record[1], &record[2], &record[3], &record[4], type);
    return 0;
}

// 0x82520368. Adds the record's decal going forward, its time made relative to the replay's.
int32_t ReplayEvent_AddDecal(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    // As VolumetricDecals_RecordDecal records it.
    struct DecalRecord
    {
        float matrix[16];
        uint32_t type; // 0x40
        float sizeX;   // 0x70
        float sizeY;   // 0x74
        float sizeZ;   // 0x78
        float strength; // 0x68, 0x50
        float time;
        float lifetime;       // 0x64
        float fadeInShare;    // 0x6C
        float startGrowth;    // 0x80, 0x60
        uint8_t growsWithAge; // 0x7C
    };
    if (Reversing(script))
        return 0;
    const auto* const record = static_cast<const DecalRecord*>(data);
    GameWorld* const world = script->world;
    VolumetricDecalSet* const entry = VolumetricDecals_GetOrCreateSet(world, record->type);
    if (!entry)
        return 0;
    const float time = (record->time - script->replayTime) + world->clock.time;
    VolumetricDecalSet_AddDecal(entry, record->matrix, record->sizeX, record->sizeY, record->sizeZ, record->strength,
                                  time, record->lifetime, record->fadeInShare, record->startGrowth, record->growsWithAge);
    return 0;
}

namespace
{
constexpr int32_t kShowEvent = 88;

// Shows or hides an entity object for playback to apply, but not a kind 5 one.
void SetObjectShown(LevelScript* script, uint32_t id, bool shown)
{
    constexpr int32_t kSkippedKind = 5;
    ReplayObject* const object = ReplayObjects_FindById(script, id);
    if (!object || object->kind == kSkippedKind)
        return;
    object->isShown = shown;
    object->shownChanged = 1;
}
} // namespace

// 0x825216A0. Hides the object; going back, shows it again when the record before was an event 88 or there was none.
int32_t ReplayEvent_HideObject(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    struct HideRecord
    {
        uint32_t id;
        uint32_t unk04;
        const ReplayRecord* previous; // 0x08, 32 bits on the Xbox
    };
    const auto* const record = static_cast<const HideRecord*>(data);
    const bool shown = Reversing(script) && (!record->previous || record->previous->type == kShowEvent);
    SetObjectShown(script, record->id, shown);
    return 0;
}

// 0x82521600. Shows the object; going back, keeps it shown only when the record before was an event 88 too.
int32_t ReplayEvent_ShowObject(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const IdEvent*>(data);
    const bool shown = !Reversing(script) || (record->previous && record->previous->type == kShowEvent);
    SetObjectShown(script, record->id, shown);
    return 0;
}

// 0x82521380. Sends the gate object the recorded state for the first player, once the session has one; going
// back, the state before, or 0.
int32_t ReplayEvent_SetGateState(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    if (!g_session.hasFirstPlayer)
        return 0;
    const auto* const record = static_cast<const WordEvent*>(data);
    const ReplayObject* const object = ReplayObjects_FindById(script, record->id);
    if (!object)
        return 0;
    const WordEvent* const state = StateToApply<WordEvent>(script, data);
    WorldMessageGateState message;
    WorldMessage_Init(&message, kObjMsgBanjoAvatarGateChangeState);
    message.playerSlot = Player_SlotFromController(g_session.players[0]);
    message.state = state ? static_cast<int32_t>(state->value) : 0;
    static_cast<WorldActorObject*>(object->key)->HandleMessage(&message);
    return 0;
}

// 0x8251A050. Makes a kind 23 object for an entry of the owner entity's ragdoll, once per id.
int32_t ReplayEvent_AddRagdollBody(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kKind = 23;
    // As ScriptHandleKind_RecordMrPatchKeyframe records it.
    struct EntryRecord
    {
        uint32_t id;
        uint32_t owner;
        uint32_t value; // the entry's entryNumber
    };
    const auto* const record = static_cast<const EntryRecord*>(data);
    if (ReplayObjects_FindById(script, record->id))
        return 0;
    const ReplayObject* const owner = ReplayObjects_FindById(script, record->owner);
    if (!owner)
        return 0;
    auto* const entity = static_cast<Entity*>(owner->key);
    ReplayObject* const object = ReplayObjects_Create(script, kKind, record->id, nullptr, 0);
    if (!object)
        return 0;
    ReplayObjects_InitKeyBuffer(object);
    object->ragdollBody.entity = entity;
    object->ragdollBody.bodyIndex = -1;
    object->ragdollBody.bodyBone = record->value;
    if (const EntityRagdoll* const list = entity->ragdoll)
    {
        const uint32_t* const map = list->ragdoll->replayNumbers;
        object->ragdollBody.bodyIndex = static_cast<int32_t>(map ? map[record->value] : record->value);
    }
    return 0;
}

// 0x82523220. Pairs the shown row with its nearest neighbour for the two-row display: shownRows[1] gets the row
// placed above it, or with no position shownRows[0] keeps it and shownRows[1] the closest row.
void Replay_PickShownRows(LevelScript* script)
{
    constexpr int32_t kRows = 8;
    constexpr int32_t kStart = 10;
    const int32_t self = script->ownRow;
    const LevelScriptScoreRow* const rows = script->scoreRows;
    const auto position = [&](int32_t row) { return static_cast<uint32_t>(rows[row].place); };
    script->shownRows[0] = -1;
    script->shownRows[1] = -1;
    int32_t best = kStart;
    if (rows[self].place)
    {
        script->shownRows[1] = self;
        for (int32_t i = 0; i < kRows; ++i)
        {
            if (!rows[i].isUsed || i == self || position(i) >= position(self))
                continue;
            // The difference is negative here, so the last such row wins.
            const auto difference = static_cast<int32_t>(position(i) - position(self));
            if (difference < best)
            {
                script->shownRows[0] = i;
                best = std::abs(difference);
            }
        }
        return;
    }
    script->shownRows[0] = self;
    for (int32_t i = 0; i < kRows; ++i)
    {
        if (!rows[i].isUsed || i == self)
            continue;
        const int32_t difference = std::abs(rows[i].place - rows[self].place);
        if (difference < best)
        {
            best = difference;
            script->shownRows[1] = i;
        }
    }
}

// 0x82523110. As Replay_PickShownRows for the shown row's scoreCurves entry, into shownCurves.
void Replay_PickShownCurves(LevelScript* script)
{
    constexpr uint32_t kCurves = 2;
    constexpr int32_t kStart = 10;
    const uint32_t self = script->scoreRows[script->ownRow].curveIndex;
    script->shownCurves[0] = -1;
    script->shownCurves[1] = -1;
    if (self >= kCurves)
        return;
    const LevelScriptScoreCurve* const curves = script->scoreCurves;
    const auto position = [&](uint32_t curve) { return static_cast<uint32_t>(curves[curve].place); };
    int32_t best = kStart;
    if (curves[self].place)
    {
        script->shownCurves[1] = static_cast<int32_t>(self);
        for (uint32_t i = 0; i < kCurves; ++i)
        {
            if (i == self || position(i) >= position(self))
                continue;
            const auto difference = static_cast<int32_t>(position(i) - position(self));
            if (difference < best)
            {
                script->shownCurves[0] = static_cast<int32_t>(i);
                best = std::abs(difference);
            }
        }
        return;
    }
    script->shownCurves[0] = static_cast<int32_t>(self);
    for (uint32_t i = 0; i < kCurves; ++i)
    {
        if (i == self)
            continue;
        const int32_t difference = std::abs(curves[i].place - curves[self].place);
        if (difference < best)
        {
            best = difference;
            script->shownCurves[1] = static_cast<int32_t>(i);
        }
    }
}

namespace
{
// Re-pairs the score display's rows when it shows two: by curve with showsSides set, else by row.
void PairScoreRows(LevelScript* script)
{
    if (!script->showsTwoRows)
        return;
    if (script->showsSides)
        Replay_PickShownCurves(script);
    else
        Replay_PickShownRows(script);
}

// The record the score setup events carry; 56-byte rows and 260-byte curves on the Xbox too.
struct ScoreSetupRow
{
    int32_t id;          // the replay object whose entity the row follows, or negative
    uint8_t shown;
    uint8_t pad05[3];
    uint32_t curve;      // 0x08
    uint32_t colour;     // 0x0C
    char16_t name[0x10]; // 0x10
    uint64_t xuid;       // 0x30
};
struct ScoreSetupCurve
{
    uint32_t colour;
    char16_t name[0x80];
};
struct ScoreSetup
{
    uint8_t used;
    uint8_t twoRows;   // 0x01, to showsTwoRows
    uint8_t byCurve;   // 0x02, to showsSides
    uint8_t pad03;
    int32_t shownRow;  // 0x04, to ownRow
    ScoreSetupRow rows[8];      // 0x08
    ScoreSetupCurve curves[2];  // 0x1C8
};

// Replay event 96's older record: 48-byte rows with a 15-character name and no XUID.
struct ScoreSetupRowV1
{
    int32_t id;
    uint8_t shown;
    uint8_t pad05[3];
    uint32_t curve;
    uint32_t colour;
    char16_t name[0x10];
};
struct ScoreSetupV1
{
    uint8_t used;
    uint8_t twoRows;
    uint8_t byCurve;
    uint8_t pad03;
    int32_t shownRow;
    ScoreSetupRowV1 rows[8];    // 0x08
    ScoreSetupCurve curves[2];  // 0x188
};

// The Xbox narrows with sprintf_s's "%S"; characters past Latin-1 become '?' here.
std::string NarrowName(const char16_t* name)
{
    std::string text;
    for (; *name; ++name)
        text.push_back(*name < 0x100 ? static_cast<char>(*name) : '?');
    return text;
}
} // namespace

// 0x825218B8. Sets up the score display from the record once its shown row is used: the rows with their profiles
// and name scenes, and the curves; then pairs the rows and shows the controls' button bar if it's up.
int32_t Replay_SetUpScoreDisplay(LevelScript* script, const void* data)
{
    constexpr int32_t kRows = 8;
    constexpr int32_t kCurves = 2;
    constexpr int32_t kPlayerTextScene = 23;
    const auto* const setup = static_cast<const ScoreSetup*>(data);
    // The Xbox doesn't bound the shown row from above.
    if (setup->shownRow < 0 || setup->shownRow >= kRows || !setup->rows[setup->shownRow].shown)
        return 0;
    script->hasGame = setup->used;
    script->showsSides = setup->byCurve;
    script->showsTwoRows = setup->twoRows;
    script->ownRow = setup->shownRow;
    for (int32_t i = 0; i < kRows; ++i)
    {
        const ScoreSetupRow& source = setup->rows[i];
        LevelScriptScoreRow& row = script->scoreRows[i];
        row.isUsed = source.shown;
        row.curveIndex = source.curve;
        row.place = i;
        row.score = 0;
        row.medal = 0;
        row.fillColour = source.colour;
        row.entity = nullptr;
        row.entityIsShown = 0;
        if (!source.shown)
        {
            WString_CopyS(row.name, 0x10, u"");
            continue;
        }
        WString_CopyS(row.name, 0x10, source.name);
        row.xuid = source.xuid;
        if (row.isUsed && !row.profile)
        {
            const ProfileCreateArg arg = {};
            const std::string name = NarrowName(row.name);
            if (source.xuid)
            {
                row.profile = Profile_AcquireRemote(name, &row.xuid, 4, &arg);
                row.profile->remoteHasGamercard = 1;
            }
            else
            {
                row.profile = Profile_CreateNamedLocal(name, 4);
            }
        }
        if (source.id >= 0)
        {
            if (ReplayObject* const object = ReplayObjects_FindById(script, static_cast<uint32_t>(source.id)))
            {
                row.entityIsShown = 1;
                row.entity = static_cast<Entity*>(object->key);
            }
        }
        if (!script->showsTwoRows || !g_session.hasFirstPlayer || !row.entity || row.nameScene != kNoScene)
            continue;
        Profile* const player = g_session.players[0];
        const MPPlayerTextParams params{nullptr, Player_SlotFromController(player), row.entity};
        row.nameScene = App_OpenScene(g_app, kPlayerTextScene, &params, static_cast<uint32_t>(player->padIndex),
                                  reinterpret_cast<uintptr_t>(row.entity), 0, 0, 0, 0);
        if (row.nameScene == kNoScene)
            continue;
        const std::string name = NarrowName(row.name);
        if (UIScene* const scene = App_FindSceneInstance(g_app->sceneTable, row.nameScene))
            MPPlayerText_SetNameAndColour(static_cast<MPPlayerText*>(scene), name.c_str(), row.fillColour);
    }
    for (int32_t i = 0; i < kCurves; ++i)
    {
        LevelScriptScoreCurve& curve = script->scoreCurves[i];
        curve.place = i;
        curve.fillColour = setup->curves[i].colour;
        curve.scoreCurve = {};
        WString_CopyS(curve.name, 0x80, setup->curves[i].name);
    }
    PairScoreRows(script);
    script->scoresAreSetUp = 1;
    if (script->showsButtonBar)
        Replay_ShowControlsButtonBar(script);
    return 0;
}

// 0x82521C10. The older score setup: converts it to the current record first.
int32_t ReplayEvent_SetUpScoresFromOldRecord(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const old = static_cast<const ScoreSetupV1*>(data);
    ScoreSetup setup;
    setup.used = old->used;
    setup.twoRows = old->twoRows;
    setup.byCurve = old->byCurve;
    setup.shownRow = old->shownRow;
    for (int32_t i = 0; i < 8; ++i)
    {
        const ScoreSetupRowV1& source = old->rows[i];
        ScoreSetupRow& row = setup.rows[i];
        row.xuid = 0;
        row.id = source.id;
        row.shown = source.shown;
        row.curve = source.curve;
        row.colour = source.colour;
        WString_CopyN(row.name, 0x10, source.name, 15);
    }
    for (int32_t i = 0; i < 2; ++i)
    {
        setup.curves[i].colour = old->curves[i].colour;
        WString_CopyN(setup.curves[i].name, 0x80, old->curves[i].name, 127);
    }
    if (!setup.used)
        return 0;
    return Replay_SetUpScoreDisplay(script, &setup);
}

// 0x82521D08
int32_t ReplayEvent_SetUpScores(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    if (!*static_cast<const uint8_t*>(data))
        return 0;
    return Replay_SetUpScoreDisplay(script, data);
}

// 0x82522648. Shows the session's first player the score and time award a keyframe recorded (see
// LevelScript_RecordScoreTimeAward) while playing forward, and tints the score with the record's colour.
int32_t ReplayEvent_ShowScoreTimeAward(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    struct AwardRecord
    {
        uint32_t colour; // RGBA, or kNoColour
        uint32_t unused;
        uint32_t score; // 0x08
        float time;     // 0x0C
        uint32_t timeUpKind;
        uint32_t showsTime;       // 0x14
        uint32_t showsScore;      // 0x18
        uint32_t showsRanking;    // 0x1C
        uint32_t scoreIsPosition; // 0x20
        uint32_t showsHealth;     // 0x24
        uint32_t rankMode;        // 0x28
        uint32_t barValues[4];    // 0x2C
        uint32_t lowerIsBetter;
        uint32_t online; // 0x40
    };
    constexpr uint32_t kNoColour = 232133;
    static constexpr int32_t kZero = 0; // dword_82108278
    if (!g_session.hasFirstPlayer || script->speed < 0.0f)
        return 0;
    const auto* const event = static_cast<const AwardRecord*>(data);
    Profile* const player = g_session.players[0];
    IngameView_ShowScoreTimeAward(player, event->showsTime, event->showsScore, event->showsRanking, event->scoreIsPosition, event->showsHealth, &kZero,
                                  event->rankMode, event->score, event->time, event->timeUpKind, event->barValues, event->lowerIsBetter,
                                  event->online);
    if (event->colour != kNoColour)
    {
        if (UIScene* const scene = IngameView_GetChallengeScoreTimeScene(g_app->layoutStack, player))
            XuiElement_SetTextColor(&static_cast<ChalScoreTime*>(scene)->elements[2], event->colour);
    }
    script->scoreSceneIsMade = 1;
    return 0;
}

// 0x82521D28. Sets the curve of the time shown over the replay's, while the score display is used.
int32_t ReplayEvent_SetShownTime(LevelScript* script, const ReplayRecord* record, void* data, int32_t)
{
    struct TimeRecord
    {
        float value;
        const ReplayRecord* previous; // 32 bits on the Xbox
        const ReplayRecord* next;
    };
    if (script->scoresAreSetUp)
        SetCurve(script, &script->timeCurve, record, static_cast<const TimeRecord*>(data));
    return 0;
}

// 0x82521DC0. Sets a score curve's values, while the score display is used.
int32_t ReplayEvent_SetSideScore(LevelScript* script, const ReplayRecord* record, void* data, int32_t)
{
    struct ScoreRecord
    {
        uint32_t index;
        int32_t value;                // 0x04
        const ReplayRecord* previous; // 0x08, 32 bits on the Xbox
        const ReplayRecord* next;
    };
    const auto* const event = static_cast<const ScoreRecord*>(data);
    if (script->scoresAreSetUp)
        SetCurve(script, &script->scoreCurves[event->index].scoreCurve, record, event);
    return 0;
}

// 0x82521EF8. Sets a score curve's position, then re-pairs the rows.
int32_t ReplayEvent_SetSidePlace(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    struct PositionRecord
    {
        uint32_t index;
        int32_t value;                // 0x04
        const ReplayRecord* previous; // 0x08, 32 bits on the Xbox
    };
    if (!script->scoresAreSetUp)
        return 0;
    const auto* const event = static_cast<const PositionRecord*>(data);
    if (const PositionRecord* const state = StateToApply<PositionRecord>(script, data))
        script->scoreCurves[event->index].place = state->value;
    PairScoreRows(script);
    return 0;
}

// 0x82521FB8. Sets a score row's medal and position, then re-pairs the rows.
int32_t ReplayEvent_SetPlayerMedalAndPlace(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    struct RowRecord
    {
        uint32_t index;
        uint32_t medal;               // 0x04
        int32_t position;             // 0x08
        const ReplayRecord* previous; // 0x0C, 32 bits on the Xbox
    };
    if (!script->scoresAreSetUp)
        return 0;
    const auto* const event = static_cast<const RowRecord*>(data);
    if (const RowRecord* const state = StateToApply<RowRecord>(script, data))
    {
        LevelScriptScoreRow& row = script->scoreRows[event->index];
        row.place = state->position;
        row.medal = state->medal;
    }
    PairScoreRows(script);
    return 0;
}

// 0x825225A8. Sets the replay's end entries and sidePlacesAndScores as a keyframe recorded them; hasResults is raised
// by any entry with hasResult set.
int32_t ReplayEvent_SetResults(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    struct EndRecord
    {
        struct
        {
            uint8_t hasResult; // 0x00
            uint8_t unk01[3];
            int32_t place; // 0x04
            int32_t score; // 0x08
            float time;    // 0x0C
            uint8_t hasFinished;
            uint8_t isInRound;
            uint8_t unk12[2];
        } entries[8];
        int32_t sideResults[4]; // 0x182C, 0xA0
    };
    const auto* const record = static_cast<const EndRecord*>(data);
    for (int i = 0; i < 8; ++i)
    {
        LevelScriptEndEntry& entry = script->results[i];
        const auto& source = record->entries[i];
        entry.hasResult = source.hasResult;
        entry.place = source.place;
        entry.score = source.score;
        entry.time = source.time;
        entry.hasFinished = source.hasFinished;
        entry.isInRound = source.isInRound;
        script->hasResults = script->hasResults || source.hasResult;
    }
    for (int i = 0; i < 4; ++i)
        script->sidePlacesAndScores[i] = record->sideResults[i];
    return 0;
}

namespace
{
constexpr int32_t kTransitionBeginEvent = 103;
constexpr int32_t kTransitionEndEvent = 104;

// Drops the replay's hold on the transition; the last of the script's holds releases the transition's too.
void ReleaseTransition(LevelScript* script)
{
    if (script->transitionHoldCount <= 0)
        return;
    if (--script->transitionHoldCount == 0 && g_transitionHolds-- == 1)
        Transitions_RestoreAfterHold();
}

// Record types 103 and 104's: a byte, then the linked records.
struct TransitionRecord
{
    uint8_t unk00;
    uint8_t unk01[3];
    const ReplayRecord* endRecord;   // 0x04, type 103's: its type 104; 32 bits on the Xbox
    const ReplayRecord* beginRecord; // 0x08, type 104's: its type 103
};
} // namespace

// 0x82521740. Starts a held transition when the record has its end; going back, drops the hold.
int32_t ReplayEvent_TransitionBegin(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const TransitionRecord*>(data);
    if (!record->endRecord || record->endRecord->type != kTransitionEndEvent)
        return 0;
    if (Reversing(script))
    {
        ReleaseTransition(script);
        return 0;
    }
    Transitions_Begin(0, 0);
    ++script->transitionHoldCount;
    return 0;
}

// 0x825217E8. Drops the hold its begin took; going back from a second in, starts the transition again.
int32_t ReplayEvent_TransitionEnd(LevelScript* script, const ReplayRecord* event, void* data, int32_t)
{
    constexpr float kMinTime = 1.0f;
    constexpr float kRestartTime = 10.0f;
    const auto* const record = static_cast<const TransitionRecord*>(data);
    if (!record->beginRecord || record->beginRecord->type != kTransitionBeginEvent)
        return 0;
    if (!Reversing(script))
    {
        ReleaseTransition(script);
        return 0;
    }
    if (event->time < kMinTime)
        return 0;
    Transitions_Begin(0, 0);
    g_jiggyWallSpeed = kRestartTime;
    ++script->transitionHoldCount;
    return 0;
}

// 0x82524218. Whether the model is one of the four note models.
bool Asset_IsNoteModel(const AssetId* id)
{
    static const AssetId notes[4] = {
        AssetId_FromName("aid_model_banjox_objects_note", 0),       // dword_82E29624
        AssetId_FromName("aid_model_banjox_objects_bronzenote", 0), // dword_82E29628
        AssetId_FromName("aid_model_banjox_objects_silvernote", 0), // dword_82E2962C
        AssetId_FromName("aid_model_banjox_objects_goldnote", 0),   // dword_82E29630
    };
    for (const AssetId& note : notes)
    {
        if (Movie_SameAsset(id, &note))
            return true;
    }
    return false;
}

namespace
{
// Record type 105's.
struct ObjectSpawnRecord
{
    uint32_t id;
    AssetId model;  // 0x04
    uint8_t unk08[8];
    Vec4 position;  // 0x10
    Vec4 rotation;  // 0x20
    float tint[3];  // 0x30
    uint8_t unk3C[0x14];
    uint32_t owner; // 0x50, the object it goes with
    uint8_t unk54[0xC];
};
} // namespace

// 0x8251FFE8. Spawns a default avatar class object with the record's model, place, angles and tint, kept as a kind
// 15 object turned by g_replaySpinRotation too when it's a note.
Entity* Replay_SpawnEventObject(LevelScript* script, const void* data)
{
    constexpr int32_t kKind = 15;
    constexpr float kFlat = 0.000001f;
    const auto* const record = static_cast<const ObjectSpawnRecord*>(data);
    if (AssetMissing(record->model))
        return nullptr;
    const float x = record->rotation.x;
    const float y = record->rotation.y;
    const float z = record->rotation.z;
    const float w = record->rotation.w;
    const float sinPitch = (z * 2.0f) * y - w * (x * 2.0f);
    const float a = w * (y * 2.0f) + (z * 2.0f) * x;
    const float b = 1.0f - (y * (y * 2.0f) + x * (x * 2.0f));
    const float cosPitch = std::sqrt(b * b + a * a);
    float yaw;
    float pitch;
    float roll;
    if (cosPitch <= kFlat)
    {
        yaw = Math_Atan2(-((y * 2.0f) * x - w * (z * 2.0f)), 1.0f - (z * (z * 2.0f) + y * (y * 2.0f)));
        pitch = Math_Atan2(-sinPitch, cosPitch);
        roll = 0.0f;
    }
    else
    {
        yaw = Math_Atan2((y * 2.0f) * x + w * (z * 2.0f), 1.0f - (z * (z * 2.0f) + x * (x * 2.0f)));
        pitch = Math_Atan2(-sinPitch, cosPitch);
        roll = Math_Atan2(a, b);
    }

    AvatarParams params;
    AvatarParams_InitDefaults(&params);
    params.position[0] = record->position.x;
    params.position[1] = record->position.y;
    params.position[2] = record->position.z;
    params.takesBodyFromAsset = 0;
    params.anglesAndScale[0] = pitch;
    params.hasCollisionSound = 0;
    params.anglesAndScale[1] = roll;
    params.anglesAndScale[2] = yaw;
    params.modelId = record->model;
    params.worldAddress = Caff_Address(script->world);
    auto* const entity =
        reinterpret_cast<Entity*>(Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, nullptr));
    if (!entity)
        return nullptr;
    if (const auto* const instance = reinterpret_cast<const ModelInstance*>(entity->model))
        RenderGraphInstance_SetTint(reinterpret_cast<RenderGraphInstance*>(instance->renderGraph), 0, record->tint[0],
                                    record->tint[1], record->tint[2]);
    if (ReplayObject* const object = ReplayObjects_Create(script, kKind, record->id, entity, 0))
    {
        ReplayObjects_InitKeyBuffer(object);
        object->objectPart.ownerId = record->owner;
        object->objectPart.spins = Asset_IsNoteModel(&record->model);
        Entity_SetUsesRootMotion(entity, 0);
    }
    return entity;
}

// 0x82520208. Spawns the record's object; going back, takes it out of the world.
int32_t ReplayEvent_SpawnObject(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const uint32_t id = static_cast<const ObjectSpawnRecord*>(data)->id;
    if (!Reversing(script))
    {
        Replay_SpawnEventObject(script, data);
        return 0;
    }
    if (const ReplayObject* const object = ReplayObjects_FindById(script, id))
    {
        auto* const entity = static_cast<Entity*>(object->key);
        ReplayObjects_Destroy(script, object->id);
        Entity_RemoveWithChildren(entity, 0);
    }
    return 0;
}

// 0x82520280. Takes the object out of the world; going back, spawns it again from its spawn record.
int32_t ReplayEvent_DestroyObject(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const IdEvent*>(data);
    if (Reversing(script))
    {
        if (record->previous)
            Replay_SpawnEventObject(script, record->previous->payload);
        return 0;
    }
    if (const ReplayObject* const object = ReplayObjects_FindById(script, record->id))
    {
        auto* const entity = static_cast<Entity*>(object->key);
        ReplayObjects_Destroy(script, object->id);
        Entity_RemoveWithChildren(entity, 0);
    }
    return 0;
}

namespace
{
// The gate class's params, 488 bytes; the "gate_params" asset holds the defaults.
struct GateParams : AvatarParams
{
    uint32_t trailCount;         // 0x1C0
    uint32_t isRectangle;        // 0x1C4
    float radiusToTrailSpeed[4]; // 0x1C8
    uint8_t unk1D8[0x10];
};
static_assert(sizeof(GateParams) == 0x1E8);

// Record type 89's.
struct GateRecord
{
    uint32_t id;
    uint8_t unk04[0x98];
    float position[3]; // 0x9C
    float rotation[4]; // 0xA8
    uint8_t unkB8[0x2CC];
    uint32_t trailCount;         // 0x384
    uint32_t isRectangle;        // 0x388
    float radiusToTrailSpeed[4]; // 0x38C
    uint8_t unk39C[0x10];
};
} // namespace

// 0x82521430. Spawns a gate from the "gate_params" defaults with the record's place and values, once per id, kept
// as a kind 11 object.
int32_t ReplayEvent_SpawnGate(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kKind = 11;
    constexpr int32_t kGateType = 3;
    const auto* const record = static_cast<const GateRecord*>(data);
    if (ReplayObjects_FindById(script, record->id))
        return 0;
    AssetId id;
    NamedAssets_Find("gate_params", &id);
    ObjCreateParams* const defaults = Asset_AllocCopy(&id);
    if (!defaults)
        return 0;
    GateParams params;
    std::memcpy(&params, defaults, sizeof(params));
    params.takesBodyFromAsset = 0;
    params.hasCollisionSound = 0;
    params.trailCount = record->trailCount;
    params.isRectangle = record->isRectangle;
    params.worldAddress = Caff_Address(script->world);
    std::memcpy(params.position, record->position, sizeof(record->position));
    std::memcpy(params.anglesAndScale, record->rotation, sizeof(record->rotation));
    std::memcpy(params.radiusToTrailSpeed, record->radiusToTrailSpeed, sizeof(record->radiusToTrailSpeed));
    auto* const gate =
        reinterpret_cast<Entity*>(Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(&params)), &params, nullptr));
    if (gate)
    {
        gate->unkA7C = 1;
        // The Xbox initialises the key buffer of a null object when Create fails.
        if (ReplayObject* const object = ReplayObjects_Create(script, kKind, record->id, gate, 0))
        {
            ReplayObjects_InitKeyBuffer(object);
            object->isShown = 1;
            object->shownChanged = 0;
            object->objectType = kGateType;
        }
    }
    Mem_Free(defaults);
    return 0;
}

// 0x8251F9F0. Clears the effect's isActive; going back, sets it. Only with the world's effect manager.
int32_t ReplayEvent_DeactivateEffect(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const ReplayObject* const object = ReplayObjects_FindById(script, *static_cast<const uint32_t*>(data));
    if (object && script->world->effectManager)
        SetEffectFlag(script, Reversing(script) ? Effect_Activate : Effect_Deactivate, object->key);
    return 0;
}

// 0x8251E270. Sets the world's box and bounds as a keyframe recorded them, the bounds widened by 100.
int32_t ReplayEvent_SetWorldBounds(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr float kMargin = 100.0f; // flt_82000AD8
    const auto* const bounds = static_cast<const Vec4*>(data);
    GameWorld* const world = script->world;
    WorldBounds_Set(&world->bounds, &bounds[0], &bounds[1]);
    world->bounds.hasGridBounds = 1;
    world->lowCorner.x = bounds[2].x - kMargin;
    world->lowCorner.y = bounds[2].y - kMargin;
    world->lowCorner.z = bounds[2].z - kMargin;
    world->highCorner.x = bounds[3].x + kMargin;
    world->highCorner.y = bounds[3].y + kMargin;
    world->highCorner.z = bounds[3].z + kMargin;
    return 0;
}

// 0x825220B0. Sets the wantsShown of a world object in bucket 24 (a hologram), recording a change.
int32_t ReplayEvent_ShowHologram(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kKind = 24;
    const ReplayObject* const object = ReplayObjects_FindById(script, static_cast<const FlagEvent*>(data)->id);
    if (!object)
        return 0;
    auto* const world = static_cast<WorldObject*>(object->key);
    if (world->bucket != kKind)
        return 0;
    const FlagEvent* const state = StateToApply<FlagEvent>(script, data);
    if (!state)
        return 0;
    auto* const hologram = static_cast<HologramEffect*>(world);
    if (hologram->wantsShown != state->value)
    {
        hologram->wantsShown = state->value;
        LevelScript_RecordHologramShown(hologram);
    }
    return 0;
}

// 0x825224D0. Sets the entity's alpha, flagging it translucent below 1; with nothing before, opaque.
int32_t ReplayEvent_SetObjectOpacity(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr uint32_t kTranslucent = 0x20;
    const ReplayObject* const object = ReplayObjects_FindById(script, static_cast<const FloatEvent*>(data)->id);
    if (!object)
        return 0;
    auto* const entity = static_cast<Entity*>(object->key);
    const FloatEvent* const state = StateToApply<FloatEvent>(script, data);
    const float alpha = state ? state->value : 1.0f;
    entity->colourWeight = 1.0f;
    entity->colour.w = alpha;
    if (alpha < 1.0f)
        entity->drawFlags |= kTranslucent;
    else
        entity->drawFlags &= ~kTranslucent;
    return 0;
}

// 0x825223A0. Sets the vehicle block's chameleon state; with nothing before, off and held.
int32_t ReplayEvent_SetVehicleChameleon(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const ReplayObject* const object = ReplayObjects_FindById(script, static_cast<const FlagEvent*>(data)->id);
    if (!object)
        return 0;
    auto* const vehicle = static_cast<Entity*>(object->key);
    if (const FlagEvent* const state = StateToApply<FlagEvent>(script, data))
        Vehicle_SetChameleon(vehicle, state->value, state->value2);
    else
        Vehicle_SetChameleon(vehicle, 0, 1);
    return 0;
}

namespace
{
// Type 24's: a vehicle's id, then where it was spawned and its angles.
struct VehicleSpawnRecord
{
    uint32_t id;
    uint8_t unk04[0x98];
    float position[3]; // 0x9C, unaligned
    float angles[3];   // 0xA8
};
} // namespace

// 0x8251C528. Shows the vehicle again, or hides it going back; with none yet, spawns one where it was recorded.
int32_t ReplayEvent_SpawnVehicle(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kKind = 4;
    const auto* const record = static_cast<const VehicleSpawnRecord*>(data);
    ReplayObject* const found = ReplayObjects_FindById(script, record->id);
    if (Reversing(script))
    {
        if (found)
            avatar_Hide(static_cast<Entity*>(found->key), 1);
        return 0;
    }
    if (found)
    {
        avatar_Show(static_cast<Entity*>(found->key), script->world);
        return 0;
    }
    const Vec4 position{record->position[0], record->position[1], record->position[2], 0.0f};
    const Vec4 rotation = Quat_Normalize(Quat_FromEuler(record->angles));
    VehicleSpawner spawn(script->world, &position, &rotation);
    Entity* const vehicle = VehicleSpawner_Spawn(&spawn);
    if (!vehicle)
        return 0;
    ++vehicle->noSplitCount;
    ++vehicle->collisionInfo.sounds.silenceCount;
    ++vehicle->collisionInfo.effects.holdCount;
    // The Xbox initialises the key buffer of a null object when Create fails.
    ReplayObject* const object = ReplayObjects_Create(script, kKind, record->id, vehicle, 0);
    if (!object)
        return 0;
    ReplayObjects_InitKeyBuffer(object);
    object->shownChanged = 0;
    object->isShown = 1;
    object->objectType = 3;
    object->vehicle.damageStage = 0;
    object->vehicle.isWhole = 1;
    return 0;
}

// 0x8251CAD8. Played forward, adds the recorded quad to the entity's quads list once.
int32_t ReplayEvent_AddSkidQuad(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr float kStep = 0.03f; // 0.029999999
    auto* const record = static_cast<QuadRecord*>(data);
    if (Reversing(script) || record->wasAdded)
        return 0;
    const ReplayObject* const object = ReplayObjects_FindById(script, record->id);
    if (!object)
        return 0;
    QuadList* const list = static_cast<Entity*>(object->key)->quads;
    Vec4 corners[4];
    for (int i = 0; i < 4; ++i)
        corners[i] = Vec4{record->corners[i][0], record->corners[i][1], record->corners[i][2], 0.0f};
    const Vec4 values{record->endDarkness[0], record->endDarkness[0], record->endDarkness[1], record->endDarkness[1]};
    const float t = record->stripStart;
    const float uvs[8] = {0.0f, t + kStep, 1.0f, t + kStep, 1.0f, t, 0.0f, t};
    if (list)
    {
        DecalBatch_AddCornerQuad(script->world, list, corners, &values, uvs, record->lifetime);
        record->wasAdded = 1;
    }
    return 0;
}

// 0x825227A0. Destroys the kind 8 replay objects posing the block's bones, then the block's own replay object.
void ReplayObjects_DestroyForObject(LevelScript* script, VehicleBlock* block)
{
    constexpr int32_t kBoneKind = 8;
    FixedPool ids;
    FixedPool_Init(&ids, 8, 100);
    ReplayObjectCursor objects{};
    for (ReplayObject* object = ReplayObjects_First(script, &objects); object;
         object = ReplayObjects_Next(script, &objects))
    {
        if (object->kind != kBoneKind || object->blockBone.block != block)
            continue;
        if (auto* const slot = static_cast<uint32_t*>(FixedPool_Alloc(&ids)))
            *slot = object->id;
    }
    ArenaCursor cursor = {&ids.arena.first, nullptr};
    const uint32_t* slot = nullptr;
    if (ids.arena.first.start && ids.arena.first.start < ids.arena.first.cur)
    {
        cursor.element = ids.arena.first.start - ids.elementSize;
        slot = reinterpret_cast<const uint32_t*>(FixedPool_NextUsedBlock(&ids, &cursor));
    }
    for (; slot; slot = reinterpret_cast<const uint32_t*>(FixedPool_NextUsedBlock(&ids, &cursor)))
        ReplayObjects_Destroy(script, *slot);
    ChunkedArena_Free(&ids.arena);
    if (const ReplayObject* const own = ReplayObjects_FindByKey(script, block))
        ReplayObjects_Destroy(script, own->id);
}

// 0x82522FF8. At the scene's end every flame the kind 13 replay objects hold finishes and lets its light go.
void Replay_StopFlames(LevelScript* script)
{
    constexpr int32_t kEffectKind = 13;
    constexpr int32_t kFlameBucket = 20;
    FixedPool objects;
    FixedPool_Init(&objects, 8, 100);
    ReplayObjectKindCursor kinds{};
    for (ReplayObject* object = ReplayObjects_FirstOfType(script, &kinds, kEffectKind); object;
         object = ReplayObjects_NextOfType(script, &kinds))
    {
        if (auto* const slot = static_cast<void**>(FixedPool_Alloc(&objects)))
            *slot = object->key;
    }
    ArenaCursor cursor = {&objects.arena.first, nullptr};
    void* const* slot = nullptr;
    if (objects.arena.first.start && objects.arena.first.start < objects.arena.first.cur)
    {
        cursor.element = objects.arena.first.start - objects.elementSize;
        slot = reinterpret_cast<void* const*>(FixedPool_NextUsedBlock(&objects, &cursor));
    }
    for (; slot; slot = reinterpret_cast<void* const*>(FixedPool_NextUsedBlock(&objects, &cursor)))
    {
        auto* const effect = static_cast<WorldObject*>(*slot);
        if (effect->bucket != kFlameBucket)
            continue;
        auto* const flame = static_cast<FlameParticlesEffect*>(effect);
        flame->isStopped = 1;
        if (flame->lightHandle != -1)
        {
            FxGravityGun_RemoveEntry(flame->world->environment, flame->lightHandle);
            flame->lightHandle = -1;
        }
    }
    ChunkedArena_Free(&objects.arena);
}

namespace
{
// A chained record's link to the next one, after its own fields; 32 bits at that offset on the Xbox.
template <size_t Size>
struct ChainedRecord
{
    uint8_t fields[Size];
    const ReplayRecord* next;
};

template <size_t Size>
const ReplayRecord* ChainNext(const ReplayRecord* record)
{
    return static_cast<const ChainedRecord<Size>*>(record->payload)->next;
}
} // namespace

// 0x8251F440. Plays each record of the chain in turn. Only types 2, 3, 63, 64, 72 and 73 link on; the Xbox plays a
// record of another type again forever.
void Replay_ApplyEventChain(LevelScript* script, const ReplayRecord* record)
{
    while (record)
    {
        kReplayEventHandlers[record->type](script, record, record->payload, 0);
        switch (record->type)
        {
        case 2:
            record = ChainNext<0x11C>(record);
            break;
        case 3:
        case 63:
        case 64:
            record = ChainNext<0x18>(record);
            break;
        case 72:
            record = ChainNext<0xC>(record);
            break;
        case 73:
            record = ChainNext<0x10>(record);
            break;
        default:
            return;
        }
    }
}

namespace
{
// Type 30's, as LevelScript_RecordModelEffects sends it: the block's id and its asset.
struct BlockSpawnRecord
{
    uint32_t id;
    AssetId asset; // 0x04, the block's
    const ReplayRecord* next;     // 0x08, as type 31's; 32 bits on the Xbox
    const ReplayRecord* previous; // 0x0C
};

// Type 31's, as LevelScript_RecordBlockPlacement sends it.
struct BlockPlaceRecord
{
    uint32_t vehicle;
    uint32_t block;    // 0x04
    int32_t other;     // 0x08, the block the position is from, or -1
    uint32_t position; // 0x0C, packed
    int32_t rotation;  // 0x10, the block's kBlockTurns entry
    uint32_t colour;   // 0x14
    const ReplayRecord* next;     // 0x18, the block's next type 30 to 33 record; 32 bits on the Xbox
    const ReplayRecord* previous; // 0x1C, its previous one
    const ReplayRecord* spawn;    // 0x20, the block's type 30 record
};

// Type 32's: where the block sat before it was split off, filled in when played forward.
struct BlockSplitRecord
{
    uint32_t vehicle;
    uint32_t block;            // 0x04
    const ReplayRecord* place; // 0x08, the block's type 31 record; 32 bits on the Xbox, then 4 unknown bytes
    int32_t other;             // 0x10, as type 31's
    uint32_t position;         // 0x14
    int32_t rotation;          // 0x18
    const ReplayRecord* next;     // 0x1C, as type 31's
    const ReplayRecord* previous; // 0x20
};

// Type 33's: a block destroyed, with the records that make it again going back.
struct BlockDestroyRecord
{
    uint32_t id;
    const ReplayRecord* spawn; // 0x04, its type 30 record; 32 bits on the Xbox
    const ReplayRecord* chain; // 0x08, the first record of its chain
    const ReplayRecord* value; // 0x0C, a type 28 record for its damageStage, or null
    const ReplayRecord* next;     // 0x10, as type 31's
    const ReplayRecord* previous; // 0x14
};

// 0x8251E310. Makes the record's block and a vehicle around it, as a replay object of kind 1.
// The Xbox clears damageStage of a null object when Create fails.
void Replay_SpawnBlock(LevelScript* script, const BlockSpawnRecord* record)
{
    constexpr int32_t kKind = 1;
    VehicleBlock* const block = VehicleBlock_CreateFromAsset(&record->asset, nullptr, script->world, 0, 0);
    if (!block)
        return;
    const Vec4 origin{0.0f, 0.0f, 0.0f, 0.0f};
    const Vec4 identity{0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
    SingleBlockSpawner spawn(script->world, &origin, &identity);
    spawn.block = block;
    spawn.turn = 0;
    SingleBlockSpawner_Spawn(&spawn);
    if (ReplayObject* const object = ReplayObjects_Create(script, kKind, record->id, block, 0))
        object->damageStage = 0;
}

// The turn taking the block's kBlockTurns entry to the wanted one; identity when they're within 1e-5.
Vec4 BlockTurn(int32_t wanted, int32_t own)
{
    constexpr float kEpsilon = 1e-5f; // 0x82109B08
    constexpr Vec4 kIdentity{0.0f, 0.0f, 0.0f, 1.0f};
    const Vec4& a = kBlockTurns[wanted];
    Vec4 b = kBlockTurns[own];
    if (a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f)
        b = Vec4{-b.x, -b.y, -b.z, -b.w};
    const auto within = [](const Vec4& v) {
        return std::fabs(v.x) <= kEpsilon && std::fabs(v.y) <= kEpsilon && std::fabs(v.z) <= kEpsilon &&
               std::fabs(v.w) <= kEpsilon;
    };
    const Vec4 difference{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
    const Vec4 sum{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
    if (within(difference) || within(sum))
        return kIdentity;
    Vec4 turn = Quat_Normalize(Quat_Multiply(a, Vec4{-b.x, -b.y, -b.z, b.w}));
    if (turn.w < 0.0f)
        turn = Vec4{-turn.x, -turn.y, -turn.z, -turn.w};
    return turn;
}

// 0x8251E598. Puts the block on the vehicle at the recorded place: still on a vehicle of its own, that vehicle's
// blocks are moved over turned to match; else the block is added alone. Then sets the block's colour.
// The position is from the other block's when other isn't negative and the position isn't 0; the Xbox doesn't
// check that the other block's object is found. It always gives 0.
void Replay_PlaceBlock(LevelScript* script, uint32_t blockId, uint32_t vehicleId, int32_t otherId,
                                     const uint32_t* position, int32_t rotation, const uint32_t* colour)
{
    const ReplayObject* const vehicleObject = ReplayObjects_FindById(script, vehicleId);
    const ReplayObject* const blockObject = ReplayObjects_FindById(script, blockId);
    if (!vehicleObject || !blockObject)
        return;
    auto* const vehicle = static_cast<Entity*>(vehicleObject->key);
    auto* const block = static_cast<VehicleBlock*>(blockObject->key);
    const bool inWorld = vehicle->world != nullptr;
    Entity* const current = block->vehicle;
    uint32_t target = *position;
    if (otherId >= 0 && *position != 0)
    {
        const ReplayObject* const other = ReplayObjects_FindById(script, static_cast<uint32_t>(otherId));
        if (!other)
            return;
        target = PackedGridPos_Add(*position, static_cast<VehicleBlock*>(other->key)->cell);
    }
    if (current)
    {
        const Vec4 turn = BlockTurn(rotation, static_cast<int32_t>(block->turn));
        const uint32_t from = block->cell;
        uint32_t turned;
        PackedGridPos_Rotate(&turned, &turn, &from);
        const uint32_t offset = PackedGridPos_Sub(target, turned);
        Vehicle_MergeFrom(vehicle, current, &offset, BlockTurn_FindNearest(turn), nullptr, 0,
                                      0);
    }
    else
    {
        if (inWorld)
            Vehicle_ReleasePhysics(vehicle, script->world);
        Vehicle_AddBlock(vehicle, block, target, rotation, nullptr);
        vehicle->vehicleState = (vehicle->vehicleState & ~0x1E0000u) | 0x160000u;
        if (inWorld)
        {
            GameWorld* const world = script->world;
            Vehicle_BuildPhysicsBody(vehicle, world);
            Vehicle_BuildPhysicsParts(vehicle, world);
            Vehicle_CreateBreakableConstraint(vehicle, world);
        }
    }
    block->colour = *colour;
    block->drawFlags = static_cast<uint8_t>((block->drawFlags & 0x7F) | (block->assetColour != *colour ? 0x80 : 0));
    Color_UnpackArgb(*colour, block->unpackedColour);
}

// Going back over types 30 and 33: destroys the block's replay objects, then takes its vehicle out of the world,
// or queues it on vehiclesToRemove when it isn't in one, unless a replay object has it.
void RemoveBlock(LevelScript* script, uint32_t id)
{
    const ReplayObject* const object = ReplayObjects_FindById(script, id);
    if (!object)
        return;
    auto* const block = static_cast<VehicleBlock*>(object->key);
    ReplayObjects_Destroy(script, object->id);
    Entity* const vehicle = block->vehicle;
    ReplayObjects_DestroyForObject(script, block);
    if (!vehicle || ReplayObjects_FindByKey(script, vehicle))
        return;
    if (vehicle->world)
        Entity_RemoveWithChildren(vehicle, 0);
    else
        *static_cast<Entity**>(Array_Push(&script->vehiclesToRemove)) = vehicle;
}

// Splits the block off its vehicle; in no world, the new vehicle goes in the script's.
void SplitBlock(LevelScript* script, Entity* vehicle, VehicleBlock* block)
{
    const bool inWorld = vehicle->world != nullptr;
    uint32_t origin;
    uint32_t offset;
    Vehicle_SplitOffBlock(vehicle, block, &origin, &offset, 0, inWorld, inWorld,
                                  inWorld ? nullptr : script->world);
}
} // namespace

// 0x8251E3B8. Makes the recorded block and its vehicle once, unless skipsBlocks is set; going back, removes it.
int32_t ReplayEvent_SpawnBlock(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const BlockSpawnRecord*>(data);
    if (Reversing(script))
    {
        RemoveBlock(script, record->id);
        return 0;
    }
    if (!script->skipsBlocks && !ReplayObjects_FindById(script, record->id))
        Replay_SpawnBlock(script, record);
    return 0;
}

// 0x8251E8E8. Puts the block on the vehicle, making it first from its type 30 record when it's gone; going back,
// splits it off again. Going back, the Xbox doesn't check that the block's object or its vehicle are there.
int32_t ReplayEvent_PlaceBlock(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const BlockPlaceRecord*>(data);
    if (Reversing(script))
    {
        const ReplayObject* const object = ReplayObjects_FindById(script, record->block);
        auto* const block = object ? static_cast<VehicleBlock*>(object->key) : nullptr;
        if (block && block->vehicle)
            SplitBlock(script, block->vehicle, block);
        return 0;
    }
    if (!ReplayObjects_FindById(script, record->block) && record->spawn)
        Replay_SpawnBlock(script, static_cast<const BlockSpawnRecord*>(record->spawn->payload));
    Replay_PlaceBlock(script, record->block, record->vehicle, record->other, &record->position,
                                    record->rotation, &record->colour);
    return 0;
}

// 0x8251E9C8. Keeps where the block sits on its vehicle, from another of its blocks when it has more than one,
// then splits it off; going back, puts it back. With more than one, the Xbox doesn't check the other's object.
int32_t ReplayEvent_SplitBlock(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    auto* const record = static_cast<BlockSplitRecord*>(data);
    if (Reversing(script))
    {
        if (record->place)
            Replay_PlaceBlock(script, record->block, record->vehicle, record->other, &record->position,
                                            record->rotation,
                                            &static_cast<const BlockPlaceRecord*>(record->place->payload)->colour);
        return 0;
    }
    const ReplayObject* const object = ReplayObjects_FindById(script, record->block);
    if (!object)
        return 0;
    auto* const block = static_cast<VehicleBlock*>(object->key);
    Entity* const vehicle = block->vehicle;
    if (!vehicle)
        return 0;
    VehicleBlockGrid& grid = vehicle->blockGrid;
    if (grid.sizesAreStale)
        VehicleBlockGrid_UpdateBounds(&grid);
    if (static_cast<int32_t>(grid.blockCount) > 1)
    {
        VehicleBlock* other = nullptr;
        for (VehicleBlockEntry* it = vehicle->blocks; it < vehicle->blocksEnd; ++it)
        {
            if (it->block != block)
            {
                other = it->block;
                break;
            }
        }
        const ReplayObject* const handle = ReplayObjects_FindByKey(script, other);
        record->position = PackedGridPos_Sub(block->cell, other->cell);
        record->other = static_cast<int32_t>(handle->id);
    }
    else
    {
        record->other = -1;
        record->position = 0;
    }
    record->rotation = static_cast<int32_t>(block->turn);
    SplitBlock(script, vehicle, block);
    return 0;
}

// 0x8251E490. Removes the block; going back, makes it again from its type 30 record, plays its chain and sets its
// damageStage from the type 28 record. The Xbox doesn't check that the type 30 record is there.
int32_t ReplayEvent_DestroyBlock(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const BlockDestroyRecord*>(data);
    if (!Reversing(script))
    {
        RemoveBlock(script, record->id);
        return 0;
    }
    if (ReplayObjects_FindById(script, record->id))
        return 0;
    Replay_SpawnBlock(script, static_cast<const BlockSpawnRecord*>(record->spawn->payload));
    Replay_ApplyEventChain(script, record->chain);
    ReplayObject* const object = ReplayObjects_FindById(script, record->id);
    if (object && record->value)
        object->damageStage = static_cast<const WordEvent*>(record->value->payload)->value;
    return 0;
}

namespace
{
// What types 81 to 83 pack: up to these of each; the Xbox doesn't bound the counts.
constexpr int kFxObjects = 4;
constexpr int kFxVectors = 4;
constexpr int kFxAssets = 4;
constexpr int kFxValues = 8;

struct FxValues
{
    void* objects[kFxObjects];         // the replay objects' keys, null for ids not found
    const Vec4* vectors[kFxVectors];   // null for the ones within 0.001 of -1
    Vec4 vectorStore[kFxVectors];
    const AssetId* assets[kFxAssets];  // null for 0
    AssetId assetStore[kFxAssets];
    float floats[kFxValues];
    int32_t words[kFxValues];
};

// Types 81's and 83's: the counts of object ids, vectors, asset ids, floats and words, then each in turn.
struct FxRecord
{
    uint32_t id;
    int32_t effectType; // 0x04, type 81's: the effect type; type 83's: set to change nothing
    uint8_t counts[5];
    uint8_t values[1]; // 0x0D, unaligned
};

// Type 82's: the effect's id and its type 81 record.
struct FxStopRecord
{
    uint32_t id;
    const ReplayRecord* create; // 0x04, 32 bits on the Xbox
};

template <typename T>
T ReadUnaligned(const uint8_t*& at)
{
    T value;
    std::memcpy(&value, at, sizeof(T));
    at += sizeof(T);
    return value;
}
} // namespace

// 0x82520410. Unpacks the record's values; vectors near -1, asset id 0 and missing assets come out null.
void FxRecord_Unpack(LevelScript* script, const FxRecord* record, FxValues* out)
{
    constexpr Vec4 kUnset{-1.0f, -1.0f, -1.0f, -1.0f}; // unk_821007B0
    constexpr float kBound = 0.001f;                   // 0x820FEFEC
    constexpr AssetId kNone = 0;                       // dword_82108278
    const uint8_t* at = record->values;
    for (int i = 0; i < record->counts[0]; ++i)
    {
        const ReplayObject* const object = ReplayObjects_FindById(script, ReadUnaligned<uint32_t>(at));
        if (i < kFxObjects)
            out->objects[i] = object ? object->key : nullptr;
    }
    for (int i = 0; i < record->counts[1]; ++i)
    {
        const Vec4 v = ReadUnaligned<Vec4>(at);
        if (i >= kFxVectors)
            continue;
        out->vectorStore[i] = v;
        const bool unset = std::fabs(v.x - kUnset.x) <= kBound && std::fabs(v.y - kUnset.y) <= kBound &&
                           std::fabs(v.z - kUnset.z) <= kBound;
        out->vectors[i] = unset ? nullptr : &out->vectorStore[i];
    }
    for (int i = 0; i < record->counts[2]; ++i)
    {
        const AssetId id = ReadUnaligned<AssetId>(at);
        if (i >= kFxAssets)
            continue;
        out->assetStore[i] = id;
        out->assets[i] = Movie_SameAsset(&out->assetStore[i], &kNone) || AssetMissing(id) ? nullptr : &out->assetStore[i];
    }
    for (int i = 0; i < record->counts[3]; ++i)
    {
        const float value = ReadUnaligned<float>(at);
        if (i < kFxValues)
            out->floats[i] = value;
    }
    for (int i = 0; i < record->counts[4]; ++i)
    {
        const int32_t value = ReadUnaligned<int32_t>(at);
        if (i < kFxValues)
            out->words[i] = value;
    }
}

namespace
{
// Whether the entity's type is a vehicle's, 267, or one made from it.
bool IsVehicleType(int32_t type)
{
    constexpr int32_t kVehicleType = 0x10B;
    for (; type; type = ObjectType_Parent(type))
    {
        if (type == kVehicleType)
            return true;
    }
    return false;
}
} // namespace

// 0x825206D8. Makes the world effect object of the record's type from its values; null for a type it doesn't make,
// missing values or no memory.
void* Replay_CreateWorldEffect(LevelScript* script, const FxRecord* record)
{
    FxValues v{};
    FxRecord_Unpack(script, record, &v);
    GameWorld* const world = script->world;
    switch (record->effectType)
    {
    case 3:
        if (!v.objects[0])
            return nullptr;
        return new EntityBreakUpEffect(world, static_cast<Entity*>(v.objects[0]), 0, 1, nullptr, nullptr, nullptr,
                                 nullptr);
    case 4:
        if (!v.objects[0])
            return nullptr;
        return new EntityGenerateEffect(world, static_cast<Entity*>(v.objects[0]), nullptr, v.floats[0], v.floats[1], 0.0f,
                                 0x80, 2.1f, 0);
    case 7:
        if (!v.objects[0] || !v.assets[0])
            return nullptr;
        return new CirclingSpritesEffect(world, static_cast<Entity*>(v.objects[0]), v.assets[0], v.words[0]);
    case 10:
        if (!v.vectors[0] || !v.vectors[1] || !v.assets[0] || !*v.assets[0])
            return nullptr;
        return new RegionWalls(world, v.assets[0], v.floats[0], v.words[0], *v.vectors[0], *v.vectors[1]);
    case 11:
    {
        auto* const vehicle = static_cast<Entity*>(v.objects[0]);
        if (!vehicle || !v.words[0] || !IsVehicleType(vehicle->type))
            return nullptr;
        return new FxEffectFrozen(world, vehicle, v.floats[0], *v.vectors[0]);
    }
    case 14:
        if (!v.objects[0] || !v.assets[0])
            return nullptr;
        return new WispTrailEffect(world, static_cast<Entity*>(v.objects[0]), v.assets[0]);
    case 16:
        if (!v.vectors[0] || !v.vectors[1])
            return nullptr;
        return new WindFunnelEffect(world, v.vectors[0], v.vectors[1], v.floats[0], v.floats[1], v.floats[2]);
    case 18:
        if (!v.objects[0] || !v.objects[1])
            return nullptr;
        return new GravityGunBeam(world, static_cast<Entity*>(v.objects[0]), static_cast<Entity*>(v.objects[1]),
                                 static_cast<int32_t>(v.words[0]), static_cast<int32_t>(v.words[1]),
                                 static_cast<int32_t>(v.words[2]), false, v.vectors[0], v.words[3] != 0);
    case 19:
        if (!v.objects[0] || !v.objects[1])
            return nullptr;
        return new ZapperEffect(world, static_cast<Entity*>(v.objects[0]), static_cast<Entity*>(v.objects[1]));
    case 20:
        return new FlameParticlesEffect(world);
    case 21:
        if (!v.objects[0])
            return nullptr;
        return new ChargeUpEffect(world, static_cast<Entity*>(v.objects[0]), v.floats[0]);
    case 24:
    {
        // With neither an object nor a model, the second word is drawn as up to three of the world's digits.
        const Vec4 position = v.vectors[0] ? *v.vectors[0] : Vec4{0.0f, 0.0f, 0.0f, 0.0f};
        auto* const object = static_cast<Entity*>(v.objects[0]);
        const AssetId* const model = v.assets[0];
        if (object || (model && *model))
            return new HologramEffect(world, object, model, nullptr, nullptr, nullptr, v.floats[0], v.floats[1],
                                     v.floats[2], v.floats[3], v.floats[4], position, v.words[0], 0, 0);
        constexpr int32_t kMaxNumber = 1000;
        const int32_t number = v.words[1];
        if (record->counts[4] < 2 || number < 0 || number >= kMaxNumber)
            return nullptr;
        ModelInstance* const* const digits = world->objectHolder->digitModels;
        const int32_t hundreds = number / 100;
        const int32_t tens = number % 100 / 10;
        ModelInstance* const first = hundreds > 0 ? digits[hundreds] : nullptr;
        ModelInstance* const second = tens > 0 ? digits[tens] : nullptr;
        ModelInstance* const third = digits[number % 10];
        if (!first && !second && !third)
            return nullptr;
        return new HologramEffect(world, nullptr, nullptr, first, second, third, v.floats[0], v.floats[1], v.floats[2],
                                 v.floats[3], v.floats[4], position, v.words[0], 0, number);
    }
    case 29:
        return new ScreenCorruptionEffect(world, true, v.floats[0], v.words[1], 0);
    case 30:
        return new ScreenBlurEffect(world, v.floats[0], v.floats[1], v.words[0] != 0);
    default:
        return nullptr;
    }
}

// 0x825205F0. Keeps the effect as a replay object: type 16's with keys, type 30's with its three values held.
ReplayObject* Replay_CreateFxRecord(LevelScript* script, const FxRecord* record, void* effect)
{
    constexpr int32_t kKeyedType = 16;
    constexpr int32_t kValuesType = 30;
    const int32_t kind = record->effectType == kKeyedType ? 19 : record->effectType == kValuesType ? 21 : 13;
    ReplayObject* const object = ReplayObjects_Create(script, kind, record->id, effect, 0);
    if (record->effectType == kKeyedType)
    {
        // The Xbox initialises the key buffer of a null object when Create fails.
        if (object)
            ReplayObjects_InitKeyBuffer(object);
    }
    else if (record->effectType == kValuesType && object)
    {
        // Each curve starts and ends at its value, the value standing in for both times too.
        const auto* const target = static_cast<const ScreenBlurEffect*>(effect);
        const float values[3] = {target->fade, target->scale, target->secondFade};
        for (int i = 0; i < 3; ++i)
            object->screenBlur.curves[i] = ReplayCurve{values[i], values[i], values[i], values[i]};
    }
    return object;
}

// 0x82520D10. Stops the effect by its type's flag, or with objMsgId_Effect_Kill.
void Replay_StopWorldEffect(LevelScript* script, void* effect)
{
    auto* const object = static_cast<WorldObject*>(effect);
    switch (object->bucket)
    {
    case 11:
        static_cast<FxEffectFrozen*>(object)->endsWithTime = 1;
        return;
    case 16:
        static_cast<WindFunnelEffect*>(object)->stopMode = 1;
        return;
    case 18:
        script->isChangingEffect = 1;
        GravityGunBeam_Stop(effect);
        script->isChangingEffect = 0;
        return;
    case 19:
        static_cast<ZapperEffect*>(object)->isStopped = 1;
        return;
    case 21:
        static_cast<ChargeUpEffect*>(object)->isStopped = 1;
        return;
    case 24:
        static_cast<HologramEffect*>(object)->isStopped = 1;
        return;
    case 29:
        static_cast<ScreenCorruptionEffect*>(object)->isStopped = 1;
        return;
    case 30:
        static_cast<ScreenBlurEffect*>(object)->isStopped = 1;
        return;
    default:
    {
        WorldMessage message;
        WorldMessage_Init(&message, kObjMsgEffectKill);
        object->HandleMessage(&message);
        return;
    }
    }
}

namespace
{
// Takes the effect's replay object away and stops the effect.
void StopFx(LevelScript* script, uint32_t id)
{
    if (const ReplayObject* const object = ReplayObjects_FindById(script, id))
    {
        void* const effect = object->key;
        ReplayObjects_Destroy(script, id);
        Replay_StopWorldEffect(script, effect);
    }
}

void StartFx(LevelScript* script, const FxRecord* record)
{
    if (void* const effect = Replay_CreateWorldEffect(script, record))
        Replay_CreateFxRecord(script, record, effect);
}
} // namespace

// 0x82521000. Starts the effect; going back stops it.
int32_t ReplayEvent_StartWorldEffect(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const FxRecord*>(data);
    if (Reversing(script))
        StopFx(script, record->id);
    else
        StartFx(script, record);
    return 0;
}

// 0x82520E20. Stops the effect; going back starts it again from its type 81 record.
int32_t ReplayEvent_StopWorldEffect(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const FxStopRecord*>(data);
    if (!Reversing(script))
        StopFx(script, record->id);
    else if (record->create)
        StartFx(script, static_cast<const FxRecord*>(record->create->payload));
    return 0;
}

// 0x82521080. Sets the type 20 effect's emission from three vectors and four floats, unless effectType is set.
int32_t ReplayEvent_SetFlameEmission(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const auto* const record = static_cast<const FxRecord*>(data);
    FxValues v{};
    FxRecord_Unpack(script, record, &v);
    const ReplayObject* const object = ReplayObjects_FindById(script, record->id);
    if (!object || record->effectType || !v.vectors[0] || !v.vectors[1] || !v.vectors[2])
        return 0;
    static_cast<FlameParticlesEffect*>(object->key)
        ->SetEmission(*v.vectors[0], *v.vectors[1], *v.vectors[2], v.floats[0], v.floats[1], v.floats[2], v.floats[3]);
    return 0;
}

namespace
{
// Type 84's: a type 10 target's points and values.
struct PointsRecord
{
    uint32_t id;
    uint8_t unused[0xC];
    Vec4 points[64]; // 0x10
    Vec4 position;   // 0x410
    int32_t count;   // 0x420
    float unk[3];    // 0x424
};

// Type 85's: three values a pool 21 object eases between, with the records either side.
struct CurvesRecord
{
    uint32_t id;
    float values[3];              // 0x04
    const ReplayRecord* previous; // 0x10, 32 bits on the Xbox
    const ReplayRecord* next;     // 0x14, likewise
};

// Type 86's: an entity's 4-bit model value, with the one it replaced kept for going back.
struct ModelValueRecord
{
    uint32_t id;
    uint8_t index; // 0x04
    uint8_t value; // 0x05
    uint8_t unk06[2];
    int32_t unk;   // 0x08
    uint8_t saved; // 0x0C
};
} // namespace

// 0x82521198. Copies the type 10 target's points, position and values.
int32_t ReplayEvent_SetRegionWalls(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    constexpr int32_t kMaxPoints = 64;
    const auto* const event = static_cast<const PointsRecord*>(data);
    const ReplayObject* const object = ReplayObjects_FindById(script, event->id);
    if (!object)
        return 0;
    auto* const target = static_cast<RegionWalls*>(object->key);
    const int32_t count = event->count >= kMaxPoints ? kMaxPoints : event->count;
    std::memcpy(target->polygonCorners, event->points, static_cast<size_t>(count) * sizeof(Vec4));
    target->cornerCount = count;
    target->center = event->position;
    target->cylinderRadius = event->unk[0];
    target->wallHeight = event->unk[1];
    target->radius = event->unk[0] + event->unk[1];
    target->alpha = event->unk[2];
    target->drawsInFirstSlot = 1;
    target->drawsInSecondSlot = 1;
    return 0;
}

// 0x82520EB8. Sets the object's three curves to hold the values, easing from the record before going back, or to
// the one after going forward.
int32_t ReplayEvent_SetScreenBlur(LevelScript* script, const ReplayRecord* record, void* data, int32_t)
{
    const auto* const event = static_cast<const CurvesRecord*>(data);
    ReplayObject* const object = ReplayObjects_FindById(script, event->id);
    if (!object)
        return 0;
    ReplayCurve* const curves = object->screenBlur.curves;
    for (int i = 0; i < 3; ++i)
        curves[i] = ReplayCurve{record->time, event->values[i], record->time, event->values[i]};
    if (Reversing(script))
    {
        if (const ReplayRecord* const previous = event->previous)
        {
            const auto* const values = static_cast<const CurvesRecord*>(previous->payload)->values;
            for (int i = 0; i < 3; ++i)
            {
                curves[i].startTime = previous->time;
                curves[i].startValue = values[i];
            }
        }
    }
    else if (const ReplayRecord* const next = event->next)
    {
        const auto* const values = static_cast<const CurvesRecord*>(next->payload)->values;
        for (int i = 0; i < 3; ++i)
        {
            curves[i].endTime = next->time;
            curves[i].endValue = values[i];
        }
    }
    return 0;
}

// 0x82521230. Sets the entity's 4-bit model value, keeping the old one; going back puts the kept one back.
int32_t ReplayEvent_SetEntityModelValue(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    auto* const event = static_cast<ModelValueRecord*>(data);
    const ReplayObject* const object = ReplayObjects_FindById(script, event->id);
    if (!object)
        return 0;
    auto* const entity = static_cast<Entity*>(object->key);
    if (Reversing(script))
    {
        Entity_SetModelValue(entity, event->index, event->saved, false);
        return 0;
    }
    event->saved = Entity_GetModelValue(entity, event->index);
    Entity_SetModelValue(entity, event->index, event->value, event->unk != 0);
    return 0;
}

// 0x825222E8. Turns the block's spotlights on its vehicle on or off; on, the vehicle's light is rebuilt in its world.
int32_t ReplayEvent_SwitchBlockSpotlights(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const ReplayObject* const object = ReplayObjects_FindById(script, static_cast<const FlagEvent*>(data)->id);
    if (!object)
        return 0;
    auto* const block = static_cast<VehicleBlock*>(object->key);
    Entity* const vehicle = block->vehicle;
    if (!vehicle)
        return 0;
    const FlagEvent* const state = StateToApply<FlagEvent>(script, data);
    if (state && state->value)
    {
        Entity* const lit = Vehicle_AddBlockSpotlights(vehicle, block);
        if (auto* const world = reinterpret_cast<GameWorld*>(lit->world))
            Vehicle_RebuildSpotlight(lit, world);
    }
    else
    {
        Vehicle_RemoveBlockSpotlights(vehicle, block);
    }
    return 0;
}

// 0x82522210. Sets the entity's isFadedFirst and firstOpacity with it; played forward, it also asks for the world's
// chameleon effect in both viewports.
int32_t ReplayEvent_SetObjectFaded(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    const ReplayObject* const object = ReplayObjects_FindById(script, static_cast<const FlagEvent*>(data)->id);
    if (!object)
        return 0;
    auto* const entity = static_cast<Entity*>(object->key);
    const FlagEvent* const state = StateToApply<FlagEvent>(script, data);
    const uint8_t value = state ? state->value : 0;
    Entity_SetFaded(entity, value);
    entity->firstOpacity = value ? 0.5f : 1.0f;
    if (!Reversing(script))
    {
        script->world->chameleon.isRequested[0] = 1;
        script->world->chameleon.isRequested[1] = 1;
    }
    return 0;
}

// 0x82522188. Sets whether the vehicle is still whole; with nothing before, it is.
int32_t ReplayEvent_SetVehicleWrecked(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    ReplayObject* const object = ReplayObjects_FindById(script, static_cast<const FlagEvent*>(data)->id);
    if (!object)
        return 0;
    const FlagEvent* const state = StateToApply<FlagEvent>(script, data);
    object->vehicle.isWhole = state ? state->value : 1;
    return 0;
}

// 0x82522150
int32_t ReplayEvent_OffsetMovingPartByBody(LevelScript* script, const ReplayRecord*, void* data, int32_t)
{
    if (ReplayObject* const object = ReplayObjects_FindById(script, *static_cast<const uint32_t*>(data)))
        object->movingPart.offsetsByBody = 1;
    return 0;
}

const ReplayEventFn kReplayEventHandlers[kReplayEventTypes] = { // 0x821007C8
    NoEvent,                                                    // 0
    ReplayEvent_AddKeys,                                          // 1
    ReplayEvent_AddMovingPart,                                          // 2
    ReplayEvent_AddMovingPartBone,                                          // 3
    ReplayEvent_AvatarPlayAnim,                                 // 4
    ReplayEvent_AvatarClearAnimLayer,                           // 5
    ReplayEvent_AvatarSetAnimLayerSpeed,                        // 6
    ReplayEvent_AvatarSetAnimLayerWrapMode,                                          // 7
    ReplayEvent_AvatarSetAnimLayerDirection,                    // 8
    ReplayEvent_AvatarSetAnimLayerTime,                                          // 9
    ReplayEvent_AvatarSetAnimSlotDuration,                         // 10
    ReplayEvent_AvatarSetAnimLayerPlayFade,                                         // 11
    ReplayEvent_AvatarFadeOutAnimLayer,                         // 12
    ReplayEvent_AvatarHoldAnimLayer,                                         // 13
    ReplayEvent_AvatarReleaseAnimLayer,                                         // 14
    ReplayEvent_SkipUnrecorded,                                         // 15
    ReplayEvent_SkipObjectValue,                                         // 16
    ReplayEvent_SetObjectTint,                                  // 17
    ReplayEvent_SetObjectScale,                                         // 18
    ReplayEvent_SetObjectColour,                                         // 19
    ReplayEvent_SetObjectGlow,                                         // 20
    ReplayEvent_SpawnAvatar,                                         // 21
    ReplayEvent_RemoveAvatar,                                     // 22
    ReplayEvent_SpawnAvatarWithBody,                                         // 23
    ReplayEvent_SpawnVehicle,                                         // 24
    ReplayEvent_AddSkidQuad,                                         // 25
    ReplayEvent_SetVehicleDamageStage,                                         // 26
    ReplayEvent_SetVehicleFlashTime,                                         // 27
    ReplayEvent_SetBlockDamageStage,                                         // 28
    ReplayEvent_SetBlockFlashTime,                                         // 29
    ReplayEvent_SpawnBlock,                                         // 30
    ReplayEvent_PlaceBlock,                                         // 31
    ReplayEvent_SplitBlock,                                         // 32
    ReplayEvent_DestroyBlock,                                         // 33
    ReplayEvent_SetBlockModelValue,                                         // 34
    ReplayEvent_SetBlockAnimState,                                         // 35
    ReplayEvent_PlayBlockAnim,                                         // 36
    ReplayEvent_SkipObjectValue,                                         // 37
    ReplayEvent_SetWorldBounds,                                         // 38
    ReplayEvent_PlayCue,                                        // 39
    ReplayEvent_PlayCueAt,                                         // 40
    ReplayEvent_PlayCueWithDirection,                                         // 41
    NoEvent,                                                    // 42
    ReplayEvent_StopCue,                                        // 43
    ReplayEvent_NameCueSlider,                                         // 44
    ReplayEvent_SetCueSlider,                                         // 45
    ReplayEvent_SetCueVolume,                                         // 46
    ReplayEvent_AddWaterSheet,                                         // 47
    ReplayEvent_SetWaterLayerLevel,                                         // 48
    ReplayEvent_SwitchLights,                                         // 49
    ReplayEvent_SetFollowedEntity,                                         // 50
    ReplayEvent_SetCameraTarget,                                         // 51
    ReplayEvent_SetRide,                                         // 52
    ReplayEvent_EnterChallenges,                                         // 53
    ReplayEvent_LeaveChallenges,                                         // 54
    ReplayEvent_EnterCutscene,                                         // 55
    ReplayEvent_LeaveCutscene,                                         // 56
    ReplayEvent_AddCamera,                                         // 57
    ReplayEvent_SpawnScoreboard,                                         // 58
    ReplayEvent_AddBackground,                                         // 59
    ReplayEvent_CopyBackgroundSettings,                                         // 60
    ReplayEvent_AddStickyBallRope,                                         // 61
    ReplayEvent_SpawnEffect,                                    // 62
    ReplayEvent_AddEntityEffect,                                         // 63
    ReplayEvent_AddBlockEffect,                                         // 64
    ReplayEvent_RemoveEffect,                                   // 65
    ReplayEvent_ActivateEffect,                                         // 66
    ReplayEvent_DeactivateEffect,                                         // 67
    ReplayEvent_SetEffectParamToShortBlock,                                         // 68
    ReplayEvent_SetEffectParamToLongBlock,                                         // 69
    ReplayEvent_SetEffectParamToNull,                                         // 70
    ReplayEvent_SetEffectParamToWord,                                         // 71
    ReplayEvent_AddEntityBone,                                         // 72
    ReplayEvent_AddBlockBone,                                         // 73
    ReplayEvent_SetEntityBoneScale,                                         // 74
    ReplayEvent_SetSkyModels,                                         // 75
    ReplayEvent_PushWorldScript,                                         // 76
    ReplayEvent_LoadAssetBundle,                                // 77
    ReplayEvent_LoadAssetBundleStream,                          // 78
    ReplayEvent_CreateDecalSet,                                         // 79
    ReplayEvent_AddDecal,                                         // 80
    ReplayEvent_StartWorldEffect,                                         // 81
    ReplayEvent_StopWorldEffect,                                         // 82
    ReplayEvent_SetFlameEmission,                                         // 83
    ReplayEvent_SetRegionWalls,                                         // 84
    ReplayEvent_SetScreenBlur,                                         // 85
    ReplayEvent_SetEntityModelValue,                                         // 86
    ReplayEvent_HideObject,                                         // 87
    ReplayEvent_ShowObject,                                         // 88
    ReplayEvent_SpawnGate,                                      // 89
    ReplayEvent_SetGateState,                                         // 90
    ReplayEvent_SpawnMrPatch,                                         // 91
    ReplayEvent_AddRagdollBody,                                         // 92
    ReplayEvent_ShowScoreTimeAward,                                         // 93
    NoEvent,                                                    // 94
    NoEvent,                                                    // 95
    ReplayEvent_SetUpScoresFromOldRecord,                                         // 96
    ReplayEvent_SetShownTime,                                         // 97
    ReplayEvent_SetSideScore,                                         // 98
    ReplayEvent_SetSidePlace,                                         // 99
    ReplayEvent_SetPlayerScore,                                        // 100
    ReplayEvent_SetPlayerMedalAndPlace,                                        // 101
    ReplayEvent_SetResults,                                        // 102
    ReplayEvent_TransitionBegin,                                // 103
    ReplayEvent_TransitionEnd,                                  // 104
    ReplayEvent_SpawnObject,                                    // 105
    ReplayEvent_DestroyObject,                                  // 106
    ReplayEvent_EnableControls,                                        // 107
    NoEvent,                                                    // 108
    NoEvent,                                                    // 109
    ReplayEvent_CreateDigitModels,                                           // 110
    ReplayEvent_ShowScoreScene,                                           // 111
    ReplayEvent_SetUpScores,                                           // 112
    ReplayEvent_SetResultSideScores,                                           // 113
    ReplayEvent_ShowHologram,                                           // 114
    ReplayEvent_SetObjectOpacity,                                           // 115
    ReplayEvent_SetVehicleChameleon,                                           // 116
    ReplayEvent_SwitchBlockSpotlights,                                           // 117
    ReplayEvent_SetObjectFaded,                                           // 118
    ReplayEvent_SetVehicleWrecked,                                           // 119
    ReplayEvent_OffsetMovingPartByBody,                                           // 120
    NoEvent,                                                    // 121
};
