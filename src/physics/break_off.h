#pragma once

#include <unordered_map>

#include "game/collision_info.h"
#include "physics/world.h"

namespace physics
{
class BreakOffUtil;

// What an hkpBreakOffPartsUtil keeps of a body: the impulse each of its parts breaks off at.
class BreakOffListener final : public HavokObject, public HavokCollisionListener
{
public:
    BreakOffListener(BreakOffUtil* util_, RigidBody* body_) : util(util_), body(body_) { referenceCount = 1; }
    static void* operator new(std::size_t size) { return Allocate(size); }
    static void operator delete(void* p) { Free(p); }

    void contactPointAddedCallback(HavokContactPointAddedEvent* event) override; // 0x829D9440
    void contactPointConfirmedCallback(void*) override {}
    void contactPointRemovedCallback(void*) override {}
    void contactProcessCallback(void*) override {}

    BreakOffUtil* util;
    RigidBody* body;
    std::unordered_map<uint32_t, uint8_t> impulses; // by shape key, as hkUFloat8s
};

// hkpBreakOffPartsUtil: tells the game's listener of parts hit too hard, and puts what it breaks off in the world.
class BreakOffUtil final : public HavokObject
{
public:
    BreakOffUtil(World* world_, HavokBreakOffPartsListener* listener_);
    ~BreakOffUtil() override;
    BreakOffUtil(const BreakOffUtil&) = delete;
    BreakOffUtil& operator=(const BreakOffUtil&) = delete;
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}

    BreakOffListener* ListenerOf(RigidBody* body); // a new one when it has none
    void EntityRemoved(RigidBody* body);
    void WorldGone();
    void LimitsBreached(const std::vector<Breach>& breaches);

    World* world;
    HavokBreakOffPartsListener* listener;
    HavokArray listeners; // each with the only reference
};
} // namespace physics
