#include "assets/record_types.h"
#include "assets/types/anim_record.h"

// A cutscene: CutsceneAsset and CutsceneTrack in game/asset_handlers.h, CutsceneCamera in game/cutscene.h.
namespace assets
{
namespace
{
constexpr uint32_t kCameraBytes = 0x94;
constexpr uint32_t kChannels = 12;
constexpr uint32_t kChannelBytes = 0x0C;
constexpr uint32_t kTrackBytes = 0x30;

// CutsceneCameraChannel.
void VisitChannel(Codec& c, uint32_t at)
{
    const uint32_t keys = c.U16("keyCount", at);
    c.F32("length", at + 0x04);
    c.PointerF32s("keys", at + 0x08, keys);
}

void VisitCamera(Codec& c, uint32_t at)
{
    c.PointerText("unk00", at);
    c.List("channels", at + 0x04, kChannels, kChannelBytes, VisitChannel);
}

// CutsceneTrack. vehicleBlueprint is a vehicle's id and rider an objparams'.
void VisitTrack(Codec& c, uint32_t at)
{
    c.Aid("model", at);
    c.Aid("vehicleBlueprint", at + 0x04);
    c.Aid("rider", at + 0x08);
    c.U32("secondRider", at + 0x0C);
    c.U32("thirdRider", at + 0x10);
    c.F32s("actorOffset", at + 0x14, 3);
    c.F32("suspensionShare", at + 0x20);
    c.PointerRecord("animation", at + 0x24, kAnimBytes, VisitAnimRecord);
    c.F32("scale", at + 0x28);
    c.U8("actorId", at + 0x2C);
    c.U8("trackFlags", at + 0x2D);
}
} // namespace

void VisitCutscene(Codec& c, uint32_t at)
{
    c.U16("cameraFrameCount", at);
    const uint32_t cameras = c.U8("cameraCount", at + 0x02);
    const uint32_t tracks = c.U8("trackCount", at + 0x03);
    c.F32("length", at + 0x04);
    c.PointerList("cameras", at + 0x08, cameras, kCameraBytes, VisitCamera);
    c.PointerList("tracks", at + 0x0C, tracks, kTrackBytes, VisitTrack);
}
} // namespace assets
