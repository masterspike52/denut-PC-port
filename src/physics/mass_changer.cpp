#include <new>
#include <utility>

#include "game/collision_info.h"
#include "physics/world.h"

namespace
{
using namespace physics;

// hkpMassChangerUtil, 32 bytes on the Xbox: has body A's contacts with body B solved with their inverse masses scaled.
class MassChanger final : public HavokObject, public HavokCollisionListener
{
public:
    MassChanger(RigidBody* bodyA_, RigidBody* bodyB_, float scaleA_, float scaleB_)
        : bodyA(bodyA_), bodyB(bodyB_), scaleA(scaleA_), scaleB(scaleB_)
    {
        referenceCount = 2; // the maker's and body A's
        hkReferencedObject_addReference(bodyA);
        hkpEntity_AddCollisionListener(bodyA, static_cast<HavokCollisionListener*>(this));
    }
    static void* operator new(std::size_t, void* memory) { return memory; }
    static void operator delete(void* p) { Free(p); }
    static void operator delete(void*, void*) {}

    // 0x829DC490
    void contactPointAddedCallback(HavokContactPointAddedEvent* event) override
    {
        const physics::WorldObject* const ownerA = RootOf(event->bodyA)->owner;
        const physics::WorldObject* const ownerB = RootOf(event->bodyB)->owner;
        if ((ownerA == bodyA && ownerB == bodyB) || ownerA == bodyB)
            ConstraintModifier_SetMassChange(event->constraint, bodyA, bodyB, event->collisionOutput, scaleA, scaleB);
    }
    void contactPointConfirmedCallback(void*) override {}
    void contactPointRemovedCallback(void*) override {}
    void contactProcessCallback(void*) override {}

    // 0x829DC348. On the Xbox the body's deletion calls it too; here the changer holds the body, so it never does.
    void LetGo(void* body)
    {
        hkpEntity_RemoveCollisionListener(body, static_cast<HavokCollisionListener*>(this));
        if (RigidBody* const held = std::exchange(bodyA, nullptr))
            hkReferencedObject_removeReference(held);
        hkReferencedObject_removeReference(static_cast<HavokReferencedObject*>(this));
    }

    RigidBody* bodyA; // 0x10, null once let go; with a reference
    RigidBody* bodyB; // 0x14
    float scaleA;     // 0x18
    float scaleB;     // 0x1C
};

static_assert(sizeof(MassChanger) <= 32 * 2 + 64);
} // namespace

// 0x829DC3D8
HavokReferencedObject* hkpMassChangerUtil_ctor(void* changer, void* bodyA, void* bodyB, float massA, float massB)
{
    return new (changer) MassChanger(AsBody(bodyA), AsBody(bodyB), massA, massB);
}

void* HavokMassChanger_BodyA(HavokReferencedObject* changer)
{
    return static_cast<MassChanger*>(changer)->bodyA;
}

void HavokMassChanger_LetGo(HavokReferencedObject* changer, void* body)
{
    static_cast<MassChanger*>(changer)->LetGo(body);
}

// 0x82969B68. The factors scale the inverse masses, so that 0 makes a body immovable to the other.
void ConstraintModifier_SetMassChange(void* constraint, void* bodyA, void* bodyB, void*, float massA, float massB)
{
    Contact* const contact = AsContact(constraint);
    if (!contact)
        return;
    const bool swapped = contact->bodyA == AsBody(bodyB) && contact->bodyA != AsBody(bodyA);
    contact->inverseMassScaleA = swapped ? massB : massA;
    contact->inverseMassScaleB = swapped ? massA : massB;
}
