#include "game/cutscene.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/array.h"
#include "core/asset_key.h"
#include "core/caff.h"
#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "core/io/file_manager.h"
#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/anim_events.h"
#include "game/animation.h"
#include "game/app.h"
#include "game/audio.h"
#include "game/audio_main.h"
#include "game/camera.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/game_mode.h"
#include "game/ingame_view.h"
#include "game/input.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/localization.h"
#include "game/model_instance.h"
#include "game/model_textures.h"
#include "game/movie.h"
#include "game/objects.h"
#include "game/profiles.h"
#include "game/r1_audio.h"
#include "game/script_conditions.h"
#include "game/session.h"
#include "game/world_effects.h"
#include "game/worlds.h"

// Types 5, 9, 23 to 25 and 31 hold a function that does nothing (0x824E3AD0) on the Xbox; null skips them the same.
AnimEventType g_animEventTypes[kAnimEventTypeCount] = { // 0x82D9CA38
    {nullptr, nullptr},
    {CutsceneEvent_PlayCue, nullptr},
    {CutsceneEvent_PlayActorSound, nullptr},
    {nullptr, nullptr},
    {CutsceneEvent_SpawnParticles, nullptr},
    {nullptr, nullptr},
    {CutsceneEvent_SetLight, nullptr},
    {CutsceneEvent_SetAmbientColour, nullptr},
    {CutsceneEvent_ShowFakePauseScreen, nullptr},
    {nullptr, nullptr},
    {CutsceneEvent_SetActiveValue, nullptr},
    {CutsceneEvent_ClearActiveValue, nullptr},
    {CutsceneEvent_PlaySound, nullptr},
    {Unreferenced_822D2550, nullptr},
    {CutsceneEvent_ActivateObjects, nullptr},
    {nullptr, nullptr},
    {nullptr, nullptr},
    {CutsceneEvent_ReportValue, nullptr},
    {CutsceneEvent_SetCameraPath, nullptr},
    {CutsceneEvent_SpawnParticlesAtPoint, nullptr},
    {CutsceneEvent_SpawnParticlesAtPointKinds, nullptr},
    {CutsceneEvent_SpawnParticlesAtBone, nullptr},
    {CutsceneEvent_RumblePad, nullptr},
    {nullptr, nullptr},
    {nullptr, nullptr},
    {nullptr, nullptr},
    {CutsceneEvent_PlayCue, nullptr},
    {nullptr, nullptr},
    {nullptr, nullptr},
    {CutsceneEvent_ShakeCamera, nullptr},
    {CutsceneEvent_SpawnActorMotionBlur, nullptr},
    {nullptr, nullptr},
    {CutsceneEvent_BlendOnValueChange, nullptr},
    {CutsceneEvent_ShakeCameraOnCurve, nullptr},
    {CutsceneEvent_OverrideDepthOfField, nullptr},
    {CutsceneEvent_SetSoundDistanceScale, nullptr},
    {CutsceneEvent_LoopWhileHeld, nullptr},
    {CutsceneEvent_SetActorModelValue, nullptr},
    {CutsceneEvent_PlayCustomStateAnim, nullptr},
    {CutsceneEvent_StartActorEffects, nullptr},
    {CutsceneEvent_StopActorEffects, nullptr},
    {CutsceneEvent_ForceSceneryDetail, nullptr},
    {CutsceneEvent_RestoreSceneryDetail, nullptr},
    {CutsceneEvent_PlayAvatarCustomAnim, nullptr},
    {CutsceneEvent_TurnOnVehicleChameleon, nullptr},
    {CutsceneEvent_TurnOffVehicleChameleon, nullptr},
    {CutsceneEvent_BlendBloomTint, nullptr},
    {CutsceneEvent_PulseActorTint, nullptr},
    {CutsceneEvent_ZapBetweenActors, nullptr},
    {CutsceneEvent_SetCategoryVolumes, nullptr},
    {CutsceneEvent_SetActorTint, nullptr},
    {CutsceneEvent_HideActor, nullptr},
    {CutsceneEvent_ActivateAvatarChild, nullptr},
    {CutsceneEvent_BlurScreen, nullptr},
    {CutsceneEvent_OverrideLighting, nullptr},
    {CutsceneEvent_BlendLightingIntensity, nullptr},
    {CutsceneEvent_HideAmbientEffects, nullptr},
    {CutsceneEvent_BreakUpActor, nullptr},
    {CutsceneEvent_PlayMovie, nullptr},
    {CutsceneEvent_SetUnderwaterView, nullptr},
    {CutsceneEvent_HideObject, nullptr},
    {CutsceneEvent_PlayCueForLanguage, nullptr},
};

const uint32_t kAnimEventSizes[kAnimEventTypeCount] = { // 0x82110FF8
    0x14, 0x1C, 0x20, 0x50, 0x14, 0x14, 0x20, 0x14, 0x14, 0x18, 0x14, 0x14, 0x24, 0x14, 0x54, 0x14,
    0x20, 0x14, 0x14, 0x30, 0x30, 0x30, 0x18, 0x1C, 0x28, 0x14, 0x18, 0x28, 0x18, 0x30, 0x20, 0x1C,
    0x28, 0x6C, 0x20, 0x14, 0x10, 0x1C, 0x58, 0x60, 0x5C, 0x110, 0x10, 0x20, 0x18, 0x18, 0x1C, 0x28,
    0x14, 0x14, 0x18, 0x18, 0x18, 0x18, 0x6C, 0x1C, 0x10, 0x14, 0x1C, 0x14, 0x14, 0x5C,
};

namespace
{
constexpr uint8_t kAnyDatabase = 0xFF;
constexpr AssetId kDoubledModel = 0x4FD29F1;

AssetId g_cutsceneActorParams; // 0x82DE97D8, the params Cutscene_CreateActor copies when set; nothing writes it


CutsceneEvent* NextEvent(CutsceneEvent* event)
{
    return reinterpret_cast<CutsceneEvent*>(reinterpret_cast<uint8_t*>(event) + kAnimEventSizes[event->type]);
}

// Reads of an event's data at its Xbox offsets, each the width the Xbox loads.
template <typename T>
T* EventData(CutsceneEvent* event, uint32_t offset)
{
    return reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(event) + offset);
}
template <typename T>
T EventValue(const CutsceneEvent* event, uint32_t offset)
{
    T value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(event) + offset, sizeof(value));
    return value;
}
const AssetId* EventAsset(const CutsceneEvent* event, uint32_t offset)
{
    return reinterpret_cast<const AssetId*>(reinterpret_cast<const uint8_t*>(event) + offset);
}
const char* EventString(const CutsceneEvent* event, uint32_t offset)
{
    return reinterpret_cast<const char*>(event) + offset;
}

// The game's inlined random number: an LCG step, its low 23 bits as the mantissa of a float in [1, 2), less 1.
float RandomUnit()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    const uint32_t bits = (g_randomSeed & 0x7FFFFF) | 0x3F800000;
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value - 1.0f;
}

// The entity of the actor whose track has the id, or null.
Entity* ActorEntity(const Cutscene* cutscene, uint8_t id)
{
    const int32_t index = Cutscene_FindActorIndex(cutscene, id);
    return index == -1 ? nullptr : cutscene->actors[index].entity;
}

// The world object whose elementId is the id, or null; id 0 finds none.
WorldEntityObject* FindObjectById(const GameWorld* world, uint16_t id)
{
    if (!id)
        return nullptr;
    for (const WorldObjectEntry* entry = InlineArray_Begin<const WorldObjectEntry>(world->objects);
         entry < InlineArray_End<const WorldObjectEntry>(world->objects); ++entry)
    {
        if (entry->object->elementId == id)
            return entry->object;
    }
    return nullptr;
}

GameWorld* CutsceneWorld(const Cutscene* cutscene)
{
    return cutscene->player->world;
}

const CutsceneTrack* Tracks(const CutsceneAsset* asset)
{
    return reinterpret_cast<const CutsceneTrack*>(Caff_Pointer(asset->tracks));
}

WorldEntityObject* AsObject(Entity* entity)
{
    return reinterpret_cast<WorldEntityObject*>(entity);
}

float WorldFrameTime(const GameWorld* world)
{
    return world->clock.stopTime <= 0.0f ? world->clock.timeScale * g_frameTime : 0.0f;
}

void PostCutsceneMessage(GameWorld* world, int32_t type, Cutscene* cutscene)
{
    WorldMessageObject message;
    WorldMessage_Init(&message, type);
    message.object = cutscene;
    World_SendToObjects(world, &message);
    WorldMessages_Post(world, &message);
}

ModelInstance* Instance(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

// The model asset an entity's model leads to, as ModelAsset_SetTopMipsWanted takes it, or null.
ModelAsset* EntityModel(const Entity* entity)
{
    return entity->model ? Instance(entity)->asset : nullptr;
}
} // namespace

namespace
{
constexpr int32_t kCutCamNotStarted = -1;
constexpr int32_t kCutCamDone = -2;
constexpr int32_t kKeyHolding = 0;
constexpr int32_t kKeyMoving = 1;
constexpr int32_t kKeyDone = 2;
constexpr float kCutCamLastDepthOfField = 0.8f; // flt_82108A34

int32_t KeyCount(const Array* keys)
{
    return static_cast<int32_t>((keys->end - keys->begin) / keys->elementSize);
}

CutCamKey* KeyAt(const Array* keys, int32_t index)
{
    return reinterpret_cast<CutCamKey*>(keys->begin + keys->elementSize * index);
}

// The key after the playing one, or null at the end.
CutCamKey* NextKey(const CutCam* cutCam)
{
    const int32_t index = cutCam->keyIndex;
    if (index == kCutCamDone || index + 1 >= KeyCount(cutCam->keys))
        return nullptr;
    return KeyAt(cutCam->keys, index + 1);
}

// Puts the camera at the key, with its fov, angles and depthOfField values.
void ApplyKey(Camera* camera, const CutCamKey* key)
{
    camera->position = key->position;
    camera->focalLength = key->fov;
    camera->pitch = key->angles[0];
    camera->yaw = key->angles[1];
    camera->roll = key->angles[2];
    if (key->usesDepthOfField)
    {
        camera->flags |= kCameraFlagDepthOfField;
        for (int i = 0; i < 4; ++i)
            camera->depthOfField[i] = key->depthOfField[i];
        camera->depthOfField[4] = kCutCamLastDepthOfField;
    }
    else
    {
        camera->flags &= ~kCameraFlagDepthOfField;
    }
}

Vec4 Scaled(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

float Length3(const Vec4& v)
{
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

// One key of a cutcam asset, 60 bytes.
struct CutCamAssetKey
{
    float position[3];         // 0x00, the position
    float angles[3];           // 0x0C, the angles
    uint32_t moveKind;         // 0x18, how it moves
    float fov;                 // 0x1C, the fov
    float holdTime;            // 0x20, the hold time
    float moveTime;            // 0x24, how long the move takes
    uint32_t usesDepthOfField; // 0x28, set when depthOfField is used
    float depthOfField[4];     // 0x2C
};
static_assert(sizeof(CutCamAssetKey) == 60);
} // namespace

// 0x822D1468. Readies a queued cut camera, with a key for each of the asset's; a key without a hold time starts
// out moving, unless it cuts or speeds up.
void CutCam_Init(CutCamQueue* queue, CutCam* cutCam, const void* keys, int32_t count)
{
    cutCam->keys = nullptr;
    cutCam->keyIndex = kCutCamNotStarted;
    cutCam->unkE4 = 0.0f;
    cutCam->viewport = 0;
    cutCam->owner = queue->owner;
    cutCam->onStart = nullptr;
    cutCam->startData = nullptr;
    cutCam->onDone = nullptr;
    cutCam->doneData = nullptr;
    Camera_Init(&cutCam->camera, "cutcam", 1);
    if (!keys)
        return;
    cutCam->keys = Array_Create(sizeof(CutCamKey), count);
    const auto* from = static_cast<const CutCamAssetKey*>(keys);
    for (int32_t i = 0; i < count; ++i, ++from)
    {
        auto* const key = static_cast<CutCamKey*>(Array_Push(&cutCam->keys));
        std::memset(key, 0, cutCam->keys->elementSize);
        key->fov = from->fov;
        key->moveKind = static_cast<int32_t>(from->moveKind);
        key->position = Vec4{from->position[0], from->position[1], from->position[2], 0.0f};
        key->angles[0] = from->angles[0];
        key->angles[1] = from->angles[1];
        key->angles[2] = from->angles[2];
        key->holdTime = from->holdTime;
        key->moveDuration = from->moveTime;
        key->usesDepthOfField = static_cast<int32_t>(from->usesDepthOfField);
        if (key->usesDepthOfField)
        {
            for (int j = 0; j < 4; ++j)
                key->depthOfField[j] = from->depthOfField[j];
        }
        if (key->holdTime == 0.0f && from->moveKind >= 1)
        {
            if (from->moveKind < 3)
                key->state = kKeyMoving;
        }
        else
        {
            key->state = kKeyHolding;
        }
        key->stateChanged = 1;
    }
}

// 0x822D15F0. Adds the camera, selects it, and puts it at the first key; without keys it's done at once.
void CutCam_Start(CutCam* cutCam)
{
    CameraSystem_AddCamera(cutCam->viewport, &cutCam->camera, 0);
    CameraList_SelectByName(cutCam->viewport, "cutcam");
    Array* const keys = cutCam->keys;
    if (!keys || !KeyCount(keys))
    {
        cutCam->keyIndex = kCutCamDone;
        return;
    }
    cutCam->keyIndex = 0;
    ApplyKey(&cutCam->camera, KeyAt(keys, 0));
}

// 0x822D1708. Starts it on first use, plays the current key, and once done takes the camera out and reports it.
bool CutCam_Update(CutCam* cutCam, float frameTime)
{
    bool played = false;
    if (cutCam->keyIndex == kCutCamNotStarted)
    {
        if (cutCam->onStart)
            cutCam->onStart(cutCam, cutCam->startData);
        else
            CutCam_Start(cutCam);
    }
    if (cutCam->keys && cutCam->keyIndex >= 0 && cutCam->keyIndex < KeyCount(cutCam->keys))
    {
        CutCam_AdvanceKeyframe(cutCam, frameTime);
        played = true;
    }
    if (cutCam->keyIndex == kCutCamDone)
    {
        CameraSystem_RemoveCamera(&cutCam->camera);
        if (cutCam->onDone)
            cutCam->onDone(cutCam, cutCam->doneData);
    }
    return played;
}

// 0x822D17F0. A key holds until its time runs out, then cuts or moves to the next one; done moves the camera on.
int32_t CutCam_AdvanceKeyframe(CutCam* cutCam, float frameTime)
{
    CutCamKey* const key = KeyAt(cutCam->keys, cutCam->keyIndex);
    key->holdTime -= frameTime;
    int32_t state;
    switch (key->state)
    {
    case kKeyHolding:
        state = kKeyHolding;
        if (key->holdTime < 0.0f)
            state = key->moveKind == 0 ? kKeyDone : (static_cast<uint32_t>(key->moveKind) < 3 ? kKeyMoving : kKeyHolding);
        break;
    case kKeyMoving:
        state = CutCam_MoveTowardNextKey(key, cutCam, frameTime);
        break;
    case kKeyDone:
        state = kKeyDone;
        break;
    default:
        state = 3;
        break;
    }
    if (key->stateChanged)
        key->stateChanged = 0;
    if (state != key->state)
    {
        key->state = state;
        key->stateChanged = 1;
    }
    if (key->state == kKeyDone)
    {
        if (CutCamKey* const next = NextKey(cutCam))
        {
            ApplyKey(&cutCam->camera, next);
            ++cutCam->keyIndex;
        }
        else
        {
            cutCam->keyIndex = kCutCamDone;
        }
    }
    return state;
}

// 0x822D19C0. Moves the camera from the key toward the next: on the first update it works out the rates, mode 1 at
// a steady speed and mode 2 speeding up to halfway then slowing. Done once the position and angles arrive.
int32_t CutCam_MoveTowardNextKey(CutCamKey* key, CutCam* cutCam, float frameTime)
{
    constexpr Vec4 kZero{0.0f, 0.0f, 0.0f, 0.0f};
    const CutCamKey* const next = NextKey(cutCam);
    if (!next)
        return kKeyDone;
    if (key->stateChanged)
    {
        const Vec4 delta{next->position.x - key->position.x, next->position.y - key->position.y, next->position.z - key->position.z,
                         next->position.w - key->position.w};
        float angles[3];
        EulerAngles_Difference(angles, next->angles, key->angles);
        const float length = Length3(delta);
        const float largest = std::max(std::fabs(angles[0]), std::max(std::fabs(angles[1]), std::fabs(angles[2])));
        key->turnSpeed = largest;
        key->fovSpeed = next->fov - key->fov;
        for (int i = 0; i < 4; ++i)
            key->depthOfFieldChange[i] = next->depthOfField[i] - key->depthOfField[i];
        key->moveTime = 0.0f;
        key->distanceMoved = 0.0f;
        key->halfDistance = length * 0.5f;
        const float duration = key->moveDuration;
        // The Xbox takes the zero vectors from registers it doesn't set here.
        if (duration == 0.0f)
        {
            key->velocity = kZero;
            key->acceleration = kZero;
        }
        else
        {
            const float inverse = 1.0f / duration;
            key->turnSpeed = largest * inverse;
            key->fovSpeed *= inverse;
            if (key->moveKind == 1)
            {
                key->velocity = Scaled(delta, inverse);
                key->acceleration = kZero;
            }
            else if (key->moveKind == 2)
            {
                key->velocity = kZero;
                const float lengthSq = delta.x * delta.x + delta.y * delta.y + delta.z * delta.z;
                const Vec4 direction = lengthSq == 0.0f ? kZero : Scaled(delta, 1.0f / std::sqrt(lengthSq));
                const float acceleration = key->halfDistance * 2.0f / (duration * duration * 0.25f);
                key->acceleration = Scaled(direction, acceleration);
            }
        }
    }

    key->moveTime += frameTime;
    const float push = key->distanceMoved >= key->halfDistance ? -frameTime : frameTime;
    const Vec4& acceleration = key->acceleration;
    key->velocity = Vec4{acceleration.x * push + key->velocity.x, acceleration.y * push + key->velocity.y,
                      acceleration.z * push + key->velocity.z, acceleration.w * push + key->velocity.w};
    const Vec4 step = Scaled(key->velocity, frameTime);
    key->distanceMoved += Length3(step);
    if (key->moveTime < key->moveDuration)
        key->position = Vec4{key->position.x + step.x, key->position.y + step.y, key->position.z + step.z, key->position.w + step.w};
    else
        key->position = next->position;
    for (int i = 0; i < 3; ++i)
        key->angles[i] = Angle_StepToward(key->angles[i], next->angles[i], key->turnSpeed, frameTime);
    key->fov += key->fovSpeed * frameTime;
    for (int i = 0; i < 4; ++i)
        key->depthOfField[i] += key->depthOfFieldChange[i] * frameTime;
    ApplyKey(&cutCam->camera, key);

    const bool arrived = next->position.x == key->position.x && next->position.y == key->position.y && next->position.z == key->position.z;
    if (arrived && EulerAngles_AreSameRotation(key->angles, next->angles))
        return kKeyDone;
    return key->state;
}

// 0x822D1E28
void CutCamQueue_Clear(CutCamQueue* queue)
{
    for (uint32_t count = RingQueue_Count(queue); count; --count)
        CutCamQueue_PopFront(queue);
}

// 0x822D1EB8. The Xbox reads the front without checking for an empty queue.
void CutCamQueue_PopFront(CutCamQueue* queue)
{
    auto* const front = reinterpret_cast<CutCam*>(RingQueue_Front(queue->queue));
    CameraSystem_RemoveCamera(&front->camera);
    if (front->keys)
    {
        Mem_Free(front->keys);
        front->keys = nullptr;
    }
    RingQueue_PopFront(queue->queue);
}

// 0x822D1F70. Fills the shared spawn params with the entity's place and scale, attached as given.
ParticleSpawnParams* ParticleSpawnParams_InitFromEntity(Entity* entity, const ParticleSpawnAttach* attach)
{
    static ParticleSpawnParams params{}; // 0x82E2B760
    params.flags = 0;
    params.attach = attach;
    params.flags |= 8;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    params.position[0] = entity->position.x;
    params.position[1] = entity->position.y;
    params.position[2] = entity->position.z;
    params.flags |= 1 | 4;
    params.angles[0] = angles[0];
    params.angles[1] = angles[1];
    params.angles[2] = angles[2];
    params.flags |= 0x40;
    params.scale = entity->scaleZ;
    return &params;
}

// 0x822D2058. Runs each event's handler with the phase the time step puts it in: 0 as it starts, 1 as it ends and 2
// while it runs; finishing makes each of those 3. With skip set the events are only walked.
void Cutscene_DispatchEvents(Cutscene* cutscene, CutsceneEventState* state, CutsceneEvent* events, Entity* actor,
                             float time, float previous, int32_t finish, int32_t skip)
{
    for (CutsceneEvent* event = events; event->type; event = NextEvent(event))
    {
        if (skip)
            continue;
        const float start = event->startTime;
        const float end = event->endTime;
        int32_t phase;
        if (start >= previous && (start < time || finish))
            phase = finish ? kAnimEventFinish : kAnimEventStart;
        else if (end == 0.0f)
            continue;
        else if (end >= previous && (end < time || finish))
            phase = finish ? kAnimEventFinish : kAnimEventEnd;
        else if (start < time && (time < end || finish))
            phase = finish ? kAnimEventFinish : kAnimEventRun;
        else
            continue;

        if (const AnimEventHandler handler = g_animEventTypes[event->type].handler)
            handler(cutscene, state, event, actor, phase);
    }
}

// 0x822D21C0
void Cutscene_FinishEvents(Cutscene* cutscene, CutsceneEventState* state, CutsceneEvent* events, Entity* actor,
                           float time, float previous)
{
    Cutscene_DispatchEvents(cutscene, state, events, actor, time, previous, 1, 0);
    state->unk0C = 0;
    state->activeEventValue = 0;
}

// 0x822D2268. Runs World_PreopenMovie on the data of each type 58 event in the asset.
void Cutscene_PreopenMovies(void* context, const AssetId* id)
{
    AssetKey key(*id);
    if (!FileManager_Contains(&key, kAnyDatabase))
        return;
    auto* const events = static_cast<CutsceneEvent*>(Asset_Get(id, 1));
    if (!events)
        return;
    for (CutsceneEvent* event = events; event->type; event = NextEvent(event))
    {
        if (event->type == 58)
            World_PreopenMovie(static_cast<GameWorld*>(context),
                                          reinterpret_cast<const AssetId*>(event + 1));
    }
    Asset_Release(events);
}

// 0x822D2328. Touches the assets the events name, so they're loaded before they play.
void Cutscene_PrecacheEventAssets(CutsceneEvent* events)
{
    if (!events)
        return;
    for (CutsceneEvent* event = events; event->type; event = NextEvent(event))
    {
        uint32_t offset;
        switch (event->type)
        {
        case 4:
        case 16:
        case 18:
            offset = 0x10;
            break;
        case 19:
        case 20:
        case 21:
        case 22:
            offset = 0x14;
            break;
        case 38:
            if (void* asset = Asset_Get(EventAsset(event, 0x50), 0))
                Asset_Release(asset);
            offset = 0x54;
            break;
        default:
            continue;
        }
        if (void* asset = Asset_Get(EventAsset(event, offset), 0))
            Asset_Release(asset);
    }
}

// 0x822D2410. Notes the event's value in the state as it starts, unless finishing.
void CutsceneEvent_SetActiveValue(Cutscene*, CutsceneEventState* state, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventFinish)
        state->activeEventValue = *reinterpret_cast<const uint32_t*>(event + 1);
}

// 0x822D2450. Clears the state's value when it's this event's.
void CutsceneEvent_ClearActiveValue(Cutscene*, CutsceneEventState* state, CutsceneEvent* event, Entity*, int32_t)
{
    if (state->activeEventValue == *reinterpret_cast<const uint32_t*>(event + 1))
        state->activeEventValue = 0;
}

// 0x822D2470. Turns on the chameleon blocks of the actor's vehicle (type 267) as it starts.
void CutsceneEvent_TurnOnVehicleChameleon(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart)
        return;
    Entity* const entity = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x10));
    if (entity && entity->type == 267)
        Vehicle_SetChameleon(entity, 1, EventValue<uint32_t>(event, 0x14));
}

// 0x822D24E0. Turns them off as it starts.
void CutsceneEvent_TurnOffVehicleChameleon(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart)
        return;
    Entity* const entity = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x10));
    if (entity && entity->type == 267)
        Vehicle_SetChameleon(entity, 0, EventValue<uint32_t>(event, 0x14));
}

// 0x822D2550. Sets the actor's unk18 while the event runs.
void Unreferenced_822D2550(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart && phase != kAnimEventEnd)
        return;
    const int32_t index = Cutscene_FindActorIndex(cutscene, static_cast<uint8_t>(EventValue<uint16_t>(event, 0x10)));
    if (index != -1)
        cutscene->actors[index].unk18 = phase == kAnimEventStart ? 1 : 0;
}

namespace
{
// Sends the message to the object with the event's id (0x50), or without one to the objects of its named type.
void SendToEventObjects(Cutscene* cutscene, const CutsceneEvent* event, WorldMessage* message)
{
    const uint32_t id = EventValue<uint32_t>(event, 0x50);
    GameWorld* const world = CutsceneWorld(cutscene);
    if (!id)
        World_SendToObjectsOfType(world, message, ObjType_FindByName(EventString(event, 0x10)));
    else if (WorldEntityObject* const object = FindObjectById(world, static_cast<uint16_t>(id)))
        object->HandleMessage(message);
}
} // namespace

// 0x822D25D0. Activates the event's objects as it starts and deactivates them as it ends; finishing does both.
void CutsceneEvent_ActivateObjects(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    WorldMessage activate;
    WorldMessage deactivate;
    switch (phase)
    {
    case kAnimEventStart:
        WorldMessage_Init(&activate, kObjMsgGeneralActivate);
        SendToEventObjects(cutscene, event, &activate);
        break;
    case kAnimEventEnd:
        WorldMessage_Init(&deactivate, kObjMsgGeneralDeactivate);
        SendToEventObjects(cutscene, event, &deactivate);
        break;
    case kAnimEventFinish:
        WorldMessage_Init(&activate, kObjMsgGeneralActivate);
        WorldMessage_Init(&deactivate, kObjMsgGeneralDeactivate);
        SendToEventObjects(cutscene, event, &activate);
        SendToEventObjects(cutscene, event, &deactivate);
        break;
    default:
        break;
    }
}

// 0x822D27F0. Raises the hiddenCount of the object with the id (0x10) as it starts, from 0 only, and lowers it as it
// ends or finishes; each change goes to LevelScript_RecordVisibility.
void CutsceneEvent_HideObject(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart && phase != kAnimEventEnd && phase != kAnimEventFinish)
        return;
    const uint32_t id = EventValue<uint32_t>(event, 0x10);
    if (!id)
        return;
    auto* const entity = reinterpret_cast<Entity*>(FindObjectById(CutsceneWorld(cutscene), static_cast<uint16_t>(id)));
    if (!entity)
        return;
    if (phase == kAnimEventStart)
    {
        if (entity->hiddenCount)
            return;
        entity->hiddenCount = 1;
    }
    else
    {
        if (!entity->hiddenCount)
            return;
        --entity->hiddenCount;
    }
    LevelScript_RecordVisibility(entity);
}

// 0x822D28E8. Hands the event's value to the cutscene's callback, every phase.
void CutsceneEvent_ReportValue(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    if (cutscene->valueCallback)
        cutscene->valueCallback(cutscene, cutscene->valueContext, EventValue<uint32_t>(event, 0x10));
}

// 0x822D2908. Takes the camera path from the event, every phase; the one held before isn't released.
void CutsceneEvent_SetCameraPath(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    CutscenePlayer* const player = cutscene->player;
    auto* const path = static_cast<CutsceneCameraPath*>(Asset_Get(EventAsset(event, 0x10), 0));
    player->cameraPath = path;
    player->pathTime = path->length;
}

// 0x822D2948. Holds the cutscene from the event's start to its end: at the end, while held, it seeks back to the start.
void CutsceneEvent_LoopWhileHeld(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase == kAnimEventStart)
    {
        cutscene->isHeldByDialog = 1;
        cutscene->seeksToEnd = 0;
        cutscene->seekTime = event->endTime;
    }
    else if (phase == kAnimEventEnd)
    {
        if (cutscene->isHeldByDialog)
        {
            Cutscene_SeekNormalized(cutscene, event->startTime / cutscene->length, false);
            return;
        }
        cutscene->seekTime = -1.0f;
    }
}

// 0x822D29A0. Sets one of the actor's 4-bit model values, every phase.
void CutsceneEvent_SetActorModelValue(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    if (Entity* const entity = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x10)))
        Entity_SetModelValue(entity, static_cast<uint8_t>(EventValue<uint32_t>(event, 0x14)),
                             static_cast<uint8_t>(EventValue<uint32_t>(event, 0x18)), false);
}

// 0x822D2A08. Sends objMsgId_Actor_PlayCustomStateAnimation with the event's two anims to the objects of its named
// type, every phase.
void CutsceneEvent_PlayCustomStateAnim(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    const int32_t type = ObjType_FindByName(EventString(event, 0x10));
    WorldMessageCustomStateAnim message;
    WorldMessage_Init(&message, kObjMsgActorPlayCustomStateAnimation);
    message.animationId = EventValue<uint32_t>(event, 0x50);
    message.animationEventsId = EventValue<uint32_t>(event, 0x54);
    World_SendToObjectsOfType(CutsceneWorld(cutscene), &message, type);
}

// 0x822D2A60. Opens scene 80 as it starts, keeping its id in the event, and closes it as it ends or finishes.
void CutsceneEvent_ShowFakePauseScreen(Cutscene*, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    uint32_t* const scene = EventData<uint32_t>(event, 0x10);
    if (phase == kAnimEventStart)
    {
        *scene = App_OpenScene(g_app, 80, nullptr, g_firstPlayerPad, 0, 0, 0, 0, 0);
    }
    else if (phase == kAnimEventEnd || phase == kAnimEventFinish)
    {
        if (*scene != 0xFFFFFFFF)
        {
            App_CloseScene(g_app, scene, 0);
            *scene = 0xFFFFFFFF;
        }
    }
}

// 0x822D2B08. Posts objMsgId_Avatar_PlayCustomAnim with the event's four values, every phase.
void CutsceneEvent_PlayAvatarCustomAnim(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    WorldMessageCustomAnim message;
    WorldMessage_Init(&message, kObjMsgAvatarPlayCustomAnim);
    for (int i = 0; i < 4; ++i)
        message.blockAnimIds[i] = EventValue<uint32_t>(event, 0x10 + i * 4);
    World_SendToObjects(CutsceneWorld(cutscene), &message);
}

// 0x822D2B78. Fades the Sfx, Music and Speech categories to the event's volume at once as it starts, and back to the
// Sfx volume as it ends or finishes.
void CutsceneEvent_SetCategoryVolumes(Cutscene*, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase == kAnimEventStart)
    {
        const float volume = EventValue<float>(event, 0x10);
        Audio_FadeCategory("Sfx", volume, 0.0f);
        Audio_FadeCategory("Music", volume, 0.0f);
        Audio_FadeCategory("Speech", volume, 0.0f);
    }
    else if (phase == kAnimEventEnd || phase == kAnimEventFinish)
    {
        Audio_FadeCategory("Sfx", g_sfxVolume, 0.0f);
        Audio_FadeCategory("Music", g_sfxVolume, 0.0f);
        Audio_FadeCategory("Speech", g_sfxVolume, 0.0f);
    }
}

// 0x822D2C40. Posts objMsgId_Avatar_ActivateChild with the event's two values, on as it starts and off as it ends.
void CutsceneEvent_ActivateAvatarChild(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart && phase != kAnimEventEnd)
        return;
    WorldMessageActivateChild message;
    WorldMessage_Init(&message, kObjMsgAvatarActivateChild);
    message.vehicleId = EventValue<uint32_t>(event, 0x10);
    message.blockAssetId = EventValue<uint32_t>(event, 0x14);
    message.isActive = phase == kAnimEventStart;
    World_SendToObjects(CutsceneWorld(cutscene), &message);
}

namespace
{
// The entity events 39 and 40 work on: the level's scenery when 0x10 is set and there is one, else the actor (0x14).
Entity* EffectEventEntity(const Cutscene* cutscene, const CutsceneEvent* event)
{
    if (EventValue<uint32_t>(event, 0x10) && cutscene->scenery)
        return cutscene->scenery;
    return ActorEntity(cutscene, EventValue<uint8_t>(event, 0x14));
}

// Sets the parameter, then the scale when asked, on each of the entity's effects with the event's name (0x15), when the
// chance at 0x58 comes up.
void SetEventEffects(const Cutscene* cutscene, const CutsceneEvent* event, int32_t param, bool scale)
{
    if (RandomUnit() > EventValue<float>(event, 0x58))
        return;
    Entity* const entity = EffectEventEntity(cutscene, event);
    if (!entity)
        return;
    ModelInstance* const instance = Instance(entity);
    if (!CutsceneWorld(cutscene)->effectManager || !instance)
        return;
    const char* const name = EventString(event, 0x15);
    for (Effect* effect = LocatorList_FindByName(&instance->effects, name); effect;
         effect = LocatorList_FindNextByName(&instance->effects, name, effect))
    {
        EffectInstance* const target = effect->instance;
        target->SetParameter(param, 0);
        const float value = EventValue<float>(event, 0x5C);
        if (scale && value != 1.0f)
            target->SetParameter(20, EventValue<uint32_t>(event, 0x5C));
    }
}
} // namespace

// 0x822D2CA8. Starts the named effects as it starts (parameter 5), with the event's scale (parameter 20) unless 1.
void CutsceneEvent_StartActorEffects(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase == kAnimEventStart)
        SetEventEffects(cutscene, event, 5, true);
}

// 0x822D2E00. Stops the named effects as it starts (parameter 0).
void CutsceneEvent_StopActorEffects(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase == kAnimEventStart)
        SetEventEffects(cutscene, event, 0, false);
}

// 0x822D2F20. Spawns the event's particle asset, every phase.
void CutsceneEvent_SpawnParticles(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    ParticleManager_SpawnFromAsset(&CutsceneWorld(cutscene)->particles, EventAsset(event, 0x10), nullptr);
}

// 0x822D2F40. Rumbles the first player's pad with the event's asset as it starts, from the actor (0x10), else from the
// camera, else from the origin.
void CutsceneEvent_RumblePad(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart || !EventValue<uint32_t>(event, 0x14))
        return;
    Vec4 position;
    const int32_t index = Cutscene_FindActorIndex(cutscene, EventValue<uint8_t>(event, 0x10));
    if (index != -1)
        position = cutscene->actors[index].entity->position;
    else if (g_currentCamera)
        position = g_currentCamera->position;
    else
        position = Vec4{0.0f, 0.0f, 0.0f, 0.0f};
    if (Profile* const player = g_session.players[0])
        RumbleEffects_Play(EventAsset(event, 0x14), &position, 1.0f, player->padIndex);
}

namespace
{
// The place and scale events 29 and 33 take from the actor; scaleByModel picks modelScale times scaleX over scaleZ.
// With no actor the scale is the cutscene's cameraScale.z.
bool ActorPlaceAndScale(const Cutscene* cutscene, uint8_t id, bool scaleByModel, Vec4* position, float* scale)
{
    const int32_t index = Cutscene_FindActorIndex(cutscene, id);
    if (index == -1)
    {
        *scale = cutscene->cameraScale.z;
        return false;
    }
    const Entity* const entity = cutscene->actors[index].entity;
    *position = entity->position;
    *scale = scaleByModel ? entity->modelScale * entity->scaleX : entity->scaleZ;
    return true;
}
} // namespace

// 0x822D3000. Starts a camera shake of the event's kind, scaled by the actor and placed at it when 0x20 is set.
// Without an actor that place is a register the Xbox never set; the port uses the origin.
void CutsceneEvent_ShakeCamera(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart)
        return;
    Vec4 position = {0.0f, 0.0f, 0.0f, 0.0f};
    float scale;
    ActorPlaceAndScale(cutscene, EventValue<uint8_t>(event, 0x10), EventValue<uint32_t>(event, 0x2C) != 0, &position,
                       &scale);
    const float offset = EventValue<float>(event, 0x18) * scale;
    const float decay = EventValue<float>(event, 0x1C);
    CameraEffect* const request = CameraEffects_Add(static_cast<uint8_t>(EventValue<uint32_t>(event, 0x14)));
    request->offset = offset;
    request->decay = decay;
    if (EventValue<uint32_t>(event, 0x20))
    {
        request->position = position;
        request->hasPosition = 1;
        request->nearDistance = EventValue<float>(event, 0x24) * scale;
        request->farDistance = EventValue<float>(event, 0x28) * scale;
    }
}

// 0x822D3100. Starts a camera shake on the curve at 0x1C for the event's length, scaled by the actor; with
// 0x5C set it's placed at the actor, or without one at the cutscene's cameraScale.
void CutsceneEvent_ShakeCameraOnCurve(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart)
        return;
    Vec4 position = cutscene->cameraScale;
    float scale;
    ActorPlaceAndScale(cutscene, EventValue<uint8_t>(event, 0x10), EventValue<uint32_t>(event, 0x68) != 0, &position,
                       &scale);
    const float length = event->endTime - event->startTime;
    const float strength = EventValue<float>(event, 0x18) * scale;
    const bool placed = EventValue<uint32_t>(event, 0x5C) != 0;
    CameraEffect* const request = CameraEffects_Add(static_cast<uint8_t>(EventValue<uint32_t>(event, 0x14)));
    request->curveKeyCount = 8;
    std::memcpy(request->curve, EventData<uint8_t>(event, 0x1C), sizeof(request->curve));
    request->amplitude = strength;
    request->duration = length;
    request->state = 2;
    request->time = 0.0f;
    request->offsetSign = strength >= 0.0f ? 1.0f : -1.0f;
    if (placed)
    {
        request->position = position;
        request->hasPosition = 1;
        request->nearDistance = EventValue<float>(event, 0x60) * scale;
        request->farDistance = EventValue<float>(event, 0x64) * scale;
    }
}

// 0x822D3268. Zeroes the actor's motionBlurTime as it starts and spawns motion blur at the event's rate while it runs;
// with 0x18 set a 4-bit model value (0x1C) is set to 0x1D around the call, then put back.
void CutsceneEvent_SpawnActorMotionBlur(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    Entity* const entity = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x10));
    if (!entity)
        return;
    if (phase == kAnimEventStart)
    {
        entity->motionBlurTime = 0.0f;
        return;
    }
    if (phase != kAnimEventRun)
        return;
    const bool swap = EventValue<uint32_t>(event, 0x18) != 0;
    const uint8_t index = EventValue<uint8_t>(event, 0x1C);
    uint8_t saved = 0;
    if (swap)
    {
        saved = Entity_GetModelValue(entity, index);
        Entity_SetModelValue(entity, index, EventValue<uint8_t>(event, 0x1D), false);
    }
    Entity_SpawnMotionBlur(entity, EventValue<float>(event, 0x14), &entity->motionBlurTime);
    if (swap)
        Entity_SetModelValue(entity, index, saved, false);
}

namespace
{
// The event's 8-bit colour (0x10 to 0x12) with alpha 1.
Vec4 EventColor(const CutsceneEvent* event)
{
    constexpr float kByteScale = 1.0f / 255.0f;
    return Vec4{EventValue<uint8_t>(event, 0x10) * kByteScale, EventValue<uint8_t>(event, 0x11) * kByteScale,
                EventValue<uint8_t>(event, 0x12) * kByteScale, 1.0f};
}
} // namespace

// 0x822D3338. Sets the light colour and its direction, unit z turned by the event's angles (0x14), every phase.
void CutsceneEvent_SetLight(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    const Vec4 color = EventColor(event);
    WorldEnvironment* const environment = CutsceneWorld(cutscene)->environment;
    // The Xbox makes unit z from v39 | v71, with v39 taken as zero as elsewhere.
    const Vec4 direction = Vector3_RotateByEulerXYZ(EventData<float>(event, 0x14), Vec4{0.0f, 0.0f, 1.0f, 0.0f});
    environment->records[0].lightColor = color;
    environment->records[0].lightDirection = direction;
}

// 0x822D3400. Sets the ambient colour and posts objMsgId_Scene_LightingUpdated, every phase.
void CutsceneEvent_SetAmbientColour(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    WorldMessage message;
    WorldEnvironment* const environment = CutsceneWorld(cutscene)->environment;
    environment->isApplied = 0;
    environment->records[0].ambientColor = EventColor(event);
    WorldMessage_Init(&message, kObjMsgSceneLightingUpdated);
    World_SendToObjects(environment->world, &message);
}

// 0x822D34D0. From its start, follows the value at 0x14: when it changes the old one goes to 0x20 and the blend (0x18)
// to 1, which then falls by the event's progress until it reaches 0 and the event stops following.
void CutsceneEvent_BlendOnValueChange(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    uint32_t* const active = EventData<uint32_t>(event, 0x1C);
    float* const blend = EventData<float>(event, 0x18);
    if (phase == kAnimEventStart)
        *active = 1;
    if (!*active)
        return;
    const uint32_t current = EventValue<uint32_t>(event, 0x14);
    uint32_t* const last = EventData<uint32_t>(event, 0x24);
    if (*last != current)
    {
        *EventData<uint32_t>(event, 0x20) = *last;
        *blend = 1.0f;
    }
    else
    {
        if (*blend > 0.0f)
            *blend -= (cutscene->time - event->startTime) / (event->endTime - event->startTime);
        if (*blend < 0.0f)
        {
            *blend = 0.0f;
            *active = 0;
        }
    }
    *last = current;
}

// 0x822D3568. Turns on the world's 0x680 effect with the event's four values as it starts, and off as it ends.
void CutsceneEvent_OverrideDepthOfField(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    WorldDepthOfField* const effect = CutsceneWorld(cutscene)->depthOfField;
    if (phase == kAnimEventStart)
    {
        effect->overrideRanges[2] = EventValue<float>(event, 0x14);
        effect->usesOverride = 1;
        effect->overrideRanges[3] = EventValue<float>(event, 0x1C);
        effect->overrideRanges[0] = EventValue<float>(event, 0x10);
        effect->overrideRanges[1] = EventValue<float>(event, 0x18);
        effect->overrideRanges[4] = 0.8f;
    }
    else if (phase == kAnimEventEnd)
    {
        effect->usesOverride = 0;
    }
}

// 0x822D35D8. While it runs, blends both environment records' bloomTint from 0x10 to 0x14 over the event; as it
// ends or finishes, with 0x18 set, puts them back to 1.
void CutsceneEvent_BlendBloomTint(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    WorldEnvironment* const environment = CutsceneWorld(cutscene)->environment;
    if (phase == kAnimEventRun)
    {
        const float value = Math_Remap(cutscene->time, event->startTime, event->endTime, EventValue<float>(event, 0x10),
                                       EventValue<float>(event, 0x14));
        for (WorldEnvironmentRecord& record : environment->records)
            record.bloomTint = value;
    }
    else if ((phase == kAnimEventEnd || phase == kAnimEventFinish) && EventValue<uint32_t>(event, 0x18))
    {
        for (WorldEnvironmentRecord& record : environment->records)
            record.bloomTint = 1.0f;
    }
}

// 0x822D3670. While it runs, tints the actor (0x14) towards the event's colour (0x10) scaled by 0x18, pulsing at a rate
// blended from 0x1C to 0x20; as it ends or finishes, with 0x24 set, clears the tint.
void CutsceneEvent_PulseActorTint(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    static const float kDefaultTint[4] = {1.0f, 1.0f, 1.0f, 1.0f}; // 0x821060A0
    Entity* const entity = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x14));
    if (!entity)
        return;
    ModelInstance* const instance = Instance(entity);
    if (phase == kAnimEventRun)
    {
        if (!instance)
            return;
        const float t = Math_Remap(cutscene->time, event->startTime, event->endTime, 0.0f, 1.0f);
        const float from = EventValue<float>(event, 0x1C);
        const float rate = (EventValue<float>(event, 0x20) - from) * t + from;
        float color[4];
        Color_UnpackArgb(EventValue<uint32_t>(event, 0x10), color);
        const float scale = EventValue<float>(event, 0x18);
        for (int i = 0; i < 3; ++i)
            color[i] = scale * ((color[i] - 1.0f) * t + 1.0f);
        color[3] = (color[3] - 1.0f) * t + 1.0f;
        if (instance->pulseStrength == 0.0f)
            instance->pulsePosition = 0.0f;
        instance->pulseStrength = rate;
        instance->pulsePeriod = 0.0f;
        instance->isPulsing = 0;
        instance->tintPulses = 0;
        instance->pulseUpdatesLeft = EventValue<uint32_t>(event, 0x24) ? 1 : -1;
        ModelInstance_SetTintColor(instance, color);
    }
    else if (phase == kAnimEventEnd || phase == kAnimEventFinish)
    {
        if (instance && EventValue<uint32_t>(event, 0x24))
            ModelInstance_SetTintColor(instance, kDefaultTint);
    }
}

// 0x822D37E8. Makes a zapper (ZapperEffect) from the actor at 0x10 to the one at 0x11 as it starts, and sends
// objMsgId_Effect_StopZapper for the first as it ends or finishes.
void CutsceneEvent_ZapBetweenActors(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase == kAnimEventStart)
    {
        Entity* const from = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x10));
        Entity* const to = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x11));
        if (!from || !to)
            return;
        new ZapperEffect(CutsceneWorld(cutscene), from, to);
    }
    else if (phase == kAnimEventEnd || phase == kAnimEventFinish)
    {
        Entity* const from = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x10));
        if (!from)
            return;
        WorldMessageObject message;
        WorldMessage_Init(&message, kObjMsgEffectStopZapper);
        message.object = from;
        WorldObjectHolder_SendMessage(CutsceneWorld(cutscene)->objectHolder, &message);
    }
}

// 0x822D3908. Tints the actor's (0x14) render graph slot 0 with the event's colour (0x10), every phase. The Xbox
// unpacks the colour with vector ops to what Color_UnpackArgb gives.
void CutsceneEvent_SetActorTint(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    Entity* const entity = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x14));
    if (!entity)
        return;
    ModelInstance* const instance = Instance(entity);
    if (!instance)
        return;
    float color[4];
    Color_UnpackArgb(EventValue<uint32_t>(event, 0x10), color);
    RenderGraphInstance_SetTint(reinterpret_cast<RenderGraphInstance*>(instance->renderGraph), 0, color[0], color[1],
                                color[2]);
}

// 0x822D39B8. Raises the actor's hiddenCount as it starts and, with 0x14 set, lowers it as it ends or finishes; each
// change goes to LevelScript_RecordVisibility.
void CutsceneEvent_HideActor(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    Entity* const entity = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x10));
    if (!entity)
        return;
    if (phase == kAnimEventStart)
        ++entity->hiddenCount;
    else if ((phase == kAnimEventEnd || phase == kAnimEventFinish) && EventValue<uint32_t>(event, 0x14))
        --entity->hiddenCount;
    else
        return;
    LevelScript_RecordVisibility(entity);
}

// 0x822D3A48. Makes a ScreenBlurEffect for the event's length (at least 0.01) as it starts.
void CutsceneEvent_BlurScreen(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart)
        return;
    const float length = event->endTime - event->startTime;
    GameWorld* const world = CutsceneWorld(cutscene);
    new ScreenBlurEffect(world, length - 0.01f >= 0.0f ? length : 0.01f, EventValue<float>(event, 0x10),
                      EventValue<uint32_t>(event, 0x14) != 0);
}

// 0x822D3AD8. Sets the environment from the event as it starts, and goes back to record 0 as it ends or finishes.
void CutsceneEvent_OverrideLighting(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    GameWorld* const world = CutsceneWorld(cutscene);
    if (phase == kAnimEventStart)
    {
        WorldEnvironment_OverrideLighting(world->environment, EventValue<uint32_t>(event, 0x10), EventValue<uint32_t>(event, 0x14),
                      EventData<float>(event, 0x20), EventValue<uint32_t>(event, 0x18), world,
                      EventValue<uint32_t>(event, 0x1C), EventValue<float>(event, 0x2C), EventValue<float>(event, 0x3C),
                      EventValue<float>(event, 0x40), EventValue<float>(event, 0x44), EventValue<float>(event, 0x48),
                      EventValue<float>(event, 0x4C), EventValue<float>(event, 0x50), EventValue<float>(event, 0x54),
                      EventValue<float>(event, 0x58), EventValue<float>(event, 0x5C), EventValue<float>(event, 0x60),
                      EventValue<float>(event, 0x64), EventValue<float>(event, 0x68));
    }
    else if (phase == kAnimEventEnd || phase == kAnimEventFinish)
    {
        world->environment->recordIndex = 0;
    }
}

// 0x822D3B80. Sets record 0's intensity: 1 with 0x18 set, else blended from 0x10 to 0x14 over the event, ending at
// 0x14.
void CutsceneEvent_BlendLightingIntensity(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    WorldEnvironment* const environment = CutsceneWorld(cutscene)->environment;
    float value;
    if (EventValue<uint32_t>(event, 0x18))
        value = 1.0f;
    else if (phase == kAnimEventEnd || phase == kAnimEventFinish)
        value = EventValue<float>(event, 0x14);
    else
        value = Math_Remap(cutscene->time, event->startTime, event->endTime, EventValue<float>(event, 0x10),
                           EventValue<float>(event, 0x14));
    environment->records[0].intensity = value;
}

// 0x822D3BF8. Sets the world objects' hidesAmbientEffects as it starts and clears it as it ends or finishes.
void CutsceneEvent_HideAmbientEffects(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t phase)
{
    WorldObjectHolder* const objects = CutsceneWorld(cutscene)->objectHolder;
    if (phase == kAnimEventStart)
        objects->hidesAmbientEffects = 1;
    else if (phase == kAnimEventEnd || phase == kAnimEventFinish)
        objects->hidesAmbientEffects = 0;
}

// 0x822D3C30. Makes a EntityBreakUpEffect on the actor (0x10) in its world as it starts.
void CutsceneEvent_BreakUpActor(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    Entity* const entity = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x10));
    if (!entity || phase != kAnimEventStart)
        return;
    GameWorld* const world = AsObject(entity)->world;
    new EntityBreakUpEffect(world, entity, 0, 0, nullptr, nullptr, nullptr, nullptr);
}

ParticleSpawnAttach g_particleSpawnAttach; // 0x82DF0C30

namespace
{
// Spawns the event's particle asset (0x14) on the actor (0x10) as it starts, when the chance at 0x24 comes up: scaled
// by 0x20, ending after the event's length when 0x1C is set, then plays the cue at 0x2C on sound slot 0x28.
void SpawnActorParticle(Cutscene* cutscene, CutsceneEvent* event, uint32_t mode)
{
    if (RandomUnit() > EventValue<float>(event, 0x24))
        return;
    Entity* const entity = ActorEntity(cutscene, EventValue<uint8_t>(event, 0x10));
    if (!entity)
        return;
    GameWorld* const world = CutsceneWorld(cutscene);
    g_particleSpawnAttach.mode = mode;
    g_particleSpawnAttach.entity = entity;
    if (mode == 1)
        g_particleSpawnAttach.attachPoint.id = EventValue<uint16_t>(event, 0x18);
    else
        g_particleSpawnAttach.attachPoint.kinds = EventValue<uint32_t>(event, 0x18);
    ParticleSpawnParams* const params = ParticleSpawnParams_InitFromEntity(entity, &g_particleSpawnAttach);
    params->scale = entity->scaleZ * EventValue<float>(event, 0x20);
    params->flags |= 0x40;
    if (ParticleManager_SpawnFromAsset(&world->particles, EventAsset(event, 0x14), params) != -1)
        World_EndLastEmitterWhenDone(world, EventValue<uint32_t>(event, 0x1C) ? event->endTime - event->startTime : -2.0f);
    const uint32_t* const cue = EventData<uint32_t>(event, 0x2C);
    if (*cue)
        avatar_PlaySlotSound(entity, EventValue<int32_t>(event, 0x28), cue, nullptr, nullptr, 0);
}
} // namespace

// 0x822D3CF0. Spawns the particle attached by id (mode 1).
void CutsceneEvent_SpawnParticlesAtPoint(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase == kAnimEventStart)
        SpawnActorParticle(cutscene, event, 1);
}

// 0x822D3E60. Spawns the particle attached by kinds (mode 0).
void CutsceneEvent_SpawnParticlesAtPointKinds(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase == kAnimEventStart)
        SpawnActorParticle(cutscene, event, 0);
}

// 0x822D3FD0. Spawns the particle attached to a bone (mode 2).
void CutsceneEvent_SpawnParticlesAtBone(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase == kAnimEventStart)
        SpawnActorParticle(cutscene, event, 2);
}

// 0x822D4140. Plays the cue (0x14) at the event's volume as it starts, on the actor whose id is at 0x20 when there is
// one, keeping it in the state's slot (0x10); stops it as it ends.
void CutsceneEvent_PlaySound(Cutscene* cutscene, CutsceneEventState* state, CutsceneEvent* event, Entity*,
                             int32_t phase)
{
    const uint32_t slot = EventValue<uint32_t>(event, 0x10);
    if (phase == kAnimEventEnd)
    {
        Audio_StopCue(state->cues[slot], 0);
        return;
    }
    if (phase != kAnimEventStart)
        return;
    const uint32_t* const cue = EventData<uint32_t>(event, 0x14);
    const float volume = EventValue<float>(event, 0x18);
    const uint32_t actor = EventValue<uint32_t>(event, 0x20);
    const int32_t index = actor == 0xFFFFFFFF ? -1 : Cutscene_FindActorIndex(cutscene, static_cast<uint8_t>(actor));
    if (index == -1)
        state->cues[slot] = Audio_PlayCueHash(cue, 0, volume);
    else
        state->cues[slot] = audioMainPlayHashAvatar(cue, cutscene->actors[index].entity, 4, volume,
                                                     CutsceneWorld(cutscene)->audioWorkspace);
}

// 0x822D4208. Plays the movie (0x10) as it starts, looping when 0x18 is above 0, and stops it as it ends or finishes.
// While it runs, a loop within 0x18 of its end marks where it started.
void CutsceneEvent_PlayMovie(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    GameWorld* const world = CutsceneWorld(cutscene);
    const float loop = EventValue<float>(event, 0x18);
    if (phase == kAnimEventStart)
    {
        const bool looping = loop > 0.0f;
        if (!World_PlayPreopenedMovie(world, 0, looping))
            World_PlayMovie(world, EventAsset(event, 0x10), 0, looping);
        World_StartMoviePlayback(world, 0, 0);
        world->movie.fadeInTime = EventValue<float>(event, 0x14);
    }
    else if (phase == kAnimEventEnd || phase == kAnimEventFinish)
    {
        World_StopMovie(world);
    }
    else if (phase == kAnimEventRun && loop > 0.0f)
    {
        WorldMovie& movie = world->movie;
        const float played = movie.movie ? movie.movie->length - movie.time : 0.0f;
        if (played <= loop && movie.fadeOutStart == 0.0f)
        {
            movie.fadeOutStart = movie.time;
            movie.fadeInTime = 0.0f;
        }
    }
}

// 0x822D4308. Plays the cue for the language (0x14 to 0x50 by language index, else 0x10) as it starts.
void CutsceneEvent_PlayCueForLanguage(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    // Per language index from 2 to 18, the offset of its cue.
    static constexpr uint8_t kLanguageCue[17] = {0x1C, 0x20, 0x40, 0x40, 0x24, 0x44, 0x2C, 0x4C, 0x3C,
                                                 0x28, 0x48, 0x30, 0x18, 0x34, 0x14, 0x50, 0x38};
    if (phase != kAnimEventStart)
        return;
    const uint32_t language = static_cast<uint32_t>(g_languageIndex - 2);
    uint32_t cue = EventValue<uint32_t>(event, language <= 16 ? kLanguageCue[language] : 0x10);
    if (!cue)
        cue = EventValue<uint32_t>(event, 0x10);
    if (!cue)
        return;
    const float volume = EventValue<float>(event, 0x54);
    GameWorld* const world = CutsceneWorld(cutscene);
    Audio_PlayCueHash(&cue, world->audioWorkspace, volume);
    LevelScript_RecordCue(nullptr, &cue, nullptr, nullptr, world->audioWorkspace, false, nullptr, volume);
}

// 0x822D4460. Plays the cue (0x10) on the actor whose id is at 0x1C as it starts.
void CutsceneEvent_PlayActorSound(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*,
                                  int32_t phase)
{
    const int32_t index =
        Cutscene_FindActorIndex(cutscene, static_cast<uint8_t>(EventValue<uint32_t>(event, 0x1C)));
    if (phase != kAnimEventStart || index == -1)
        return;
    audioMainPlayHashAvatar(EventData<uint32_t>(event, 0x10), cutscene->actors[index].entity, 0,
                            EventValue<float>(event, 0x14), CutsceneWorld(cutscene)->audioWorkspace);
}

// 0x822D44D8. Plays the cue (0x10) at the event's volume as it starts.
void CutsceneEvent_PlayCue(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart)
        return;
    const float volume = EventValue<float>(event, 0x14);
    const uint32_t* const cue = EventData<uint32_t>(event, 0x10);
    GameWorld* const world = CutsceneWorld(cutscene);
    if (!*cue)
        return;
    Audio_PlayCueHash(cue, world->audioWorkspace, volume);
    LevelScript_RecordCue(nullptr, cue, nullptr, nullptr, world->audioWorkspace, false, nullptr, volume);
}

// 0x822D4578. Sets the world's sound distance scale to the event's (1 when not above 0) as it starts.
void CutsceneEvent_SetSoundDistanceScale(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t phase)
{
    if (phase != kAnimEventStart)
        return;
    float scale = EventValue<float>(event, 0x10);
    if (!(scale > 0.0f))
        scale = 1.0f;
    g_audioWorkspaceManager->SetDistanceScalar(CutsceneWorld(cutscene)->audioWorkspace, scale);
}

// 0x822D45B0. Sets flag 0x4000000, full detail, on the scenery's attachment with the event's name, every phase.
void CutsceneEvent_ForceSceneryDetail(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    const auto* const scenery = static_cast<const Entity*>(CutsceneWorld(cutscene)->background);
    if (!scenery || !Instance(scenery))
        return;
    if (ModelInstanceAttachment* const attachment = ModelAttachments_FindByName(Instance(scenery),
                                                                                EventString(event, 0x10)))
        attachment->flags |= 0x4000000;
}

// 0x822D4610. Clears flag 0x4000000, full detail, on all the scenery's attachments, every phase.
void CutsceneEvent_RestoreSceneryDetail(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent*, Entity*, int32_t)
{
    const auto* const scenery = static_cast<const Entity*>(CutsceneWorld(cutscene)->background);
    if (scenery && Instance(scenery))
        ModelAttachments_SetFullDetail(Instance(scenery), 0);
}

// 0x822D3CE0. Sets the cutscene's usesUnderwaterView to the event's value, every phase.
void CutsceneEvent_SetUnderwaterView(Cutscene* cutscene, CutsceneEventState*, CutsceneEvent* event, Entity*, int32_t)
{
    cutscene->usesUnderwaterView = EventValue<int32_t>(event, 0x10);
}

// 0x822D4640. The actors follow the cutscene in the same allocation.
Cutscene* Cutscene_Create(CutscenePlayer* player, int32_t actors, CutsceneAsset* asset, float length,
                          uint32_t flags)
{
    auto* const block = static_cast<uint8_t*>(Mem_AllocZeroed(sizeof(Cutscene) + actors * sizeof(CutsceneActor)));
    auto* const cutscene = reinterpret_cast<Cutscene*>(block);
    cutscene->player = player;
    cutscene->cameraScale = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
    cutscene->events = nullptr;
    cutscene->length = length;
    cutscene->isCameraCut = 0;
    cutscene->asset = asset;
    cutscene->showsSkipPrompt = 0;
    cutscene->actorCount = actors;
    cutscene->actors = reinterpret_cast<CutsceneActor*>(block + sizeof(Cutscene));
    cutscene->cameraIndex = asset->cameraCount - 1;
    cutscene->scenery = player->world ? static_cast<Entity*>(player->world->background) : nullptr;
    cutscene->isHeldByDialog = 0;
    cutscene->seeksToEnd = 0;
    cutscene->flags = flags;
    cutscene->unkB8 = 0;
    cutscene->stopDialog = nullptr;
    cutscene->dialogId = -1;
    cutscene->lookAheadDistance = 6.0f;
    cutscene->seekTime = -1.0f;
    cutscene->blendTimeLeft = -1.0f;
    cutscene->blendTime = -1.0f;
    cutscene->blendFromRotation = Vec4{0.0f, 0.0f, 0.0f, 1.0f};
    cutscene->eventState.cues[0] = nullptr;
    cutscene->eventState.cues[1] = nullptr;
    cutscene->eventState.cues[2] = nullptr;
    if (flags & 0x40)
    {
        WorldPad_CreateMerged(&cutscene->pad);
        World_AttachPad(player->world, cutscene->pad, "Cutscene", 1, 0);
    }
    return cutscene;
}

// 0x822D4788. Makes the cutscene from its asset, spawns its actors and loads its events (the id as type 9).
Cutscene* Cutscene_Begin(CutscenePlayer* player, const AssetId* id, uint32_t flags, Camera* camera)
{
    auto* const asset = static_cast<CutsceneAsset*>(Asset_Get(id, 1));
    Cutscene* const cutscene = Cutscene_Create(player, asset->trackCount, asset, asset->length, flags);
    cutscene->assetId = *id;
    Cutscene_SpawnActors(cutscene, player->world, asset, flags & 2, flags & 4, player->onActorSpawned);

    AssetId events = 0;
    if (*id)
    {
        events = *id;
        AssetId_SetType(&events, 9);
    }
    Cutscene_LoadEvents(cutscene, &events);

    if (asset->cameraCount && camera && !player->current)
        Cutscene_UpdateCamera(cutscene, camera);
    for (int32_t i = 0; i < cutscene->actorCount; ++i)
    {
        const Entity* const entity = cutscene->actors[i].entity;
        if (entity && EntityModel(entity))
            ModelAsset_SetTopMipsWanted(EntityModel(entity), 1);
    }

    PostCutsceneMessage(player->world, kObjMsgSceneCutsceneAlloc, cutscene);
    cutscene->usesUnderwaterView = 0;
    if (camera)
        camera->flags &= ~0x80u;
    if (cutscene->pad)
        cutscene->showsSkipPrompt = IngameView_ShowSkipPrompt(Session_GetLocalPlayerInSlot(0, false));
    return cutscene;
}

// 0x822D4920. Finishes the events, destroys the actors, releases the assets, stops the cues and frees it.
void Cutscene_End(Cutscene* cutscene, CutscenePlayer* player)
{
    for (int32_t i = 0; i < cutscene->actorCount; ++i)
    {
        const Entity* const entity = cutscene->actors[i].entity;
        if (entity && EntityModel(entity))
            ModelAsset_SetTopMipsWanted(EntityModel(entity), 0);
    }
    if (WorldPad* const pad = cutscene->pad)
    {
        World_DetachPad(player->world, pad);
        pad->destroy(pad);
        cutscene->pad = nullptr;
    }
    if (cutscene->showsSkipPrompt)
    {
        IngameView_HideReturnUI(g_app->layoutStack, Session_GetLocalPlayerInSlot(0, false), 0);
        cutscene->showsSkipPrompt = 0;
    }
    PostCutsceneMessage(player->world, kObjMsgSceneCutsceneFree, cutscene);

    if (cutscene->events)
        Cutscene_FinishEvents(cutscene, &cutscene->eventState, cutscene->events, nullptr, cutscene->time, cutscene->previousTime);
    for (int32_t i = 0; i < cutscene->actorCount; ++i)
    {
        CutsceneActor& actor = cutscene->actors[i];
        if (actor.events)
            Cutscene_FinishEvents(cutscene, &cutscene->eventState, actor.events, actor.entity, cutscene->time,
                                  cutscene->previousTime);
    }
    for (int32_t i = 0; i < cutscene->actorCount; ++i)
        Cutscene_DestroyActor(cutscene, i);

    if (const Entity* const scenery = static_cast<const Entity*>(cutscene->player->world->background))
    {
        if (ModelInstance* const instance = Instance(scenery))
            ModelAttachments_SetFullDetail(instance, 0);
    }

    cutscene->isCameraCut = 0;
    cutscene->actorCount = 0;
    cutscene->cameraCutTime = 0.0f;
    cutscene->previousTime = 0.0f;
    cutscene->time = 0.0f;
    if (cutscene->asset)
    {
        Asset_Release(cutscene->asset);
        cutscene->asset = nullptr;
    }
    if (cutscene->events)
        Asset_Release(cutscene->events);
    cutscene->events = nullptr;
    for (void* cue : cutscene->eventState.cues)
    {
        if (AudioEmitter_IsHandlePlaying(cue))
            Audio_StopCue(cue, 0);
    }
    Audio_UnloadIdleWavebanks();
    Mem_Free(cutscene);
}

// 0x822D4B80. Plays the track's anim in the actor's first slot, places it at its root record's point scaled by scaleZ,
// poses it and tells it the cutscene began.
void Cutscene_StartActorAnim(const CutsceneAsset* asset, Entity* entity, GameWorld* world, int32_t index)
{
    WorldMessage message;
    WorldMessage_Init(&message, kObjMsgAvatarCutSceneBegin);
    AnimMixParams params;
    params.blendType = 32;
    params.layerFade = 0.2f; // flt_82100488
    params.wrapMode = 1;
    params.endMode = 64;
    params.playFade = 0.2f;
    const uint32_t anim = Tracks(asset)[index].animation;
    EntityAnimSlots* const slots = Entity_GetOrCreateAnimSlots(entity, 1);
    AnimRef ref;
    ref.id = nullptr;
    ref.asset = Caff_Pointer(anim);
    EntityAnimSlots_PlayAnimation(slots, 0, Animation_Create(&ref, 0.0f, 1.0f, 0), &params);

    const AnimSlot* const slot = entity->animSlots->slots[0];
    if (slot->eventAnimation)
        AnimClip_SetBlendsKeys(&slot->eventAnimation->clip, 1);
    float point[3] = {0.0f, 0.0f, 0.0f};
    if (slot->animation)
        AnimClip_GetRootStartPosition(&slot->eventAnimation->clip, &point[0], &point[1], &point[2]);
    const float scale = entity->scaleZ;
    const Vec4 local{point[0] * scale, point[1] * scale, point[2] * scale, 0.0f};
    if (Entity_GetParentKind(entity))
    {
        const Matrix44& m = entity->attachment->inverseParentFrame;
        entity->translation = Vec4{local.x * m.r[0].x + local.y * m.r[1].x + local.z * m.r[2].x + m.r[3].x,
                             local.x * m.r[0].y + local.y * m.r[1].y + local.z * m.r[2].y + m.r[3].y,
                             local.x * m.r[0].z + local.y * m.r[1].z + local.z * m.r[2].z + m.r[3].z,
                             local.x * m.r[0].w + local.y * m.r[1].w + local.z * m.r[2].w + m.r[3].w};
    }
    else
    {
        entity->translation = local;
    }
    entity->hasTransform = 0;
    entity->wantedPosition = entity->translation;
    Entity_UpdateTransform(entity);
    if (entity->animPlayer)
        AnimPlayer_Step(entity->animPlayer, 0.0f);
    Entity_PoseModel(entity, world);
    Avatar_HoldAnimLayer(entity, 0);
    AsObject(entity)->HandleMessage(&message);
}

// 0x822D4DB0. Creates and starts each actor. With cutsceneUpdates set the actors leave the world's 0x8D4 list and the
// cutscene updates them; the spawn callback, when there is one, gets each track's values.
void Cutscene_SpawnActors(Cutscene* cutscene, GameWorld* world, const CutsceneAsset* asset, int32_t unk,
                          int32_t cutsceneUpdates, CutsceneSpawnCallback spawn)
{
    for (int32_t i = 0; i < cutscene->actorCount; ++i)
    {
        // The Xbox sets the entity's flags before checking it for null.
        Entity* const entity = Cutscene_CreateActor(cutscene, asset, i, unk);
        if (entity)
        {
            entity->drawFlags |= 0x400000;
            entity->drawFlags |= 0x40000;
            entity->drawFlags |= 0x200000;
            CutsceneActor& actor = cutscene->actors[i];
            if (cutsceneUpdates)
            {
                UnlinkWorldLink(&AsObject(entity)->insertLink);
                actor.worldUpdates = 0;
            }
            else
            {
                actor.worldUpdates = 1;
            }
            actor.isSpawned = 1;
            Cutscene_StartActorAnim(asset, entity, world, i);
            if (spawn)
            {
                const CutsceneTrack& track = Tracks(asset)[i];
                uint32_t values[4] = {track.vehicleBlueprint, track.rider, track.secondRider, track.thirdRider};
                const Vec4 position = {track.actorOffset[0], track.actorOffset[1], track.actorOffset[2], 0.0f};
                int32_t extra = 0;
                actor.spawnedEntity = spawn(cutscene, world, i, &entity->position, &entity->rotation, &values[0], &values[1],
                                    &values[2], &values[3], &position, (track.trackFlags >> 1) & 1, track.suspensionShare, &extra);
                if (extra)
                    Entity_RemoveFromVisibleList(entity);
            }
        }
        CutsceneActor& actor = cutscene->actors[i];
        actor.entity = entity;
        actor.events = nullptr;
        actor.unk18 = 0;
        actor.skipsAnimation = 0;
    }
}

// 0x822D4FD0. Makes the track's object at the origin from the default params (g_cutsceneActorParams's copy, or the
// avatar params), scaled by the track. When the copy fails the Xbox writes to a null object; the port returns null.
Entity* Cutscene_CreateActor(Cutscene* cutscene, const CutsceneAsset* asset, int32_t index, int32_t unk)
{
    static const Vec4 kActorOrigin = {0.0f, 0.0f, 0.0f, 0.0f}; // 0x82E2B730, made once from v77
    const CutsceneTrack& track = Tracks(asset)[index];
    float scale = track.scale;
    const AssetId model = track.model;
    if (scale < 0.0f || scale > 1000.0f)
        scale = 1.0f;
    const bool flagged = !unk && (track.trackFlags & 1);

    AvatarParams local;
    AvatarParams* params;
    ObjCreateParams* copy = nullptr;
    if (g_cutsceneActorParams)
    {
        copy = Asset_AllocCopy(&g_cutsceneActorParams);
        if (!copy)
            return nullptr;
        params = static_cast<AvatarParams*>(copy);
    }
    else
    {
        AvatarParams_InitDefaults(&local);
        params = &local;
    }

    params->position[0] = kActorOrigin.x;
    params->position[1] = kActorOrigin.y;
    params->position[2] = kActorOrigin.z;
    params->worldAddress = Caff_Address(cutscene->player->world);
    params->modelScale = scale;
    params->anglesAndScale[3] = 1.0f;
    if (model)
        params->modelId = model;
    if (flagged)
        params->unkE8 = 2;
    auto* const entity =
        reinterpret_cast<Entity*>(Object_Create(ObjectTypes_Find(ObjCreateParams_ClassName(params)), params, nullptr));
    if (copy)
        Mem_Free(copy);
    if (model == kDoubledModel)
        entity->radiusScale *= 2.0f;
    return entity;
}

// 0x822D5178. Loads the events asset, runs each event's load function and touches what the events name.
void Cutscene_LoadEvents(Cutscene* cutscene, const AssetId* id)
{
    cutscene->eventState.unk0C = 0;
    cutscene->eventState.activeEventValue = 0;
    AssetKey key(*id);
    if (!FileManager_Contains(&key, kAnyDatabase))
    {
        cutscene->events = nullptr;
        return;
    }
    auto* const events = static_cast<CutsceneEvent*>(Asset_Get(id, 1));
    if (events)
    {
        for (CutsceneEvent* event = events; event->type; event = NextEvent(event))
        {
            if (const auto load = g_animEventTypes[event->type].onLoad)
                load(event);
        }
    }
    Cutscene_PrecacheEventAssets(events);
    cutscene->events = events;
}

// 0x822D5980. Tints and seeks each actor, runs its events and, unless the world updates it, steps it.
void Cutscene_UpdateActors(Cutscene* cutscene, GameWorld* world, float time)
{
    for (int32_t i = 0; i < cutscene->actorCount; ++i)
    {
        Entity* const entity = cutscene->actors[i].entity;
        if (!entity)
            continue;
        CutsceneEvent* const events = cutscene->actors[i].events;
        if (!cutscene->actors[i].skipsAnimation)
        {
            Entity_SetScaleVector(entity, &cutscene->cameraScale, 0);
            Avatar_SetAnimLayerTime(entity, 0, time);
        }
        if (events)
            Cutscene_DispatchEvents(cutscene, &cutscene->eventState, events, entity, cutscene->time, cutscene->previousTime, 0, 0);
        if (!cutscene->actors[i].worldUpdates)
        {
            entity->frameTime = entity->timeScale * WorldFrameTime(world);
            AsObject(entity)->Step(world);
        }
    }
}

// 0x822D5B78. Seeks the actors and the cutscene to the fraction of its length and posts
// objMsgId_Scene_CutsceneSetCycle. Dispatching only walks the events: the Xbox passes skip with it.
void Cutscene_SeekNormalized(Cutscene* cutscene, float time, bool dispatchEvents)
{
    cutscene->blendTime = 0.0f;
    cutscene->blendTimeLeft = 0.0f;
    for (int32_t i = 0; i < cutscene->actorCount; ++i)
    {
        if (Entity* const entity = cutscene->actors[i].entity)
            Avatar_SetAnimLayerTime(entity, 0, time);
    }
    const float previous = cutscene->time;
    cutscene->time = cutscene->length * time;
    cutscene->timeStep = 0.0f;
    cutscene->previousTime = previous;
    if (dispatchEvents && cutscene->events)
        Cutscene_DispatchEvents(cutscene, &cutscene->eventState, cutscene->events, nullptr, cutscene->time, previous, 0, 1);
    PostCutsceneMessage(cutscene->player->world, kObjMsgSceneCutsceneSetCycle, cutscene);
}

// 0x822D5C80. Takes (hold 1) or releases (0) a hold on the actors' animations and the cues; releasing the last one
// calls releaseCallback. The Xbox pauses the cues for any hold other than 1.
void Cutscene_SetHeld(Cutscene* cutscene, int32_t hold)
{
    cutscene->holdCount += hold ? 1 : -1;
    for (int32_t i = 0; i < cutscene->actorCount; ++i)
    {
        const CutsceneActor& actor = cutscene->actors[i];
        Entity* const entity = actor.entity;
        if (!entity)
            continue;
        if (hold)
        {
            if (actor.skipsAnimation)
                Avatar_HoldAnimLayer(entity, 1);
            Avatar_HoldAnimLayer(entity, 0);
        }
        else
        {
            if (actor.skipsAnimation)
                Avatar_ReleaseAnimLayer(entity, 1);
            Avatar_ReleaseAnimLayer(entity, 0);
        }
    }
    if (!(cutscene->flags & 8))
    {
        for (void* cue : cutscene->eventState.cues)
            Audio_PauseSound(cue, hold != 1);
    }
    if (cutscene->releaseCallback && !hold && !cutscene->holdCount)
        cutscene->releaseCallback(cutscene, cutscene->releaseContext, 0);
}

// 0x822D5DB0. The index of the track with the id, or -1.
int32_t Cutscene_FindActorIndex(const Cutscene* cutscene, uint8_t id)
{
    const CutsceneTrack* const tracks = Tracks(cutscene->asset);
    for (int32_t i = 0; i < cutscene->actorCount; ++i)
    {
        if (tracks[i].actorId == id)
            return i;
    }
    return -1;
}

// 0x822D5DF8
void Cutscene_DestroyActor(Cutscene* cutscene, int32_t index)
{
    CutsceneActor& actor = cutscene->actors[index];
    if (actor.entity)
    {
        Entity_RemoveWithChildren(actor.entity, 0);
        if (actor.spawnedEntity)
        {
            Entity_RemoveWithChildren(actor.spawnedEntity, 0);
            actor.spawnedEntity = nullptr;
        }
        actor.entity = nullptr;
    }
    if (actor.events)
    {
        Asset_Release(actor.events);
        actor.events = nullptr;
    }
}

// 0x822D5E90. Ends every cutscene and lets go of the camera, the path, the count and the raised groups.
void CutscenePlayer_StopAll(CutscenePlayer* player)
{
    if (player->current)
        player->current = nullptr;
    InlineArray& list = player->cutscenes;
    auto* const end = InlineArray_End<QueuedCutscene>(list);
    for (auto* entry = InlineArray_Begin<QueuedCutscene>(list); entry < end; ++entry)
        Cutscene_End(entry->cutscene, player);
    list.count = 0;
    list.end = list.data;
    player->state = 0;
    if (player->cameraAdded)
    {
        CameraSystem_RemoveCamera(&player->camera);
        player->cameraAdded = 0;
    }
    if (player->cameraPath)
    {
        Asset_Release(player->cameraPath);
        player->cameraPath = nullptr;
    }
    if (player->isCounted)
    {
        player->isCounted = 0;
        --g_pauseBlockCount;
    }
    if (player->heldGroups)
    {
        EntityGroupPauses_HoldOrRelease(&player->world->holds, player->heldGroups, 1);
        player->heldGroups = 0;
    }
    g_activeModeBits &= ~1u;
}

// 0x822D5F80. Ends the one playing, then begins the cutscene first in the list (blendsCameraKeys sets flags 0x10,
// canSkip 0x40) and adds the player's camera the first time.
Cutscene* CutscenePlayer_Play(CutscenePlayer* player, const AssetId* id, int32_t blendsCameraKeys, int32_t canSkip,
                              uint32_t endsWhenDone)
{
    InlineArray& list = player->cutscenes;
    if (player->current)
    {
        auto* const first = InlineArray_Begin<QueuedCutscene>(list);
        Cutscene_End(first->cutscene, player);
        InlineArray_Remove(&list, first);
        player->current = nullptr;
    }

    const uint16_t count = list.count;
    auto* entry = static_cast<QueuedCutscene*>(InlineArray_Push(&list));
    if (count)
    {
        entry = InlineArray_Begin<QueuedCutscene>(list);
        std::memmove(list.data + list.elementSize, list.data, list.end - list.elementSize - list.data);
    }

    uint32_t flags = blendsCameraKeys ? 0x11 : 1;
    if (canSkip)
        flags |= 0x40;
    Cutscene* const cutscene = Cutscene_Begin(player, id, flags, &player->camera);
    entry->blendsCameraKeys = blendsCameraKeys;
    entry->canSkip = canSkip;
    entry->cutscene = cutscene;
    entry->endsWhenDone = endsWhenDone;
    player->current = cutscene;
    if (!player->isCounted)
    {
        player->isCounted = 1;
        ++g_pauseBlockCount;
    }
    g_activeModeBits |= 1;
    if (!player->cameraAdded)
    {
        CameraSystem_AddCamera(0, &player->camera, 1);
        player->cameraAdded = 1;
        Cutscene_UpdateCamera(player->current, &player->camera);
    }
    player->state = 1;
    player->unk110 = 0.0f;
    player->time = 0.0f;
    return player->current;
}

// 0x822D60D8. Ends the cutscene and takes it off the list; stopping the one playing sets state to 2.
void CutscenePlayer_Stop(CutscenePlayer* player, Cutscene* cutscene)
{
    InlineArray& list = player->cutscenes;
    for (auto* entry = InlineArray_Begin<QueuedCutscene>(list);
         entry < InlineArray_End<QueuedCutscene>(list); ++entry)
    {
        if (entry->cutscene != cutscene)
            continue;
        if (cutscene == player->current)
        {
            player->current = nullptr;
            player->state = 2;
        }
        Cutscene_End(entry->cutscene, player);
        InlineArray_Remove(&list, entry);
        return;
    }
}

// 0x8226EB00. Ends the front cutscene once it's done, unless its endsWhenDone is clear; then starts the next one,
// taking the camera, or stops everything once none is left.
void CutscenePlayer_UpdateQueue(CutscenePlayer* player)
{
    if (const Cutscene* const cutscene = player->current)
    {
        auto* const front = InlineArray_Begin<QueuedCutscene>(player->cutscenes);
        const bool done =
            !cutscene->isHeldByDialog && (cutscene->isSkipped || cutscene->time >= cutscene->length);
        if (!front->endsWhenDone || !done)
        {
            CutscenePlayer_Update(player);
            return;
        }
        Cutscene_End(front->cutscene, player);
        InlineArray_Remove(&player->cutscenes, front);
        player->current = nullptr;
        player->state = 2;
    }
    if (player->cutscenes.end != player->cutscenes.data)
    {
        player->current = InlineArray_Begin<QueuedCutscene>(player->cutscenes)->cutscene;
        if (!player->state)
        {
            if (!player->isCounted)
            {
                player->isCounted = 1;
                ++g_pauseBlockCount;
            }
            g_activeModeBits |= 1;
            if (!player->cameraAdded)
            {
                CameraSystem_AddCamera(0, &player->camera, 1);
                player->cameraAdded = 1;
                Cutscene_UpdateCamera(player->current, &player->camera);
            }
        }
        player->state = 1;
        player->unk110 = 0.0f;
        player->time = 0.0f;
        CutscenePlayer_Update(player);
        return;
    }
    if (player->state == 2)
    {
        CutscenePlayer_StopAll(player);
        player->state = 0;
    }
}

// 0x822D6168. Steps the cutscene playing and moves the camera along the looping path.
void CutscenePlayer_Update(CutscenePlayer* player)
{
    const float step = WorldFrameTime(player->world);
    player->lastTime = player->time;
    player->time += step;
    Cutscene_Step(player->current, &player->camera, step);
    CutsceneCameraPath* const path = player->cameraPath;
    if (!path)
        return;
    player->pathTime += step;
    if (player->pathTime >= path->length)
        player->pathTime -= path->length;
    Vec4 offset;
    CutsceneTrack_SamplePosition(Caff_Pointer(path->path) + 4, player->pathTime, &offset, 1);
    Vec4& position = player->camera.position;
    position = Vec4{position.x + offset.x, position.y + offset.y, position.z + offset.z, position.w + offset.w};
}

namespace
{
const float* ChannelKeys(const CutsceneCameraChannel* channel)
{
    return reinterpret_cast<const float*>(Caff_Pointer(channel->keys));
}
} // namespace

// 0x822D6408. Gives the keys either side of the time and how far it is between them.
float CutsceneTrack_GetKeyPair(const CutsceneCameraChannel* channel, float time, float* first, float* second)
{
    const float* const keys = ChannelKeys(channel);
    const uint32_t count = channel->keyCount;
    if (count == 1)
    {
        *second = keys[0];
        *first = keys[0];
        return 0.0f;
    }
    const float position = time / channel->length * static_cast<float>(static_cast<int32_t>(count));
    if (position < 1.0f)
    {
        *first = keys[0];
        *second = keys[1];
        return position;
    }
    const auto index = static_cast<uint32_t>(static_cast<int64_t>(position));
    if (index >= count - 1)
    {
        *first = keys[count - 2];
        *second = keys[count - 1];
        return 1.0f;
    }
    *first = keys[index];
    *second = keys[index + 1];
    const double whole = std::nearbyint(static_cast<double>(position) - 0.49999999);
    return static_cast<float>(static_cast<double>(position) - static_cast<double>(static_cast<float>(whole)));
}

// 0x822D6518. The key the time falls in, without blending.
float CutsceneTrack_SampleStep(const CutsceneCameraChannel* channel, float time)
{
    const uint32_t count = channel->keyCount;
    auto index = static_cast<uint32_t>(static_cast<int64_t>(time / channel->length * static_cast<float>(count)));
    if (index >= count)
        index = count - 1;
    return ChannelKeys(channel)[index];
}

// Nothing sets it on the Xbox.
static int32_t (*s_keepsCutsceneHeld)() = nullptr; // 0x82E185F0

// 0x82264F38. Steps the cutscene: skip on the pad ends it, then the time, events, camera and actors move on.
// The camera goes under water (flag 0x20) by the world's water; 1 once done or skipped.
int32_t Cutscene_Step(Cutscene* cutscene, Camera* camera, float step)
{
    const WorldPad* const pad = cutscene->pad;
    if (pad && pad->state.samples[pad->state.latestIndex].pressed & 0x8000)
    {
        if (cutscene->dialogId != -1 && cutscene->stopDialog)
            cutscene->stopDialog(cutscene);
        if (camera)
            camera->flags &= ~0x80u;
        cutscene->isSkipped = 1;
        return 1;
    }
    if (cutscene->holdCount && cutscene->autoReleasesHold && !(s_keepsCutsceneHeld ? s_keepsCutsceneHeld() : 0))
        Cutscene_SetHeld(cutscene, 0);
    if (!cutscene->holdCount)
    {
        const float previous = cutscene->time;
        cutscene->timeStep = step;
        cutscene->previousTime = previous;
        cutscene->time = previous + step;
        if (cutscene->time > cutscene->length)
            cutscene->time = cutscene->length;
        if (cutscene->time < 0.0f)
            cutscene->time = 0.0f;
    }
    if (cutscene->blendTimeLeft > 0.0f)
        cutscene->blendTimeLeft -= step;
    if (cutscene->events && !cutscene->holdCount && step != 0.0f)
        Cutscene_DispatchEvents(cutscene, &cutscene->eventState, cutscene->events, nullptr, cutscene->time, cutscene->previousTime,
                                0, 0);
    cutscene->cameraCutTime = 0.0f;
    cutscene->isCameraCut = 0;
    if (cutscene->asset->cameraCount && camera)
        Cutscene_UpdateCamera(cutscene, camera);

    Cutscene_UpdateActors(cutscene, cutscene->player->world,
                          (cutscene->isCameraCut ? cutscene->cameraCutTime : cutscene->time) / cutscene->length);
    // The actors' events can move the time, so it's read again.
    const float time = (cutscene->isCameraCut ? cutscene->cameraCutTime : cutscene->time) / cutscene->length;
    if (Entity* const scenery = cutscene->scenery)
    {
        Entity_SetScaleVector(scenery, &cutscene->cameraScale, 0);
        Avatar_SetAnimLayerTime(scenery, 0, time);
    }

    if (camera)
    {
        if (cutscene->player && cutscene->player->world)
        {
            const Vec4 point = camera->position;
            float height = 0.0f;
            if (LevelWater* const water = cutscene->player->world->water;
                water && LevelWater_GetHeight(water, &point.x, &height, nullptr, 0) && point.y < height)
                camera->flags |= 0x20;
            else
                camera->flags &= ~0x20u;
        }
        if (cutscene->usesUnderwaterView)
            camera->flags |= 0x80;
    }

    if (cutscene->isHeldByDialog || (!cutscene->isSkipped && cutscene->time < cutscene->length))
        return 0;
    if (camera)
    {
        camera->flags &= ~0x80u;
        cutscene->usesUnderwaterView = 0;
    }
    return 1;
}

// 0x82265750. Samples the x, y and z channels; blend set mixes the keys either side.
void CutsceneTrack_SamplePosition(const void* path, float time, Vec4* out, int32_t blend)
{
    const auto* const channels = static_cast<const CutsceneCameraChannel*>(path);
    float* const values[3] = {&out->x, &out->y, &out->z};
    for (int i = 0; i < 3; ++i)
    {
        if (blend)
        {
            float first = 0.0f;
            float second = 0.0f;
            const float t = CutsceneTrack_GetKeyPair(&channels[i], time, &first, &second);
            *values[i] = (1.0f - t) * first + second * t;
        }
        else
        {
            *values[i] = CutsceneTrack_SampleStep(&channels[i], time);
        }
    }
}

namespace
{
// The camera the cutscene plays, its asset's last.
const CutsceneCamera* PlayedCamera(const Cutscene* cutscene)
{
    return reinterpret_cast<const CutsceneCamera*>(Caff_Pointer(cutscene->asset->cameras)) + cutscene->cameraIndex;
}

// The Xbox only blends between the keys, 30 a second, with flag 0x10; here every cutscene does, except where the
// camera cuts.
int32_t BlendCameraKeys(const Cutscene* cutscene)
{
    return !cutscene->isCameraCut;
}

float SampleChannel(const CutsceneCameraChannel* channel, float time, int32_t blend)
{
    if (!blend)
        return CutsceneTrack_SampleStep(channel, time);
    float first = 0.0f;
    float second = 0.0f;
    const float t = CutsceneTrack_GetKeyPair(channel, time, &first, &second);
    return (1.0f - t) * first + second * t;
}

// The key at the index, or the last past the end.
float ChannelKey(const CutsceneCameraChannel* channel, int32_t index)
{
    const int32_t count = channel->keyCount;
    return ChannelKeys(channel)[index >= count ? count - 1 : index];
}

Vec4 PositionKey(const CutsceneCameraChannel* channels, int32_t index)
{
    return Vec4{ChannelKey(&channels[0], index), ChannelKey(&channels[1], index), ChannelKey(&channels[2], index),
                0.0f};
}

Vec4 RotationKey(const CutsceneCameraChannel* channels, int32_t index)
{
    return Vec4{ChannelKey(&channels[3], index), ChannelKey(&channels[4], index), ChannelKey(&channels[5], index),
                ChannelKey(&channels[6], index)};
}

float KeyDistance(const Vec4& from, const Vec4& to)
{
    const float dx = to.x - from.x;
    const float dy = to.y - from.y;
    const float dz = to.z - from.z;
    return std::sqrt(dy * dy + dz * dz + dx * dx);
}
} // namespace

// 0x822750A8. 1 when the camera cuts after the frame the time falls in: a jump fifty times the steps either side,
// or a turn past 45 degrees. A cut gives that frame's time in cutTime.
int32_t CutsceneTrack_FindCameraCut(const CutsceneCameraChannel* channels, float length, float time, int32_t frames,
                                        float* cutTime)
{
    const float frameCount = static_cast<float>(frames);
    const auto frame = static_cast<int32_t>(static_cast<int64_t>(time / length * frameCount));
    if (frame - 1 < 0 || frame + 2 > frames - 1)
        return 0;
    const Vec4 at = PositionKey(channels, frame);
    const Vec4 next = PositionKey(channels, frame + 1);
    const float step = KeyDistance(at, next);
    if (step <= 0.00099999993f) // flt_82109B70
        return 0;

    const float before = KeyDistance(PositionKey(channels, frame - 1), at);
    const float after = KeyDistance(next, PositionKey(channels, frame + 2));
    const bool jumpBefore = before <= 1e-5f || step / before > 50.0f;
    const bool jumpAfter = after <= 1e-5f || step / after > 50.0f;
    // Port only: the few cuts in the files that the Xbox's test misses, which blending would show.
    const bool jumpsFar = step > 0.5f && step > 5.0f * std::max(before, after);
    if ((!jumpBefore || !jumpAfter) && !jumpsFar)
    {
        const Vec4 a = RotationKey(channels, frame);
        const Vec4 b = RotationKey(channels, frame + 1);
        const float cosHalf = std::fabs(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
        if (!(cosHalf < 0.9238795f))
            return 0;
    }
    if (cutTime)
        *cutTime = length / frameCount * static_cast<float>(frame);
    return 1;
}

// 0x822652B0. Slerps between the keys of the four rotation channels either side of the time.
void CutsceneTrack_SampleRotation(const CutsceneCameraChannel* x, const CutsceneCameraChannel* y, const CutsceneCameraChannel* z,
                                     const CutsceneCameraChannel* w, float time, Vec4* out)
{
    Vec4 first{};
    Vec4 second{};
    const float t = CutsceneTrack_GetKeyPair(x, time, &first.x, &second.x);
    CutsceneTrack_GetKeyPair(y, time, &first.y, &second.y);
    CutsceneTrack_GetKeyPair(z, time, &first.z, &second.z);
    CutsceneTrack_GetKeyPair(w, time, &first.w, &second.w);
    *out = Quat_Slerp(first, second, t);
}

// 0x822D5268. The played camera's position and rotation at the time, placed by the cutscene's scale, angles and
// origin; either may be null.
void Cutscene_GetCameraPlacement(const Cutscene* cutscene, Vec4* position, Vec4* rotation, float time)
{
    const CutsceneCameraChannel* const channels = PlayedCamera(cutscene)->channels;
    const int32_t blend = BlendCameraKeys(cutscene);
    if (position)
    {
        CutsceneTrack_SamplePosition(channels, time, position, blend);
        const Vec4& scale = cutscene->cameraScale;
        const Vec4 scaled{position->x * scale.x, position->y * scale.y, position->z * scale.z, position->w * scale.w};
        const Vec4 turned = Vector3_RotateByEuler(cutscene->cameraAngles, scaled);
        const Vec4& origin = cutscene->cameraOrigin;
        *position = Vec4{turned.x + origin.x, turned.y + origin.y, turned.z + origin.z, turned.w + origin.w};
    }
    if (!rotation)
        return;
    if (blend)
    {
        CutsceneTrack_SampleRotation(&channels[3], &channels[4], &channels[5], &channels[6], time, rotation);
    }
    else
    {
        rotation->x = CutsceneTrack_SampleStep(&channels[3], time);
        rotation->y = CutsceneTrack_SampleStep(&channels[4], time);
        rotation->z = CutsceneTrack_SampleStep(&channels[5], time);
        rotation->w = CutsceneTrack_SampleStep(&channels[6], time);
    }
    *rotation = Quat_Multiply(Quat_Normalize(Quat_FromEuler(cutscene->cameraAngles)), *rotation);
}

// 0x822D5830. Samples the played camera's last four channels, its depth of field; a null output is skipped, and all 0,
// which is none, isn't blended with.
void Cutscene_GetCameraDepthOfField(const Cutscene* cutscene, float* a, float* b, float* c, float* d, float time,
                                     int32_t blend)
{
    const CutsceneCameraChannel* const channels = PlayedCamera(cutscene)->channels;
    float* const outs[4] = {a, b, c, d};
    bool startsBlurred = false;
    bool endsBlurred = false;
    for (int i = 0; i < 4; ++i)
    {
        float first = 0.0f;
        float second = 0.0f;
        CutsceneTrack_GetKeyPair(&channels[8 + i], time, &first, &second);
        startsBlurred |= first != 0.0f;
        endsBlurred |= second != 0.0f;
    }
    for (int i = 0; i < 4; ++i)
    {
        if (outs[i])
            *outs[i] = SampleChannel(&channels[8 + i], time, blend && startsBlurred == endsBlurred);
    }
}

// 0x82265440. Moves the camera along the cutscene's played camera, blending in from blendFromPosition and
// blendFromRotation while blendTimeLeft runs down; it looks lookAheadDistance ahead.
void Cutscene_UpdateCamera(Cutscene* cutscene, Camera* camera)
{
    const CutsceneCameraChannel* const channels = PlayedCamera(cutscene)->channels;
    cutscene->isCameraCut =
        CutsceneTrack_FindCameraCut(channels, cutscene->length, cutscene->time, cutscene->asset->cameraFrameCount,
                                        &cutscene->cameraCutTime);
    Vec4 position{};
    Vec4 rotation{};
    Cutscene_GetCameraPlacement(cutscene, &position, &rotation, cutscene->time);
    if (cutscene->blendTimeLeft > 0.0f)
    {
        const float t = Math_Remap(cutscene->blendTimeLeft, cutscene->blendTime, 0.0f, 0.0f, 1.0f);
        const Vec4& from = cutscene->blendFromPosition;
        position = Vec4{(position.x - from.x) * t + from.x, (position.y - from.y) * t + from.y,
                        (position.z - from.z) * t + from.z, (position.w - from.w) * t + from.w};
        rotation = Quat_Slerp(cutscene->blendFromRotation, rotation, t);
    }
    camera->position = position;
    Camera_SetRotation(camera, &rotation);
    const int32_t blend = BlendCameraKeys(cutscene);
    camera->focalLength = SampleChannel(&channels[7], cutscene->time, blend);

    float values[4] = {};
    Cutscene_GetCameraDepthOfField(cutscene, &values[0], &values[1], &values[2], &values[3], cutscene->time, blend);
    if (values[0] == 0.0f && values[1] == 0.0f && values[2] == 0.0f && values[3] == 0.0f)
    {
        camera->flags &= ~kCameraFlagDepthOfField;
    }
    else
    {
        std::copy(std::begin(values), std::end(values), camera->depthOfField);
        camera->depthOfField[4] = 0.8f;
        camera->flags |= kCameraFlagDepthOfField;
    }

    cutscene->lookAheadDistance = 6.0f;
    Vec4 direction{};
    Camera_GetDirection(camera, &direction);
    const Vec4& eye = camera->position;
    const float ahead = cutscene->lookAheadDistance;
    camera->lookAt = Vec4{direction.x * ahead + eye.x, direction.y * ahead + eye.y, direction.z * ahead + eye.z,
                         direction.w * ahead + eye.w};
}
