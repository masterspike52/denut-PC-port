#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/memory.h"
#include "game/entity.h"
#include "game/water_query.h"

struct VehicleDriverPad;

// The engine's listener (vtable 0x82160B84, 64 bytes on the Xbox): in the air it turns the vehicle as its driver
// steers, and slows its fall.
class VehicleEngineListener final : public RigidBodyProbeListener
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    virtual ~VehicleEngineListener() = default;
    void AdjustForces(void* body, const Matrix44* transform, RigidBodyProbe* probe, float deltaTime) override; // 0x825E6E68
    void OnForcesApplied(void*, RigidBodyProbe*, float) override {} // 0x824E3AD0, does nothing

    float sinceAirSteer = 0.0f; // 0x04, how long since steeredInAir was last set
    float dragScale = 1.0f;     // 0x08, what list 1's impulses are scaled by, CountScale_Get's
    int32_t isEnabled = 0;      // 0x0C, it steps only while set
    int32_t isOffGround = 0;    // 0x10, set while the vehicle is off the ground
    uint8_t unk14[4]{};
    int32_t dampsTurn = 0;     // 0x18, set for it to slow the turn
    int32_t controlsWork = 0;  // 0x1C, Vehicle_CanUseControls's
    int32_t isLocal = 1;       // 0x20, set offline or while the vehicle is local
    int32_t cushionCount = 0;  // 0x24, the vehicle's hoverCushionCount unless it's held
    int32_t balloonCount = 0;  // 0x28, and its balloonCount
    int32_t steeredInAir = 0;  // 0x2C, set once it steered in the air
    float steerX = 0.0f;       // 0x30, the engine's, as the three below
    float steerY = 0.0f;       // 0x34
    float cameraSteerX = 0.0f; // 0x38
    float cameraSteerZ = 0.0f; // 0x3C
};
void VehicleEngineListener_SteerWithBalloons(VehicleEngineListener* listener, void* body, const Matrix44* transform, RigidBodyProbe* probe,
                                float deltaTime); // 0x825E6FA8, steers it in the air
void VehicleEngineListener_TurnWithHoverCushions(VehicleEngineListener* listener, void* body, const Matrix44* transform,
                                         RigidBodyProbe* probe, float deltaTime); // 0x825E7308, turns it about its up

// A vehicle's engine (vtable 0x820036DC, 112 bytes on the Xbox), its controllers[0].
class VehicleEngine final : public VehicleController
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    static void operator delete(void* block) { Mem_Free(block); }

    explicit VehicleEngine(Entity* vehicle) { this->vehicle = vehicle; } // inlined in 0x825DC068
    ~VehicleEngine() override = default;                                 // 0x825E6628
    void Start() override;                                                     // 0x825E6670
    void SetEnabled(bool on) override;                                              // 0x825E6720
    void Stop() override;                                                     // 0x825E6738
    void Step(float deltaTime) override;                                      // 0x8224D630
    void UpdateControls(float deltaTime) override;                                      // 0x821DCA28
    void StepAfterPhysicsWhileActive(float deltaTime) override;                                      // 0x821DCAE0
    void StepAfterPhysics(float deltaTime) override;                                      // 0x821D65A8
    float GetBlockForce(int32_t id, const Vec4* a, const Vec4* b, const Vec4* c, const Vec4* d, int32_t e, int32_t f, int32_t g,
              float h, Vec4* out, Vec4* out2, Vec4* out3, Vec4* out4) override; // 0x825E6790

    float throttle = 0.0f;    // 0x0C, the throttle, from its driver's triggers
    int32_t cushionCount = 0; // 0x10, the vehicle's hoverCushionCount
    uint8_t unk14[0xC]{};
    Matrix44 inertia{};        // 0x20, its body's inertia, a 3x3 on the Xbox
    float steerX = 0.0f;       // 0x50, the steering, turned round, and the stick's other value
    float steerY = 0.0f;       // 0x54
    float cameraSteerX = 0.0f; // 0x58, the same as its driver's camera sees it
    float cameraSteerZ = 0.0f; // 0x5C
    VehicleEngineListener* listener = nullptr; // 0x60, its listener, which Start makes
};
// Takes the steering of its driver, null for none.
void VehicleEngine_UpdateSteering(VehicleEngine* engine, const VehicleDriverPad* driver); // 0x821DB9D0
