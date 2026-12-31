#include "game/collision_attach.h"

#include <algorithm>

#include "core/inline_array.h"
#include "game/actuator.h"
#include "game/physics_audio.h"
#include "libraries/havok.h"

namespace
{
constexpr uint32_t kPropertySoundSurface = 0x2020;
constexpr uint32_t kPropertySoundSurfaceFlags = 0x2021;
constexpr float kAttachedHold = 0.8f; // 0x3F4CCCCD
constexpr int32_t kImpactEffects = 10;
constexpr int32_t kScrapeEffects = 5;

void PutProperty(void* body, uint32_t key, uint64_t value)
{
    if (HavokEntity_HasProperty(body, key))
        hkpWorldObject_EditProperty(body, key, value);
    else
        hkpWorldObject_AddProperty(body, key, value);
}

void AddListener(void* body, CollisionInfoListener* listener)
{
    hkpEntity_AddCollisionListener(body, listener);
    HavokEntity_SetContactCallbackDelay(body, 1);
    HavokEntity_CompactCollisionListeners(body);
}
} // namespace

// 0x822A0480
void avatar_AddBodyContactListener(Entity* entity, void* body, Entity* other)
{
    entity->collisionFlags |= 1;
    auto* const element = static_cast<EntityBodyListener*>(InlineArray_Push(&entity->bodyListeners));
    element->body = body;
    element->listener = new CollisionInfoListener(entity->collisionFlags & 8, other);
    AddListener(body, element->listener);
}

// 0x822A0508
void avatar_RemoveBodyContactListener(Entity* entity, void* body)
{
    CollisionInfo* const info = &entity->collisionInfo;
    EntityBodyListener* element = InlineArray_Begin<EntityBodyListener>(entity->bodyListeners);
    EntityBodyListener* end = InlineArray_End<EntityBodyListener>(entity->bodyListeners);
    while (element < end)
    {
        if (element->body != body)
        {
            ++element;
            continue;
        }
        hkpEntity_RemoveCollisionListener(body, element->listener);
        if (element->listener)
            element->listener->Destroy(1);
        HavokEntity_CompactCollisionListeners(body);
        InlineArray_RemoveUnordered(&entity->bodyListeners, element);
        --end;

        auto* const contacts = InlineArray_Begin<CollisionContact>(info->contacts);
        auto* const records = InlineArray_Begin<CollisionContactRecord>(info->records);
        ptrdiff_t count = InlineArray_End<CollisionContact>(info->contacts) - contacts;
        for (ptrdiff_t i = 0; i < count;)
        {
            if (body && contacts[i].body == body)
            {
                InlineArray_RemoveUnordered(&info->records, &records[i]);
                InlineArray_RemoveUnordered(&info->contacts, &contacts[i]);
                --count;
            }
            else
            {
                ++i;
            }
        }
    }
}

// 0x822A2988
void CollisionEffects_SetSlotCountsByBodySize(CollisionEffects* effects, GameWorld* world, void* body, int32_t maxImpacts,
                                   int32_t maxScrapes)
{
    CollisionEffects_RemoveAll(effects, world);
    Vec4 low;
    Vec4 high;
    HavokRigidBody_GetShapeBox(body, &low, &high);
    const float x = high.x - low.x;
    const float y = high.y - low.y;
    const float z = high.z - low.z;
    const float face = std::max({y * z, z * x, x * y});
    const float side = std::max({x, y, z});
    effects->impactSlotCount = std::min(std::max(static_cast<int32_t>(face), 1), std::min(maxImpacts, kImpactEffects));
    effects->scrapeSlotCount = std::min(std::max(static_cast<int32_t>(side), 2), std::min(maxScrapes, kScrapeEffects));
}

// 0x822A0E38
void CollisionInfo_AttachToBody(CollisionInfo* info, void* body, GameWorld* world, int32_t maxImpacts,
                                int32_t maxScrapes, int32_t soundSlots, int32_t noListener, int32_t listenerFlags)
{
    if (body && !noListener && !info->listener)
    {
        PutProperty(body, kPropertySoundSurface, info->surface);
        PutProperty(body, kPropertySoundSurfaceFlags, info->surfaceFlags);
        info->listener = new CollisionInfoListener(listenerFlags, nullptr);
        AddListener(body, info->listener);
    }
    if (info->flags & 1)
    {
        info->sounds.silentTime = kAttachedHold;
        if (body)
            CollisionSounds_StartConstantSound(&info->sounds, world, soundSlots, HavokEntity_Position(body));
    }
    if (info->flags & 2)
    {
        CollisionEffects_SetSlotCountsByBodySize(&info->effects, world, body, maxImpacts, maxScrapes);
        info->effects.settleTime = kAttachedHold;
    }
}
