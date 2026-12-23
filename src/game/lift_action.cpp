#include "game/lift_action.h"

#include <cfloat>

#include "core/thread_context.h"
#include "game/asset_handlers.h"

namespace
{
constexpr int32_t kActionMemoryClass = 41;
constexpr int32_t kConstraintMemoryClass = 44;
constexpr int32_t kMotorSize = 28;
constexpr float kMotorForce = 100000.0f;

constexpr uint32_t kGoingDown = 0;
constexpr uint32_t kGoingUp = 1;
constexpr uint32_t kAtTop = 2;
constexpr uint32_t kAtBottom = 3;
} // namespace

// 0x82337CE8
HavokActionLift::HavokActionLift(void* constraintData, float top, float bottom, float speedUp, float speedDown, float wait,
                             float strength, float damping, int32_t stopsAtEnds, int32_t state)
    : HavokArrayAction(0)
{
    name = "Lift";
    this->constraintData = constraintData;
    phase = static_cast<uint32_t>(state);
    height = 0.0f;
    this->top = top;
    this->bottom = bottom;
    this->speedUp = speedUp;
    this->speedDown = speedDown;
    waitTime = wait;
    motorStrength = strength * 1000.0f;
    motorDamping = damping * 1000.0f;
    isRunning = 1;
    this->stopsAtEnds = stopsAtEnds;

    void* const memory = hkThreadMemory_allocateChunk(t_havokThreadMemory, kMotorSize, kConstraintMemoryClass);
    static_cast<HavokReferencedObject*>(memory)->memSizeAndFlags = kMotorSize;
    HavokReferencedObject* const motor = hkpSpringDamperConstraintMotor_ctor(memory, motorStrength, motorDamping, FLT_MAX);
    vehicleBlockStickyBall_util_8296DA10(this->constraintData, motor);
    HavokPrismatic_SetLimits(this->constraintData, -FLT_MAX, FLT_MAX);
    HavokMotor_SetForceLimits(motor, -kMotorForce, kMotorForce);
    HavokReferencedObject_RemoveReference(motor);
    waitLeft = 0.0f;
}

// 0x82337C78 frees the chunk by its memSizeAndFlags.
void HavokActionLift::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x82337E58. The Xbox wraps this in the Havok monitor's "TtLift" timer.
void HavokActionLift::ApplyAction(const HavokStepInfo* step)
{
    const float time = isRunning ? step->deltaTime : 0.0f;
    for (int32_t i = 0; i < entityCount; ++i)
    {
        void* const constraint = hkpEntity_GetConstraint(entities[i], 0);
        if (!constraint || HavokConstraint_Data(constraint) != constraintData)
            continue;
        switch (phase)
        {
        case kGoingDown:
            if (height > bottom)
            {
                height -= speedDown * time;
            }
            else
            {
                waitLeft = waitTime;
                phase = kAtBottom;
            }
            break;
        case kGoingUp:
            if (height < top)
            {
                height += speedUp * time;
            }
            else
            {
                waitLeft = waitTime;
                phase = kAtTop;
            }
            break;
        case kAtTop:
        case kAtBottom:
            if (stopsAtEnds)
                break;
            if (waitLeft > 0.0f)
                waitLeft -= time;
            else
                phase = phase == kAtTop ? kGoingDown : kGoingUp;
            break;
        default:
            break;
        }
        HavokPrismatic_SetMotorTarget(constraintData, height);
    }
}
