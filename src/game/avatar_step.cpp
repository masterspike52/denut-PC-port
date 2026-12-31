#include "game/avatar_step.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>

#include "core/frame_timer.h"
#include "core/inline_array.h"
#include "game/animation.h"
#include "game/avatar.h"
#include "game/avatar_callouts.h"
#include "game/avatar_navigation.h"
#include "game/avatar_net_fields.h"
#include "game/avatar_net_object.h"
#include "game/avatar_physics.h"
#include "game/camera.h"
#include "game/collision_effects.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/level_script.h"
#include "game/light_probes.h"
#include "game/model_instance.h"
#include "game/multiplayer.h"
#include "game/named_assets.h"
#include "game/party_slave.h"
#include "game/physics_audio.h"
#include "game/script_conditions.h"
#include "game/world_effects.h"
#include "game/worlds.h"

namespace
{
constexpr float kFarSquared = 10000.0f; // flt_82106E9C
constexpr float kStill = 0.1f;          // flt_820FF3BC
constexpr float kBubbleDepth = 5.0f;
constexpr int32_t kBubbleFrames = 4;
constexpr uint32_t kInfoSounds = 1;
constexpr uint32_t kInfoEffects = 2;
constexpr uint32_t kGraphAmbientSet = 0x40000000;
constexpr uint32_t kGraphWorldAmbient = 0x80000000;

// 0x82115FC0, what a colour's first four coefficients are scaled by.
constexpr float kColourCoefficientScales[4] = {0x1.C5F304p-1f, 0x1.062184p+0f, 0x1.062184p+0f, 0x1.062184p+0f};

ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

Vec4 Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

bool IsStill(const Vec4& velocity)
{
    return std::fabs(velocity.x) <= kStill && std::fabs(velocity.y) <= kStill && std::fabs(velocity.z) <= kStill;
}

bool IsRecording(const LevelScript* script)
{
    return script && script->isRecording && !script->isReplay;
}

// The graph's three colours of ambient light, sixteen coefficients each.
float* AmbientRow(RenderGraphInstance* graph, int colour)
{
    return reinterpret_cast<float*>(graph->ambientCoefficients) + colour * 16;
}

// The scaled first four of each colour, which the pixel shader takes in place of the world's.
void StoreAmbient(RenderGraphInstance* graph)
{
    Vec4* const targets[3] = {graph->ambientRed, graph->ambientGreen, graph->ambientBlue};
    for (int i = 0; i < 3; ++i)
    {
        const float* const row = AmbientRow(graph, i);
        *targets[i] = Vec4{row[0] * kColourCoefficientScales[0], row[1] * kColourCoefficientScales[1], row[2] * kColourCoefficientScales[2],
                           row[3] * kColourCoefficientScales[3]};
    }
    graph->flags |= kGraphAmbientSet;
}
} // namespace

// 0x82218AC8
void avatar_Step(Entity* entity, GameWorld* world)
{
    if (Entity_GetParentKind(entity))
        Entity_UpdateTransform(entity);
    avatar_UpdateVisibilityAndPulse(entity);
    Entity_StepAnimPlayer(entity);
    Entity_PoseModel(entity, world);
    avatar_SpawnWaterImpactBubbles(entity, world);
    avatar_UpdateAttachedFx(entity, world);
    avatar_UpdateModelAndTint(entity);
    avatar_StepNavigation(entity, 0);
    avatar_StepNetObject(entity);
    avatar_UpdateNetFollow(entity);
    Entity_UpdateCollisionSoundsAndEffects(entity);
    MovingPartList_UpdateSoundsAndEffects(&entity->movingPartList, entity->world);
    entity->age += entity->frameTime;
    ++entity->stepCount;
    avatar_UpdateAmbientLight(entity);
}

// 0x82219B88
void avatar_UpdateVisibilityAndPulse(Entity* entity)
{
    Vec4 middle;
    float radius;
    Entity_GetDrawSphere(entity, &middle, &radius);
    int32_t visible = 0;
    for (int i = 0; i < 2; ++i)
        if (g_viewportCameras[i] && Frustum_SphereVisible(&g_viewportFrustums[i], &middle, radius))
            visible |= 1 << i;
    entity->isVisible = visible;
    if (entity->pulseTimeLeft != 0.0f)
    {
        const float now = entity->world->clock.time;
        const float elapsed = now - entity->pulseStartTime;
        entity->pulseStartTime = now;
        entity->pulseTimeLeft = std::max(entity->pulseTimeLeft - elapsed, 0.0f);
    }
}

// 0x82219AD0
bool Frustum_SphereVisible(const Frustum* view, const Vec4* centre, float radius)
{
    for (const float* const plane : view->planes)
        if (centre->x * plane[0] + centre->y * plane[1] + centre->z * plane[2] - plane[3] > radius)
            return false;
    return true;
}

// 0x8229E698
void avatar_SpawnWaterImpactBubbles(Entity* entity, GameWorld* world)
{
    if (!world->effectManager)
        return;
    if (!entity->bubblesEffect)
        NamedAssets_Find("fxBlockWaterImpactBubbles", &entity->bubblesEffect);
    if (!entity->isProbeInWater)
    {
        entity->bubbleFrames = 0;
        return;
    }
    if (entity->leastWaterDepth < kBubbleDepth || entity->bubbleFrames >= kBubbleFrames)
        return;
    int32_t index = entity->bubbleFrames;
    for (const auto* it = InlineArray_Begin<WaterContact>(entity->waterContacts);
         it < InlineArray_End<WaterContact>(entity->waterContacts); ++it, ++index)
    {
        if (index & 3)
            continue;
        const Vec4 position{it->position.x, it->position.y - 1.0f, it->position.z, it->position.w};
        World_SpawnEffect(world, &entity->bubblesEffect, &position, 0.0f, &position, nullptr, nullptr, nullptr);
    }
    ++entity->bubbleFrames;
}

// 0x8229D990. New entries are spawned, finished ones stopped and dropped, and the others' emitters moved along.
void avatar_UpdateAttachedFx(Entity* entity, GameWorld* world)
{
    auto* fx = InlineArray_Begin<AvatarAttachedFx>(entity->attachedEffects);
    auto* end = InlineArray_End<AvatarAttachedFx>(entity->attachedEffects);
    while (fx < end)
    {
        if (fx->needsSpawn)
        {
            if (!avatar_SpawnAttachedFx(entity, fx))
            {
                InlineArray_Remove(&entity->attachedEffects, fx);
                --end;
                continue;
            }
            fx->needsSpawn = 0;
        }
        ParticleEmitter* const emitter =
            world->particles.tables[(fx->emitterHandle >> 8) & 0xFF]->entries[fx->emitterHandle & 0xFF];
        const bool done = !emitter->holderCount && (emitter->deadCount == emitter->capacity ||
                                               (emitter->spawnInterval == -1.0f && emitter->usedCount == emitter->deadCount));
        if (done)
        {
            emitter->spawnInterval = -1.0f;
            emitter->flags |= 8;
            InlineArray_Remove(&entity->attachedEffects, fx);
            --end;
            continue;
        }
        Vec4 position;
        float angles[3];
        avatar_GetAttachedFxPlacement(entity, fx, &position, angles);
        if (fx->flags & 1)
            emitter->position = position;
        if (fx->flags & 2)
            std::copy(angles, angles + 3, emitter->angles);
        ++fx;
    }
}

// 0x82219660
void avatar_UpdateModelAndTint(Entity* entity)
{
    if (ModelInstance* const model = Model(entity))
    {
        ModelInstance_Update(model, &entity->transform, entity->world->frameIndex, entity->frameTime);
        WorldEnvironment* const environment = entity->world->environment;
        const Matrix44 transform = entity->transform;
        for (int32_t i = 0; i < model->lightCount; ++i)
            WorldEnvironment_UpdateLight(environment, model->lightHandles[i], transform, model);
    }
    if (entity->world->environment && entity->environmentIndex >= 0)
        SortedBoxes_Move(entity->world->environment->lightBoxes->boxes, entity->environmentIndex, entity->position, 1.0f);
    if (entity->tintFrames > 0 && --entity->tintFrames == 0)
    {
        entity->colour = Vec4{1.0f, 1.0f, 1.0f, 1.0f};
        LevelScript_RecordColour(entity);
    }
}

// 0x82216700. A local object's state has its world's slot, 2 when no slot has the world.
void avatar_StepNetObject(Entity* entity)
{
    MultiplayerObject* const net = entity->netObject;
    if (!net)
        return;
    AvatarNetObj_Step(net);
    if (!NetObj_IsLocal(net) || net->tellsLinks || !entity->world)
        return;
    uint8_t value = 2;
    for (const WorldSlot& slot : g_worldSlots)
    {
        if (slot.world == entity->world)
        {
            value = static_cast<uint8_t>(slot.sceneId);
            break;
        }
    }
    NetField_SetByteInRange(&static_cast<AvatarNetFields*>(net->fields)->sceneId, value);
    avatar_SendNetChanges(entity);
}

// 0x8236A890
void avatar_SendNetChanges(Entity* entity)
{
    auto* const net = static_cast<ObjNetObj*>(entity->netObject);
    if (!net || !NetObj_IsLocal(net) || !g_sendsNetObjects || !net->CanBeSent())
        return;
    net->WriteBlockList();
    NetObj_SendCreateToAll(net);
}

// 0x822165E0. Once the time to get there is up, one that is still or told to go on keeps to the last update.
void avatar_UpdateNetFollow(Entity* entity)
{
    if (!entity->followsNet)
        return;
    const bool local = entity->netObject ? NetObj_IsLocal(entity->netObject) : entity->isLocal != 0;
    if (local || entity->hasNetTransform != 1 || entity->netFollowTime == 0.0f)
        return;
    entity->netFollowTime = std::max(entity->netFollowTime - g_frameTime, 0.0f);
    if (entity->netFollowTime != 0.0f)
        return;
    if ((IsStill(entity->netVelocity) && IsStill(entity->netAcceleration)) || entity->keepsFollowingNet)
    {
        entity->netHasSpeeds = 0;
        entity->netTargetIsNew = 1;
    }
    else
    {
        entity->chasesNetTarget = 0;
        entity->hasNetTransform = 0;
    }
}

// 0x8221A8A0
void Entity_UpdateCollisionSoundsAndEffects(Entity* entity)
{
    for (auto* it = InlineArray_Begin<EntitySwing>(entity->swings); it < InlineArray_End<EntitySwing>(entity->swings);
         ++it)
        SwingSound_Update(&it->sound, entity, &it->position, &it->relativeSpin, it->angle, it->minAngle, it->maxAngle);

    CollisionInfo* const info = &entity->collisionInfo;
    if (LevelScript* const script = Level_CurrentScript(); IsRecording(script))
    {
        if (ScriptHandle* const handle = ScriptHandles_Find(&script->handles, entity, 0))
        {
            const auto* const end = InlineArray_End<CollisionContactRecord>(info->records);
            const auto* const found =
                std::find_if(InlineArray_Begin<CollisionContactRecord>(info->records),
                             InlineArray_End<CollisionContactRecord>(info->records),
                             [](const CollisionContactRecord& record) { return !(record.flags & 4); });
            if (found < end)
                ScriptHandleKind_SendCurrentTransform(handle->kindId, script, handle, false);
        }
    }

    Vec4 low{0.0f, 0.0f, 0.0f, 0.0f};
    Vec4 high = low;
    Vec4 soundPosition = low;
    if (info->flags & (kInfoSounds | kInfoEffects))
    {
        const Vec4 middle{entity->capsuleBase.x, entity->capsuleHeight * 0.5f + entity->capsuleBase.y, entity->capsuleBase.z, 0.0f};
        Entity_GetScaledLocalBox(entity, &low, &high);
        const Vec4 turned = Vec3_TransformNormal(middle, entity->transform);
        const Vec4& origin = entity->transform.r[3];
        soundPosition = Vec4{turned.x + origin.x, turned.y + origin.y, turned.z + origin.z, turned.w + origin.w};
    }
    const PhysicsWaterState water{entity->probeAction != nullptr, entity->totalVolume, entity->submergedVolume, entity->isProbeInWater,
                                  &entity->waterContacts};
    CollisionInfo_UpdateSoundsAndEffects(info, entity, &water, entity->mass, low, high, entity->velocity, entity->angularVelocity, soundPosition);
}

// 0x82349728
void MovingPartList_UpdateSoundsAndEffects(InlineArray* parts, GameWorld* world)
{
    for (auto* part = InlineArray_Begin<MovingPart>(*parts); part < InlineArray_End<MovingPart>(*parts); ++part)
    {
        if (part->worldState != 1)
            continue;
        CollisionInfo* const info = &part->collisionInfo;
        LevelScript* const script = world ? &world->level->script : Level_CurrentScript();
        if (IsRecording(script))
        {
            if (ScriptHandle* const handle = ScriptHandles_Find(&script->handles, part, 0))
            {
                const auto* const end = InlineArray_End<CollisionContact>(info->contacts);
                const auto* const found =
                    std::find_if(InlineArray_Begin<CollisionContact>(info->contacts),
                                 InlineArray_End<CollisionContact>(info->contacts),
                                 [](const CollisionContact& contact) { return !(contact.flags & 4); });
                if (found < end)
                    ScriptHandleKind_SendCurrentTransform(handle->kindId, script, handle, false);
            }
        }
        MovingPart_MoveNavigationAgent(part);
        const PhysicsWaterState water{part->probe.probeAction != nullptr, part->totalVolume, part->submergedVolume, part->isInWater,
                                      &part->probePoints};
        CollisionInfo_UpdateSoundsAndEffects(info, part->entity, &water, part->mass, part->boxMin, part->boxMax, part->velocity,
                             part->angularVelocity, info->position);
    }
}

// 0x8221A668
void CollisionInfo_UpdateSoundsAndEffects(CollisionInfo* info, Entity* entity, const PhysicsWaterState* water, float mass,
                          const Vec4& low, const Vec4& high, const Vec4& velocity, const Vec4& angularVelocity,
                          const Vec4& soundPosition)
{
    float nearest = FLT_MAX;
    float facing = -1.0f;
    if (info->flags & (kInfoSounds | kInfoEffects))
    {
        for (const Camera* const camera : g_viewportCameras)
        {
            if (!camera)
                continue;
            const Vec4 toInfo = Sub(info->position, camera->position);
            nearest = std::min(nearest, Dot3(toInfo, toInfo));
            Vec4 forward;
            Camera_GetDirection(camera, &forward);
            facing = std::max(facing, Dot3(toInfo, forward));
        }
    }

    const auto* const begin = InlineArray_Begin<CollisionContactRecord>(info->records);
    const auto* const end = InlineArray_End<CollisionContactRecord>(info->records);
    const bool far = nearest >= kFarSquared;
    if ((info->flags & kInfoSounds) && (!far || info->sounds.maySound))
        PhysicsAudio_Update(&info->sounds, info, entity, water, begin, far ? begin : end, far, info->position, info->rotation,
                            velocity, angularVelocity, soundPosition);
    const bool unseen = far || facing <= 0.0f;
    if ((info->flags & kInfoEffects) && (!unseen || info->effects.mayPlay))
        CollisionEffects_Update(&info->effects, entity, begin, unseen ? begin : end, water, mass, info, unseen,
                                    info->position, info->rotation, low, high, velocity);

    if (info->contacts.count)
        entity->collisionInfo.flags |= 0x20;
    else
        entity->collisionInfo.flags &= ~0x20u;
    info->contacts.end = info->contacts.data;
    info->contacts.count = 0;
    info->records.end = info->records.data;
    info->records.count = 0;
}

// 0x82218CD8
void avatar_UpdateAmbientLight(Entity* entity)
{
    const ModelInstance* const model = Model(entity);
    if (!model)
        return;
    GameWorld* const world = entity->world;
    RenderGraph_SetAmbientLight(world->lightProbes, model->renderGraph, &entity->transform);
    if (entity->drawFlags & 0x40)
        return;
    if (!world->environment->isApplied)
        WorldEnvironment_Apply(world->environment);
    ModelInstance_LightAttachments(model, world->lightProbes);
    entity->drawFlags |= 0x40;
}

// 0x82218D60. The light where the model is, or for a flagged graph the probes' own or the world's.
void RenderGraph_SetAmbientLight(LightProbes* probes, RenderGraphInstance* graph, const Matrix44* transform)
{
    constexpr size_t kRowSize = 0x40;
    if (!(graph->flags & kGraphWorldAmbient))
    {
        LightProbes_GetLighting(probes, transform, AmbientRow(graph, 0), AmbientRow(graph, 1), AmbientRow(graph, 2), 1,
                              2);
    }
    else if (probes->isOn && probes->isLoaded)
    {
        // Each colour is nine coefficients there, but sixteen words are copied.
        const auto* const source = reinterpret_cast<const uint8_t*>(probes);
        std::memcpy(AmbientRow(graph, 0), source, kRowSize);
        std::memcpy(AmbientRow(graph, 1), source + 0x24, kRowSize);
        std::memcpy(AmbientRow(graph, 2), source + 0x48, kRowSize);
    }
    else
    {
        std::memcpy(AmbientRow(graph, 0), g_environmentConstants.ambientRed, kRowSize);
        std::memcpy(AmbientRow(graph, 1), g_environmentConstants.ambientGreen, kRowSize);
        std::memcpy(AmbientRow(graph, 2), g_environmentConstants.ambientBlue, kRowSize);
    }
    StoreAmbient(graph);
}

// 0x822E7228
void ModelInstance_LightAttachments(const ModelInstance* instance, LightProbes* probes)
{
    for (int32_t i = 0; i < instance->attachmentCount; ++i)
    {
        const ModelInstanceAttachment& attachment = instance->attachments[i];
        const Vec4 position =
            attachment.firstChild ? Vec4{attachment.centre.x, attachment.centre.y, attachment.centre.z, 1.0f}
                             : attachment.firstFrame->r[3];
        RenderGraphInstance* const graph = attachment.instance->renderGraph;
        LightProbes_BlendAtPosition(probes, &position, AmbientRow(graph, 0), AmbientRow(graph, 1), AmbientRow(graph, 2), 0);
        StoreAmbient(graph);
        ModelInstance_LightAttachments(attachment.instance, probes);
    }
}
