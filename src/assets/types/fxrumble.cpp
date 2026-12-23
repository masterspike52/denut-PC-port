#include "assets/record_types.h"

// Rumble assets: RumbleAsset in game/input.h.
namespace assets
{
namespace
{
constexpr uint32_t kChannelBytes = 0x6C;

void VisitChannel(Codec& c, uint32_t at)
{
    c.F32s("levelCurve", at, 10);
    c.F32s("falloffCurve", at + 0x28, 10);
    c.F32("waveLow", at + 0x50);
    c.F32("waveHigh", at + 0x54);
    c.F32("waveSpeed", at + 0x58);
    c.F32("startPhase", at + 0x5C);
    c.F32("falloffNear", at + 0x60);
    c.F32("falloffFar", at + 0x64);
    c.F32("frontSpeed", at + 0x68);
}
} // namespace

void VisitFxRumble(Codec& c, uint32_t at)
{
    c.F32("duration", at);
    c.List("channels", at + 0x04, 2, kChannelBytes, VisitChannel);
}
} // namespace assets
