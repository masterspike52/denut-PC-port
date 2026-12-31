#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/memory.h"

class VehicleFlightListener;
class VehicleFlight;

// A flight surface (vtable 0x82160ACC); the flight steps its surfaces through these each step.
class VehicleFlightSurface
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    explicit VehicleFlightSurface(int32_t id);
    virtual void SetPosition(const Vec4* position, const Vec4* centred); // 0x825DF768
    virtual void SetTurnStrengths(float a, float b, float c, float d, float e); // 0x825DF788
    virtual int32_t IsThrustSurface() = 0;
    virtual int32_t FacesWrongWay(const VehicleFlight* flight) = 0;
    virtual int32_t UpdateForwardDirection(const VehicleFlight* flight, void* body, const Matrix44* transform, Vec4* out,
                        Vec4* out2, float* most) = 0;
    // direction is the flight's gravityDirection; best is set to how well the surface faces it.
    virtual void GetLiftDirection(const VehicleFlight* flight, void* body, const Matrix44* transform, const Vec4* direction,
                     Vec4* out, Vec4* out2, float* best) = 0;
    virtual int32_t CanSteer() = 0;
    virtual void AddTurnStrengths(void* body, const VehicleFlightListener* controller, const Matrix44* transform, float* a, float* b,
                     float* c, float* d, float* e) = 0;
    virtual void UpdateStepPush(float scale, float deltaTime) = 0;
    // a to c are the flight's wingPush, rotorPush and rotorDirection, d its rotorPushSum.
    virtual void AddStepPush(Vec4* a, Vec4* b, Vec4* c, float* d) = 0;
    virtual void UpdateFlapTargets(const VehicleFlightListener*, float, float, float, float) {} // DoNothing on the Xbox
    virtual float GetThrust() { return 0.0f; }                                   // 0x8267AB60
    virtual int32_t IsWingSurface() { return 0; }                                    // ReturnZero on the Xbox
    virtual void ClearStepState() {}                                                  // DoNothing on the Xbox

    uint8_t unk04[0xC];
    int32_t blockId;              // 0x10, its block's id
    int32_t takesProbePushes = 0; // 0x14
    int32_t isEnabled = 1;        // 0x18, the controller runs its AddTurnStrengths and UpdateStepPush only while set
    int32_t isUsed = 0;           // 0x1C, set by UpdateForwardDirection
    int32_t givesNoPush = 0;      // 0x20, while set a wing surface's stepPush is 0
    float stepPush = 0.0f;        // 0x24, what UpdateStepPush works out
    float rollStrength = 0.0f;    // 0x28, SetTurnStrengths' a
    float pitchStrength = 0.0f;   // 0x2C, b
    float yawStrength = 0.0f;     // 0x30, c
    float unk34 = 0.0f;           // 0x34, d
    float unk38 = 0.0f;           // 0x38, e
    uint8_t unk3C[4];
    Vec4 position{};        // 0x40, as SetPosition got it
    Vec4 centredPosition{}; // 0x50, and that from the block grid's centre
    Vec4 pushAxis;          // 0x60
    Vec4 pushDirection;     // 0x70, the controller's summed push direction
    float push = 0.0f;      // 0x80, and its length
    float liftShare = 0.0f; // 0x84
    uint8_t unk88[8];
    Vec4 facing;          // 0x90
};

// A jet, lift or sail block's thrust (vtable 0x82003DA0, 176 bytes on the Xbox).
class VehicleThrustSurface final : public VehicleFlightSurface
{
public:
    explicit VehicleThrustSurface(int32_t id);
    int32_t IsThrustSurface() override { return 1; } // 0x826B9BD0
    int32_t FacesWrongWay(const VehicleFlight* flight) override; // 0x825E4580
    int32_t UpdateForwardDirection(const VehicleFlight* flight, void* body, const Matrix44* transform, Vec4* out, Vec4* out2,
                float* most) override; // 0x825E45C0
    void GetLiftDirection(const VehicleFlight* flight, void* body, const Matrix44* transform, const Vec4* direction,
             Vec4* out, Vec4* out2, float* best) override; // 0x825E4670
    int32_t CanSteer() override { return canSteer; } // 0x825E4738
    void AddTurnStrengths(void* body, const VehicleFlightListener* controller, const Matrix44* transform, float* a, float* b, float* c,
             float* d, float* e) override; // 0x825E4740
    void UpdateStepPush(float scale, float deltaTime) override; // 0x825E47F0
    void AddStepPush(Vec4* a, Vec4* b, Vec4* c, float* d) override; // 0x825E4818
    float GetThrust() override { return strength; } // 0x825E4888

    float strength = 0.0f;      // 0xA0, its entry's; facing is the entry's direction
    int32_t pushesBackward = 0; // 0xA4, while set GetLiftDirection and AddStepPush turn pushDirection around
    int32_t canSteer = 0;          // 0xA8, set when its entry's is
    uint8_t unkAC[4];
};

// A wing block's surface (vtable 0x82003CF8, 272 bytes on the Xbox).
class VehicleWingSurface final : public VehicleFlightSurface
{
public:
    explicit VehicleWingSurface(int32_t id);
    int32_t IsThrustSurface() override { return 0; } // ReturnZero on the Xbox
    int32_t FacesWrongWay(const VehicleFlight* flight) override; // 0x825E5D18
    int32_t UpdateForwardDirection(const VehicleFlight* flight, void* body, const Matrix44* transform, Vec4* out, Vec4* out2,
                float* most) override; // 0x825E5D68
    void GetLiftDirection(const VehicleFlight* flight, void* body, const Matrix44* transform, const Vec4* direction,
             Vec4* out, Vec4* out2, float* best) override; // 0x825E5F48
    int32_t CanSteer() override { return hasFlaps; } // 0x82C57788
    void AddTurnStrengths(void* body, const VehicleFlightListener* controller, const Matrix44* transform, float* a, float* b, float* c,
             float* d, float* e) override; // 0x825E60A0
    void UpdateStepPush(float scale, float deltaTime) override; // 0x825E65A0
    void AddStepPush(Vec4* a, Vec4* b, Vec4* c, float* d) override; // 0x825E65D0
    void UpdateFlapTargets(const VehicleFlightListener* controller, float a, float b, float c, float d) override; // 0x825E63C0
    int32_t IsWingSurface() override { return 1; } // 0x826B9BD0
    void ClearStepState() override; // 0x825E6610

    Vec4 spanDirection;            // 0xA0
    Vec4 liftDirection;            // 0xB0, spanDirection cross facing
    int32_t hasFlaps = 1;          // 0xC0
    int32_t canBeUsed = 1;             // 0xC4, UpdateForwardDirection takes it in only while set
    float firstFlapTarget = 0.0f;  // 0xC8
    float secondFlapTarget = 0.0f; // 0xCC
    Vec4 summedStrength{};         // 0xD0, its first three strengths as AddTurnStrengths spread them
    Vec4 axisStrength{};           // 0xE0, the same
    float alignment = 0.0f;        // 0xF0, |cos| between its velocity and facing in the world
    float speedAlong = 0.0f;       // 0xF4, |its velocity along facing in the world|, at least 0.001
    float liftArea = 1.0f;         // 0xF8
    float unkFC = 0.0f;            // 0xFC
    float unk100 = 1.0f;     // 0x100
    float speedScale = 1.0f; // 0x104, AddTurnStrengths' scale
    uint8_t unk108[8];
};

// A new thrust surface for the block id, added to the flight's surfaces.
VehicleThrustSurface* VehicleFlight_AddThrustSurface(VehicleFlight* flight, int32_t id); // 0x825DF368
