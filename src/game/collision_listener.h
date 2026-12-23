#pragma once

#include <cstdint>

#include "core/math.h"
#include "game/collision_info.h"

struct Entity;

// Has the listener reject contact points with the body, or with the entity owning it.
void CollisionInfoListener_AddUnique(CollisionInfoListener* listener, void* body); // 0x822A6480
// Forgets the records of the entity's bodies.
void avatar_HandleMessage_helper_822A1ED8(CollisionInfoListener* listener, const Entity* entity); // 0x822A1ED8
// Forgets the records at the references' shape keys, on the listener's own body or on another. The three words of a
// reference are a BrokenOffPart's.
void avatar_HandleMessage_helper_822A21D0(CollisionInfoListener* listener, const void* body,
                                          const BrokenOffPart* begin,
                                          const BrokenOffPart* end); // 0x822A21D0
// Forgets the entity's contacts with other, and its listeners' records of it.
void avatar_HandleMessage_helper_822A0600(Entity* entity, const Entity* other); // 0x822A0600

// Turns the listener's records, the info's own without one, into contacts of the info, then clears them. flags are
// the entity's collisionFlags.
void avatar_shared_82216D88(CollisionInfo* info, void* body, CollisionInfoListener* listener, uint32_t flags); // 0x82216D88
void avatar_shared_helper(CollisionInfo* info, InlineArray* contacts, void* body, const ListenerRecord96* record,
                          uint32_t flags); // 0x822A11D0
void avatar_shared_helper_822A16E0(CollisionInfo* info, InlineArray* contacts, void* body,
                                   const ListenerRecord80* record, uint32_t flags); // 0x822A16E0
// The contact's impulse from how fast the bodies met, the other body's mass against its own, which of the two moved
// and the restitution. 0 below 0.1.
float avatar_shared_helper_822A1B38(const CollisionContact* contact, float restitution); // 0x822A1B38
// The surface and flags of the other body at the key: its mesh material's, or its physics sound's surface.
void avatar_shared_822A1DC0(CollisionInfo* info, Entity* entity, void* body, uint32_t part, uint32_t key,
                            uint8_t* surface, int32_t* flags, const Vec4& point); // 0x822A1DC0
// The corners of the body's mesh triangle at the key, in the world; false when it isn't one.
bool avatar_shared_822A2518(void* body, uint32_t key, Vec4* corners); // 0x822A2518
Matrix44 avatar_util_82217130(void* body);                            // 0x82217130, its transform now
