#pragma once

#include <cstddef>
#include <cstdint>

#include "core/math.h"
#include "core/memory.h"

class VehicleFlightListener;
class VehicleFlight1064;

// A flight surface (vtable 0x82160ACC); the flight steps its surfaces through these each step.
class VehicleSurface82160ACC
{
public:
    static void* operator new(size_t size) noexcept { return Mem_Alloc(static_cast<uint32_t>(size)); }
    explicit VehicleSurface82160ACC(int32_t id);
    virtual void vf0(const Vec4* position, const Vec4* centred); // 0x825DF768
    virtual void vf1(float a, float b, float c, float d, float e); // 0x825DF788
    virtual int32_t vf2() = 0;
    virtual int32_t vf3(const VehicleFlight1064* flight) = 0;
    virtual int32_t vf4(const VehicleFlight1064* flight, void* body, const Matrix44* transform, Vec4* out,
                        Vec4* out2, float* most) = 0;
    // direction is the flight's gravityDirection; best is set to how well the surface faces it.
    virtual void vf5(const VehicleFlight1064* flight, void* body, const Matrix44* transform, const Vec4* direction,
                     Vec4* out, Vec4* out2, float* best) = 0;
    virtual int32_t vf6() = 0;
    virtual void vf7(void* body, const VehicleFlightListener* controller, const Matrix44* transform, float* a, float* b,
                     float* c, float* d, float* e) = 0;
    virtual void vf8(float scale, float deltaTime) = 0;
    // a to c are the flight's wingPush, rotorPush and rotorDirection, d its unk4C0.
    virtual void vf9(Vec4* a, Vec4* b, Vec4* c, float* d) = 0;
    virtual void vf10(const VehicleFlightListener*, float, float, float, float) {} // DoNothing on the Xbox
    virtual float vf11() { return 0.0f; }                                   // 0x8267AB60
    virtual int32_t vf12() { return 0; }                                    // ReturnZero on the Xbox
    virtual void vf13() {}                                                  // DoNothing on the Xbox

    uint8_t unk04[0xC];
    int32_t blockId;              // 0x10, its block's id
    int32_t takesProbePushes = 0; // 0x14
    int32_t isEnabled = 1;        // 0x18, the controller runs its vf7 and vf8 only while set
    int32_t isUsed = 0;           // 0x1C, set by vf4
    int32_t givesNoPush = 0;      // 0x20, while set a block surface's vf8 gives 0
    float stepPush = 0.0f;        // 0x24, what vf8 works out
    float rollStrength = 0.0f;    // 0x28, vf1's a
    float pitchStrength = 0.0f;   // 0x2C, b
    float yawStrength = 0.0f;     // 0x30, c
    float unk34 = 0.0f;           // 0x34, d
    float unk38 = 0.0f;           // 0x38, e
    uint8_t unk3C[4];
    Vec4 position{};        // 0x40, vf0's position
    Vec4 centredPosition{}; // 0x50, and that from the block grid's centre
    Vec4 pushAxis;          // 0x60
    Vec4 pushDirection;     // 0x70, the controller's summed push direction
    float push = 0.0f;      // 0x80, and its length
    float liftShare = 0.0f; // 0x84
    uint8_t unk88[8];
    Vec4 facing;          // 0x90
};

// A wing's surface (vtable 0x82003DA0, 176 bytes on the Xbox).
class VehicleSurface82003DA0 final : public VehicleSurface82160ACC
{
public:
    explicit VehicleSurface82003DA0(int32_t id);
    int32_t vf2() override { return 1; } // 0x826B9BD0
    int32_t vf3(const VehicleFlight1064* flight) override; // 0x825E4580
    int32_t vf4(const VehicleFlight1064* flight, void* body, const Matrix44* transform, Vec4* out, Vec4* out2,
                float* most) override; // 0x825E45C0
    void vf5(const VehicleFlight1064* flight, void* body, const Matrix44* transform, const Vec4* direction,
             Vec4* out, Vec4* out2, float* best) override; // 0x825E4670
    int32_t vf6() override { return unkA8; } // 0x825E4738
    void vf7(void* body, const VehicleFlightListener* controller, const Matrix44* transform, float* a, float* b, float* c,
             float* d, float* e) override; // 0x825E4740
    void vf8(float scale, float deltaTime) override; // 0x825E47F0
    void vf9(Vec4* a, Vec4* b, Vec4* c, float* d) override; // 0x825E4818
    float vf11() override { return strength; } // 0x825E4888

    float strength = 0.0f;      // 0xA0, the wing's unk2C; facing is the wing's direction
    int32_t pushesBackward = 0; // 0xA4, while set vf5 and vf9 turn pushDirection around
    int32_t unkA8 = 0;          // 0xA8, set when the wing's unk00 is
    uint8_t unkAC[4];
};

// A block's flight surface (vtable 0x82003CF8, 272 bytes on the Xbox).
class VehicleSurface82003CF8 final : public VehicleSurface82160ACC
{
public:
    explicit VehicleSurface82003CF8(int32_t id);
    int32_t vf2() override { return 0; } // ReturnZero on the Xbox
    int32_t vf3(const VehicleFlight1064* flight) override; // 0x825E5D18
    int32_t vf4(const VehicleFlight1064* flight, void* body, const Matrix44* transform, Vec4* out, Vec4* out2,
                float* most) override; // 0x825E5D68
    void vf5(const VehicleFlight1064* flight, void* body, const Matrix44* transform, const Vec4* direction,
             Vec4* out, Vec4* out2, float* best) override; // 0x825E5F48
    int32_t vf6() override { return hasFlaps; } // 0x82C57788
    void vf7(void* body, const VehicleFlightListener* controller, const Matrix44* transform, float* a, float* b, float* c,
             float* d, float* e) override; // 0x825E60A0
    void vf8(float scale, float deltaTime) override; // 0x825E65A0
    void vf9(Vec4* a, Vec4* b, Vec4* c, float* d) override; // 0x825E65D0
    void vf10(const VehicleFlightListener* controller, float a, float b, float c, float d) override; // 0x825E63C0
    int32_t vf12() override { return 1; } // 0x826B9BD0
    void vf13() override; // 0x825E6610

    Vec4 spanDirection;            // 0xA0
    Vec4 liftDirection;            // 0xB0, spanDirection cross facing
    int32_t hasFlaps = 1;          // 0xC0
    int32_t unkC4 = 1;             // 0xC4, vf4 takes it in only while set
    float firstFlapTarget = 0.0f;  // 0xC8
    float secondFlapTarget = 0.0f; // 0xCC
    Vec4 summedStrength{};         // 0xD0, vf7's spread of its first three values
    Vec4 axisStrength{};           // 0xE0, the same
    float alignment = 0.0f;        // 0xF0, |cos| between its velocity and facing in the world
    float speedAlong = 0.0f;       // 0xF4, |its velocity along facing in the world|, at least 0.001
    float topSpeed = 1.0f;         // 0xF8
    float unkFC = 0.0f;            // 0xFC
    float unk100 = 1.0f;     // 0x100
    float speedScale = 1.0f; // 0x104, vf7's scale
    uint8_t unk108[8];
};

// A new wing surface for the block id, added to the flight's surfaces.
VehicleSurface82003DA0* Vehicle_util_825DF368(VehicleFlight1064* flight, int32_t id); // 0x825DF368
