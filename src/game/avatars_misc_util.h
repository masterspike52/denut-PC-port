#pragma once

#include <cstdint>
#include <new>

#include "core/inline_array.h"
#include "core/math.h"
#include "core/thread_context.h"
#include "game/asset_handlers.h"
#include "game/avatars_nutty_acres_util.h"
#include "game/avatars_showdown_town_util.h"
#include "game/entity.h"
#include "game/level_shapes.h"
#include "game/model_instance.h"
#include "game/worlds.h"
#include "libraries/havok.h"

// What the code of the avatars and props no level owns inlines in several places.
namespace avatars_misc
{
using namespace showdown_town;
using nutty_acres::HasContactOfKind;
using nutty_acres::InChallenge;
using nutty_acres::Size;
using nutty_acres::StartEffects;
using nutty_acres::StartEffectsOnce;
using nutty_acres::StopHandle;

constexpr int32_t kMsgZapperState = 201;      // objMsgId_Banjo_Avatar_ZapperState
constexpr int32_t kMsgFullyInitialised = 249; // objMsgId_Banjo_Challenge_FullyInitialised
constexpr int32_t kMsgNotifyFinish = 250;     // objMsgId_Banjo_Challenge_NotifyFinish

constexpr Vec4 kIdentityRotation = {0.0f, 0.0f, 0.0f, 1.0f}; // kDefaultRotation
constexpr Vec4 kQuarterTurnX = {0.70710677f, 0.0f, 0.0f, 0.70710677f}; // unk_82105F30
constexpr float kNoAngles[3] = {0.0f, 0.0f, 0.0f}; // flt_82105ED0

inline ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

inline Vec4 Vec4_FromFloats(const float* v)
{
    return Vec4{v[0], v[1], v[2], 0.0f};
}

// Hands the message to the entity's own handler.
inline void SendTo(Entity* entity, void* message)
{
    Entity_Class(entity)->handleMessage(reinterpret_cast<Object*>(entity), message);
}

// Makes the asset's object at the position.
inline Entity* SpawnAt(GameWorld* world, const AssetId* asset, const Vec4& position,
                       const float* angles = kNoAngles)
{
    return AsEntity(World_CreateObjectAt(world, asset, &position, angles, 1.0f, 0, 0, 0));
}

inline LevelShape* ShapeById(const LevelShapes& shapes, uint16_t id)
{
    for (LevelShape* shape = shapes.begin; shape < shapes.end; ++shape)
    {
        if (shape->id == id)
            return shape;
    }
    return nullptr;
}

// A new hkpAabbPhantom over the box, with one reference.
inline HavokReferencedObject* NewPhantom(const Vec4& min, const Vec4& max, uint32_t filterInfo = 0)
{
    constexpr int32_t kPhantomSize = sizeof(HavokAabbPhantom); // 208 on the Xbox
    constexpr int32_t kPhantomMemoryClass = 49;
    const Vec4 aabb[2] = {min, max};
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kPhantomSize, kPhantomMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kPhantomSize;
    return hkpAabbPhantom_ctor(memory, aabb, filterInfo);
}

// Takes the phantom out of its world, if it's in one, and lets go of it.
inline void FreePhantom(GameWorld* world, HavokReferencedObject* phantom)
{
    if (HavokPhantom_World(phantom))
        WorldPhysics_RemovePhantom(&world->physics, phantom, 1);
    hkReferencedObject_removeReference(phantom);
}

// A new action in a Havok chunk, with one reference.
template <class T, class... Args>
T* NewAction(Args... args)
{
    constexpr int32_t kActionMemoryClass = 41;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(T), kActionMemoryClass);
    T* const action = new (memory) T(args...);
    action->memSizeAndFlags = sizeof(T);
    return action;
}

// The entity whose body the phantom's overlap i is.
inline Entity* OverlapEntity(void* phantom, int32_t i)
{
    return static_cast<Entity*>(HavokPhantom_OverlapUserData(phantom, i));
}

// The recording the entity's events go to, or null while there's none.
inline LevelScript* RecordingScript(const Entity* entity)
{
    LevelScript* const script = entity->world ? &entity->world->level->script : Level_CurrentScript();
    return script && script->keepsHandles && !script->isReplay ? script : nullptr;
}

// Has the entity's actuator draw it to the place, with these strengths.
inline void PullTo(Entity* entity, const Vec4& position, const Vec4& rotation)
{
    entity->hasNewTarget = 1;
    entity->stopsActuator = 1;
    entity->holdsTarget = 0;
    entity->movesToTarget = 1;
    entity->turnsToTarget = 1;
    entity->targetLinearDamping = 0.94f;
    entity->targetLinearSmoothing = 0.7f;
    entity->targetLinearPeriod = 1.0f;
    entity->targetAngularDamping = 0.94f;
    entity->targetTorqueSmoothing = 0.7f;
    entity->targetAngularPeriod = 1.0f;
    entity->targetPosition = position;
    entity->targetRotation = rotation;
}

inline void StopPulling(Entity* entity)
{
    entity->hasNewTarget = 0;
    entity->stopsActuator = 1;
    entity->holdsTarget = 0;
}

// Whether the model is there and the entity's world draws effects.
inline bool HasEffects(const Entity* entity)
{
    return entity->model && entity->world && entity->world->effectManager;
}

// Hands the value to parameter 0 of every effect of the name in the model.
inline void SetEffects(Entity* entity, const char* name, int32_t value)
{
    const ModelInstanceEffects* const effects = &Model(entity)->effects;
    for (EffectInstance* effect = LocatorList_FindInstanceByName(effects, name); effect;)
    {
        effect->SetParameter(0, static_cast<uintptr_t>(value));
        const Effect* const next = LocatorList_FindNextByName(effects, name, effect->ownerEffect);
        effect = next ? next->instance : nullptr;
    }
}

// Shows or hides the model's locators of the name.
inline void ShowLocators(Entity* entity, const char* name, bool shown)
{
    const ModelInstanceEffects* const effects = &Model(entity)->effects;
    for (Effect* locator = LocatorList_FindByName(effects, name); locator;
         locator = LocatorList_FindNextByName(effects, name, locator))
    {
        if (shown)
            Effect_Activate(locator);
        else
            Effect_Deactivate(locator);
    }
}
} // namespace avatars_misc
