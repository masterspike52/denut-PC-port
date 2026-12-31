#include "assets/types/model_record.h"

#include "assets/types/texture_record.h"

// ModelAsset and its chunks. tools/assets/check_model.py runs this file and model_graph.cpp as they are against the
// game's models, so they keep to plain calls, constants, ifs and loops.
namespace assets
{
void VisitGraphPointer(ModelCodec& c, uint32_t at, uint32_t count); // the rest are in model_graph.cpp
void VisitGraph(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphFilters(ModelCodec& c, uint32_t at, uint32_t count);
void VisitProperties(ModelCodec& c, uint32_t at, uint32_t count);
void VisitPropertyList(ModelCodec& c, uint32_t at, uint32_t count);
void VisitPropertyIndex(ModelCodec& c, uint32_t at, uint32_t count);
void VisitShaderProperty(ModelCodec& c, uint32_t at, uint32_t count);
void VisitShaderPropertyParts(ModelCodec& c, uint32_t at, uint32_t count);
void VisitShaderPropertyList(ModelCodec& c, uint32_t at, uint32_t count);
void VisitShaderPropertyValues(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphPlaces(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphPlaceList(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphPlace(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphObjects(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphObjectList(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphTextures(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphEffects(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphEmitters(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphColors(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphLighting(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphLights(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphLightIndex(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphLevels(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphLevelList(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphLevelObjects(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphSpheres(ModelCodec& c, uint32_t at, uint32_t count);
void VisitStateProgram(ModelCodec& c, uint32_t at, uint32_t count);
void VisitStateOps(ModelCodec& c, uint32_t at, uint32_t count);
void VisitStateProgramLists(ModelCodec& c, uint32_t at, uint32_t count);
void VisitStateProgramList(ModelCodec& c, uint32_t at, uint32_t count);
void VisitStateProgramPairs(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphTemplate(ModelCodec& c, uint32_t at, uint32_t count);
void VisitTemplateSections(ModelCodec& c, uint32_t at, uint32_t count);
void VisitTemplateInfo(ModelCodec& c, uint32_t at, uint32_t count);
void VisitGraphResources(ModelCodec& c, uint32_t at, uint32_t count);
void VisitLinks(ModelCodec& c, uint32_t at, uint32_t count);
void VisitResourceVertexBuffers(ModelCodec& c, uint32_t at, uint32_t count);
void VisitResourceIndexBuffers(ModelCodec& c, uint32_t at, uint32_t count);
void VisitStreams(ModelCodec& c, uint32_t at, uint32_t count);
void VisitSkeleton(ModelCodec& c, uint32_t at, uint32_t count);
void VisitSkeletonBones(ModelCodec& c, uint32_t at, uint32_t count);
void VisitPasses(ModelCodec& c, uint32_t at, uint32_t count);
void VisitDrawEntries(ModelCodec& c, uint32_t at, uint32_t count);
void VisitDrawItems(ModelCodec& c, uint32_t at, uint32_t count);
void VisitDrawStreams(ModelCodec& c, uint32_t at, uint32_t count);
void VisitDrawExtraStreams(ModelCodec& c, uint32_t at, uint32_t count);
void VisitDrawConstants(ModelCodec& c, uint32_t at, uint32_t count);
void VisitDrawTextures(ModelCodec& c, uint32_t at, uint32_t count);

namespace
{
constexpr uint32_t kSkeletonRoles = 0x5B;
constexpr uint32_t kNodeBytes = 0x44;
constexpr uint32_t kAttachmentBytes = 0x144;
constexpr uint32_t kAttachmentNameBytes = 0x108;
constexpr uint32_t kEffectBytes = 0x148;
constexpr uint32_t kEffectNameBytes = 0x80;
constexpr uint32_t kPatchBytes = 0xC4;
constexpr uint32_t kZoneBytes = 0x2C;
constexpr uint32_t kGridBytes = 0xA0;
constexpr uint32_t kLightBytes = 0x5C;
constexpr uint32_t kSphereEntryKind = 0;
constexpr uint32_t kBoxEntryKind = 2;

// A chunk's kind by its id; ids 6 and 7 are in the game's code but in no model.
const char* ChunkKind(uint32_t id)
{
    if (id == 0)
        return "ModelChunk0";
    if (id == 1)
        return "ModelChunk1";
    if (id == 2)
        return "ModelChunk2";
    if (id == 4)
        return "ModelChunk4";
    if (id == 5)
        return "ModelChunk5";
    if (id == 8)
        return "ModelChunk8";
    if (id == 10)
        return "RenderGraphPasses";
    if (id == 12)
        return "ModelChunk12";
    if (id == 17)
        return "ModelChunk17";
    if (id == 22)
        return "ModelChunk22";
    if (id == 23)
        return "ModelChunk23";
    if (id == 24)
        return "LevelWaterSheetChunk";
    if (id == 26)
        return "ModelShadowBalls";
    if (id == 27)
        return "ModelChunk27";
    if (id == 30)
        return "ModelChunk30";
    if (id == 31)
        return "ModelChunk31";
    if (id == 32)
        return "ModelChunk32";
    if (id == 35)
        return "ModelChunk35";
    if (id == 37)
        return "ModelLights";
    if (id == 38)
        return "LevelWaterGridChunk";
    return "a chunk that no model had";
}

void VisitModelAsset(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t chunks = c.U32("chunkCount", at + 0x04);
    c.Object("chunkTable", at, "ModelChunkEntry", chunks);
    c.U32("modelFlags", at + 0x08);
    c.U32s("unk0C", at + 0x0C, 2);
}

void VisitChunkEntry(ModelCodec& c, uint32_t at)
{
    const uint32_t id = c.U32("id", at);
    c.Object("address", at + 0x04, ChunkKind(id), 1);
}

void VisitChunkEntries(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x08, VisitChunkEntry);
}

// Chunk 0, boxes in grids.
void VisitModelBoxGridsChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    c.F32s("bounds", at, 6);
    const uint32_t grids = c.U32("gridCount", at + 0x18);
    c.Object("grids", at + 0x1C, "ModelBoxGrid", grids);
}

void VisitBoxGrid(ModelCodec& c, uint32_t at)
{
    const uint32_t across = c.U32("sizeX", at);
    const uint32_t down = c.U32("sizeY", at + 0x04);
    const uint32_t deep = c.U32("sizeZ", at + 0x08);
    c.U32s("unk0C", at + 0x0C, 3);
    c.Object("cells", at + 0x18, "ModelBoxCell", across * down * deep);
}

void VisitBoxGrids(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x1C, VisitBoxGrid);
}

void VisitBoxCell(ModelCodec& c, uint32_t at)
{
    c.U32("unk00", at);
    c.I32("cellId", at + 0x04);
    c.F32s("low", at + 0x08, 3);
    c.F32s("high", at + 0x14, 3);
}

void VisitBoxCells(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x20, VisitBoxCell);
}

// Chunk 1, the occluders.
void VisitModelOccludersChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("occluderCount", at);
    c.Object("occluders", at + 0x04, "ModelOccluder", count);
}

void VisitOccluder(ModelCodec& c, uint32_t at)
{
    c.F32s("size", at, 3);
    c.F32s("angles", at + 0x0C, 3);
    c.F32s("position", at + 0x18, 3);
}

void VisitOccluders(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x24, VisitOccluder);
}

void VisitNode(ModelCodec& c, uint32_t at)
{
    c.U16("id", at);
    c.I16("bone", at + 0x02);
    c.F32s("frame", at + 0x04, 16);
}

// Chunk 2, nodes found by id.
void VisitModelNodesChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("nodeCount", at);
    c.List("items", at + 0x04, count, kNodeBytes, VisitNode);
}

// Chunk 4, spheres and boxes; each gives its own size but the last, whose size is 0.
void VisitModelSpheresAndBoxesChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("entryCount", at);
    c.U32("unk04", at + 0x04);
    uint32_t next = at + 0x08;
    c.BeginList("items");
    for (uint32_t i = 0; i < count; ++i)
    {
        c.BeginItem();
        const uint32_t kind = c.U8("kind", next);
        const uint32_t bytes = c.U8("size", next + 0x01);
        c.I16("id", next + 0x02);
        c.U32("flags", next + 0x04);
        c.I16("bone", next + 0x08);
        c.U16("unk0A", next + 0x0A);
        if (kind == kSphereEntryKind)
            c.F32s("sphere", next + 0x0C, 4);
        else if (kind == kBoxEntryKind)
            c.F32s("box", next + 0x0C, 10);
        else
            c.Fail("a kind of chunk 4 entry that no model had");
        c.EndItem();
        next += bytes;
    }
    c.EndList();
}

// Chunk 5, the model's bounds.
void VisitModelBoundsChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    c.F32s("bounds", at, 22);
}

// Chunk 8, the bone each role has, 0xFF for none.
void VisitModelBoneRolesChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    c.U8s("roleBones", at, kSkeletonRoles);
}

// Chunk 12, what the model's instances attach.
void VisitModelAttachmentsChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t ids = c.U32("assetIdCount", at);
    const uint32_t attachments = c.U32("attachmentCount", at + 0x04);
    const uint32_t frames = c.U32("frameCount", at + 0x08);
    const uint32_t vectors = c.U32("centreCount", at + 0x0C);
    const uint32_t indices = c.U32("childCount", at + 0x10);
    const uint32_t steps = c.U32("steppedCount", at + 0x14);
    c.Object("assetIds", at + 0x18, "AssetId", ids);
    c.Object("attachmentDescs", at + 0x1C, "ModelAttachmentDesc", attachments);
    c.Object("frames", at + 0x20, "Matrix44", frames);
    c.Object("centres", at + 0x24, "float", vectors * 3);
    c.Object("childIndices", at + 0x28, "uint32_t", indices);
    c.Object("steppedIndices", at + 0x2C, "uint32_t", steps);
}

void VisitAssetIds(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.Aids("items", at, count);
}

void VisitAttachment(ModelCodec& c, uint32_t at)
{
    c.I32("modelIndex", at);
    c.I32("animationIndex", at + 0x04);
    c.I32("eventsIndex", at + 0x08);
    c.I32("textureIndex", at + 0x0C);
    c.I32s("frameRange", at + 0x10, 2);
    c.I32("centreIndex", at + 0x18);
    c.I32s("childRange", at + 0x1C, 2);
    c.U32s("unk24", at + 0x24, 2);
    c.F32("childDistance", at + 0x2C);
    c.U32("flags", at + 0x30);
    c.F32("animationStart", at + 0x34);
    c.U32("holdsAnimation", at + 0x38);
    c.Text("name", at + 0x3C, kAttachmentNameBytes);
}

void VisitAttachments(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, kAttachmentBytes, VisitAttachment);
}

void VisitMatrix(ModelCodec& c, uint32_t at)
{
    c.F32s("r", at, 16);
}

void VisitMatrices(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x40, VisitMatrix);
}

void VisitPatch(ModelCodec& c, uint32_t at)
{
    c.Aid("itemModel", at);
    c.U32("unk04", at + 0x04);
    c.F32s("low", at + 0x08, 3);
    c.F32s("high", at + 0x14, 3);
    c.F32("itemSpacing", at + 0x20);
    c.F32("unk24", at + 0x24);
    c.F32("swayAmount", at + 0x28);
    c.F32("animationSpeed", at + 0x2C);
    c.F32("waveLength", at + 0x30);
    c.F32("jitter", at + 0x34);
    c.Aid("heightTexture", at + 0x38);
    c.F32("minHeightScale", at + 0x3C);
    c.F32("maxHeightScale", at + 0x40);
    c.Text("placementTextureName", at + 0x44, 0x80);
}

// Chunk 17, a level's patches of grass and the like.
void VisitModelScatterPatchesChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("patchCount", at);
    c.List("items", at + 0x04, count, kPatchBytes, VisitPatch);
}

void VisitZone(ModelCodec& c, uint32_t at)
{
    c.I32("isDisabled", at);
    if (c.U8("size", at + 0x04) != kZoneBytes)
        c.Fail("a reverb zone of another size");
    c.U8s("unk05", at + 0x05, 3);
    c.U32("reverb", at + 0x08);
    c.F32s("basePosition", at + 0x0C, 3);
    c.F32s("axis", at + 0x18, 3);
    c.F32("radius", at + 0x24);
    c.F32("height", at + 0x28);
}

// Chunk 22, reverb zones.
void VisitModelReverbZonesChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("zoneCount", at);
    c.List("items", at + 0x04, count, kZoneBytes, VisitZone);
}

// Chunk 23, outlines for path finding: a count of corners, where they are, then the corners.
void VisitModelPathObstaclesChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("obstacleCount", at);
    uint32_t next = at + 0x04;
    c.BeginList("items");
    for (uint32_t i = 0; i < count; ++i)
    {
        c.BeginItem();
        const uint32_t corners = c.U32("cornerCount", next);
        c.Link("cornersAddress", next + 0x04);
        c.F32s("corners", next + 0x08, corners * 2);
        next += 0x08 + corners * 0x08;
        c.EndItem();
    }
    c.EndList();
}

// Chunk 24, a water sheet.
void VisitWaterSheet(ModelCodec& c, uint32_t at, uint32_t)
{
    c.F32s("corners", at, 16);
    c.I32("waterEntry", at + 0x40);
    c.U32s("unk44", at + 0x44, 3);
}

// Chunk 26
void VisitShadowBall(ModelCodec& c, uint32_t at)
{
    c.F32s("centre", at, 3);
    c.F32("radius", at + 0x0C);
    c.F32("fadeShare", at + 0x10);
    c.F32("firstPixelShare", at + 0x14);
    c.F32("secondPixelShare", at + 0x18);
}

void VisitShadowBalls(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("ballCount", at);
    c.List("balls", at + 0x04, count, 0x1C, VisitShadowBall);
}

// Chunk 27, a bit for each of the model's values.
void VisitModelValueBitsChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U8("valueCount", at);
    c.U8s("unk01", at + 0x01, 3);
    c.U8s("valueBits", at + 0x04, (count + 7) / 8);
}

void VisitChunk31(ModelCodec& c, uint32_t at, uint32_t)
{
    c.U32("unk00", at);
    c.F32s("unk04", at + 0x04, 7);
}

void VisitModelEffectDesc(ModelCodec& c, uint32_t at)
{
    c.Text("name", at, kEffectNameBytes);
    c.Aid("effectId", at + 0x80);
    c.Text("effectType", at + 0x84, kEffectNameBytes);
    c.F32s("axis", at + 0x104, 3);
    c.F32("angle", at + 0x110);
    c.F32s("position", at + 0x114, 3);
    c.F32s("extents", at + 0x120, 3);
    c.U32("bone", at + 0x12C);
    c.U8("arcsInBursts", at + 0x130);
    c.U8("startsShown", at + 0x131);
    c.U8s("unk132", at + 0x132, 2);
    c.U32("boltIndex", at + 0x134);
    c.U32("boltColour", at + 0x138);
    c.U8("hasFuelShape", at + 0x13C);
    c.U8s("unk13D", at + 0x13D, 3);
    c.U32("fuelRingCount", at + 0x140);
    c.F32("fuelBulge", at + 0x144);
}

// Chunk 32, the model's effects.
void VisitModelEffectsChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("entryCount", at);
    c.List("entries", at + 0x04, count, kEffectBytes, VisitModelEffectDesc);
}

// Chunk 35, membranes: each has its columns and rows, then a point and a byte per vertex.
void VisitModelMembranesChunk(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("membraneCount", at);
    c.U32("vertexCount", at + 0x04);
    uint32_t next = at + 0x08;
    c.BeginList("items");
    for (uint32_t i = 0; i < count; ++i)
    {
        c.BeginItem();
        c.U32("firstVertex", next);
        const uint32_t columns = c.U32("columns", next + 0x04);
        const uint32_t rows = c.U32("rows", next + 0x08);
        c.F32s("points", next + 0x0C, columns * rows * 3);
        next += 0x0C + columns * rows * 0x0C;
        c.U8s("pinned", next, columns * rows);
        next += columns * rows;
        c.EndItem();
    }
    c.EndList();
}

// Chunk 37
void VisitLights(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("lightCount", at + 0x04);
    c.Object("lights", at, "ModelLight", count);
}

void VisitLight(ModelCodec& c, uint32_t at)
{
    c.U32("unk00", at);
    c.F32s("position", at + 0x04, 3);
    c.F32("innerRadius", at + 0x10);
    c.F32("radius", at + 0x14);
    c.F32s("colour", at + 0x18, 4);
    c.I32("bone", at + 0x28);
    c.F32s("direction", at + 0x2C, 3);
    c.F32("coneAngle", at + 0x38);
    c.F32("unk3C", at + 0x3C);
    c.I32("changeKind", at + 0x40);
    c.F32("changePeriod", at + 0x44);
    c.F32s("changeColour", at + 0x48, 4);
    c.I32("regionId", at + 0x58);
}

void VisitLightList(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, kLightBytes, VisitLight);
}

// Chunk 38, water grids. Their vertices are in the .gpu part.
void VisitWaterGrids(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("gridCount", at);
    c.Object("grids", at + 0x04, "LevelWaterGrid", count);
}

void VisitWaterGrid(ModelCodec& c, uint32_t at)
{
    c.I32("waterEntry", at);
    const uint32_t ranges = c.U32("bufferCount", at + 0x04);
    c.Object("ranges", at + 0x08, "LevelWaterGridRange", ranges);
    c.I32("vertexCount", at + 0x0C);
    c.Link("vertices", at + 0x10);
    c.U32s("unk14", at + 0x14, 3);
    c.F32s("corners", at + 0x20, 16);
    c.F32s("origin", at + 0x60, 4);
    c.F32s("farCorner", at + 0x70, 4);
    c.F32s("cellSize", at + 0x80, 4);
    const uint32_t columns = c.U32("columnCount", at + 0x90);
    const uint32_t rows = c.U32("rowCount", at + 0x94);
    c.Object("cells", at + 0x98, "LevelWaterGridCell", columns * rows);
    c.U32("unk9C", at + 0x9C);
}

void VisitWaterGridList(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, kGridBytes, VisitWaterGrid);
}

void VisitWaterRange(ModelCodec& c, uint32_t at)
{
    c.U32("unk00", at);
    c.U32("indexCount", at + 0x04);
    c.U32("firstIndex", at + 0x08);
    c.F32s("bounds", at + 0x0C, 6);
}

void VisitWaterRanges(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x24, VisitWaterRange);
}

void VisitWaterCell(ModelCodec& c, uint32_t at)
{
    const uint32_t pieces = c.U32("pieceCount", at);
    c.Object("pieces", at + 0x04, "LevelWaterGridPiece", pieces);
}

void VisitWaterCells(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x08, VisitWaterCell);
}

void VisitWaterPiece(ModelCodec& c, uint32_t at)
{
    c.F32("height", at);
    c.I32("stopsSearch", at + 0x04);
    const uint32_t triangles = c.U32("triangleCount", at + 0x08);
    c.Object("triangles", at + 0x0C, "float", triangles * 6);
}

void VisitWaterPieces(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x10, VisitWaterPiece);
}

void VisitTexture(ModelCodec& c, uint32_t at, uint32_t)
{
    VisitTextureRecord(c, at);
}

void VisitBytes(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.U8s("items", at, count);
}

void VisitFloats(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.F32s("items", at, count);
}

void VisitWords(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.U32s("items", at, count);
}

void VisitSigned(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.I32s("items", at, count);
}

constexpr ModelCodec::Kind kKinds[] = {
    {"ModelAsset", VisitModelAsset, 0},
    {"ModelChunkEntry", VisitChunkEntries, 0},
    {"ModelChunk0", VisitModelBoxGridsChunk, 0},
    {"ModelBoxGrid", VisitBoxGrids, 0},
    {"ModelBoxCell", VisitBoxCells, 0},
    {"ModelChunk1", VisitModelOccludersChunk, 0},
    {"ModelOccluder", VisitOccluders, 0},
    {"ModelChunk2", VisitModelNodesChunk, 0},
    {"ModelChunk4", VisitModelSpheresAndBoxesChunk, 0},
    {"ModelChunk5", VisitModelBoundsChunk, 0},
    {"ModelChunk8", VisitModelBoneRolesChunk, 0},
    {"ModelChunk12", VisitModelAttachmentsChunk, 0},
    {"AssetId", VisitAssetIds, 0},
    {"ModelAttachmentDesc", VisitAttachments, 0},
    {"Matrix44", VisitMatrices, 0},
    {"ModelChunk17", VisitModelScatterPatchesChunk, 0},
    {"ModelChunk22", VisitModelReverbZonesChunk, 0},
    {"ModelChunk23", VisitModelPathObstaclesChunk, 0},
    {"LevelWaterSheetChunk", VisitWaterSheet, 0},
    {"ModelShadowBalls", VisitShadowBalls, 0},
    {"ModelChunk27", VisitModelValueBitsChunk, 0},
    {"ModelChunk31", VisitChunk31, 0},
    {"ModelChunk32", VisitModelEffectsChunk, 0},
    {"ModelChunk35", VisitModelMembranesChunk, 0},
    {"ModelLights", VisitLights, 0},
    {"ModelLight", VisitLightList, 0},
    {"LevelWaterGridChunk", VisitWaterGrids, 0},
    {"LevelWaterGrid", VisitWaterGridList, 0},
    {"LevelWaterGridRange", VisitWaterRanges, 0},
    {"LevelWaterGridCell", VisitWaterCells, 0},
    {"LevelWaterGridPiece", VisitWaterPieces, 0},
    {"ModelChunk30", VisitGraphPointer, 0},
    {"ModelAsset_10_54", VisitGraph, 0},
    {"RenderGraphObjectFilter", VisitGraphFilters, 0},
    {"RenderGraphProperties", VisitProperties, 0},
    {"RenderGraphProperty", VisitPropertyList, 0},
    {"RenderGraphPropertyIndex", VisitPropertyIndex, 0},
    {"RenderGraphProperty_08", VisitShaderProperty, 0},
    {"RenderGraphProperty_08_00", VisitShaderPropertyParts, 0},
    {"RenderGraphProperty_08_00_04", VisitShaderPropertyList, 0},
    {"RenderGraphProperty_08_00_04_04", VisitShaderPropertyValues, 0},
    {"ModelAsset_10_54_24", VisitGraphPlaces, 0},
    {"ModelAsset_10_54_24_04", VisitGraphPlaceList, 0},
    {"ModelAsset_10_54_24_04_08", VisitGraphPlace, 0},
    {"RenderGraphObjects", VisitGraphObjects, 0},
    {"RenderGraphObject", VisitGraphObjectList, 0},
    {"ModelAsset_10_54_7C", VisitGraphTextures, 0},
    {"RenderGraphEffectsAsset", VisitGraphEffects, 0},
    {"RenderGraphEmitterDesc", VisitGraphEmitters, 0},
    {"RenderGraphColorDesc", VisitGraphColors, 0},
    {"ModelAsset_10_54_E4", VisitGraphLighting, 0},
    {"ModelAsset_10_54_E4_1C", VisitGraphLights, 0},
    {"ModelAsset_10_54_E4_20", VisitGraphLightIndex, 0},
    {"ModelAsset_10_54_144", VisitGraphLevels, 0},
    {"ModelAsset_10_54_144_04", VisitGraphLevelList, 0},
    {"ModelAsset_10_54_144_04_0C", VisitGraphLevelObjects, 0},
    {"ModelAsset_10_54_148", VisitGraphSpheres, 0},
    {"RenderStateProgram", VisitStateProgram, 0},
    {"RenderStateOp", VisitStateOps, 0},
    {"RenderStateProgram_04", VisitStateProgramLists, 0},
    {"RenderStateProgram_04_00", VisitStateProgramList, 0},
    {"RenderStateProgram_04_00_00", VisitStateProgramPairs, 0},
    {"RenderGraphTemplate", VisitGraphTemplate, 0},
    {"RenderGraphTemplateSection", VisitTemplateSections, 0},
    {"RenderGraphSectionInfo", VisitTemplateInfo, 0},
    {"RenderResources", VisitGraphResources, 0},
    {"RenderResources_00", VisitLinks, 0},
    {"RenderResourcesVertexBuffer", VisitResourceVertexBuffers, 0},
    {"RenderResourcesIndexBuffer", VisitResourceIndexBuffers, 0},
    {"RenderStateOp_08", VisitStreams, 0x10},
    {"Skeleton", VisitSkeleton, 0},
    {"SkeletonBone", VisitSkeletonBones, 0},
    {"RenderGraphPasses", VisitPasses, 0},
    {"RenderGraphDrawEntry", VisitDrawEntries, 0},
    {"RenderGraphDrawItem", VisitDrawItems, 0},
    {"RenderGraphDrawItem_00", VisitDrawStreams, 0},
    {"RenderGraphDrawItem_04", VisitDrawExtraStreams, 0},
    {"RenderGraphDrawItem_08", VisitLinks, 0},
    {"RenderGraphDrawItem_14", VisitDrawConstants, 0},
    {"RenderGraphDrawItem_18", VisitDrawTextures, 0},
    {"RenderGraphDrawItem_1C", VisitDrawStreams, 0},
    {"TextureAsset", VisitTexture, 0},
    {"uint8_t", VisitBytes, 1},
    {"float", VisitFloats, 4},
    {"uint32_t", VisitWords, 4},
    {"int32_t", VisitSigned, 4},
};
} // namespace

std::span<const ModelCodec::Kind> ModelKinds()
{
    return kKinds;
}
} // namespace assets
