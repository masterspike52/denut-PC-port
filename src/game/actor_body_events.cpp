#include "game/actor_body_events.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

#include "core/asset_key.h"
#include "core/io/file_manager.h"
#include "core/string_util.h"
#include "game/actor_body_points.h"
#include "game/actor_drone.h"
#include "game/actor_parts.h"
#include "game/avatar_callouts.h"
#include "game/cutscene.h"
#include "game/effect_manager.h"
#include "game/entity_math.h"
#include "game/entity_strategy.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/named_assets.h"
#include "game/objects.h"
#include "game/state_attack.h"
#include "game/worlds.h"

using namespace actor_state;

namespace
{
constexpr uint8_t kAnyDatabase = 0xFF;
constexpr uint8_t kSurfaceWater = 7;
constexpr int kSurfaceCount = 26;
constexpr size_t kFxNameSize = 128;
constexpr uint32_t kSpawnPosition = 1; // ParticleSpawnParams::flags's flags
constexpr uint32_t kSpawnAngles = 4;
constexpr uint32_t kSpawnAttach = 8;
constexpr uint32_t kSpawnScale = 0x40;
constexpr uint32_t kEmitterFlagEndWhenDone = 8; // ParticleEmitter::flags
constexpr uint16_t kParticleNode = 5;
constexpr int16_t kFootBone = 18; // the right one's; the left one's is next
constexpr int32_t kFootPrintStepParam = 21;
constexpr float kDegrees = 0.017453292f;

// The callouts for each surface, by SurfaceType_GetName's order.
const int32_t kFootstepCallouts[kSurfaceCount] = {99,  107, 123, 135, 97,  125, 109, 143, 101, 145, 139, 141, 113, // 0x82D9DE80
                                               115, 105, 111, 137, 127, 129, 102, 116, 118, 133, 131, 121, 0};
const int32_t kSurfaceCallouts[kSurfaceCount] = {37, 41, 49, 55, 36, 50, 42, 59, 38, 60, 57, 58, 44, // 0x82D9DF50
                                               45, 40, 43, 56, 51, 52, 39, 46, 47, 54, 53, 48, 0};
const int32_t kFootstepKind2Callouts[kSurfaceCount] = {200, 204, 212, 218, 199, 213, 205, 222, 201, 223, 220, 221, 207, // 0x82D9DFB8
                                               208, 203, 206, 219, 214, 215, 202, 209, 210, 217, 216, 211, 0};

// A field of the event past its header, at the Xbox's offset.
template <typename T>
T EventValue(const AnimMixEvent* event, uint32_t offset)
{
    T value;
    std::memcpy(&value, reinterpret_cast<const uint8_t*>(event) + offset, sizeof(value));
    return value;
}
const char* EventString(const AnimMixEvent* event, uint32_t offset)
{
    return reinterpret_cast<const char*>(event) + offset;
}

int32_t SurfaceCallout(const int32_t* table, int32_t surface)
{
    return table[std::min<uint32_t>(static_cast<uint8_t>(surface), kSurfaceCount - 1)];
}

// The bones of the entity's model for this frame, or null.
const EntityBones* BoneSlot(const Entity* entity)
{
    if (!entity->world || !entity->model)
        return nullptr;
    const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
    return static_cast<const EntityBones*>(model->boneSlots[entity->world->frameIndex]);
}

// The object tag's name after its last '_'.
const char* TagSuffix(int32_t tag)
{
    const char* const name = tag ? kObjectTags[tag - 1] : g_nullObjectTag;
    const char* const last = std::strrchr(name, '_');
    return (last ? last : name) + 1;
}

// Whether there are particles by the name.
bool FindFx(const char* name, AssetId* out)
{
    NamedAssets_Find(name, out);
    if (!*out)
        return false;
    const AssetKey key(*out);
    return FileManager_Contains(&key, kAnyDatabase);
}

void SetPosition(ParticleSpawnParams* params, const Vec4& position)
{
    Vector3_Store(params->position, position);
    params->flags |= kSpawnPosition;
}
} // namespace

// 0x823ADB40
const char* SurfaceType_GetName(uint8_t surface)
{
    static const char* const names[] = {
        "none",  "grass", "metal",      "sand",  "cobbles", "mud",  "Ice",     "water",       "fabric",
        "wood",  "stone", "swamp",      "lava",  "leather", "glass", "inflatable", "snow",    "nuts",
        "plastic", "fabricGrass", "leatherGrass", "leatherSand", "ricketyWood", "puddles", "longGrass", "max"};
    return surface < std::size(names) ? names[surface] : nullptr;
}

// 0x823A8F20
bool FxEmitter_FindKickedUp(AssetId* out, const char* name, const char* tag, const char* suffix, uint8_t surface)
{
    char buffer[kFxNameSize];
    const char* const surfaceName = SurfaceType_GetName(surface);
    String_Printf(buffer, sizeof(buffer), "fxEmitterKickedup_%s_%s_%s%s", name, surfaceName, tag, suffix);
    if (FindFx(buffer, out))
        return true;
    String_Printf(buffer, sizeof(buffer), "fxEmitterKickedup_%s_%s_default", name, surfaceName);
    if (FindFx(buffer, out))
        return true;
    *out = 0;
    return false;
}

// 0x823A9018
bool FxEmitter_FindFootstepSplash(AssetId* out, const char* tag)
{
    char buffer[kFxNameSize];
    const char* const surfaceName = SurfaceType_GetName(kSurfaceWater);
    String_Printf(buffer, sizeof(buffer), "fxEmitterFootstepSplash_%s_%s", surfaceName, tag);
    if (FindFx(buffer, out))
        return true;
    String_Printf(buffer, sizeof(buffer), "fxEmitterFootstepSplash_%s_default", surfaceName);
    if (FindFx(buffer, out))
        return true;
    *out = 0;
    return false;
}

// 0x82262FF0
int32_t actorBody_HandleAnimationEvent(ActorBody* body, const StateAnimationEventMessage* message)
{
    const AnimMixEvent* const event = message->event;
    Entity* const entity = body->entity;
    switch (event->type)
    {
    case 2:
        if (message->phase)
        {
            actorBody_EndAttackPoints(body, EventValue<int16_t>(event, 0x10));
        }
        else if (body->attackPoints)
        {
            actorBody_StartAttackPoints(body->attackPoints, entity, EventValue<int16_t>(event, 0x10),
                                    EventValue<uint16_t>(event, 0x12), EventValue<float>(event, 0x14));
            body->attackPointHits = 0;
        }
        break;
    case 6:
        actorBody_PlayFootstepFx(body, event);
        break;
    case 7:
        if (message->phase)
            actorBody_RemoveInvulnerability(body, EventValue<uint32_t>(event, 0x10));
        else
            actorBody_AddInvulnerability(body, EventValue<uint32_t>(event, 0x10));
        break;
    case 9:
    {
        const TargetBox* const target = entity->mind ? entity->mind->secondTarget : nullptr;
        const float angle = target ? avatar_YawDeltaToTarget(entity, target) : 0.0f;
        actorBody_PushAtAngle(body, static_cast<int32_t>(EventValue<float>(event, 0x10)), angle);
        break;
    }
    case 10:
        actorBody_PushAtAngle(body, static_cast<int32_t>(EventValue<float>(event, 0x10)),
                                                EventValue<float>(event, 0x14) * kDegrees);
        break;
    case 0xD:
        actorBody_SetFlagForAnimEvent(body, message, event);
        break;
    case 0xE:
    case 0xF:
        actorBody_PlaySurfaceCallout(body);
        break;
    case 0x12:
        actorBody_SpawnEventParticles(body, message, event);
        break;
    case 0x24:
        actorBody_PlayKickedUpFx(body, event);
        break;
    case 0x29:
    {
        const float least = EventValue<float>(event, 0x10);
        const float time = (EventValue<float>(event, 0x14) - least) * Random() + least;
        if (time > body->noInputTime)
        {
            body->noInputTime = time;
            body->timersRun = 1;
        }
        break;
    }
    case 0x2E:
    {
        ParticleSpawnParams params{}; // g_attachedFxSpawnParams
        const bool turned = EventValue<int32_t>(event, 0x50) != 0;
        if (turned)
        {
            params.flags = kSpawnAngles;
            Entity_GetWorldAngles(entity, params.angles);
        }
        Entity_RunCallouts(entity, AvatarCallout_FindId(EventString(event, 0x10)), turned ? &params : nullptr);
        break;
    }
    default:
        break;
    }
    return 0;
}

// 0x82278F50
void actorBody_SetFlagForAnimEvent(ActorBody* body, const StateAnimationEventMessage* message,
                                             const AnimMixEvent* event)
{
    PutFlag(body, static_cast<uint32_t>(FlagByName(EventString(event, 0x10))), !message->phase);
}

// 0x82279000
void actorBody_SpawnEventParticles(ActorBody* body, const StateAnimationEventMessage* message,
                                             const AnimMixEvent* event)
{
    if (message->phase)
        return;
    Entity* const entity = body->entity;
    GameWorld* const world = entity->world;
    const AssetId* asset;
    if (Flag(body, kActorBodyFlagIsWaterBased) && !Flag(body, kActorBodyFlagIsAtWaterTop))
        asset = &body->underwaterEventParticles;
    else if (world->flags & 1)
        asset = &body->eventParticles;
    else
        return;
    if (!*asset)
        return;
    const ModelNode* const node = avatar_FindModelNodeById(entity, kParticleNode);
    if (!node)
        return;

    g_particleSpawnAttach.mode = 1;
    g_particleSpawnAttach.entity = entity;
    g_particleSpawnAttach.attachPoint.id = kParticleNode;
    ParticleSpawnParams params{}; // g_attachedFxSpawnParams
    Vec4 position;
    ModelNode_GetPosition(node, &entity->transform, BoneSlot(entity), &position);
    ModelNode_GetAngles(node, &entity->transform, BoneSlot(entity), params.angles);
    SetPosition(&params, position);
    params.attach = &g_particleSpawnAttach;
    params.flags |= kSpawnAngles | kSpawnAttach;
    const int32_t handle = ParticleManager_SpawnFromAsset(&world->particles, asset, &params);
    if (static_cast<int16_t>(handle) == -1)
        return;
    ParticleEmitter* const emitter = world->particles.tables[(handle >> 8) & 0xFF]->entries[handle & 0xFF];
    emitter->flags |= kEmitterFlagEndWhenDone;
    if (event->endTime != 0.0f)
        emitter->timeLeft = (event->endTime - event->startTime) * Actor_GetAnimSlotDuration(entity, message->index);
}

// 0x82279228
void actorBody_PushAtAngle(ActorBody* body, int32_t distance, float angle)
{
    Entity* const entity = body->entity;
    float angles[3];
    Entity_GetWorldAngles(entity, angles);
    if (distance == 0)
        distance = 40;
    const Vec4 push = Vector3_MoveAlongYaw(Vec4{0.0f, 0.0f, 0.0f, 0.0f}, angles[1] + angle,
                                           static_cast<float>(distance));
    const Vec4 velocity{entity->velocity.x + push.x, entity->velocity.y + push.y, entity->velocity.z + push.z,
                        entity->velocity.w + push.w};
    Actor_SetVelocity(body, &velocity, false);
}

// 0x822794F0
void actorBody_PlaySurfaceCallout(ActorBody* body)
{
    ParticleSpawnParams params{}; // g_attachedFxSpawnParams
    SetPosition(&params, body->entity->position);
    if (!Entity_RunCallouts(body->entity, SurfaceCallout(kSurfaceCallouts, body->floorSurface), &params))
        Entity_RunCallouts(body->entity, kSurfaceCallouts[0], &params);
}

// 0x82262CC0
void actorBody_PlayFootstepFx(ActorBody* body, const AnimMixEvent* event)
{
    Entity* const entity = body->entity;
    const bool right = EventValue<int32_t>(event, 0x10) != 0;
    const float over = LengthXZ(entity->velocity) / TopSpeed(body) - 1.0f;
    const float size = EventValue<int32_t>(event, 0x14) ? entity->modelScale * entity->scaleX : entity->scaleZ;
    const float scale = size * Math_Remap(over >= 0.0f ? over : 0.0f, 0.0f, 1.0f, 0.6f, 1.0f);

    ParticleSpawnParams params{}; // g_attachedFxSpawnParams
    Vec4 position = entity->position;
    const int32_t bone = Entity_GetSkeletonBoneIndex(entity, right ? kFootBone : kFootBone + 1);
    if (bone != -1)
        Entity_GetBonePosition(entity, static_cast<uint16_t>(bone), &position);

    const CastHit& water = body->contacts[2];
    int32_t callout;
    int32_t fallback = 0;
    if (Flag(body, kActorBodyFlagSupressWater) || !water.isHit || water.position.y <= position.y)
    {
        const int32_t* const table = EventValue<int32_t>(event, 0x18) == 2 ? kFootstepKind2Callouts : kFootstepCallouts;
        fallback = table[0];
        callout = SurfaceCallout(table, body->floorSurface);
        SetPosition(&params, position);
    }
    else
    {
        position.y = water.position.y;
        SetPosition(&params, position);
        callout = kFootstepCallouts[kSurfaceWater];
        AssetId splash = 0;
        if (FxEmitter_FindFootstepSplash(&splash, TagSuffix(entity->tag)))
            avatar_PlayAttachedFx(entity, &splash, -1, 8, &params);
        Entity_AddRipplesAndWetCamera(entity, 0, 1, false);
    }
    params.scale = scale;
    params.flags |= kSpawnScale;
    if (!Entity_RunCallouts(entity, callout, &params))
        Entity_RunCallouts(entity, fallback, &params);

    const auto* const model = reinterpret_cast<const ModelInstance*>(entity->model);
    if (!model || !entity->world->effectManager)
        return;
    if (const Effect* const print = LocatorList_FindByName(&model->effects, right ? "RightFootPrint" : "LeftFootPrint"))
        print->instance->SetParameter(kFootPrintStepParam, 0);
}

// 0x82279300
void actorBody_PlayKickedUpFx(ActorBody* body, const AnimMixEvent* event)
{
    if (!(Random() <= EventValue<float>(event, 0x1C)))
        return;
    Entity* const entity = body->entity;
    const ModelNode* const node = avatar_FindModelNodeById(entity, EventValue<uint16_t>(event, 0x14));
    if (!node)
        return;
    ParticleSpawnParams params{}; // g_attachedFxSpawnParams
    Vec4 position;
    ModelNode_GetPosition(node, &entity->transform, BoneSlot(entity), &position);
    ModelNode_GetAngles(node, &entity->transform, BoneSlot(entity), params.angles);
    SetPosition(&params, position);
    params.scale = EventValue<int32_t>(event, 0x20) ? entity->scaleX * entity->modelScale : entity->scaleZ;
    params.flags |= kSpawnAngles | kSpawnScale;
    const uint32_t kind = EventValue<uint32_t>(event, 0x18);
    if (kind == 0 || kind == 2)
        actorBody_SpawnKickedUpParticles(body, &params, "dust");
    if (kind == 1 || kind == 2)
        actorBody_SpawnKickedUpParticles(body, &params, "bits");
}

// 0x822795A8
void actorBody_SpawnKickedUpParticles(ActorBody* body, ParticleSpawnParams* params, const char* name)
{
    const uint8_t surface = static_cast<uint8_t>(body->floorSurface);
    AssetId asset = 0;
    if (!surface || !FxEmitter_FindKickedUp(&asset, name, TagSuffix(body->fxObjectType), "", surface))
        return;
    GameWorld* const world = body->entity->world;
    if (ParticleManager_SpawnFromAsset(&world->particles, &asset, params) != -1)
        World_EndLastEmitterWhenDone(world, -2.0f);
}
