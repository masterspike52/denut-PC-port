#include "game/floaty_action.h"

#include <cmath>

#include "core/math.h"
#include "core/thread_context.h"
#include "game/asset_handlers.h"
#include "game/avatars_banjoland_util.h"
#include "game/avatars_showdown_town_util.h"

namespace
{
constexpr int32_t kActionMemoryClass = 41;
} // namespace

// 0x82336B90. The offset and the force are overwritten before the action is ever used.
HavokActionFloaty::HavokActionFloaty(float offset, float force, float period) : HavokArrayAction(0)
{
    offsetZ = offset;
    strength = force;
    this->period = period;
    time = 0.0f;
    upPhase = banjoland::Random() * period;
    acrossPhase = banjoland::Random() * period;
    alongPhase = banjoland::Random() * period;
    offsetZ = 0.0f;
    name = "Floaty";
    strength = 0.0f;
    this->period = 1.0f;
}

// 0x82336B20 frees the chunk by its memSizeAndFlags.
void HavokActionFloaty::operator delete(void* p, std::size_t size)
{
    hkThreadMemory_deallocateChunk(t_havokThreadMemory, p, static_cast<int32_t>(size), kActionMemoryClass);
}

// 0x82336CA8. The Xbox wraps this in the Havok monitor's "TtFloaty" timer; its time runs once for each body.
void HavokActionFloaty::ApplyAction(const HavokStepInfo* step)
{
    using showdown_town::Vec4_AddScaled;
    using showdown_town::Vec4_Scaled;
    for (int32_t i = 0; i < entityCount; ++i)
    {
        void* const body = entities[i];
        const Vec4 rotation = HavokRigidBody_Rotation(body);
        const Vec4 along = Quat_Rotate(rotation, Vec4{0.0f, 0.0f, 1.0f, 0.0f});
        const Vec4 across = Quat_Rotate(rotation, Vec4{1.0f, 0.0f, 0.0f, 0.0f});
        time += step->deltaTime;
        const Vec4 point = Vec4_AddScaled(HavokEntity_Position(body), along, offsetZ);

        const float phase = time / period;
        const Vec4 forces[3] = {
            Vec4_Scaled(showdown_town::kUnitY, std::cos(upPhase + phase) * strength),
            Vec4_Scaled(along, std::sin(alongPhase + phase) * strength),
            Vec4_Scaled(across, std::cos(acrossPhase + phase) * strength),
        };
        for (const Vec4& force : forces)
        {
            hkpEntity_Activate(body);
            HavokEntity_ApplyForceAt(body, step->deltaTime, &force, &point);
        }
    }
}
