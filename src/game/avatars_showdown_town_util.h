#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "core/inline_array.h"
#include "core/math.h"
#include "core/thread_context.h"
#include "game/animation.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/entity_math.h"
#include "game/game_callback3.h"
#include "game/game_state.h"
#include "game/level_elements.h"
#include "game/level_script.h"
#include "game/profiles.h"
#include "game/session.h"
#include "game/worlds.h"
#include "libraries/havok.h"

// What the Showdown Town avatars' code inlines in several places.
namespace showdown_town
{
constexpr Vec4 kUnitY = {0.0f, 1.0f, 0.0f, 0.0f};
constexpr uint32_t kAllGroups = 0xFFFF;

inline Vec4 Vec4_Add(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w};
}

inline Vec4 Vec4_Sub(const Vec4& a, const Vec4& b)
{
    return Vec4{a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w};
}

inline Vec4 Vec4_Scaled(const Vec4& v, float scale)
{
    return Vec4{v.x * scale, v.y * scale, v.z * scale, v.w * scale};
}

inline Vec4 Vec4_AddScaled(const Vec4& a, const Vec4& b, float scale)
{
    return Vec4{a.x + b.x * scale, a.y + b.y * scale, a.z + b.z * scale, a.w + b.w * scale};
}

inline float Vec4_Dot3(const Vec4& a, const Vec4& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline float Vec4_Length3(const Vec4& v)
{
    return std::sqrt(Vec4_Dot3(v, v));
}

inline float Vec4_Distance3(const Vec4& a, const Vec4& b)
{
    return Vec4_Length3(Vec4_Sub(a, b));
}

// The inlined XMVector3Transform: the point's x, y and z through the matrix, its translation added.
inline Vec4 Vec4_Through(const Vec4& point, const Matrix44& m)
{
    return Vec4_Add(Vec3_TransformNormal(point, m), m.r[3]);
}

inline float Clamp01(float value)
{
    return std::clamp(value, 0.0f, 1.0f);
}

inline Entity* AsEntity(Object* object)
{
    return reinterpret_cast<Entity*>(object);
}

inline bool PlayerHasFlag(uint32_t flag)
{
    return (g_session.players[0]->flags->data[flag >> 3] & (1u << (flag & 7))) != 0;
}

// The game flag a name stands for, or 0 for none.
inline uint32_t GameFlagByName(const char* name)
{
    const int32_t index = WorldChallenges_FindSortedName(static_cast<int32_t>(g_gameStateDefinition.flagCount) - 1,
                                                         g_gameStateDefinition.flagNames + 1, name);
    return index == -1 ? 0 : static_cast<uint32_t>(index) + 1;
}

inline void MoveTo(Entity* entity, const Vec4& position, const float* angles = nullptr)
{
    Entity_MoveToPosition(entity, &position, angles, 0, 0);
}

// Swaps one of the entity's collidesCount for one of its keyframedCount, which keeps its body from moving, and back.
inline void HoldBody(Entity* entity)
{
    --entity->collidesCount;
    ++entity->keyframedCount;
}

inline void FreeBody(Entity* entity)
{
    ++entity->collidesCount;
    --entity->keyframedCount;
}

// Hides the entity by one more count, or by one less.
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

// Puts the node at the end of the parent's children.
inline void AppendChild(EntityNode* parent, EntityNode* node)
{
    EntityNode* last = parent->firstChild;
    if (!last)
    {
        parent->firstChild = node;
        node->parent = parent;
        return;
    }
    while (last->nextSibling)
        last = last->nextSibling;
    last->nextSibling = node;
    node->parent = last->parent;
}

inline AnimSlot* FirstSlot(const EntityAnimSlots* slots)
{
    return slots->slots[0];
}

// Holds the slot's animation still for its time to be set.
inline void HoldAnim(AnimSlot* slot)
{
    if (slot->eventAnimation)
        AnimClip_SetWrapMode(&slot->eventAnimation->clip, 1);
    slot->isHeldStill = 1;
}

// Whether the entity's first animation slot plays an asset's animation.
inline bool HasSlotAnim(const Entity* entity)
{
    const Animation* const animation = entity->animSlots ? FirstSlot(entity->animSlots)->animation : nullptr;
    return animation && animation->assetId != 0;
}

inline void StopSound(Entity* entity, int32_t index)
{
    AudioEmitterHandle* const sound = &entity->soundSlots[index].handle;
    if (AudioEmitter_IsPlaying(sound))
        AudioEmitter_Release(sound, true, 0);
}

// An action still queued for removal only leaves that queue; otherwise it goes into the hkpWorld.
inline void AddAction(WorldPhysics* block, void* action)
{
    for (void** queued = InlineArray_Begin<void*>(block->actionsToRemove); queued < InlineArray_End<void*>(block->actionsToRemove);
         ++queued)
    {
        if (*queued == action)
        {
            InlineArray_Remove(&block->actionsToRemove, queued);
            return;
        }
    }
    hkpWorld_AddAction(t_threadContext.world, action);
}
} // namespace showdown_town
