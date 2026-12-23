#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/memory.h"
#include "game/collision_info.h"
#include "game/entity.h"

struct Entity;

// Hears what one of a folding wing's bodies touches as it unfolds. 0x8214B728's vtable, 144 bytes on the Xbox.
class WingContactListener final : public HavokCollisionListener
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    void vf0(HavokContactPointAddedEvent* event) override; // 0x8254ADA0, turns down what's past the wing's own space
    void vf1(void* event) override;                        // 0x8254AF00
    void vf2(void*) override {}                            // DoNothing on the Xbox
    void vf3(void* event) override;                        // 0x8222A140

    void* Touched() const { return isTouching ? touchedBody : nullptr; }
    void Forget();

    Entity* vehicle = nullptr;   // 0x04, the vehicle, which it doesn't hear
    void* touchedBody = nullptr; // 0x08, the body it touches
    int32_t isTouching = 0;      // 0x0C, set while touchedBody is
    Vec4 touchPoint{};           // 0x10, where
    void* pendingBody = nullptr; // 0x20, a body whose point isn't confirmed yet
    Vec4 pendingPoint{};         // 0x30, and where that is
    Matrix44 toRoot{             // 0x40, to the root's space
        {{1.0f, 0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f}, {}}};
    float foldMargin = 0.0f;      // 0x80, how far a point may be past the space the wing folds in
    float foldLength = 1.0f;      // 0x84, how long that is
    float minContactSpeed = 0.2f; // 0x88, how fast they have to meet
};

// What a wing's params say of its hinges, 40 bytes.
struct WingHingeParams
{
    float bodyRadius;     // 0x00, the radius of its bodies
    float bodyLength;     // 0x04, and their length
    float foldedAngle;    // 0x08, the angle its root is folded at
    float unfoldedAngle;  // 0x0C, and unfolded
    float bodyMass;       // 0x10, a body's mass
    float motorForce;     // 0x14, its motors' force
    float maxBlockedTime; // 0x18, how long it may be held back
    float hingeTimes[3];  // 0x1C, how long each hinge has
};
static_assert(sizeof(WingHingeParams) == 0x28);

// Three hinged bodies a wing pushes what's around it aside with as it unfolds, 256 bytes on the Xbox.
struct WingHinges
{
    WingHingeParams params;            // 0x00
    void* vehicleBody;                 // 0x2C, the vehicle's body
    Vec4 rootPosition;                 // 0x30, where the root is on it
    Vec4 rootRotation;                 // 0x40, and how it's turned
    int32_t isInWorld;                 // 0x50, set while they are in the world
    float hingeTimeLeft;               // 0x54, what's left of the hinge's time
    int32_t hinge;                     // 0x58, the hinge that turns, 3 for none yet
    int32_t isDone;                    // 0x5C, set once the last is done
    float blockedTime;                 // 0x60, how long it has been held back
    void* bodies[3];                   // 0x64, the bodies
    HavokReferencedObject* hinges[3];  // 0x70, the hinges before each
    WingContactListener* listeners[3]; // 0x7C, and what hears them
    Vec4 startPositions[3];            // 0x90, where they start
    Vec4 startRotations[3];            // 0xC0, and how they're turned
    float unkF0;                       // 0xF0
};

void UsesStr_vapourTrailLocator_helper(WingHinges* hinges); // 0x8254A088, makes the bodies from params
void WingHinges_Destroy(WingHinges* hinges);                // port-only: inlined in vehicleBlockWing_Destroy
// Puts them in the world, folded where the point is on the vehicle's body.
void vehicleBlockWing_InitClass_callback_helper_8254A2E8(WingHinges* hinges, Entity* vehicle, void* body,
                                                         const Vec4* position, const Vec4* rotation); // 0x8254A2E8
void vehicleBlockWing_DestroyHinges(WingHinges* hinges); // 0x8254A8D8, takes them out again
// Steps them; 0 when they aren't in the world or something has held them back too long.
int32_t vehicleBlockWing_InitClass_callback_helper(WingHinges* hinges, float dt); // 0x8254A9B8
void vehicleBlockWing_InitClass_callback_helper_8254AC90(WingHinges* hinges);     // 0x8254AC90, folds them
void WingHinges_Unfold(WingHinges* hinges); // port-only: inlined in 0x8262C248, starts with the root
