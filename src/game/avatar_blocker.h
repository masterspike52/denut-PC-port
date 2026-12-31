#pragma once

#include <cstddef>
#include <cstdint>

#include "game/avatar.h"
#include "game/collision_info.h"
#include "game/objects.h"

// Something only one type of object passes through. Its fields are its entity's blocker (game/entity.h).

struct EntityAvatarBlockerParams : AvatarParams
{
    char objectTypeName[0x40]; // 0x1C0, the object type's name
};
static_assert(sizeof(EntityAvatarBlockerParams) == 0x200);

// The collision listener on a blocker's body (vtable 0x8212308C, 8 bytes on the Xbox).
class EntityAvatarBlockerListener final : public HavokCollisionListener
{
public:
    explicit EntityAvatarBlockerListener(int32_t type) : objectType(type) {}

    static void* operator new(size_t size) noexcept;
    static void operator delete(void* p); // the deleting destructor is 0x82384520

    void contactPointAddedCallback(HavokContactPointAddedEvent* event) override; // 0x823F8918
    void contactPointConfirmedCallback(void*) override {}                            // DoNothing on the Xbox, like the next two
    void contactPointRemovedCallback(void*) override {}
    void contactProcessCallback(void*) override {}

    int32_t objectType; // 0x04, the object type
};

const ObjectClass* EntityAvatarBlocker_GetClass();                               // 0x82238448
void EntityAvatarBlocker_GetSize(ObjectSizes* sizes);
int32_t EntityAvatarBlocker_Init(Object* object, const ObjCreateParams* params); // 0x823F8A18
void EntityAvatarBlocker_HandleMessage(Object* object, void* message);           // 0x823F8A50
