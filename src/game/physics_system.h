#pragma once

#include <cstddef>

#include "core/math.h"
#include "libraries/havok.h"

// The game's own hkpPhysicsSystem (vtable 0x82115F7C, 68 bytes on the Xbox): it holds a reference to all it lists.
class GamePhysicsSystem final : public HavokPhysicsSystemBase
{
public:
    ~GamePhysicsSystem() override;                          // 0x82351590
    static void operator delete(void* p, std::size_t size); // the deleting destructor is 0x82351720
};

// A copy of the system: its bodies, phantoms, constraints between the copies, and the actions that copy themselves.
HavokReferencedObject* PhysicsSystem_Clone(HavokReferencedObject* system); // 0x82351910
// Moves all of the system by the transform, with the world's side of constraints that hold a body to it.
void PhysicsSystem_ApplyTransform(HavokReferencedObject* system, const Matrix44* transform); // 0x82352D30
void Phantom_ApplyTransform(void* phantom, const Matrix44* transform);                       // 0x82352B88
// Moves the second body's side of the constraint data; nothing when there's a second body.
void UsesStr_activation_table_helper_823525E0(void* system, void* data, void* bodyB,
                                              const Matrix44* transform); // 0x823525E0
