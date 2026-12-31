#pragma once

#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"
#include "game/avatar_effects.h"
#include "game/avatars_showdown_town_util.h"
#include "game/collision_info.h"
#include "game/effect_manager.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/model_instance.h"
#include "game/replay_recorder.h"
#include "game/state_attack.h"
#include "game/worlds.h"

// What the Nutty Acres and Spiral Mountain classes' code inlines in several places.
namespace nutty_acres
{
using showdown_town::AddAction;
using showdown_town::AsEntity;
using showdown_town::Clamp01;
using showdown_town::HoldBody;
using showdown_town::kUnitY;
using showdown_town::StopSound;
using showdown_town::Vec4_Add;
using showdown_town::Vec4_AddScaled;
using showdown_town::Vec4_Dot3;
using showdown_town::Vec4_Length3;
using showdown_town::Vec4_Scaled;
using showdown_town::Vec4_Sub;
using showdown_town::Vec4_Through;

constexpr Vec4 kDown = {0.0f, -1.0f, 0.0f, 0.0f};

inline ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

// The bones its model draws with, or null without a world or a model.
inline const EntityBones* Bones(const Entity* entity)
{
    const ModelInstance* const model = Model(entity);
    return entity->world && model ? static_cast<const EntityBones*>(model->boneSlots[entity->world->frameIndex]) : nullptr;
}

// Its size: three scales multiplied.
inline float Size(const Entity* entity)
{
    return entity->modelScale * entity->sphereRadius * entity->scaleZ;
}

// Runs the callout's particles and sounds, keeping them in effects.
inline void StartEffects(Entity* entity, int32_t callout, CalloutEffects* effects)
{
    if (entity->world)
        AvatarCallout_RunWithId(entity->callouts, callout, AvatarCallout_RunKeepingEffects, nullptr, entity, effects);
}

inline void StartEffectsOnce(Entity* entity, int32_t callout, CalloutEffects* effects)
{
    if (!CalloutEffects_HasRunning(entity, effects))
        StartEffects(entity, callout, effects);
}

inline void StopHandle(AudioEmitterHandle* sound)
{
    AudioEmitter_Release(sound, true, 0);
}

// Shows or hides the model's effects of the name.
inline void ShowEffects(const ModelInstance* model, const char* name, bool shown)
{
    for (const EffectInstance* effect = LocatorList_FindInstanceByName(&model->effects, name); effect;)
    {
        if (shown)
            Effect_Activate(effect->ownerEffect);
        else
            Effect_Deactivate(effect->ownerEffect);
        const Effect* const next = LocatorList_FindNextByName(&model->effects, name, effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}

// Whether the running challenge is one of those the entity's gameRef names.
inline bool InChallenge(const Entity* entity)
{
    return (entity->world->level->gameRef & entity->gameRef) != 0;
}

inline bool HasContactOfKind(const Entity* entity, int32_t kind)
{
    const auto* const end = InlineArray_End<CollisionContact>(entity->collisionInfo.contacts);
    for (const auto* contact = InlineArray_Begin<CollisionContact>(entity->collisionInfo.contacts); contact < end; ++contact)
    {
        if (contact->damageRow == kind)
            return true;
    }
    return false;
}
} // namespace nutty_acres
