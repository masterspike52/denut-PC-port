#include "assets/record_types.h"

// Avatar Havok data assets: a word with a bit for each section it has, then those sections, as the readers in
// game/vehicle_block_class.cpp go through them. No Havok format is in it.
namespace assets
{
namespace
{
constexpr uint32_t kSectionCells = 1u << 1;
constexpr uint32_t kSectionConnectionPoints = 1u << 2;
constexpr uint32_t kSectionDensityShapes = 1u << 3;

constexpr uint32_t kSection1Header = 40;
constexpr uint32_t kCellBytes = 12;
constexpr uint32_t kSection2Header = 8;
constexpr uint32_t kPointBytes = 40;
constexpr uint32_t kSection3Header = 12;
constexpr uint32_t kShapeBytes = 204;
constexpr uint32_t kFaces = 6;
constexpr uint32_t kFaceBytes = 24;

void VisitCell(Codec& c, uint32_t at)
{
    c.I32s("position", at, 3);
}

// Section 1. Its three words at 0x1C are zero in every asset, and nothing reads them.
uint32_t VisitCellsSection(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("count", at + 0x00);
    c.I32s("min", at + 0x04, 3);
    c.I32s("max", at + 0x10, 3);
    c.List("cells", at + kSection1Header, count, kCellBytes, VisitCell);
    return at + kSection1Header + count * kCellBytes;
}

// A point other blocks join it at, vehicleBlock_InitConnectionPoints' Record from 0x0C on.
void VisitPoint(Codec& c, uint32_t at)
{
    c.I32s("cell", at + 0x00, 3);
    c.I32("face", at + 0x0C);
    c.F32s("position", at + 0x10, 3);
    c.I32("present", at + 0x1C);
    c.I32("value", at + 0x20);
    c.F32("unk24", at + 0x24);
}

// Section 2.
uint32_t VisitConnectionPointsSection(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("count", at + 0x00);
    c.U32("present", at + 0x04);
    c.List("points", at + kSection2Header, count, kPointBytes, VisitPoint);
    return at + kSection2Header + count * kPointBytes;
}

// A ProbeFaceParams, its airLift without the w.
void VisitFace(Codec& c, uint32_t at)
{
    c.F32("unk04", at + 0x00);
    c.F32("areaScale", at + 0x04);
    c.F32("dragCoefficient", at + 0x08);
    c.F32s("airLift", at + 0x0C, 3);
}

void VisitShape(Codec& c, uint32_t at)
{
    c.I32s("cell", at + 0x00, 3);
    c.U32("rotation", at + 0x0C);
    c.F32s("size", at + 0x10, 3);
    c.I32("usesProbeShift", at + 0x1C);
    c.U32("kind", at + 0x20);
    c.F32("underwaterWeight", at + 0x24);
    c.F32("unk28", at + 0x28);
    c.U32s("materials", at + 0x2C, 4);
    c.List("faces", at + 0x3C, kFaces, kFaceBytes, VisitFace);
}

// Section 3.
uint32_t VisitDensityShapesSection(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("count", at + 0x00);
    c.F32("weight", at + 0x04);
    c.I32("usesProbeShift", at + 0x08);
    c.List("shapes", at + kSection3Header, count, kShapeBytes, VisitShape);
    return at + kSection3Header + count * kShapeBytes;
}
} // namespace

void VisitAvatarHavokData(Codec& c, uint32_t at)
{
    const uint32_t sections = c.U32("sections", at);
    if ((sections & ~(kSectionCells | kSectionConnectionPoints | kSectionDensityShapes)) != 0)
        c.Fail("a section of a kind no asset had");
    uint32_t next = at + 4;
    if ((sections & kSectionCells) != 0)
    {
        c.BeginRecord("section1");
        next = VisitCellsSection(c, next);
        c.EndRecord();
    }
    if ((sections & kSectionConnectionPoints) != 0)
    {
        c.BeginRecord("section2");
        next = VisitConnectionPointsSection(c, next);
        c.EndRecord();
    }
    if ((sections & kSectionDensityShapes) != 0)
    {
        c.BeginRecord("section3");
        next = VisitDensityShapesSection(c, next);
        c.EndRecord();
    }
}
} // namespace assets
