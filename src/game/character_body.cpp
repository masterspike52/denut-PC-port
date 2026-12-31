#include <cmath>
#include <new>

#include "core/math.h"
#include "core/thread_context.h"
#include "game/avatars_showdown_town_util.h"
#include "game/entity.h"
#include "libraries/havok.h"

// The rigid body an actor walks as, and the listener that limits how hard it pushes what it touches.

using namespace showdown_town;

namespace
{
constexpr int32_t kBodyMemoryClass = 45;
constexpr int32_t kCharacterMemoryClass = 52;
constexpr int32_t kBodySize = 512;
constexpr uint32_t kPropertyDebugColour = 4400;
constexpr uint8_t kMotionKeyframed = 6;
constexpr uint8_t kMotionFixed = 7;
constexpr float kHeldPush = 0.1f;
constexpr float kMostFriction = 255.0f;

void FreeCharacterPart(void* p, size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kCharacterMemoryClass);
}
} // namespace

// 0x82344080
HavokCharacterRigidBody::HavokCharacterRigidBody(const HavokCharacterRigidBodyCinfo* info)
{
    referenceCount = 1;
    HavokRigidBodyCinfo body;
    hkpRigidBodyCinfo_ctor(&body);
    body.collisionFilterInfo = info->filterInfo;
    body.shape = info->shape;
    body.contactCallbackDelay = 0;
    body.position = info->position;
    body.rotation = info->rotation;
    body.mass = info->mass;
    body.materialAndLimits[2] = info->friction;
    body.materialAndLimits[3] = 0.0f;
    body.materialAndLimits[4] = info->maxLinearVelocity;
    body.materialAndLimits[6] = 0.1f;
    body.motionType = 9;
    body.quality = 8;
    body.contactShapeKeyCount = 1;
    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kBodySize, kBodyMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kBodySize;
    rigidBody = hkpRigidBody_ctorWithCinfo(memory, &body);
    const Matrix44 neverTurns{};
    hkpRigidBody_setInertiaInvLocal(rigidBody, &neverTurns);
    hkpWorldObject_AddProperty(rigidBody, kPropertyDebugColour,
                               static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(info->debugColour))));
    up = info->up;
    maxSlopeCosine = std::cos(info->maxSlope);
    unk24 = info->unk60;
    unk2C = info->unk58;
    unk28 = info->unk5C;

    void* const listenerMemory =
        hkThreadMemory_allocateChunk(t_havokThreadMemory, sizeof(HavokCharacterRigidBodyListener), kCharacterMemoryClass);
    auto* const listener = new (listenerMemory) HavokCharacterRigidBodyListener;
    listener->memSizeAndFlags = sizeof(HavokCharacterRigidBodyListener);
    listener->referenceCount = 1;
    listener->up = info->up;
    listener->acceleration = Vec4{};
    listener->maxForce = info->maxForce;
    listener->maxSlopeCosine = maxSlopeCosine;
    listener->gripsLeaningContacts = 0;
    listener->heldBody = nullptr;
    listener->lightlyPushedBody = nullptr; // the Xbox leaves it as it is
    listener->gripLeanFrom = 0.0f;
    listener->gripLeanTo = 1.0f;
    contactListener = listener;
    hkpEntity_AddCollisionListener(rigidBody, static_cast<HavokCollisionListener*>(listener));
    HavokEntity_CompactCollisionListeners(rigidBody);
}

// 0x82344288
HavokCharacterRigidBody::~HavokCharacterRigidBody()
{
    hkpEntity_RemoveCollisionListener(rigidBody, static_cast<HavokCollisionListener*>(contactListener));
    HavokReferencedObject_RemoveReference(contactListener);
    HavokEntity_CompactCollisionListeners(rigidBody);
    uint64_t old;
    hkpWorldObject_RemoveProperty(&old, rigidBody, kPropertyDebugColour);
    HavokReferencedObject_RemoveReference(static_cast<HavokReferencedObject*>(rigidBody));
}

void HavokCharacterRigidBody::operator delete(void* p, size_t size)
{
    FreeCharacterPart(p, size);
}

void HavokCharacterRigidBodyListener::operator delete(void* p, size_t size)
{
    FreeCharacterPart(p, size);
}

// 0x82343D28
void HavokCharacterRigidBodyListener::contactPointAddedCallback(HavokContactPointAddedEvent* event)
{
    if (event->isRejected || !gripsLeaningContacts)
        return;
    const float lean = Vec4_Dot3(event->contactPoint->normal, up);
    if (lean >= gripLeanFrom && lean <= gripLeanTo)
        hkUFloat8_assignFloat(&event->properties->friction, &kMostFriction);
}

// 0x82343DB8. What its weight and acceleration press on another body harder than maxForce makes that body as much
// heavier.
void HavokCharacterRigidBodyListener::contactProcessCallback(void* message)
{
    const auto* const event = static_cast<const HavokContactProcessEvent*>(message);
    const bool isA = HavokWorldObject_Collidable(event->callbackBody) == event->collidableA;
    void* const own = HavokCollidable_Entity(isA ? event->collidableA : event->collidableB);
    void* const other = HavokCollidable_Entity(isA ? event->collidableB : event->collidableA);

    Vec4 normal{};
    const HavokProcessedContacts* const contacts = event->contacts;
    for (const HavokProcessContactPoint* point = contacts->points; point < contacts->pointsEnd; ++point)
        normal = Vec4_Add(normal, point->contactPoint.normal);
    normal = Vec4_Scaled(normal, isA ? -1.0f : 1.0f);
    normal = Vec4_Scaled(normal, 1.0f / Vec4_Length3(normal));

    const uint8_t type = HavokEntity_MotionType(other);
    if (type == kMotionFixed || type == kMotionKeyframed)
        return;
    float mass = 1.0f;
    if (heldBody == other || lightlyPushedBody == other)
    {
        mass = kHeldPush;
    }
    else
    {
        const float push = hkpRigidBody_getMass(HavokEntity_Motion(own)) * Vec4_Dot3(normal, acceleration);
        if (push > maxForce)
            mass = push / maxForce;
    }
    ConstraintModifier_SetMassChange(event->contactConstraint, own, other, const_cast<HavokProcessedContacts*>(contacts), mass,
                                     1.0f);
}
