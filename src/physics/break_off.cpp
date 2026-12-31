#include "physics/break_off.h"

#include <algorithm>

using physics::AsBody;

namespace
{
constexpr int32_t kPointerSize = static_cast<int32_t>(sizeof(void*));
constexpr int32_t kUtilMemory = 0x2C * 2 + 64; // what the game's chunk for one holds
constexpr int32_t kBroken = 0;                 // BreakOffSubPart's answer: the keys it gave are off

static_assert(sizeof(physics::BreakOffUtil) <= kUtilMemory);

physics::BreakOffListener** Items(const HavokArray& array)
{
    return static_cast<physics::BreakOffListener**>(array.data);
}
} // namespace

namespace physics
{
// 0x829D9440. The point gets the lowest impulse of those the bodies' parts at it break off at.
void BreakOffListener::contactPointAddedCallback(HavokContactPointAddedEvent* event)
{
    Contact* const contact = AsContact(event->constraint);
    const bool isB = RootOf(event->bodyA)->owner != body;
    const auto it = impulses.find(isB ? event->bodyB->key : event->bodyA->key);
    if (it == impulses.end() || !it->second)
        return;
    uint8_t& limit = event->properties->maxImpulse;
    if (limit && limit <= it->second)
        return;
    limit = it->second;
    contact->limitOnB[event->properties - contact->properties] = isB;
}

// 0x829D9608
BreakOffUtil::BreakOffUtil(World* world_, HavokBreakOffPartsListener* listener_)
    : world(world_), listener(listener_), listeners{nullptr, 0, kHavokArrayDontDeallocate}
{
    referenceCount = 2; // its own, and the world's until it's gone
    world->breakOffUtils.push_back(this);
}

// 0x829D9970
BreakOffUtil::~BreakOffUtil()
{
    constexpr int32_t kArrayMemoryClass = 23;
    if (world)
        std::erase(world->breakOffUtils, this);
    while (listeners.size > 0)
        EntityRemoved(Items(listeners)[listeners.size - 1]->body);
    if (listeners.capacityAndFlags >= 0)
        hkThreadMemory_deallocateChunk(t_havokThreadMemory, listeners.data,
                                       (listeners.capacityAndFlags & kHavokArrayCapacityMask) * kPointerSize,
                                       kArrayMemoryClass);
}

// 0x829D97A8
BreakOffListener* BreakOffUtil::ListenerOf(RigidBody* body)
{
    BreakOffListener** const end = Items(listeners) + listeners.size;
    BreakOffListener** const at =
        std::find_if(Items(listeners), end, [body](const BreakOffListener* own) { return own->body == body; });
    if (at != end)
        return *at;
    auto* const made = new BreakOffListener(this, body);
    made->memSizeAndFlags = sizeof(BreakOffListener);
    body->breakOffListener = made;
    if (listeners.size == (listeners.capacityAndFlags & kHavokArrayCapacityMask))
        hkArrayUtil__reserveMore(&listeners, kPointerSize);
    Items(listeners)[listeners.size++] = made;
    hkpEntity_AddCollisionListener(body, static_cast<HavokCollisionListener*>(made));
    return made;
}

// 0x829D92F8
void BreakOffUtil::EntityRemoved(RigidBody* body)
{
    auto* const own = static_cast<BreakOffListener*>(body->breakOffListener);
    if (!own)
        return;
    hkpEntity_RemoveCollisionListener(body, static_cast<HavokCollisionListener*>(own));
    body->breakOffListener = nullptr;
    BreakOffListener** const end = Items(listeners) + listeners.size;
    BreakOffListener** const at = std::find(Items(listeners), end, own);
    if (at != end)
    {
        *at = end[-1];
        --listeners.size;
    }
    HavokReferencedObject_RemoveReference(own);
}

// 0x829D9270
void BreakOffUtil::WorldGone()
{
    world = nullptr;
    HavokReferencedObject_RemoveReference(this);
}

// 0x829D9FE8. A step's, put to the game a body at a time.
void BreakOffUtil::LimitsBreached(const std::vector<Breach>& breaches)
{
    HavokPhysicsSystem system;
    hkpPhysicsSystem_ctor(&system);
    std::vector<RigidBody*> seen;
    for (const Breach& first : breaches)
    {
        auto* const own = static_cast<BreakOffListener*>(first.body->breakOffListener);
        if (!own || own->util != this || std::find(seen.begin(), seen.end(), first.body) != seen.end())
            continue;
        seen.push_back(first.body);
        std::vector<HavokBreakOffPoint> points;
        for (const Breach& breach : breaches)
        {
            if (breach.body != first.body)
                continue;
            const auto it = own->impulses.find(breach.key);
            if (it != own->impulses.end() && it->second == breach.properties.maxImpulse)
                points.push_back(HavokBreakOffPoint{breach.other, breach.key, &breach.point, &breach.properties});
        }
        if (points.empty())
            continue;
        const HavokBreakOffEvent event{first.body, points.data(), static_cast<int32_t>(points.size())};
        std::vector<uint32_t> keys;
        if (listener->BreakOffSubPart(&event, &keys, &system) != kBroken)
            continue;
        for (const uint32_t key : keys)
            own->impulses.erase(key);
    }
    hkpWorld_AddPhysicsSystem(world, &system);
    hkpPhysicsSystem_dtor(&system);
}
} // namespace physics

void* hkpBreakOffPartsUtil_ctor(void* util, void* world, HavokBreakOffPartsListener* listener)
{
    return new (util) physics::BreakOffUtil(physics::AsWorld(world), listener);
}

// 0x829D98B8
void hkpBreakOffPartsUtil_MarkPieceBreakable(void* util, void* body, uint32_t key, float impulse)
{
    uint8_t limit;
    hkUFloat8_assignFloat(&limit, &impulse);
    static_cast<physics::BreakOffUtil*>(util)->ListenerOf(AsBody(body))->impulses[key] = limit;
}

// 0x829D9B88
void hkpBreakOffPartsUtil_DisableShapeKeys(void* entity, const uint32_t* keys, int32_t count)
{
    auto* const shape = const_cast<HavokShape*>(AsBody(entity)->collidable.shape);
    if (shape && (shape->type == kShapeMoppTree || shape->type == kShapeList))
        shape->DisableKeys(keys, count);
}

HavokArray* HavokBreakOffUtil_Listeners(void* util)
{
    return &static_cast<physics::BreakOffUtil*>(util)->listeners;
}

void* HavokBreakOffListener_CollisionListener(HavokReferencedObject* listener)
{
    return static_cast<HavokCollisionListener*>(static_cast<physics::BreakOffListener*>(listener));
}
