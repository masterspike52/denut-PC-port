#include "assets/record_types.h"

// Cut cameras: a CutCamAssetKey (game/cutscene.cpp) for each key, up to the asset's end.
namespace assets
{
namespace
{
constexpr uint32_t kKeyBytes = 60;

void VisitKey(Codec& c, uint32_t at)
{
    c.F32s("position", at, 3);
    c.F32s("angles", at + 0x0C, 3);
    c.U32("moveKind", at + 0x18);
    c.F32("fov", at + 0x1C);
    c.F32("holdTime", at + 0x20);
    c.F32("moveTime", at + 0x24);
    c.U32("usesDepthOfField", at + 0x28);
    c.F32s("depthOfField", at + 0x2C, 4);
}
} // namespace

void VisitCutCam(Codec& c, uint32_t at)
{
    c.List("keys", at, c.Size() / kKeyBytes, kKeyBytes, VisitKey);
}
} // namespace assets
