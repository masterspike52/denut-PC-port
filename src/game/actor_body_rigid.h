#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "game/entity.h"
#include "libraries/havok.h"

struct ActorBodyParams;

// A body with physicsKind at 1 is its entity's own rigidBody; mover keeps what goes with that.

// The "Angular Dashpot" (vtable 0x8211559C), 96 bytes on the Xbox: turns its body to targetRotation while isActive.
class HavokActionAngularDashpot final : public HavokUnaryAction
{
public:
    explicit HavokActionAngularDashpot(void* body); // inlined into actorBody_CreateStabiliserAngularDashpot
    void ApplyAction(const HavokStepInfo* step) override; // 0x823355D0
    static void operator delete(void* p, std::size_t size);

    uint8_t unk1C[4];
    Vec4 targetRotation; // 0x20, the rotation wanted
    float strength;      // 0x30, 0.1: how hard it turns
    float damping;       // 0x34, 0.01: how hard it slows the turning
    uint8_t unk38[8];
    Vec4 unk40;       // 0x40
    int32_t isActive; // 0x50, set while it acts
    uint8_t unk54[0xC];
};
bool Quat_HasTurnAxis(const Vec4& rotation); // 0x82335528, whether the rotation has an axis

extern float g_avoidanceSettings[11]; // the Spec-O-Spy's settings, from the params of the last body made

void actorBody_CreateMover(ActorBody* body, const ActorBodyParams* params);          // 0x82279A68, makes mover
void actorBody_InitSphere(ActorBody* body, const ActorBodyParams* params); // 0x8227A020
void actorBody_CreateRigidBody(ActorBody* body); // 0x8227A0D8, makes its body: the model's shape and a sphere
void actorBody_ReleaseRigidBody(ActorBody* body);       // 0x8227A640, lets go of the body and its shapes
// The asset's shape; for one of type 2 a new sphere of its reach along x, scaled by the largest of scale.
HavokReferencedObject* HavokAsset_GetScaledShape(const HavokAsset* asset, const Vec4& scale); // 0x822D6608

void actorBody_HandleMoverMessage(ActorBody* body, void* message);          // 0x82260968
void actorBody_HandleSpecospyMessage(ActorBody* body, void* message); // 0x8227A750, makes and drops the below
void actorBody_CreateSpecospyAction(ActorBody* body, GameWorld* world); // 0x8227A830, makes specospyAction
void actorBody_PlayImpactCallout(ActorBody* body); // 0x8227A8F0, callout 158 for hard contacts

void actorBody_CreateStabiliserMouseSpring(ActorBody* body, GameWorld* world);     // 0x8227AA38, makes positionSpring
void actorBody_CreateStabiliserAngularDashpot(ActorBody* body, GameWorld* world);  // 0x8227AAE0, makes rotationDashpot
void actorBody_ReleaseStabiliserMouseSpring(ActorBody* body, GameWorld* world);    // 0x8227ABE8
void actorBody_ReleaseStabiliserAngularDashpot(ActorBody* body, GameWorld* world); // 0x8227AC68
