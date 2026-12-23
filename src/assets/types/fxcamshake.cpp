#include "assets/record_types.h"

// Camera shakes: CameraEffectAsset in game/camera.cpp.
namespace assets
{
void VisitFxCamShake(Codec& c, uint32_t at)
{
    c.U32("kind", at);
    c.F32("offset", at + 0x04);
    c.F32("decay", at + 0x08);
    c.F32("nearDistance", at + 0x0C);
    c.F32("farDistance", at + 0x10);
}
} // namespace assets
