#include "assets/record_types.h"

// Preprocessed path mesh assets, as PathMesh_LoadWithPreprocess in game/path_mesh.cpp reads them. Their blocks are
// PathEngine's own "tok" streams, which it puts together byte by byte, low byte first, on every machine.
namespace assets
{
namespace
{
constexpr uint32_t kShapeCount = 3;

// A block after its size, and where the next one starts; none is aligned.
uint32_t VisitBlock(Codec& c, const char* name, uint32_t at)
{
    c.BeginRecord(name);
    const uint32_t size = c.U32("size", at);
    c.Bytes("tok", at + 4, size);
    c.EndRecord();
    return at + 4 + size;
}
} // namespace

void VisitPathEnginePreprocess(Codec& c, uint32_t at)
{
    c.U32("shapeCount", at);
    c.F32s("radii", at + 0x04, kShapeCount);
    uint32_t next = VisitBlock(c, "mesh", at + 0x10);
    c.BeginList("shapes");
    for (uint32_t i = 0; i < kShapeCount && c.Ok(); ++i)
    {
        c.BeginItem();
        next = VisitBlock(c, "collision", next);
        next = VisitBlock(c, "pathfind", next);
        c.EndItem();
    }
    c.EndList();
}
} // namespace assets
