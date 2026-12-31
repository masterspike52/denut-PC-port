#pragma once

#include <bit>
#include <cmath>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/avatars_banjoland.h"
#include "game/engine.h"
#include "game/entity.h"
#include "game/session.h"
#include "game/ui.h"
#include "game/worlds.h"

// What the Banjoland classes' code inlines in several places.
namespace banjoland
{
inline Entity* AsEntity(Object* object)
{
    return reinterpret_cast<Entity*>(object);
}

inline ModelInstance* Model(const Entity* entity)
{
    return reinterpret_cast<ModelInstance*>(entity->model);
}

inline Vec4 Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

inline Vec4 Subtract(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

inline Vec4 Scaled(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

inline Vec4 AddScaled(const Vec4& a, const Vec4& b, float scale)
{
    return Vec4{a.x + b.x * scale, a.y + b.y * scale, a.z + b.z * scale, a.w + b.w * scale};
}

inline float Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// The next random value from 0 up to 1.
inline float Random()
{
    g_randomSeed = g_randomSeed * 1664525u + 1013904223u;
    return std::bit_cast<float>((g_randomSeed & 0x7FFFFFu) | 0x3F800000u) - 1.0f;
}

// The rate a keyframed body is moved at to be there after the step, 0 without one.
inline float InverseStep(float step)
{
    return step > 0.0f ? 1.0f / step : 0.0f;
}

// Queues the dialog for the first player, the entity being told when it ends; its id, or -1.
inline int32_t QueueDialog(Entity* entity, const AssetId* dialog)
{
    return Dialog_QueueAsset(entity->world->level->dialogQueue, dialog,
                                reinterpret_cast<SceneListObject*>(entity), g_session.players[0], "", 1, nullptr,
                                0, nullptr, 0, 0, 0, 0);
}

// Raises or lowers the count that hides the entity.
inline void Hide(Entity* entity)
{
    ++entity->hiddenCount;
    LevelScript_RecordVisibility(entity);
}

inline void Unhide(Entity* entity)
{
    --entity->hiddenCount;
    LevelScript_RecordVisibility(entity);
}
} // namespace banjoland
