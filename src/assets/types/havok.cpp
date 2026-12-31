#include "assets/types/havok_record.h"

// The chunks of a havok asset, HavokAsset in game/asset_handlers.h.
namespace assets
{
namespace
{
constexpr uint32_t kChunkEntryBytes = 8; // HavokAssetChunk
constexpr uint32_t kListBytes = 8;       // an address, then how many entries it has

constexpr uint32_t kMassBytes = 0x50;        // HavokMassProperties
constexpr uint32_t kMeshChunkBytes = 0x80;   // HavokMeshChunk
constexpr uint32_t kMaterialBytes = 0x0C;    // HavokMeshMaterial
constexpr uint32_t kShapesChunkBytes = 0x1C; // HavokShapesChunk
constexpr uint32_t kShapeRecordBytes = 0x84; // BlockShapeRecord
constexpr uint32_t kShapeRecordValues = 16;
constexpr uint32_t kShapeChunkBytes = 0x60;   // HavokPackfileChunk, then its mass properties
constexpr uint32_t kRagdollChunkBytes = 0x20; // HavokRagdollChunk
constexpr uint32_t kPhysicsChunkBytes = 0x40; // HavokPhysicsChunk
constexpr uint32_t kBodyRecordBytes = 0xC0;   // HavokBodyRecord
constexpr uint32_t kNameBytes = 0x40;
constexpr uint32_t kAttachmentBytes = 8; // AttachmentAsset
constexpr uint32_t kIndicesPerTriangle = 3;

void VisitMass(Codec& c, uint32_t at)
{
    c.F32("volume", at + 0x00);
    c.F32("mass", at + 0x04);
    c.F32s("centerOfMass", at + 0x10, 4);
    c.F32s("inertiaTensor", at + 0x20, 12);
}

void VisitPointerI32s(Codec& c, const char* name, uint32_t slot, uint32_t count)
{
    const uint32_t data = c.BeginPointer(name, slot, count * 4);
    if (data != 0)
        c.I32s(name, data, count);
}

void VisitMeshMaterial(Codec& c, uint32_t at)
{
    c.U32("filterInfo", at + 0x00);
    c.U8("surface", at + 0x04);
    c.U8s("unk05", at + 0x05, 3);
    c.U32("flags", at + 0x08);
}

// Chunks 0 and 1.
void VisitMeshChunk(Codec& c, uint32_t at)
{
    const uint32_t indices = c.U32("indexCount", at + 0x0C);
    c.U32("vertexCount", at + 0x14);
    c.PointerU8s("triangleMaterials", at + 0x18, indices / kIndicesPerTriangle);
    const uint32_t materials = c.U32("materialCount", at + 0x20);
    c.PointerList("materials", at + 0x1C, materials, kMaterialBytes, VisitMeshMaterial);
    c.Record("mass", at + 0x30, VisitMass);
}

// Only the first modelValueCount values of each kind mean anything; the rest is what the Xbox's tools had in memory.
void VisitShapeRecord(Codec& c, uint32_t at)
{
    c.I32("modelValueCount", at + 0x00);
    c.U32s("modelValueIndex", at + 0x04, kShapeRecordValues);
    c.U32s("modelValue", at + 0x44, kShapeRecordValues);
}

// Chunk 3. Its shapes' offsets and sizes, textOffsets and textSizes, are the loader's.
void VisitShapesChunk(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("shapeCount", at + 0x0C);
    c.PointerList("blockShapes", at + 0x08, count, kShapeRecordBytes, VisitShapeRecord);
    c.PointerList("massProperties", at + 0x18, count, kMassBytes, VisitMass);
}

// Chunk 4.
void VisitShapeChunk(Codec& c, uint32_t at)
{
    c.Record("mass", at + 0x10, VisitMass);
}

// Chunk 5.
void VisitRagdollChunk(Codec& c, uint32_t at)
{
    const uint32_t count08 = c.U32("unk0C", at + 0x0C);
    VisitPointerI32s(c, "unk08", at + 0x08, count08);
    const uint32_t count10 = c.U32("unk14", at + 0x14);
    VisitPointerI32s(c, "unk10", at + 0x10, count10);
    const uint32_t count18 = c.U32("unk1C", at + 0x1C);
    VisitPointerI32s(c, "unk18", at + 0x18, count18);
}

void VisitShapeKeys(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("size", at + 0x04);
    c.PointerU32s("elements", at + 0x00, count);
}

void VisitBodyRecord(Codec& c, uint32_t at)
{
    c.Text("sound", at + 0x00, kNameBytes);
    c.Text("buoyancy", at + 0x40, kNameBytes);
    c.Text("effect", at + 0x80, kNameBytes);
}

void VisitName(Codec& c, uint32_t at)
{
    c.Text("name", at + 0x00, kNameBytes);
}

// Chunk 6.
void VisitPhysicsChunk(Codec& c, uint32_t at)
{
    const uint32_t count10 = c.U32("partCount", at + 0x14);
    c.PointerList("partKeys", at + 0x10, count10, kListBytes, VisitShapeKeys);
    const uint32_t count18 = c.U32("indexCount", at + 0x1C);
    c.PointerU32s("indices", at + 0x18, count18);
    const uint32_t count20 = c.U32("bodyRecordCount", at + 0x24);
    c.PointerList("bodyRecords", at + 0x20, count20, kBodyRecordBytes, VisitBodyRecord);
    const uint32_t count28 = c.U32("bodyRecordIndexCount", at + 0x2C);
    VisitPointerI32s(c, "bodyRecordIndices", at + 0x28, count28);
    const uint32_t count30 = c.U32("constraintNameCount", at + 0x34);
    c.PointerList("constraintNames", at + 0x30, count30, kNameBytes, VisitName);
    const uint32_t count38 = c.U32("constraintNameIndexCount", at + 0x3C);
    VisitPointerI32s(c, "constraintNameIndices", at + 0x38, count38);
}

void VisitAttachment(Codec& c, uint32_t at)
{
    c.Aid("unk00", at + 0x00);
    c.Aid("asset", at + 0x04);
}

void VisitAttachments(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("assetCount", at + 0x04);
    c.PointerList("assets", at + 0x00, count, kAttachmentBytes, VisitAttachment);
}

// Chunk 7.
void VisitAttachmentsChunk(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("attachmentCount", at + 0x04);
    c.PointerList("attachments", at + 0x00, count, kListBytes, VisitAttachments);
}

void VisitChunk(Codec& c, uint32_t at)
{
    const uint32_t type = c.U32("type", at + 0x00);
    const uint32_t slot = at + 0x04;
    if (type == 0 || type == 1)
        c.PointerRecord("data", slot, kMeshChunkBytes, VisitMeshChunk);
    else if (type == 3)
        c.PointerRecord("data", slot, kShapesChunkBytes, VisitShapesChunk);
    else if (type == 4)
        c.PointerRecord("data", slot, kShapeChunkBytes, VisitShapeChunk);
    else if (type == 5)
        c.PointerRecord("data", slot, kRagdollChunkBytes, VisitRagdollChunk);
    else if (type == 6)
        c.PointerRecord("data", slot, kPhysicsChunkBytes, VisitPhysicsChunk);
    else if (type == 7)
        c.PointerRecord("data", slot, kListBytes, VisitAttachmentsChunk);
    else
        c.Fail("a chunk of an unknown type");
}
} // namespace

// The rest of the record is what the load handler fills in.
void VisitHavok(Codec& c, uint32_t at)
{
    const uint32_t count = c.U32("chunkCount", at + 0x04);
    c.PointerList("chunkTable", at + 0x00, count, kChunkEntryBytes, VisitChunk);
}
} // namespace assets
