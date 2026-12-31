#include "assets/model_codec.h"

// A model's render graph, chunk 30, and its draw items, chunk 10: the structs of game/render_graph.h and
// game/model_instance.h, whose names and offsets the kinds and fields have.
namespace assets
{
namespace
{
constexpr uint32_t kWordBytes = 4;
constexpr uint32_t kConstantBindings = 8;
constexpr uint32_t kTextureBindings = 16;
constexpr uint32_t kExtraStreams = 16;
constexpr uint32_t kOpEnd = 0x1D;

void VisitGraphFilter(ModelCodec& c, uint32_t at)
{
    c.U32("testedValues", at);
    c.U8s("wantedValues", at + 0x04, 64);
}

// A texture's file is a text, a shader's parameters are lists, and the other values are plain.
void VisitProperty(ModelCodec& c, uint32_t at)
{
    const std::string name = c.Name("name", at);
    c.Name("alternateName", at + 0x04);
    if (name.starts_with("texturefile") || name == "RARE_LocatorId")
        c.Name("propertyValue", at + 0x08);
    else if (name.starts_with("shader_"))
        c.Object("propertyValue", at + 0x08, "RenderGraphProperty_08", 1);
    else
        c.U32("propertyValue", at + 0x08);
}

void VisitIndexEntry(ModelCodec& c, uint32_t at)
{
    c.U32("nameHash", at);
    c.U32("duplicateIndex", at + 0x04);
    c.Link("property", at + 0x08);
}

void VisitShaderPropertyPart(ModelCodec& c, uint32_t at)
{
    c.U32("instanceOffset", at);
    c.Object("unk04", at + 0x04, "RenderGraphProperty_08_00_04", 1);
}

void VisitShaderPropertyValue(ModelCodec& c, uint32_t at)
{
    c.Name("name", at);
    c.U32("unk04", at + 0x04);
    c.U32("unk08", at + 0x08);
    c.U32("unk0C", at + 0x0C);
}

void VisitGraphPlaceEntry(ModelCodec& c, uint32_t at)
{
    c.Name("name", at);
    c.Name("alternateName", at + 0x04);
    c.Object("propertyValue", at + 0x08, "ModelAsset_10_54_24_04_08", 1);
}

void VisitGraphObject(ModelCodec& c, uint32_t at)
{
    c.Name("path", at);
    c.Name("name", at + 0x04);
    c.U32("bitIndex", at + 0x08);
    c.U32("unk0C", at + 0x0C);
    c.U32s("unk10", at + 0x10, 15);
    c.U8("startsHidden", at + 0x4C);
    c.U8s("unk4D", at + 0x4D, 3);
}

void VisitGraphEmitter(ModelCodec& c, uint32_t at)
{
    c.Name("unk00", at);
    c.Name("name", at + 0x04);
    c.Name("unk08", at + 0x08);
    c.U32("unk0C", at + 0x0C);
    c.U32s("unk10", at + 0x10, 2);
    const uint32_t targets = c.U32("targetCount", at + 0x20);
    const uint32_t frames = c.U32("frameOffsetCount", at + 0x28);
    c.Object("matrixOffsets", at + 0x18, "int32_t", targets);
    c.Object("writtenOffsets", at + 0x1C, "int32_t", targets);
    c.Object("frameOffsets", at + 0x24, "int32_t", frames);
    c.F32("speedU", at + 0x2C);
    c.F32("speedV", at + 0x30);
    c.I32("turnsAboutCentre", at + 0x34);
    c.F32("turnSpeedX", at + 0x38);
    c.F32("turnSpeedY", at + 0x3C);
    c.F32("uvTurnSpeed", at + 0x40);
    c.F32("scaleU", at + 0x44);
    c.F32("scaleV", at + 0x48);
    c.I32("frameCount", at + 0x4C);
    c.F32("frameSpeed", at + 0x50);
    c.F32("frameWrap", at + 0x54);
    c.I32("frameMode", at + 0x58);
    c.I32("centresFrames", at + 0x5C);
    c.I32("firstFrame", at + 0x60);
}

void VisitGraphColor(ModelCodec& c, uint32_t at)
{
    c.U32s("unk00", at, 3);
    c.Name("name", at + 0x0C);
    c.F32s("startColour", at + 0x10, 4);
}

void VisitGraphLight(ModelCodec& c, uint32_t at)
{
    c.Name("name", at);
    c.U32("unk04", at + 0x04);
    c.U32("unk08", at + 0x08);
    c.F32s("unk0C", at + 0x0C, 35);
}

void VisitGraphLightHash(ModelCodec& c, uint32_t at)
{
    c.U32("nameHash", at);
    c.U32("lightIndex", at + 0x04);
}

void VisitGraphLevel(ModelCodec& c, uint32_t at)
{
    const uint32_t count = c.U32("levelCount", at);
    c.Object("levels", at + 0x04, "ModelAsset_10_54_144_04", count);
    c.F32s("centre", at + 0x08, 3);
}

void VisitGraphLevelEntry(ModelCodec& c, uint32_t at)
{
    c.F32("startDistance", at);
    c.U32("objectBlend", at + 0x04);
    const uint32_t count = c.U32("objectCount", at + 0x08);
    c.Object("objects", at + 0x0C, "ModelAsset_10_54_144_04_0C", count);
}

void VisitGraphSphere(ModelCodec& c, uint32_t at)
{
    c.F32s("centre", at, 3);
    c.F32("radius", at + 0x0C);
    c.F32("texelScale", at + 0x10);
}

void VisitStateProgramPair(ModelCodec& c, uint32_t at)
{
    c.U32("unk00", at);
    c.U32("unk04", at + 0x04);
}

void VisitTexturePair(ModelCodec& c, uint32_t at)
{
    c.U32("fromTexture", at);
    c.U32("toTexture", at + 0x04);
    c.U16s("unk08", at + 0x08, 2);
}

void VisitStateHash(ModelCodec& c, uint32_t at)
{
    c.U16s("unk00", at, 2);
    c.U32("unk04", at + 0x04);
}

void VisitTemplateSection(ModelCodec& c, uint32_t at)
{
    c.Object("sectionInfo", at, "RenderGraphSectionInfo", 1);
    c.Name("name", at + 0x04);
}

void VisitTemplateFixup(ModelCodec& c, uint32_t at)
{
    c.U32("offset", at);
    c.U32("fixupValue", at + 0x04);
}

void VisitResourceVertexBuffer(ModelCodec& c, uint32_t at)
{
    c.Link("bufferSlot", at);
    c.Link("baseOffset", at + 0x04);
    c.U32("length", at + 0x08);
}

void VisitResourceIndexBuffer(ModelCodec& c, uint32_t at)
{
    c.Link("buffer", at);
    c.Link("baseOffset", at + 0x04);
    c.U32("length", at + 0x08);
    c.U32("format", at + 0x0C);
}

void VisitStream(ModelCodec& c, uint32_t at)
{
    c.U32("stride", at);
    c.Link("buffer", at + 0x04);
    c.Link("data", at + 0x08);
    c.U32("size", at + 0x0C);
}

void VisitBone(ModelCodec& c, uint32_t at)
{
    c.F32s("parentOffset", at, 3);
    c.F32s("position", at + 0x0C, 3);
    c.F32s("rotation", at + 0x18, 4);
    c.U16("parent", at + 0x28);
    c.U16("firstChild", at + 0x2A);
    c.U16("nextSibling", at + 0x2C);
    c.U16("unk2E", at + 0x2E);
    c.U16("mirrorBone", at + 0x30);
    c.U8("depth", at + 0x32);
    c.U8("unk33", at + 0x33);
}

void VisitPass(ModelCodec& c, uint32_t at)
{
    const uint32_t count = c.U32("entryCount", at + 0x04);
    c.Object("entries", at, "RenderGraphDrawEntry", count);
}

void VisitDrawEntry(ModelCodec& c, uint32_t at)
{
    const uint32_t ids = c.U32("idCount", at);
    c.Object("ids", at + 0x04, "int32_t", ids);
    const uint32_t items = c.U32("itemCount", at + 0x08);
    c.Object("items", at + 0x0C, "RenderGraphDrawItem", items);
}

void VisitDrawItem(ModelCodec& c, uint32_t at)
{
    c.Link("vertexStream", at);
    c.Link("extraStreams", at + 0x04);
    c.Link("vertexShader", at + 0x08);
    c.Link("pixelShader", at + 0x0C);
    c.Link("blendColour", at + 0x10);
    c.Link("shaderConstants", at + 0x14);
    c.Link("textures", at + 0x18);
    c.Link("indexBuffer", at + 0x1C);
}

// A vertex buffer and its stride, or an index buffer and how many indices to draw.
void VisitDrawStream(ModelCodec& c, uint32_t at)
{
    c.Link("buffer", at);
    c.U32("strideOrIndexCount", at + 0x04);
}

void VisitDrawExtraStream(ModelCodec& c, uint32_t at)
{
    c.U32("weightCount", at);
    c.U32("boundStreamCount", at + 0x04);
    c.Link("weightsOffset", at + 0x08);
    c.U32("weightRegister", at + 0x0C);
    c.List("streams", at + 0x10, kExtraStreams, 0x08, VisitDrawStream);
}

void VisitConstantBinding(ModelCodec& c, uint32_t at)
{
    c.U32("reg", at);
    c.Link("data", at + 0x04);
    c.U32("count", at + 0x08);
}

void VisitDrawConstantSet(ModelCodec& c, uint32_t at)
{
    c.U32s("bindingCounts", at, 4);
    c.List("vertex", at + 0x10, kConstantBindings, 0x0C, VisitConstantBinding);
    c.List("vertexIndirect", at + 0x70, kConstantBindings, 0x0C, VisitConstantBinding);
    c.List("pixel", at + 0xD0, kConstantBindings, 0x0C, VisitConstantBinding);
    c.List("pixelIndirect", at + 0x130, kConstantBindings, 0x0C, VisitConstantBinding);
}

void VisitTextureBinding(ModelCodec& c, uint32_t at)
{
    c.U32("sampler", at);
    c.U16("texture", at + 0x04);
    c.U16("fallbackTexture", at + 0x06);
    c.U32("addressU", at + 0x08);
    c.U32("addressV", at + 0x0C);
}

void VisitDrawTextureSet(ModelCodec& c, uint32_t at)
{
    c.U32("bindingCount", at);
    c.Link("instanceOffset", at + 0x04);
    c.List("bindings", at + 0x08, kTextureBindings, 0x10, VisitTextureBinding);
}

// What an op has after its size and opcode. The game only reads those of 29, 32 and 67; the others are what the
// draw items were made from, and point at their buffers and shaders.
void VisitStateOpBody(ModelCodec& c, uint32_t at, uint32_t bytes, uint32_t opcode)
{
    if (opcode == 0x01)
    {
        c.U32("unk04", at + 0x04);
        c.U32("unk08", at + 0x08);
        c.Link("unk0C", at + 0x0C);
    }
    else if (opcode == 0x02 || opcode == 0x19)
    {
        c.Link("unk04", at + 0x04);
    }
    else if (opcode == 0x03)
    {
        c.U32("unk04", at + 0x04);
        c.U16s("unk08", at + 0x08, 2);
        c.F32s("unk0C", at + 0x0C, 4);
    }
    else if (opcode == 0x05)
    {
        c.U32("unk04", at + 0x04);
        c.U16s("unk08", at + 0x08, 2);
    }
    else if (opcode == 0x06)
    {
        c.U32("unk04", at + 0x04);
        c.U16s("unk08", at + 0x08, 2);
        c.F32s("unk0C", at + 0x0C, (bytes - 0x0C) / kWordBytes);
    }
    else if (opcode == 0x0C)
    {
        c.U32("unk04", at + 0x04);
        c.U32("unk08", at + 0x08);
    }
    else if (opcode == 0x0F)
    {
        c.U16s("unk04", at + 0x04, 2);
    }
    else if (opcode == 0x12)
    {
        c.Link("unk04", at + 0x04);
        const uint32_t count = c.U16("unk08", at + 0x08);
        c.U16("unk0A", at + 0x0A);
        c.List("unk0C", at + 0x0C, count, 0x08, VisitStateHash);
    }
    else if (opcode == 0x14)
    {
        c.F32("unk04", at + 0x04);
        c.U8s("unk08", at + 0x08, 4);
    }
    else if (opcode == 0x15)
    {
        c.Link("unk04", at + 0x04);
        c.U32("unk08", at + 0x08);
    }
    else if (opcode == 0x16)
    {
        const uint32_t count = c.U8("unk04", at + 0x04);
        c.U8s("unk05", at + 0x05, 3);
        c.Links("unk08", at + 0x08, count);
    }
    else if (opcode == 0x17)
    {
        c.U32("unk04", at + 0x04);
        c.Link("unk08", at + 0x08);
    }
    else if (opcode == 0x1A || opcode == 0x2A)
    {
        c.U32("unk04", at + 0x04);
    }
    else if (opcode == 0x20)
    {
        c.U32("token", at + 0x04);
        c.U32("resolverData", at + 0x08);
        c.U32("unk0C", at + 0x0C);
        c.U16s("unk10", at + 0x10, 6);
    }
    else if (opcode == 0x2E)
    {
        c.Link("unk04", at + 0x04);
        const uint32_t streams = c.U16("streamCount", at + 0x0C);
        c.U16("unk0E", at + 0x0E);
        c.Object("streams", at + 0x08, "RenderStateOp_08", streams);
        c.U32("unk10", at + 0x10);
        c.Link("vertexShader", at + 0x14);
        c.U8s("unk18", at + 0x18, 4);
    }
    else if (opcode == 0x2F)
    {
        c.U16("unk18", at + 0x18);
        const uint32_t used = c.U16("usedTargetCount", at + 0x1A);
        const uint32_t targets = c.U16("targetCount", at + 0x1C);
        c.U16("unk1E", at + 0x1E);
        c.Object("unk04", at + 0x04, "uint8_t", targets);
        c.Object("streams", at + 0x08, "RenderStateOp_08", targets + 1);
        c.Link("unk0C", at + 0x0C);
        c.Object("unk10", at + 0x10, "uint8_t", used);
        c.U32("unk14", at + 0x14);
        c.U32("unk20", at + 0x20);
        c.Link("vertexShader", at + 0x24);
        c.U8s("unk28", at + 0x28, bytes - 0x28);
    }
    else if (opcode == 0x30)
    {
        c.U32("unk04", at + 0x04);
        c.U32("unk08", at + 0x08);
        c.Link("unk0C", at + 0x0C);
        c.U32("unk10", at + 0x10);
    }
    else if (opcode == 0x3B)
    {
        c.U32("unk04", at + 0x04);
        c.F32s("unk08", at + 0x08, 3);
    }
    else if (opcode == 0x43)
    {
        c.U32("unk04", at + 0x04);
        const uint32_t count = c.U16("pairCount", at + 0x08);
        c.U16("unk0A", at + 0x0A);
        c.List("pairs", at + 0x0C, count, 0x0C, VisitTexturePair);
    }
    else if (opcode != kOpEnd)
    {
        c.Fail("a render state op that no model had");
    }
}
} // namespace

// Chunk 30: the graph, then a filter for each of its objects, whose count only the graph has.
void VisitGraphPointer(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t graph = c.Object("graph", at, "ModelAsset_10_54", 1);
    const uint32_t objects = c.Peek(graph + 0x28);
    const uint32_t count = objects ? c.Peek(objects) : 0;
    c.Object("objectFilters", at + 0x04, "RenderGraphObjectFilter", count);
}

void VisitGraph(ModelCodec& c, uint32_t at, uint32_t)
{
    c.Text("typeName", at, 0x0C);
    c.Text("version", at + 0x0C, 0x0E);
    c.U16("unk1A", at + 0x1A);
    const uint32_t textures = c.U32("textureCount", at + 0x1C);
    c.Object("properties", at + 0x20, "RenderGraphProperties", 1);
    c.Object("places", at + 0x24, "ModelAsset_10_54_24", 1);
    c.Object("objects", at + 0x28, "RenderGraphObjects", 1);
    c.U32("unk2C", at + 0x2C);
    c.U32("objectBitsSize", at + 0x30);
    c.U32s("unk34", at + 0x34, 16);
    c.U32("hierarchy", at + 0x74);
    c.U32("unk78", at + 0x78);
    c.Object("textures", at + 0x7C, "ModelAsset_10_54_7C", textures);
    c.U32("unk80", at + 0x80);
    c.F32("unk84", at + 0x84);
    c.U32s("unk88", at + 0x88, 2);
    c.U32("worldViewRegister", at + 0x90);
    c.U32s("unk94", at + 0x94, 16);
    c.U32("settingsVertexRegister", at + 0xD4);
    c.U32("settingsPixelRegister", at + 0xD8);
    c.Object("effects", at + 0xDC, "RenderGraphEffectsAsset", 1);
    c.U32("unkE0", at + 0xE0);
    c.Object("lighting", at + 0xE4, "ModelAsset_10_54_E4", 1);
    c.U32("unkE8", at + 0xE8);
    c.Object("statePrograms", at + 0xEC, "RenderStateProgram", 1);
    c.Object("sectionTemplate", at + 0xF0, "RenderGraphTemplate", 1);
    c.U32("instanceWords", at + 0xF4);
    c.U32("instanceWordCount", at + 0xF8);
    c.Object("resources", at + 0xFC, "RenderResources", 1);
    c.U32("instanceResourcesOffset", at + 0x100);
    c.Object("skeleton", at + 0x104, "Skeleton", 1);
    c.U32("flags", at + 0x108);
    c.Object("unk10C", at + 0x10C, "RenderGraphProperties", 1);
    c.Object("animProperties", at + 0x110, "RenderGraphProperties", 1);
    c.U32s("unk114", at + 0x114, 11);
    const uint32_t levels = c.U32("lodListCount", at + 0x140);
    c.Object("lodLists", at + 0x144, "ModelAsset_10_54_144", levels);
    c.Object("textureBounds", at + 0x148, "ModelAsset_10_54_148", textures);
    c.U32("unk14C", at + 0x14C);
}

void VisitGraphFilters(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x44, VisitGraphFilter);
}

void VisitProperties(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("propertyCount", at);
    c.Object("properties", at + 0x04, "RenderGraphProperty", count);
    c.Object("alternateNameIndex", at + 0x08, "RenderGraphPropertyIndex", count);
    c.Object("nameIndex", at + 0x0C, "RenderGraphPropertyIndex", count);
}

void VisitPropertyList(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x0C, VisitProperty);
}

void VisitPropertyIndex(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x0C, VisitIndexEntry);
}

void VisitShaderProperty(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("styleCount", at + 0x04);
    c.Object("styles", at, "RenderGraphProperty_08_00", count);
}

void VisitShaderPropertyParts(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x08, VisitShaderPropertyPart);
}

void VisitShaderPropertyList(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("unk00", at);
    c.Object("unk04", at + 0x04, "RenderGraphProperty_08_00_04_04", count);
}

void VisitShaderPropertyValues(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x10, VisitShaderPropertyValue);
}

// The graph's named places: properties whose values are 0x140-byte frames.
void VisitGraphPlaces(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("propertyCount", at);
    c.Object("properties", at + 0x04, "ModelAsset_10_54_24_04", count);
    c.Object("alternateNameIndex", at + 0x08, "RenderGraphPropertyIndex", count);
    c.Object("nameIndex", at + 0x0C, "RenderGraphPropertyIndex", count);
}

void VisitGraphPlaceList(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x0C, VisitGraphPlaceEntry);
}

void VisitGraphPlace(ModelCodec& c, uint32_t at, uint32_t)
{
    c.F32s("unk00", at, 24);
    c.U32s("unk60", at + 0x60, 36);
    c.I32("bone", at + 0xF0);
    c.F32s("unkF4", at + 0xF4, 6);
    c.Object("unk10C", at + 0x10C, "RenderGraphProperties", 1);
    c.U32s("unk110", at + 0x110, 7);
    c.Link("unk12C", at + 0x12C);
    c.U32("unk130", at + 0x130);
    c.U32("unk134", at + 0x134);
    c.U32s("unk138", at + 0x138, 2);
}

void VisitGraphObjects(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("objectCount", at);
    c.Object("objects", at + 0x04, "RenderGraphObject", count);
}

void VisitGraphObjectList(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x50, VisitGraphObject);
}

// Null for the textures the graph's properties name; the others are in the model's own files.
void VisitGraphTextures(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.Objects("items", at, count, "TextureAsset");
}

void VisitGraphEffects(ModelCodec& c, uint32_t at, uint32_t)
{
    c.U32("usesFrameStrip", at);
    c.F32("uvScale", at + 0x04);
    const uint32_t emitters = c.U32("emitterCount", at + 0x08);
    c.Object("emitterDescs", at + 0x0C, "RenderGraphEmitterDesc", emitters);
    const uint32_t colors = c.U32("colourCount", at + 0x10);
    c.Object("colourDescs", at + 0x14, "RenderGraphColorDesc", colors);
}

void VisitGraphEmitters(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x64, VisitGraphEmitter);
}

void VisitGraphColors(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x20, VisitGraphColor);
}

void VisitGraphLighting(ModelCodec& c, uint32_t at, uint32_t)
{
    c.Text("typeName", at, 0x09);
    c.Text("version", at + 0x09, 0x0F);
    const uint32_t count = c.U32("lightCount", at + 0x18);
    c.Object("lights", at + 0x1C, "ModelAsset_10_54_E4_1C", count);
    c.Object("lightIndex", at + 0x20, "ModelAsset_10_54_E4_20", count);
    c.U32("unk24", at + 0x24);
    c.U32("unk28", at + 0x28);
}

void VisitGraphLights(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x98, VisitGraphLight);
}

void VisitGraphLightIndex(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x08, VisitGraphLightHash);
}

void VisitGraphLevels(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x14, VisitGraphLevel);
}

void VisitGraphLevelList(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x10, VisitGraphLevelEntry);
}

void VisitGraphLevelObjects(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.Links("items", at, count);
}

void VisitGraphSpheres(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x14, VisitGraphSphere);
}

void VisitStateProgram(ModelCodec& c, uint32_t at, uint32_t)
{
    c.Object("ops", at, "RenderStateOp", 1);
    const uint32_t lists = c.U32("unk1C", at + 0x1C);
    c.Object("unk04", at + 0x04, "RenderStateProgram_04", lists);
    c.Object("properties", at + 0x08, "RenderGraphProperties", 1);
    c.U32("unk0C", at + 0x0C);
    c.U32("entries", at + 0x10);
    c.Name("name", at + 0x14);
    c.U32("unk18", at + 0x18);
    c.U16("unk20", at + 0x20);
    c.U16("entryCount", at + 0x22);
}

// Every op of the program, one after another up to its end.
void VisitStateOps(ModelCodec& c, uint32_t at, uint32_t)
{
    uint32_t next = at;
    uint32_t opcode = 0;
    c.BeginList("items");
    while (opcode != kOpEnd && c.Ok())
    {
        c.BeginItem();
        const uint32_t bytes = c.U16("size", next);
        opcode = c.U8("opcode", next + 0x02);
        c.U8("unk03", next + 0x03);
        VisitStateOpBody(c, next, bytes, opcode);
        c.EndItem();
        next += bytes;
    }
    c.EndList();
}

void VisitStateProgramLists(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.Objects("items", at, count, "RenderStateProgram_04_00");
}

void VisitStateProgramList(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t count = c.U32("unk04", at + 0x04);
    c.Object("unk00", at, "RenderStateProgram_04_00_00", count);
}

void VisitStateProgramPairs(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x08, VisitStateProgramPair);
}

void VisitGraphTemplate(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t sections = c.U32("sectionCount", at + 0x04);
    c.Object("sections", at, "RenderGraphTemplateSection", sections);
    c.U32("links", at + 0x08);
    if (c.U32("linkCount", at + 0x0C) != 0)
        c.Fail("a graph with links between its sections, which no model had");
}

void VisitTemplateSections(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x08, VisitTemplateSection);
}

void VisitTemplateInfo(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t bytes = c.U32("size", at);
    c.U32("alignment", at + 0x04);
    c.Object("source", at + 0x08, "float", bytes / kWordBytes);
    c.U32("addsAddress", at + 0x0C);
    const uint32_t fixups = c.U32("fixupCount", at + 0x10);
    c.U32("lastCopy", at + 0x14);
    c.List("fixups", at + 0x18, fixups, 0x08, VisitTemplateFixup);
}

void VisitGraphResources(ModelCodec& c, uint32_t at, uint32_t)
{
    const uint32_t pixelShaders = c.U32("pixelShaderCount", at + 0x08);
    c.Object("pixelShaderSlots", at, "RenderResources_00", pixelShaders);
    c.Object("pixelShaderCode", at + 0x04, "RenderResources_00", pixelShaders);
    const uint32_t vertexShaders = c.U32("vertexShaderCount", at + 0x14);
    c.Object("vertexShaderSlots", at + 0x0C, "RenderResources_00", vertexShaders);
    c.Object("vertexShaderCode", at + 0x10, "RenderResources_00", vertexShaders);
    c.U32s("declarations", at + 0x18, 3);
    const uint32_t vertexBuffers = c.U32("vertexBufferCount", at + 0x2C);
    c.Object("vertexBuffers", at + 0x24, "RenderResourcesVertexBuffer", vertexBuffers);
    c.U32("vertexBufferUsages", at + 0x28);
    const uint32_t indexBuffers = c.U32("indexBufferCount", at + 0x34);
    c.Object("indexBuffers", at + 0x30, "RenderResourcesIndexBuffer", indexBuffers);
    c.U32s("unk38", at + 0x38, 3);
}

void VisitLinks(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.Links("items", at, count);
}

void VisitResourceVertexBuffers(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x0C, VisitResourceVertexBuffer);
}

void VisitResourceIndexBuffers(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x10, VisitResourceIndexBuffer);
}

// Vertex buffers: the stride, the header, where its data is, and the bytes of it.
void VisitStreams(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x10, VisitStream);
}

void VisitSkeleton(ModelCodec& c, uint32_t at, uint32_t)
{
    c.Text("typeName", at, 0x0A);
    c.Text("version", at + 0x0A, 0x0E);
    c.U16("unk18", at + 0x18);
    const uint32_t bones = c.U16("boneCount", at + 0x1A);
    c.U16("floatChannelCount", at + 0x1C);
    c.U16("extraChannelCount", at + 0x1E);
    c.Object("boneProperties", at + 0x20, "RenderGraphProperties", 1);
    c.Object("floatChannelProperties", at + 0x24, "RenderGraphProperties", 1);
    c.Object("extraChannelProperties", at + 0x28, "RenderGraphProperties", 1);
    c.Object("bones", at + 0x2C, "SkeletonBone", bones);
}

void VisitSkeletonBones(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x34, VisitBone);
}

// The passes, then what their items bind: eight lists and their counts.
void VisitPasses(ModelCodec& c, uint32_t at, uint32_t)
{
    c.List("passes", at, 8, 0x08, VisitPass);
    const uint32_t streams = c.U32("vertexStreamCount", at + 0x60);
    const uint32_t extraStreams = c.U32("extraStreamCount", at + 0x64);
    const uint32_t vertexShaders = c.U32("vertexShaderCount", at + 0x68);
    const uint32_t pixelShaders = c.U32("pixelShaderCount", at + 0x6C);
    const uint32_t colors = c.U32("blendColourCount", at + 0x70);
    const uint32_t constants = c.U32("shaderConstantCount", at + 0x74);
    const uint32_t textures = c.U32("textureCount", at + 0x78);
    const uint32_t indices = c.U32("indexBufferCount", at + 0x7C);
    c.Object("vertexStreams", at + 0x40, "RenderGraphDrawItem_00", streams);
    c.Object("extraStreams", at + 0x44, "RenderGraphDrawItem_04", extraStreams);
    c.Object("vertexShaders", at + 0x48, "RenderGraphDrawItem_08", vertexShaders);
    c.Object("pixelShaders", at + 0x4C, "RenderGraphDrawItem_08", pixelShaders);
    c.Object("blendColours", at + 0x50, "uint32_t", colors);
    c.Object("shaderConstants", at + 0x54, "RenderGraphDrawItem_14", constants);
    c.Object("textures", at + 0x58, "RenderGraphDrawItem_18", textures);
    c.Object("indexBuffers", at + 0x5C, "RenderGraphDrawItem_1C", indices);
    c.U32("drawableMarker", at + 0x80);
    c.U32("matricesPerDraw", at + 0x84);
}

void VisitDrawEntries(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x10, VisitDrawEntry);
}

void VisitDrawItems(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x20, VisitDrawItem);
}

void VisitDrawStreams(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x08, VisitDrawStream);
}

void VisitDrawExtraStreams(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x90, VisitDrawExtraStream);
}

void VisitDrawConstants(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x190, VisitDrawConstantSet);
}

void VisitDrawTextures(ModelCodec& c, uint32_t at, uint32_t count)
{
    c.List("items", at, count, 0x108, VisitDrawTextureSet);
}
} // namespace assets
