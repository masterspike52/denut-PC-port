#pragma once

#include <cstddef>
#include <cstdint>

#include "core/asset_id.h"
#include "core/math.h"
#include "game/avatar.h"
#include "game/entity.h"
#include "game/objects.h"

struct LevelScript;

// The collectable class's 540-byte params.
struct CollectableParams : AvatarParams
{
    int32_t kind;              // 0x1C0, its kind
    uint32_t index;            // 0x1C4, its index in the world
    uint32_t noteCount;        // 0x1C8, the notes it's worth
    uint32_t places;           // 0x1CC, an Array of CollectableQueue_Items as a 32-bit address, or 0 for just the one
    AssetId firstDialog;       // 0x1D0, the dialog the first one plays
    char dialogFlagName[0x40]; // 0x1D4, the name of the flag that keeps it from playing again
    AssetId nearEffect;        // 0x214, the effect at each one near the camera
    AssetId collectedEffect;   // 0x218, the effect when one is collected
};
static_assert(sizeof(CollectableParams) == 0x21C);

// The collision listener on a collectable's body (vtable 0x8211E704, 32 bytes on the Xbox): keeps the first body to
// touch it until the collectable has dealt with it.
class CollectableListener final : public HavokCollisionListener
{
public:
    static void* operator new(size_t size) noexcept;
    static void operator delete(void* p); // the deleting destructor is 0x82384520

    void contactPointAddedCallback(HavokContactPointAddedEvent* event) override; // 0x82384568
    void contactPointConfirmedCallback(void* event) override;                        // 0x82384770
    void contactPointRemovedCallback(void*) override {}                            // DoNothing on the Xbox
    void contactProcessCallback(void*) override {}                            // DoNothing on the Xbox

    void* Touched() const { return wasTouched ? touchingBody : nullptr; }
    void Reset(); // inlined at each use

    int32_t isDynamic = 0;           // 0x04, set once a touch has made its body dynamic
    void* touchingBody = nullptr;    // 0x08, the body that touched it
    int32_t isPlayerTouch = 0;       // 0x0C, set when that's a player's, who takes it
    int32_t wasTouched = 0;          // 0x10, set while touchingBody is
    void* lastContactBody = nullptr; // 0x14, the last body to come into contact
    float contactSpeed = 0.0f;       // 0x18, how fast they met
    float minContactSpeed = 0.2f;    // 0x1C, the least of that to count
};

constexpr uint32_t kCollectableKeyframed = 0x10000;
constexpr uint32_t kCollectableMoved = 0x40000;
constexpr uint32_t kCollectableInWater = 0x80000;

// One of a collectable's, 48 bytes on the Xbox.
struct CollectableItem
{
    Vec4 rotation;                 // 0x00, its rotation
    float position[3];             // 0x10, its position
    uint32_t idAndFlags;           // 0x28, the element's id, the kCollectable flags, and from bit 22 its index
    void* body;                    // 0x1C, its hkpRigidBody
    Effect* effect;                // 0x20, the effect it has while near the camera
    CollectableListener* listener; // 0x24, the listener on the body
    float lastImpactTime;          // 0x2C, when it last sounded an impact
};

const ObjectClass* Collectable_GetClass();                               // 0x823E7FE0
void Collectable_GetSize(ObjectSizes* sizes);                            // 0x823E7FC8
int32_t Collectable_Init(Object* object, const ObjCreateParams* params); // 0x823E8080
void Collectable_Destroy(Object* object);                                // 0x823E83B8
void Collectable_HandleMessage(Object* object, void* message);           // 0x821D4488
void Collectable_Step(Entity* entity, GameWorld* world);                // 0x82254D68
void PhysicsObject_HandleImpact(Entity* entity, GameWorld* world);       // 0x8221EAA0
WorldDrawEntry* Collectable_AddToDrawList(Entity* entity, void* const* localPlayers,
                                                                    WorldDrawList* list); // 0x8221E218

// Drops the pool 15 handles of the entity's parts from the recording.
void LevelScript_RemovePartHandles(LevelScript* script, void* entity); // 0x821BD1A0
// Records where the entity's part is, from its draw entry; a part not seen yet gets a pool 15 handle and event 105.
void LevelScript_UpdatePartHandle(LevelScript* script, void* entity, int32_t index,
                               const WorldDrawEntry* entry); // 0x82530410
