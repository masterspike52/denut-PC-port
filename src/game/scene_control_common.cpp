#include "game/scene_control_common.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/io/file_requests.h"
#include "core/io/file_streamer.h"
#include "core/memory.h"
#include "game/anim_layers.h"
#include "game/app.h"
#include "game/audio.h"
#include "game/avatar_callouts.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/game_mode.h"
#include "game/input.h"
#include "game/level_elements.h"
#include "game/level_load.h"
#include "game/level_script.h"
#include "game/level_shapes.h"
#include "game/loading_screen.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/object_grid.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/vehicle_spawn.h"
#include "game/world_clock.h"
#include "game/world_effects.h"
#include "platform/platform.h"

using namespace scene_control;

namespace scene_control
{
int32_t QueueDialog(GameWorld* world, const AssetId* dialog, Object* object)
{
    return Common_util_823F0890(world->level->dialogQueue, dialog, reinterpret_cast<SceneListObject*>(object),
                                g_session.players[0], "", 1, nullptr, 0, nullptr, 0, 0, 0, 0);
}

bool HasFlag(const Profile* player, uint32_t flag)
{
    return (player->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

void PlayCue(GameWorld* world, const uint32_t* cue)
{
    Audio_PlayCueHash(cue, world->audioWorkspace, 1.0f);
    Common_util_822617F0(nullptr, cue, nullptr, nullptr, world->audioWorkspace, false, nullptr, 1.0f);
}

void SendToTagged(const GameWorld* world, int32_t tag, void* message)
{
    const WorldActorEntry* const end = world->actorsEnd;
    for (const WorldActorEntry* it = world->actors; it < end; ++it)
    {
        if (it->type == tag)
            it->actor->vf3(message);
    }
}
} // namespace scene_control

namespace
{
constexpr float kPi = 3.1415927f;
constexpr float kTwoPi = 6.2831855f;
constexpr uint16_t kPropElement = 46;

template <typename T>
bool Contains(const InlineArray& array, const T& value)
{
    return std::find(InlineArray_Begin<T>(array), InlineArray_End<T>(array), value) != InlineArray_End<T>(array);
}

template <typename T>
void RemoveValue(InlineArray* array, const T& value)
{
    T* const end = InlineArray_End<T>(*array);
    T* const found = std::find(InlineArray_Begin<T>(*array), end, value);
    if (found != end)
        InlineArray_Remove_822ED9F0(array, found);
}
} // namespace

// Type 29, baddieAttack.

// 0x822F04D8. The Xbox gives its own 204 bytes.
void EntitySceneControlBaddieAttack_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlBaddieAttack);
    sizes->paramsSize = sizeof(EntitySceneControlBaddieAttackParams);
}

// 0x822F0578
int32_t EntitySceneControlBaddieAttack_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlBaddieAttack*>(object);
    const auto* const own = static_cast<const EntitySceneControlBaddieAttackParams*>(params);
    for (int i = 0; i < 5; ++i)
        self->baddieTypes[i] = ObjType_FindByName(own->baddieTypeNames[i]);
    self->waitsForGroupIdle = own->waitsForGroupIdle;
    self->firstWaveCount = own->firstWaveCount;
    self->maxWaveCount = own->maxWaveCount;
    self->waveCountStep = own->waveCountStep;
    self->releaseThreshold = own->releaseThreshold;
    self->minWaveInterval = own->minWaveInterval;
    self->startWaveInterval = own->waveInterval;
    self->waveInterval = own->waveInterval;
    self->waveIntervalStep = own->waveIntervalStep;
    self->unkA8 = own->unk204;
    InlineArray_Init(&self->heldBaddies, sizeof(Entity*), 16, 0);
    self->nextWaveDelay = own->firstWaveDelay;
    self->waveCount = 0;
    return 1;
}

// 0x822F0630
void InlineArray_Free_thunk_822F0630(Object* object)
{
    InlineArray_Free(&static_cast<EntitySceneControlBaddieAttack*>(object)->heldBaddies);
}

// 0x822F0638. Lets go of the held actor nearest its target, one a frame.
void EntitySceneControlBaddieAttack_Slot5(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlBaddieAttack*>(object);
    self->age += frameTime;
    if (self->waitsForGroupIdle && !GroupIdle(world, 0))
        return;

    self->nextWaveDelay -= WorldStep(self->world);
    if (self->nextWaveDelay <= 0.0f && self->heldBaddies.end != self->heldBaddies.data)
        EntitySceneControlBaddieAttack_GetClass_callback_helper_822F09B8(self);
    if (!self->releaseCount)
        return;

    Entity** nearest = nullptr;
    float nearestSq = FLT_MAX;
    for (Entity** it = InlineArray_Begin<Entity*>(self->heldBaddies); it < InlineArray_End<Entity*>(self->heldBaddies); ++it)
    {
        Entity* const entity = *it;
        const TargetBox* const target = entity->mind ? entity->mind->target : nullptr;
        if (!target || !(entity->age > self->releaseThreshold))
            continue;
        const float x = entity->position.x - target->shape.base.x;
        const float y = entity->position.y - target->shape.base.y;
        const float z = entity->position.z - target->shape.base.z;
        const float distanceSq = x * x + y * y + z * z;
        if (!nearest || distanceSq < nearestSq)
        {
            nearest = it;
            nearestSq = distanceSq;
        }
    }
    if (!nearest)
        return;
    (*nearest)->strategy->mayAttack = 1;
    InlineArray_Remove_822ED9F0(&self->heldBaddies, nearest);
    --self->releaseCount;
}

namespace
{
// Holds the entity back when its type is one of the five and it isn't yet.
void HoldBack(EntitySceneControlBaddieAttack* self, Entity* entity)
{
    for (const int32_t type : self->baddieTypes)
    {
        if (!type || entity->tag != type)
            continue;
        if (Contains(self->heldBaddies, entity))
            return;
        *static_cast<Entity**>(InlineArray_Push(&self->heldBaddies)) = entity;
        entity->strategy->mayAttack = 0;
        return;
    }
}
} // namespace

// 0x822F07E8
void EntitySceneControlBaddieAttack_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlBaddieAttack*>(object);
    switch (MessageType(message))
    {
    case kObjMsgSceneActorInserted:
        HoldBack(self, MessageEntity(message));
        break;
    case kObjMsgSceneAvatarRemoved:
        RemoveValue(&self->heldBaddies, MessageEntity(message));
        break;
    case kObjMsgSceneBegin:
        EntitySceneControlBaddieAttack_GetClass_callback_helper(self);
        break;
    default:
        break;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x822F0900
void EntitySceneControlBaddieAttack_GetClass_callback_helper(EntitySceneControlBaddieAttack* self)
{
    const GameWorld* const world = self->world;
    for (const WorldActorEntry* it = world->actors; it < world->actorsEnd; ++it)
        HoldBack(self, reinterpret_cast<Entity*>(it->actor));
}

// 0x822F09B8. The Xbox also draws three random values it doesn't use.
void EntitySceneControlBaddieAttack_GetClass_callback_helper_822F09B8(EntitySceneControlBaddieAttack* self)
{
    const auto count = static_cast<float>(self->waveCountStep * self->waveCount + self->firstWaveCount);
    const float added = std::min(count, static_cast<float>(self->maxWaveCount));
    self->releaseCount = static_cast<int32_t>(added + static_cast<float>(self->releaseCount));
    Random();
    Random();
    Random();
    ++self->waveCount;
    self->waveInterval = std::max(self->minWaveInterval, self->waveInterval - self->waveIntervalStep);
    self->nextWaveDelay = self->waveInterval;
}

// 0x822F04F0
const ObjectClass* EntitySceneControlBaddieAttack_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlBaddieAttack_GetSize;
        table.init = EntitySceneControlBaddieAttack_Init;
        table.destroy = InlineArray_Free_thunk_822F0630;
        table.handleMessage = EntitySceneControlBaddieAttack_HandleMessage;
        table.step = EntitySceneControlBaddieAttack_Slot5;
        return table;
    }();
    return &objectClass;
}

// Type 33, e3demo.

// 0x822F0A98. The Xbox gives its own 188 bytes.
void EntitySceneControlE3Demo_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlE3Demo);
    sizes->paramsSize = sizeof(EntitySceneControlE3DemoParams);
}

// 0x822F0B38
int32_t EntitySceneControlE3Demo_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlE3Demo*>(object);
    const auto* const own = static_cast<const EntitySceneControlE3DemoParams*>(params);
    std::fill(std::begin(self->levels), std::end(self->levels), 0);
    self->nextLevel = 0;
    self->demoState = 0;
    self->hasHeldPadAgain = 0;
    self->levelCount = 0;
    self->idleTime = 0.0f;
    // The Xbox reads on past the ten until it meets a zero.
    while (self->levelCount < 10 && own->levels[self->levelCount])
    {
        self->levels[self->levelCount] = own->levels[self->levelCount];
        ++self->levelCount;
    }
    WorldPad_CreateMerged(&self->mergedPad);
    self->unk70 = own->unkA4;
    self->unk74 = own->unkA8;
    return 1;
}

// 0x822F0C08
void EntitySceneControlE3Demo_Destroy(Object* object)
{
    WorldPad* const pad = static_cast<EntitySceneControlE3Demo*>(object)->mergedPad;
    pad->destroy(pad);
}

// 0x822F0C20
void EntitySceneControlE3Demo_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlE3Demo*>(object);
    const int32_t type = MessageType(message);
    if (type == kObjMsgSceneBegin)
        World_AttachPad(self->world, self->mergedPad, "E3Demo", 0, 0);
    else if (type == kObjMsgSceneStackPromotion && !self->demoState)
        self->demoState = 1;
    sceneControlObj_HandleMessage(object, message);
}

// 0x822F0CA8
void EntitySceneControlE3Demo_Slot5(Object* object, GameWorld*, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlE3Demo*>(object);
    if (self->demoState == 1 || self->demoState == 3)
    {
        for (WorldPad* pad = self->mergedPad; pad; pad = pad->next)
            pad->sample(pad);
        const PadState& state = self->mergedPad->state;
        if (state.samples[state.latestIndex].buttons)
        {
            World_DetachPad(self->world, self->mergedPad);
            self->demoState = 2;
        }
    }
    else if (self->demoState == 2)
    {
        UsesStr_E3Demo_helper(self);
        if (!self->hasHeldPadAgain)
        {
            const uint8_t* const flags = g_session.players[0]->flags->data;
            if ((flags[62] & 4) && (flags[54] & 4) && (flags[65] & 4) && (flags[55] & 0x40) &&
                !self->world->level->gameId)
            {
                World_AttachPad(self->world, self->mergedPad, "E3Demo", 0, 0);
                self->hasHeldPadAgain = 1;
                self->demoState = 3;
            }
        }
    }
    self->age += frameTime;
}

// 0x822F0E20
void UsesStr_E3Demo_helper(EntitySceneControlE3Demo* self)
{
    GameWorld* const world = self->world;
    bool used = false;
    for (int i = 0; i < kPadCount && !used; ++i)
    {
        const PadState& state = g_controllerPads[i]->padState;
        const PadSample& sample = state.samples[state.latestIndex];
        used = sample.buttons || sample.leftTrigger != 0.0f || sample.rightTrigger != 0.0f || sample.leftX != 0.0f ||
               sample.leftY != 0.0f || sample.rightX != 0.0f || sample.rightY != 0.0f;
    }
    if (used)
    {
        self->idleTime = 0.0f;
        self->nextLevel = 0;
    }
    else
    {
        const bool movie = world->movie.movie && !(world->movie.fadeOutStart > 0.0f) && world->movie.state;
        if (!movie && !world->level->gameId && world->state == 1 && g_pauseScene == UINT32_MAX)
            self->idleTime += WorldStep(world);
    }

    if (g_demoFlag[0] && self->idleTime > 60.0f && self->nextLevel != self->levelCount)
    {
        Level_Request(reinterpret_cast<intptr_t>(world), &self->levels[self->nextLevel], 0, 1, 0, 0);
        self->idleTime = 0.0f;
        ++self->nextLevel;
    }
}

// 0x822F0AB0
const ObjectClass* EntitySceneControlE3Demo_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlE3Demo_GetSize;
        table.init = EntitySceneControlE3Demo_Init;
        table.destroy = EntitySceneControlE3Demo_Destroy;
        table.handleMessage = EntitySceneControlE3Demo_HandleMessage;
        table.step = EntitySceneControlE3Demo_Slot5;
        return table;
    }();
    return &objectClass;
}

// Type 34, fx.

// 0x822F1030. The Xbox gives its own 576 bytes.
void EntitySceneControlFx_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlFx);
    sizes->paramsSize = sizeof(EntitySceneControlFxParams);
}

namespace
{
ParticleEmitter* EmitterOf(GameWorld* world, int32_t handle)
{
    return world->particles.tables[(handle >> 8) & 0xFF]->entries[handle & 0xFF];
}
} // namespace

// 0x822F10D0
void EntitySceneControlFx_shared(EntitySceneControlFx* self, EntitySceneControlFx::Entry* entry)
{
    entry->isPlaying = 0;
    entry->changeDelay = RandomBetween(self->minRestTime, self->maxRestTime);
    if (entry->emitterHandle == -1)
        return;
    ParticleEmitter* const emitter = EmitterOf(self->world, entry->emitterHandle);
    emitter->spawnInterval = -1.0f;
    emitter->flags |= 8;
    entry->emitterHandle = -1;
}

// 0x822F1180
void EntitySceneControlFx_shared_822F1180(EntitySceneControlFx* self, EntitySceneControlFx::Entry* entry,
                                          int32_t runAhead)
{
    entry->isPlaying = 1;
    entry->changeDelay = RandomBetween(self->minPlayTime, self->maxPlayTime);
    static ParticleSpawnParams params{}; // 0x82E2B760
    Vector3_Store(params.position, entry->position);
    std::copy(std::begin(entry->angles), std::end(entry->angles), params.angles);
    params.scale = self->emitterScale;
    params.flags = 0x45;
    entry->emitterHandle = ParticleManager_SpawnFromAsset(&self->world->particles, &self->particleAsset, &params);
    if (entry->emitterHandle == -1)
        return;

    ParticleEmitter* const emitter = EmitterOf(self->world, entry->emitterHandle);
    if (self->minSpawnRate != 0.0f && self->maxSpawnRate != 0.0f)
    {
        const float rate = RandomBetween(self->minSpawnRate, self->maxSpawnRate);
        if (rate <= 0.0f)
        {
            emitter->spawnInterval = rate;
        }
        else
        {
            emitter->spawnInterval = 1.0f / rate;
            emitter->nextSpawnTimer = std::min(emitter->nextSpawnTimer, emitter->spawnInterval);
        }
    }
    if (!runAhead)
        return;
    constexpr float kFrame = 0.016666668f;
    for (float time = 0.0f; time < self->runAheadTime; time += kFrame)
        World_util_82327330(self->world, emitter, kFrame);
}

// 0x822F1398
int32_t EntitySceneControlFx_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlFx*>(object);
    const auto* const own = static_cast<const EntitySceneControlFxParams*>(params);
    self->minPlayTime = own->minPlayTime;
    self->maxPlayTime = own->maxPlayTime;
    self->minRestTime = own->minRestTime;
    self->maxRestTime = own->maxRestTime;
    self->emitterScale = own->emitterScale;
    self->minSpawnRate = own->minSpawnRate;
    self->maxSpawnRate = own->maxSpawnRate;
    self->emitterCount = own->emitterCount;
    self->spreadRadius = own->spreadRadius;
    self->runAheadTime = own->runAheadTime;
    self->particleAsset = own->particleAsset;
    self->centre = ElementPosition(own->centre);
    std::copy(std::begin(own->angles), std::end(own->angles), self->angles);
    return 1;
}

// 0x822F1440. Places the emitters round the point; ones with rests start on or off at random.
void EntitySceneControlFx_GetClass_callback_helper(EntitySceneControlFx* self)
{
    for (int32_t i = 0; i < self->emitterCount; ++i)
    {
        EntitySceneControlFx::Entry* const entry = &self->emitters[i];
        entry->emitterHandle = -1;
        entry->position = self->centre;
        if (self->spreadRadius != 0.0f)
        {
            const float distance = Random() * self->spreadRadius;
            const float angle = Random() * kTwoPi - kPi;
            entry->position = Common_util_82208AE8(entry->position, angle, distance);
        }
        std::copy(std::begin(self->angles), std::end(self->angles), entry->angles);
        const bool always = (self->minPlayTime == 0.0f && self->maxPlayTime == 0.0f) ||
                            (self->minRestTime == 0.0f && self->maxRestTime == 0.0f);
        if (!always && Random() <= 0.5f)
            EntitySceneControlFx_shared(self, entry);
        else
            EntitySceneControlFx_shared_822F1180(self, entry, 1);
    }
}

// 0x822F15E0
void EntitySceneControlFx_HandleMessage(Object* object, void* message)
{
    if (MessageType(message) == kObjMsgSceneBegin)
        EntitySceneControlFx_GetClass_callback_helper(static_cast<EntitySceneControlFx*>(object));
    sceneControlObj_HandleMessage(object, message);
}

// 0x822F1630
void EntitySceneControlFx_Slot5(Object* object, GameWorld*, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlFx*>(object);
    self->age += frameTime;
    for (int32_t i = 0; i < self->emitterCount; ++i)
    {
        EntitySceneControlFx::Entry* const entry = &self->emitters[i];
        if (!(entry->changeDelay > 0.0f))
            continue;
        entry->changeDelay -= frameTime;
        if (!(entry->changeDelay < 0.0f))
            continue;
        if (entry->isPlaying)
            EntitySceneControlFx_shared(self, entry);
        else
            EntitySceneControlFx_shared_822F1180(self, entry, 0);
    }
}

// 0x822F1048
const ObjectClass* EntitySceneControlFx_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlFx_GetSize;
        table.init = EntitySceneControlFx_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlFx_HandleMessage;
        table.step = EntitySceneControlFx_Slot5;
        return table;
    }();
    return &objectClass;
}

// Type 30, propGenerator.

// 0x822F16D8. The Xbox gives its own 272 bytes.
void EntitySceneControlPropGenerator_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlPropGenerator);
    sizes->paramsSize = sizeof(EntitySceneControlPropGeneratorParams);
}

// 0x822F1778
int32_t EntitySceneControlPropGenerator_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlPropGenerator*>(object);
    const auto* const own = static_cast<const EntitySceneControlPropGeneratorParams*>(params);
    self->challengeGroups = own->challengeGroups;
    self->propAssets = static_cast<AssetId*>(Asset_Get(&own->propAssetList, 0));
    self->propAssetCount = static_cast<int32_t>(Asset_GetSize(self->propAssets) / sizeof(AssetId));
    self->waitsForGroupIdle = own->waitsForGroupIdle;
    self->sourceType = ObjType_FindByName(own->sourceTypeName);
    self->remainingCount = own->propCount;
    self->maxPropsOut = own->maxPropsOut;
    self->throwInterval = own->throwInterval;
    self->minThrowSpeed = own->minThrowSpeed;
    self->maxThrowSpeed = own->maxThrowSpeed;
    self->minSpread = own->minSpread;
    self->maxSpread = own->maxSpread;
    self->throwsNearPlayer = own->throwsNearPlayer;
    self->throwCallout = Common_util_82223760(own->throwCalloutName);
    self->removesOldProps = own->removesOldProps;
    self->propLifetime = own->propLifetime;
    self->usesElements = own->usesElements;
    InlineArray_Init(&self->props, sizeof(EntitySceneControlPropGenerator::Entry), 16, 0);
    InlineArray_Init(&self->sourceEntities, sizeof(Entity*), 16, 0);
    InlineArray_Init(&self->sourceElements, sizeof(LevelElement*), 16, 0);
    self->showsAppearing = own->showsAppearing;
    self->unkF4 = own->unk120;
    self->throwScript = own->throwScript;
    self->minScriptInterval = own->minScriptInterval;
    self->maxScriptInterval = own->maxScriptInterval;
    self->isRunning = 0;
    self->scriptDelay = RandomBetween(self->minScriptInterval, self->maxScriptInterval);
    return 1;
}

// 0x822F1908
void EntitySceneControlPropGenerator_Destroy(Object* object)
{
    auto* const self = static_cast<EntitySceneControlPropGenerator*>(object);
    InlineArray_Free(&self->props);
    InlineArray_Free(&self->sourceEntities);
    InlineArray_Free(&self->sourceElements);
    Asset_Release(self->propAssets);
}

namespace
{
// The one across the ground nearest three seconds ahead of the player, or any one at random.
template <typename T, typename Position>
T PickSource(const EntitySceneControlPropGenerator* self, GameWorld* world, const InlineArray& sources,
             Position position)
{
    T* const first = InlineArray_Begin<T>(sources);
    if (!self->throwsNearPlayer)
        return first[static_cast<int32_t>(Random() * static_cast<float>(sources.count))];

    const Entity* const player = Common_util_821F4D38(world);
    const float x = player->position.x + player->velocity.x * 3.0f;
    const float z = player->position.z + player->velocity.z * 3.0f;
    T* nearest = first;
    float nearestDistance = FLT_MAX;
    for (T* it = first; it < InlineArray_End<T>(sources); ++it)
    {
        const Vec4 at = position(*it);
        const float distance = std::sqrt((at.z - z) * (at.z - z) + (at.x - x) * (at.x - x));
        if (distance < nearestDistance)
        {
            nearest = it;
            nearestDistance = distance;
        }
    }
    return *nearest;
}

// Starts the generator's script once its timer has run out.
void RunGeneratorScript(EntitySceneControlPropGenerator* self, GameWorld* world)
{
    if (!self->throwScript || self->scriptDelay > 0.0f)
        return;
    if (void* const script = Asset_Get(&self->throwScript, 0))
    {
        Common_util_823A1658(world, script, 1);
        Common_util_82399828(&world->scriptRequests, script, &self->throwScript);
    }
    self->scriptDelay = RandomBetween(self->minScriptInterval, self->maxScriptInterval);
}

// Makes one of the objects above an entity (at its "spawn" locator when it has one) or below an element.
void GenerateProp(EntitySceneControlPropGenerator* self, GameWorld* world)
{
    Vec4 position;
    Vec4 direction;
    float angles[3] = {0.0f, 0.0f, 0.0f};
    if (!self->usesElements && self->sourceEntities.end != self->sourceEntities.data)
    {
        const Entity* const source = PickSource<Entity*>(self, world, self->sourceEntities,
                                                         [](const Entity* entity) { return entity->position; });
        position = source->position;
        position.y += std::max(0.5f, source->modelScale * source->sphereRadius * source->scaleZ);
        direction = Vec4{0.0f, 1.0f, 0.0f, 0.0f};
        if (auto* const model = reinterpret_cast<ModelInstance*>(source->model))
        {
            if (const Effect* const spawn = LocatorList_FindByName(&model->effects, "spawn"))
            {
                direction = spawn->placedAxis;
                position = spawn->placedPosition;
                Vector3_ToPitchYaw(&angles[0], &angles[1], direction);
            }
        }
    }
    else if (self->sourceElements.end != self->sourceElements.data)
    {
        const LevelElement* const source =
            PickSource<LevelElement*>(self, world, self->sourceElements,
                                      [](const LevelElement* element) { return ElementPosition(element->position); });
        position = ElementPosition(source->position);
        direction = Vec4{0.0f, -1.0f, 0.0f, 0.0f};
    }
    else
    {
        return;
    }

    const auto index = static_cast<int32_t>(Random() * static_cast<float>(self->propAssetCount));
    Object* const made = Common_util_82384028(world, &self->propAssets[index], &position, angles, 1.0f,
                                              world->level->gameRef, 0, 1);
    if (!made)
        return;
    --self->remainingCount;
    auto* const entry = static_cast<EntitySceneControlPropGenerator::Entry*>(InlineArray_Push(&self->props));
    entry->throwDirection = direction;
    entry->entity = reinterpret_cast<Entity*>(made);
    entry->age = -1.0f;
}
} // namespace

// 0x822F1960
void EntitySceneControlPropGenerator_Slot5(Object* object, GameWorld* world, float frameTime)
{
    using Entry = EntitySceneControlPropGenerator::Entry;
    auto* const self = static_cast<EntitySceneControlPropGenerator*>(object);
    self->age += frameTime;
    if ((!self->waitsForGroupIdle || GroupIdle(world, 1)) && self->props.count < self->maxPropsOut && self->isRunning)
    {
        WorldClock_CountDown(&self->world->clock, &self->scriptDelay);
        self->throwDelay -= WorldStep(self->world);
        if (self->throwDelay <= 0.0f)
        {
            self->throwDelay += self->throwInterval;
            if (self->remainingCount)
            {
                RunGeneratorScript(self, world);
                GenerateProp(self, world);
            }
        }
    }

    if (!self->removesOldProps)
        return;
    const float step = WorldStep(self->world);
    for (Entry* it = InlineArray_Begin<Entry>(self->props); it < InlineArray_End<Entry>(self->props); ++it)
    {
        if (it->age == -1.0f)
            continue;
        it->age += step;
        if (it->age > self->propLifetime)
        {
            Entity* const entity = it->entity;
            new EntityBreakUpEffect(entity->world, entity, 1, 0, nullptr, nullptr, nullptr, nullptr);
            InlineArray_Remove_822ED9F0(&self->props, it);
            ++self->remainingCount;
            break;
        }
    }
}

namespace
{
// An object it made has joined the world: throws it.
void ThrowProp(EntitySceneControlPropGenerator* self, EntitySceneControlPropGenerator::Entry* entry)
{
    entry->age = 0.0f;
    if (void* const body = entry->entity->rigidBody)
    {
        const float around = Random() * kTwoPi;
        const float spread = RandomBetween(self->minSpread, self->maxSpread);
        const Vec4 offset = cameraModeGame_util_8221EEB8(Vec4{}, spread, around, 1.0f);
        const float speed = RandomBetween(self->minThrowSpeed, self->maxThrowSpeed);
        const Vec4 velocity{(offset.x + entry->throwDirection.x + 0.01f) * speed, (offset.y + entry->throwDirection.y) * speed,
                            (offset.z + entry->throwDirection.z + 0.01f) * speed, (offset.w + entry->throwDirection.w) * speed};
        Common_util_8225FD98(body, velocity, Vec4{});
    }
    if (self->throwCallout)
        Common_util_82223698(entry->entity, self->throwCallout, nullptr);
    if (self->showsAppearing)
        new EntityGenerateEffect(entry->entity->world, entry->entity, nullptr, 0.1f, 0.1f, 0.0f, 128, 2.1f, 0);
}
} // namespace

// 0x822F2028
void EntitySceneControlPropGenerator_HandleMessage(Object* object, void* message)
{
    using Entry = EntitySceneControlPropGenerator::Entry;
    auto* const self = static_cast<EntitySceneControlPropGenerator*>(object);
    const auto entryOf = [self](const Entity* entity)
    {
        return std::find_if(InlineArray_Begin<Entry>(self->props), InlineArray_End<Entry>(self->props),
                            [entity](const Entry& entry) { return entry.entity == entity; });
    };
    switch (MessageType(message))
    {
    case kObjMsgSceneAvatarInserted:
    {
        Entity* const entity = MessageEntity(message);
        if (entity->tag == self->sourceType)
        {
            *static_cast<Entity**>(InlineArray_Push(&self->sourceEntities)) = entity;
            break;
        }
        Entry* const entry = entryOf(entity);
        if (entry != InlineArray_End<Entry>(self->props))
            ThrowProp(self, entry);
        break;
    }
    case kObjMsgSceneAvatarRemoved:
    {
        RemoveValue(&self->sourceEntities, MessageEntity(message));
        Entry* const entry = entryOf(MessageEntity(message));
        if (entry != InlineArray_End<Entry>(self->props))
            InlineArray_Remove_822ED9F0(&self->props, entry);
        break;
    }
    case kObjMsgSceneBegin:
        if (self->usesElements)
        {
            const LevelElementLists* const elements = self->world->elementLists;
            const WorldLevel* const level = self->world->level;
            for (uint16_t id = LevelElements_FindIdByType(elements, kPropElement, false, level->gameRef, false); id;
                 id = LevelElements_FindNextIdByType(elements, id, kPropElement, false, level->gameRef))
            {
                LevelElement* const element = LevelElements_FindById(elements, id);
                *static_cast<LevelElement**>(InlineArray_Push(&self->sourceElements)) = element;
            }
        }
        else
        {
            const InlineArray& entities = self->world->objects;
            for (auto* it = InlineArray_Begin<WorldObjectEntry>(entities);
                 it < InlineArray_End<WorldObjectEntry>(entities); ++it)
            {
                if (it->type == self->sourceType)
                    *static_cast<Entity**>(InlineArray_Push(&self->sourceEntities)) = reinterpret_cast<Entity*>(it->object);
            }
        }
        break;
    case kObjMsgBanjoChallengeStart:
        if (self->world->level->gameRef & self->challengeGroups)
            self->isRunning = 1;
        break;
    case kObjMsgBanjoChallengeNotifyFinish:
        self->isRunning = 0;
        break;
    default:
        break;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x822F16F0
const ObjectClass* EntitySceneControlPropGenerator_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlPropGenerator_GetSize;
        table.init = EntitySceneControlPropGenerator_Init;
        table.destroy = EntitySceneControlPropGenerator_Destroy;
        table.handleMessage = EntitySceneControlPropGenerator_HandleMessage;
        table.step = EntitySceneControlPropGenerator_Slot5;
        return table;
    }();
    return &objectClass;
}

// Type 31, propRespawner.

// 0x822F23F8. The Xbox gives its own 272 bytes.
void EntitySceneControlPropRespawner_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlPropRespawner);
    sizes->paramsSize = sizeof(EntitySceneControlPropRespawnerParams);
}

// 0x822F2498
int32_t EntitySceneControlPropRespawner_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlPropRespawner*>(object);
    const auto* const own = static_cast<const EntitySceneControlPropRespawnerParams*>(params);
    self->firstElementId = own->firstElementId;
    self->secondElementId = own->secondElementId;
    self->waitsForGroupIdle = own->waitsForGroupIdle;
    self->propType = ObjType_FindByName(own->propTypeName);
    self->propAsset = own->propAsset;
    self->challengeBits = own->challengeBits;
    self->unk104 = Common_util_82223760(own->calloutName);
    self->respawnInterval = own->respawnInterval;
    return 1;
}

// 0x822F2518
void EntitySceneControlPropRespawner_Slot5(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlPropRespawner*>(object);
    self->age += frameTime;
    if ((self->waitsForGroupIdle && !GroupIdle(world, 1)) || self->respawnCount <= 0)
        return;
    self->respawnDelay -= WorldStep(self->world);
    if (self->respawnDelay > 0.0f)
        return;
    self->respawnDelay += self->respawnInterval;
    const Vec4 position = self->usesSecondPlace ? self->secondPosition : self->firstPosition;
    const float* const angles = self->usesSecondPlace ? self->secondAngles : self->firstAngles;
    Common_util_82384028(self->world, &self->propAsset, &position, angles, 1.0f, self->challengeBits, 0, 1);
    self->usesSecondPlace = 0;
    --self->respawnCount;
}

// 0x822F2668
void EntitySceneControlPropRespawner_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlPropRespawner*>(object);
    Entity** const end = self->collectedProps + self->collectedCount;
    switch (MessageType(message))
    {
    case kObjMsgSceneAvatarRemoved:
    {
        Entity* const entity = MessageEntity(message);
        if (entity->gameRef != static_cast<uint32_t>(self->challengeBits) || entity->tag != self->propType)
            break;
        Entity** const found = std::find(self->collectedProps, end, entity);
        if (found != end)
        {
            *found = end[-1];
            --self->collectedCount;
        }
        else
        {
            ++self->respawnCount;
        }
        break;
    }
    case kObjMsgSceneBegin:
        EntitySceneControlPropRespawner_GetClass_callback_helper(self);
        break;
    case kObjMsgBanjoChallengeCollectedObject:
    {
        Entity* const entity = MessageEntity(message);
        if (entity->tag != self->propType)
            break;
        if (std::find(self->collectedProps, end, entity) != end)
            return;
        *end = entity;
        self->usesSecondPlace = 1;
        ++self->respawnCount;
        ++self->collectedCount;
        break;
    }
    default:
        break;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x822F27D0
void EntitySceneControlPropRespawner_GetClass_callback_helper(EntitySceneControlPropRespawner* self)
{
    const LevelElementLists* const elements = self->world->elementLists;
    if (static_cast<int32_t>(self->firstElementId) > 0)
    {
        const LevelElement* const element = LevelElements_FindById(elements, static_cast<uint16_t>(self->firstElementId));
        self->firstPosition = ElementPosition(element->position);
        std::copy_n(element->anglesAndScale, 3, self->firstAngles);
    }
    if (static_cast<int32_t>(self->secondElementId) > 0)
    {
        const LevelElement* const element = LevelElements_FindById(elements, static_cast<uint16_t>(self->secondElementId));
        self->secondPosition = ElementPosition(element->position);
        std::copy_n(element->anglesAndScale, 3, self->secondAngles);
    }
}

// 0x822F2410
const ObjectClass* EntitySceneControlPropRespawner_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlPropRespawner_GetSize;
        table.init = EntitySceneControlPropRespawner_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlPropRespawner_HandleMessage;
        table.step = EntitySceneControlPropRespawner_Slot5;
        return table;
    }();
    return &objectClass;
}

// Type 32, regionalLightsAnims.

// 0x822E7D98
void EntitySceneControlRegionalLightsAnims_GetClass_callback_helper(ModelInstance* model, GameWorld* world,
                                                                    int32_t id, int32_t on)
{
    for (int32_t i = 0; i < model->steppedCount; ++i)
    {
        ModelInstanceAttachment* const attachment = model->steppedAttachments[i];
        if (!attachment->holdsAnimation)
            continue;
        const Vec4 point{attachment->firstFrame->r[3].x, attachment->firstFrame->r[3].y, attachment->firstFrame->r[3].z, 0.0f};
        if (!LevelShapes_FindByIdContainingPoint(&world->levelShapes, &point, id, false))
            continue;
        if (attachment->animSlots)
            attachment->animSlots->slots[0]->isHeldStill = on ? 0 : 1;
        Common_util_822E8258(&attachment->instance->objectValues, 29, on ? 1 : 0);
    }
}

// 0x822F28B8. The Xbox gives its own 132 bytes.
void EntitySceneControlRegionalLightsAnims_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlRegionalLightsAnims);
    sizes->paramsSize = sizeof(EntitySceneControlRegionalLightsAnimsParams);
}

// 0x822F2958
int32_t EntitySceneControlRegionalLightsAnims_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlRegionalLightsAnims*>(object);
    const auto* const own = static_cast<const EntitySceneControlRegionalLightsAnimsParams*>(params);
    self->firstRegionId = own->firstRegionId;
    self->lastRegionId = own->lastRegionId;
    self->clockModelAsset = own->clockModelAsset;
    return 1;
}

namespace
{
// Moves the lights to the region the player is in, when they're in exactly one.
void UpdateRegion(EntitySceneControlRegionalLightsAnims* self, GameWorld* world)
{
    const Profile* const player = g_session.hasFirstPlayer ? g_session.players[0] : nullptr;
    if (!player || player->isAI)
        return;
    const auto pad = static_cast<uint32_t>(player->padIndex);
    const Entity* const entity = pad < 4 ? world->players[pad].entity : nullptr;
    if (!entity)
        return;
    int32_t count = 0;
    int32_t region = 0;
    for (int32_t id = self->firstRegionId; id <= self->lastRegionId; ++id)
    {
        if (LevelShapes_FindByIdContainingPoint(&world->levelShapes, &entity->position, id, false))
        {
            ++count;
            region = id;
        }
    }
    if (count != 1 || region == self->litRegionId)
        return;
    auto* const model = reinterpret_cast<ModelInstance*>(static_cast<Entity*>(world->background)->model);
    if (self->litRegionId)
    {
        EntitySceneControlRegionalLightsAnims_util(world->environment, self->litRegionId, 0);
        EntitySceneControlRegionalLightsAnims_GetClass_callback_helper(model, world, self->litRegionId, 0);
    }
    EntitySceneControlRegionalLightsAnims_util(world->environment, region, 1);
    EntitySceneControlRegionalLightsAnims_GetClass_callback_helper(model, world, region, 1);
    self->litRegionId = region;
}
} // namespace

// 0x822F2980. The clock's hands, bones 1 and 2, show the system's time, which is UTC.
void EntitySceneControlRegionalLightsAnims_Slot5(Object* object, GameWorld* world, float frameTime)
{
    auto* const self = static_cast<EntitySceneControlRegionalLightsAnims*>(object);
    UpdateRegion(self, world);
    if (self->clockModel)
    {
        auto* const bones = static_cast<EntityBones*>(self->clockModel->boneSlots[world->frameIndex]);
        if (bones && bones->boneCount > 2)
        {
            const uint64_t minutes = platform::SystemTime() / 600000000;
            const auto minute = static_cast<float>(minutes % 60) * 0.016666668f;
            const auto hour = static_cast<float>(minutes / 60 % 24);
            Matrix44 matrix;
            Matrix_Rotation_wrapper(&matrix, (minute + hour) * 0.083333336f * -kTwoPi);
            Common_util_82217308(bones, 1, matrix);
            Matrix_Rotation_wrapper(&matrix, minute * -kTwoPi);
            Common_util_82217308(bones, 2, matrix);
        }
    }
    self->age += frameTime;
}

// 0x822F2BF8
void EntitySceneControlRegionalLightsAnims_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlRegionalLightsAnims*>(object);
    if (MessageType(message) == kObjMsgSceneBegin && self->clockModelAsset && self->world->background)
    {
        auto* const model = reinterpret_cast<ModelInstance*>(static_cast<Entity*>(self->world->background)->model);
        if (model)
            self->clockModel = ModelAttachments_FindByModelId(model, &self->clockModelAsset);
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x822F2CB8. The attached instance, at any depth, made from the model asset.
ModelInstance* ModelAttachments_FindByModelId(ModelInstance* model, const AssetId* id)
{
    if (!model)
        return nullptr;
    for (int32_t i = 0; i < model->attachmentCount; ++i)
    {
        ModelInstance* const child = model->attachments[i].instance;
        if (Movie_SameAsset(&child->assetId, id))
            return child;
        if (ModelInstance* const found = ModelAttachments_FindByModelId(child, id))
            return found;
    }
    return nullptr;
}

// 0x822F28D0
const ObjectClass* EntitySceneControlRegionalLightsAnims_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlRegionalLightsAnims_GetSize;
        table.init = EntitySceneControlRegionalLightsAnims_Init;
        table.destroy = ObjectClass_DoNothing;
        table.handleMessage = EntitySceneControlRegionalLightsAnims_HandleMessage;
        table.step = EntitySceneControlRegionalLightsAnims_Slot5;
        return table;
    }();
    return &objectClass;
}

// Type 35, ui.

const char* const kXuiPackageNames[19] = { // 0x82D98F40
    "XuiPackage_BanjoX_ProjectMenu", "XuiPackage_BanjoX_Skins",         "XuiPackage_BanjoX_Ingame",
    "XuiPackage_BanjoX_Core",        "XuiPackage_BanjoX_CoreMP",        "XuiPackage_BanjoX_Frontend",
    "XuiPackage_BanjoX_Garage",      "XuiPackage_BanjoX_Challenge",     "XuiPackage_BanjoX_ShowdownTown",
    "XuiPackage_BanjoX_Intros",      "XuiPackage_BanjoX_Quiz",          "XuiPackage_BanjoX_TU15",
    "XuiPackage_BanjoXDLC_KlungosDLC", "XuiPackage_BanjoXDLC_Skins",    "XuiPackage_BanjoXDLC_MP",
    "XuiPackage_BanjoXDLC_Ingame",   "XuiPackage_ProjectMenu",          "XuiPackage_Shared",
    "XuiPackage_Skins",
};

const char* const kXuiSceneNames[107] = { // 0x82D98D70
    "XuiScene_Common_Shared_Video",
    "XuiScene_BanjoX_Ingame_All",
    "XuiScene_BanjoX_Ingame_Container",
    "XuiScene_BanjoX_Ingame_Container_SP",
    "XuiScene_BanjoX_Ingame_Container_MPHorz",
    "XuiScene_BanjoX_Ingame_Container_MPVert",
    "XuiScene_BanjoX_Ingame_MsgBox",
    "XuiScene_BanjoX_Ingame_ListMsgBox",
    "XuiScene_BanjoX_Ingame_View_SP",
    "XuiScene_BanjoX_Ingame_View_MPHorz",
    "XuiScene_BanjoX_Ingame_View_MPVert",
    "XuiScene_BanjoX_Ingame_VehicleDials",
    "XuiScene_BanjoX_Ingame_Map",
    "XuiScene_BanjoX_Ingame_DialogDisplay",
    "XuiScene_BanjoX_Ingame_LoadVehicleDisplay",
    "XuiScene_BanjoX_Ingame_FaceButtonMenu",
    "XuiScene_BanjoX_Ingame_FullButtonMenu",
    "XuiScene_BanjoX_Ingame_FullButtonMenu2",
    "XuiScene_BanjoX_Ingame_ComponentInfoDisplay",
    "XuiScene_BanjoX_Ingame_HealthIndicator",
    "XuiScene_BanjoX_Ingame_BanjoHealthIndicator",
    "XuiScene_BanjoX_Ingame_Notes",
    "XuiScene_BanjoX_Ingame_ReturnUI",
    "XuiScene_BanjoX_Ingame_MPPlayerText",
    "XuiScene_BanjoX_Frontend_Pause",
    "XuiScene_BanjoX_Frontend_AudioSettings",
    "XuiScene_BanjoX_Frontend_DisplaySettings",
    "XuiScene_BanjoX_Frontend_GameInformation",
    "XuiScene_BanjoX_Frontend_ChallengeSelect",
    "XuiScene_BanjoX_Frontend_ComponentSelection",
    "XuiScene_BanjoX_Frontend_Photos",
    "XuiScene_BanjoX_Frontend_Replays",
    "XuiScene_BanjoX_Frontend_LoadVehicleDisplay",
    "XuiScene_BanjoX_Ingame_ShowdownTown_BoggysGym",
    "XuiScene_BanjoX_Ingame_ShowdownTown_TrophyThomas",
    "XuiScene_BanjoX_Ingame_ShowdownTown_WarpPadMenu",
    "XuiScene_BanjoX_Ingame_ShowdownTown_HumbaShop",
    "XuiScene_BanjoX_Ingame_ShowdownTown_JinjoBingo",
    "XuiScene_BanjoX_Ingame_ShowdownTown_KlungosArcade_SplashScreen",
    "XuiScene_BanjoX_Ingame_ShowdownTown_KlungosArcade_MainMenu",
    "XuiScene_BanjoX_Ingame_ShowdownTown_KlungosArcade_LevelMenu",
    "XuiScene_BanjoX_Ingame_ShowdownTown_KlungosArcade_Credits",
    "XuiScene_BanjoX_Ingame_ShowdownTown_KlungosArcade_LevelWon",
    "XuiScene_BanjoX_Ingame_ShowdownTown_KlungosArcade_GamePaused",
    "XuiScene_BanjoXDLC_Ingame_KlungosDLC_SplashScreen",
    "XuiScene_BanjoXDLC_Ingame_KlungosDLC_MainMenu",
    "XuiScene_BanjoXDLC_Ingame_KlungosDLC_LevelMenu",
    "XuiScene_BanjoXDLC_Ingame_KlungosDLC_Credits",
    "XuiScene_BanjoXDLC_Ingame_KlungosDLC_LevelWon",
    "XuiScene_BanjoXDLC_Ingame_KlungosDLC_GamePaused",
    "XuiScene_BanjoX_Ingame_ComboLock",
    "XuiScene_BanjoX_Ingame_PortalInfo",
    "XuiScene_BanjoX_Ingame_ChalScoreTime",
    "XuiScene_BanjoX_Ingame_ScoreTimeAward",
    "XuiScene_BanjoX_Ingame_ChallengeCountdown",
    "XuiScene_BanjoX_Ingame_ChallengeInfo",
    "XuiScene_BanjoX_Ingame_ChallengeInfoDLC",
    "XuiScene_BanjoX_Ingame_ChallengeStartDisplay",
    "XuiScene_BanjoX_Ingame_CrossHair",
    "XuiScene_BanjoX_Ingame_EditorDisplay",
    "XuiScene_BanjoX_Ingame_InfoPointDisplay",
    "XuiScene_BanjoX_Ingame_Garage_PartsDisplay",
    "XuiScene_BanjoX_Ingame_Garage_PaintsDisplay",
    "XuiScene_BanjoX_Ingame_Garage_BlueprintsDisplay",
    "XuiScene_BanjoX_Ingame_Garage_GuidesDisplay",
    "XuiScene_BanjoX_Ingame_Garage_Previewer",
    "XuiScene_BanjoX_Ingame_Garage_ModeDisplay",
    "XuiScene_BanjoX_Ingame_IntroMovie_NuttyAcres",
    "XuiScene_BanjoX_Ingame_IntroMovie_CPU",
    "XuiScene_BanjoX_Ingame_IntroMovie_Banjoland",
    "XuiScene_BanjoX_Ingame_IntroMovie_WorldOfSport",
    "XuiScene_BanjoX_Ingame_IntroMovie_Terrorium",
    "XuiScene_BanjoX_Ingame_IntroMovie_SpiralMountain",
    "XuiScene_BanjoX_Ingame_IntroMovie_ShowdownTown",
    "XuiScene_BanjoX_Ingame_IntroMovie_DLC1",
    "XuiScene_BanjoX_Ingame_ShowdownTown_CommonShop",
    "XuiScene_BanjoX_Frontend_MainMenu",
    "XuiScene_BanjoX_Frontend_MainMenuDemo",
    "XuiScene_BanjoX_Frontend_StartMenu",
    "XuiScene_BanjoX_Frontend_StartScreen",
    "XuiScene_BanjoX_Frontend_FakePauseScreen",
    "XuiScene_BanjoX_Frontend_DebugMenu",
    "XuiScene_BanjoX_Frontend_ListMsgBox",
    "XuiScene_BanjoX_Frontend_MainMenuMultiPlayer",
    "XuiScene_BanjoX_Frontend_MultiPlayer_Pause",
    "XuiScene_BanjoX_Frontend_MultiPlayer_DuringChallenge",
    "XuiScene_BanjoX_Frontend_MultiPlayer_PostGameResults",
    "XuiScene_BanjoX_Frontend_MultiPlayer_MenuTipsDialog",
    "XuiScene_BanjoX_Frontend_MultiPlayerCoopResults",
    "XuiScene_BanjoX_Ingame_MPTimer",
    "XuiScene_BanjoX_Ingame_FinishPositions",
    "XuiScene_BanjoX_Ingame_RewindDial",
    "XuiScene_BanjoX_Ingame_MultiPlayerCollectPoints",
    "XuiScene_BanjoXDLC_Frontend_MultiPlayer_MainMenu",
    "XuiScene_BanjoX_Frontend_MultiPlayer_MatchStarting",
    "XuiScene_BanjoX_Frontend_DialogDisplay",
    "XuiScene_BanjoX_Frontend_MultiPlayer_Loading",
    "XuiScene_BanjoX_Frontend_MultiPlayerResults",
    "XuiScene_BanjoX_Frontend_MultiPlayer_GameInfo",
    "XuiScene_BanjoX_Frontend_ProgressBox",
    "XuiScene_BanjoX_Ingame_Loading",
    "XuiScene_BanjoX_Frontend_LoadingTips",
    "XuiScene_BanjoX_Frontend_MsgBox",
    "XuiScene_BanjoX_Frontend_FullButtonMenu",
    "XuiScene_BanjoX_Ingame_TextDisplay",
    "XuiScene_Common_MessageBox",
    "XuiScene_Common_Shared_Loading",
};

// 0x82333AE0
int32_t StringArray_IndexOf(int32_t count, const char* const* strings, const char* name)
{
    for (int32_t i = 0; i < count; ++i)
    {
        if (std::strcmp(strings[i], name) == 0)
            return i;
    }
    return -1;
}

// 0x822F2D30. The Xbox gives its own 336 bytes.
void EntitySceneControlUI_GetSize(ObjectSizes* sizes)
{
    sizes->objectSize = sizeof(EntitySceneControlUI);
    sizes->paramsSize = sizeof(EntitySceneControlUIParams);
}

namespace
{
// A record of the asset uiListAsset names; a zero type ends them.
struct UIRecord
{
    int32_t type;  // 0x00, the type: 2 a scene, 3 a package
    uint32_t size; // 0x04, the record's size
    char name[1];  // 0x08, its name
};
constexpr int32_t kUIRecordScene = 2;
constexpr int32_t kUIRecordPackage = 3;
constexpr const char* kUICamera = "UI Cam";
} // namespace

// 0x822F2DD0
int32_t EntitySceneControlUI_Init(Object* object, const ObjCreateParams* params)
{
    auto* const self = static_cast<EntitySceneControlUI*>(object);
    const auto* const own = static_cast<const EntitySceneControlUIParams*>(params);
    self->blocksPause = own->blocksPause;
    self->hasCamera = own->hasCamera;
    self->opensForPlayer = own->opensForPlayer;
    if (self->blocksPause)
        ++g_pauseBlockCount;
    if (self->hasCamera)
    {
        Camera_Init(&self->uiCamera, kUICamera, 0);
        CameraSystem_AddCamera(0, &self->uiCamera, 0);
        CameraList_SelectByName(0, kUICamera);
        self->isCameraAdded = 1;
    }

    void* const asset = Asset_Get(&own->uiListAsset, 0);
    const auto* record = static_cast<const UIRecord*>(asset);
    while (record && record->type)
    {
        if (record->type == kUIRecordPackage)
        {
            // The Xbox hands over the object as the package's name; nothing reads it there.
            const int32_t package = StringArray_IndexOf(19, kXuiPackageNames, record->name);
            XuiPackage_Load(package == -1 ? 19 : package, reinterpret_cast<const char*>(self));
        }
        else if (record->type == kUIRecordScene)
        {
            const uint32_t slot = self->opensForPlayer ? static_cast<uint32_t>(g_firstPlayerPad) : 255;
            const int32_t scene = StringArray_IndexOf(107, kXuiSceneNames, record->name);
            App_OpenScene(g_app, scene == -1 ? 107 : scene, nullptr, slot, reinterpret_cast<uintptr_t>(self),
                          0, 0, 0, 0);
        }
        record = reinterpret_cast<const UIRecord*>(reinterpret_cast<const uint8_t*>(record) + record->size);
    }
    Asset_Release(asset);
    return 1;
}

// 0x822F2F60
void EntitySceneControlUI_Destroy(Object* object)
{
    auto* const self = static_cast<EntitySceneControlUI*>(object);
    if (self->blocksPause)
        --g_pauseBlockCount;
    if (self->hasCamera && self->isCameraAdded)
    {
        CameraSystem_RemoveCamera(&self->uiCamera);
        self->isCameraAdded = 0;
    }
}

// 0x822F2FD0
void EntitySceneControlUI_HandleMessage(Object* object, void* message)
{
    auto* const self = static_cast<EntitySceneControlUI*>(object);
    const int32_t type = MessageType(message);
    if (type == kObjMsgSceneStackDemotion && self->hasCamera && self->isCameraAdded)
    {
        CameraSystem_RemoveCamera(&self->uiCamera);
        self->isCameraAdded = 0;
    }
    else if (type == kObjMsgSceneStackPromotion && self->hasCamera && !self->isCameraAdded)
    {
        CameraSystem_AddCamera(0, &self->uiCamera, 0);
        CameraList_SelectByName(0, kUICamera);
        self->isCameraAdded = 1;
    }
    sceneControlObj_HandleMessage(object, message);
}

// 0x822F2D48
const ObjectClass* EntitySceneControlUI_GetClass()
{
    static const SceneControlObjClass objectClass = []
    {
        SceneControlObjClass table{};
        sceneControlObj_InitClass(&table);
        table.getSize = EntitySceneControlUI_GetSize;
        table.init = EntitySceneControlUI_Init;
        table.destroy = EntitySceneControlUI_Destroy;
        table.handleMessage = EntitySceneControlUI_HandleMessage;
        return table;
    }();
    return &objectClass;
}
