#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "libraries/havok.h"

struct Rope;

// A RopeChain's chain instance (vtable 0x82115BC4, 60 bytes on the Xbox), which bodies can also join and leave
// at the front.
class RopeChainInstance final : public HavokConstraintChainInstance
{
public:
    explicit RopeChainInstance(HavokReferencedObject* data); // inlined in RopeChain_Ctor
    // Its deleting destructor is 0x823417B8, RopeChainInstance_DeletingDtor.
    static void operator delete(void* p, std::size_t size);
};
void ConstraintChainInstance_InsertEntityAtFront(RopeChainInstance* chain, void* entity); // 0x823420C0
void ConstraintChainInstance_RemoveFrontEntity(RopeChainInstance* chain);                 // 0x823421A0

// What a chain's links are solved as.
enum class RopeChainType : uint32_t
{
    BallSocket = 0,
    StiffSpring = 1,
    Powered = 2,
};

// A chain of bodies (vtable 0x82115BB8, 28 bytes on the Xbox): the chain data and the instance over it.
class RopeChain final : public HavokObject
{
public:
    RopeChain(RopeChainType type, float tau, float damping, float maxError); // 0x82341828
    ~RopeChain() override; // 0x82341958, RopeChain_DeletingDtor
    static void operator delete(void* p, std::size_t size);

    RopeChainType type;               // 0x08
    int32_t bodyCount;                // 0x0C, how many bodies
    HavokReferencedObject* chainData; // 0x10, the chain data
    RopeChainInstance* instance;      // 0x14, the instance a world gets
    float springLength;               // 0x18, a stiff spring link's length; nothing seen sets it
};
void RopeChain_CreateChainData(RopeChain* chain); // 0x82342008
// Joins the body at the end (atEnd 1) or at the front, with the pivots of the link it makes with its neighbour.
void RopeChain_AddBody(RopeChain* chain, void* body, const Vec4* pivotA, const Vec4* pivotB,
                           int32_t atEnd);                        // 0x82341A48
void RopeChain_RemoveBody(RopeChain* chain, int32_t atEnd); // 0x82341D48

// What Rope_Build makes a rope's bodies from; 0xB0 bytes on the Xbox.
struct PhysicsRopeParams
{
    Vec4 startPosition;        // 0x00, where it starts
    Vec4 endPosition;          // 0x10, and ends
    Vec4 rotation;             // 0x20, its rotation
    float ropeLength;          // 0x30, its length, when usesSegmentCount is 0
    float segmentRadius;       // 0x34, a segment's radius
    float segmentLength;       // 0x38, a segment's length, 0 for twice the radius
    float segmentMass;         // 0x3C, a segment's mass
    float firstRadius;         // 0x40, the first segment's radius
    float firstLength;         // 0x44, its length, 0 for twice the radius
    float firstMass;           // 0x48, its mass
    float firstPivotLength;    // 0x4C, what its link pivots are half of
    float lastRadius;          // 0x50, the last segment's, in the same order
    float lastLength;          // 0x54
    float lastMass;            // 0x58
    float lastPivotLength;     // 0x5C
    float angularDamping;      // 0x60, every body's angular damping
    float linearDamping;       // 0x64, and linear damping
    float inertiaScale;        // 0x68, what every body's inertia is scaled by
    float chainTau;            // 0x6C, the chain's
    float chainDamping;        // 0x70, the chain's
    float chainMaxError;       // 0x74, the chain's
    int32_t limitsTurn;        // 0x78, set to limit how far neighbours turn
    int32_t alternatesPlanes;  // 0x7C, set to alternate the limits' plane axes
    float coneLimit;           // 0x80, the limits, each both ways
    float planeLimit;          // 0x84
    float twistLimit;          // 0x88
    float unk8C;               // 0x8C
    int32_t activeCount;       // 0x90, how many segments from the end are in the world, when limitsActiveCount is set
    int32_t lastActive;        // 0x94, the last segment in the world, when limitsLastActive is set
    int32_t limitsActiveCount; // 0x98
    int32_t limitsLastActive;  // 0x9C
    RopeChainType chainType; // 0xA0
    int32_t usesSegmentCount; // 0xA4, set to make segmentCount segments
    int32_t segmentCount;     // 0xA8
    int32_t collisionGroup;   // 0xAC, the bodies' collision group
};

// A rope's bodies and what joins them; 272 bytes on the Xbox.
struct PhysicsRope
{
    Rope* rope;                                             // 0x00, whose it is
    void (*addBody)(Rope* rope, void* body, int32_t index); // 0x04, puts a body into the world
    void (*removeBody)(Rope* rope, void* body);             // 0x08, takes one out
    int32_t segmentCount;                                   // 0x0C, how many segments
    float ropeLength;                                       // 0x10, its length
    float inertiaScale;                                     // 0x14, what every body's inertia is scaled by
    int32_t firstActive;                                    // 0x18, the first segment in the world
    int32_t endActive;                                      // 0x1C, one past the last
    // 0x20, the pivots of the links: a middle segment's ahead and behind, the first one's and the last one's.
    Vec4 pivotAhead;                // 0x20
    Vec4 pivotBehind;               // 0x30
    Vec4 firstPivotAhead;           // 0x40
    Vec4 firstPivotBehind;          // 0x50
    Vec4 lastPivotAhead;            // 0x60
    Vec4 lastPivotBehind;           // 0x70
    float segmentRadius;            // 0x80, a segment's radius
    float segmentLength;            // 0x84, and length
    float firstRadius;              // 0x88, the first segment's
    float firstLength;              // 0x8C
    float firstPivotLength;         // 0x90, what its link pivots are half of
    float lastRadius;               // 0x94, the last segment's, in the same order
    float lastLength;               // 0x98
    float lastPivotLength;          // 0x9C
    HavokReferencedObject** bodies; // 0xA0, the bodies
    HavokReferencedObject** limits; // 0xA4, the limits between neighbours, null without
    RopeChain* chain;               // 0xA8, the chain through them
    void* bodyBefore;               // 0xAC, the body the chain goes on to before the first one
    void* bodyAfter;                // 0xB0, and after the last one
    Vec4 afterBodyPivot;            // 0xC0, the pivots of the link with bodyAfter: in it, then in the last segment
    Vec4 afterRopePivot;            // 0xD0
    Vec4 beforeBodyPivot;           // 0xE0, the same with bodyBefore
    Vec4 beforeRopePivot;           // 0xF0
    int32_t collisionGroup;         // 0x100, the bodies' collision group
    int32_t unk104;                 // 0x104
};

PhysicsRope* Rope_Build(PhysicsRope* rope, Rope* owner, const PhysicsRopeParams* params); // 0x8234F5C0
void Rope_AddToWorld(PhysicsRope* rope, void* world);                                     // 0x8234FEE8
// Without removeBodies the bodies are only forgotten.
void Rope_RemoveFromWorld(PhysicsRope* rope, void* world, int32_t removeBodies); // 0x8234FFC0
void vehicleBlockStickyBall_shared_helper(PhysicsRope* rope, void* world);       // 0x823500E8, one more in front
void Rope_RemoveSegmentsFromStart(PhysicsRope* rope, void* world, int32_t count); // 0x82350368
HavokReferencedObject* Rope_CreateSegmentShape(float length, float radius, float mass,
                                               HavokMassProperties* out);      // 0x82350508
void Rope_CreateConstraintChain(PhysicsRope* rope, const PhysicsRopeParams* params); // 0x82350668
// The shape key of the body's mesh whose table entry is object, -1 without one.
uint32_t Rope_GetClass_callback_callback_helper_823A95E8(void* body, uint32_t object); // 0x823A95E8
