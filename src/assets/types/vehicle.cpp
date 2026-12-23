#include "assets/record_types.h"

// Vehicle blueprints: VehicleBlueprint and its VehicleBlueprintBlocks in game/vehicle_spawn.h.
namespace assets
{
namespace
{
constexpr uint32_t kBlocksAt = 0x7C;
constexpr uint32_t kBlockBytes = 0x24;
constexpr uint32_t kNameBytes = 0x40;

void VisitBlock(Codec& c, uint32_t at)
{
    c.U8s("cell", at, 3);
    c.U8("looseId", at + 0x03);
    c.U8("hasColour", at + 0x04);
    c.U8("setting", at + 0x05);
    c.U8("kindPlusOne", at + 0x06);
    c.Aid("asset", at + 0x08);
    c.F32s("angles", at + 0x0C, 3);
    c.U32("colour", at + 0x18);
    c.U32("firstButtonBits", at + 0x1C);
    c.U32("secondButtonBits", at + 0x20);
}
} // namespace

void VisitVehicle(Codec& c, uint32_t at)
{
    const uint32_t count = c.U16("blockCount", at);
    c.U8("isConnected", at + 0x02);
    c.U8("flags", at + 0x03);
    c.F32("topSpeed", at + 0x04);
    c.F32("fuelCapacity", at + 0x08);
    c.F32("ammoCapacity", at + 0x0C);
    c.F32("weight", at + 0x10);
    c.F32("averageBlockHealth", at + 0x14);
    c.U32("blockBits", at + 0x18);
    c.I32("hasDriverSeat", at + 0x1C);
    // The name is a text's key, or UTF-16 with nameIsText set.
    const uint32_t wide = c.U8("nameIsText", at + 0x78);
    if (wide != 0)
        c.U16s("name", at + 0x20, kNameBytes / 2);
    else
        c.Text("name", at + 0x20, kNameBytes);
    c.Aids("buttonAssets", at + 0x60, 3);
    c.U32s("buttonEntries", at + 0x6C, 3);
    c.List("blocks", at + kBlocksAt, count, kBlockBytes, VisitBlock);
    if (c.Size() != kBlocksAt + count * kBlockBytes)
        c.Fail("a vehicle whose size isn't its blocks'");
}
} // namespace assets
