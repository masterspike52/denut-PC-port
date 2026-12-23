#pragma once

#include <cstddef>
#include <cstdint>

struct ModelAsset_10_54;
struct ModelInstanceMemory;
struct RenderGraphEffects;
struct RenderGraphEffectsAsset;
struct RenderGraphInstance;
struct RenderGraphInstanceData;
struct RenderGraphObject;
struct RenderGraphObjects;

// A render graph's named property, 12 bytes; its words are the asset's 32-bit addresses.
struct RenderGraphProperty
{
    uint32_t name;          // 0x00, the name kind 1 looks up
    uint32_t alternateName; // 0x04, the name kind 0 looks up
    uint32_t propertyValue; // 0x08, the value
};
// One entry of a property index, sorted by nameHash then duplicateIndex.
struct RenderGraphPropertyIndex
{
    uint32_t nameHash;       // 0x00, AsyncIo_HashFileName of the name
    uint32_t duplicateIndex; // 0x04, 0 for the first of a hash
    uint32_t property;       // 0x08, the property
};
struct RenderGraphProperties
{
    int32_t propertyCount;       // 0x00, the count
    uint32_t properties;         // 0x04, the RenderGraphProperty array
    uint32_t alternateNameIndex; // 0x08, kind 0's index, or 0 to search the array
    uint32_t nameIndex;          // 0x0C, kind 1's index, or 0 to search the array
};

using RenderGraphNameCompare = int (*)(const char* a, const char* b);

// A render graph's resources: the shaders, declarations and buffers to set up; every word is a 32-bit address.
struct RenderResources
{
    uint32_t pixelShaderSlots;    // 0x00, pixel shader slots, each the address of a word holding the shader
    uint32_t pixelShaderCode;     // 0x04, their microcode
    int32_t pixelShaderCount;     // 0x08, the count
    uint32_t vertexShaderSlots;   // 0x0C, vertex shader slots, likewise
    uint32_t vertexShaderCode;    // 0x10, their microcode
    int32_t vertexShaderCount;    // 0x14, the count
    uint32_t declarationSlots;    // 0x18, vertex declaration slots, each the address of a word the declaration goes in
    uint32_t declarationElements; // 0x1C, their elements
    int32_t declarationCount;     // 0x20, the count
    uint32_t vertexBuffers;       // 0x24, RenderResourcesVertexBuffer entries
    uint32_t vertexBufferUsages;  // 0x28, an instance's: a byte per vertex buffer, 1 for usage 4
    int32_t vertexBufferCount;    // 0x2C, the count
    uint32_t indexBuffers;        // 0x30, RenderResourcesIndexBuffer entries
    int32_t indexBufferCount;     // 0x34, the count
    // An instance's own only.
    uint32_t unk38;
    int32_t bufferSetCount; // 0x3C, the RenderResourcesBufferSet count
    uint32_t bufferSets;    // 0x40, RenderResourcesBufferSet entries
};
// 60 bytes: buffers of one length an instance cycles through.
struct RenderResourcesBufferSet
{
    uint8_t unk00[0x20];
    uint32_t isVertexSet;  // 0x20, 0 for index buffers, 1 for vertex buffers
    uint32_t bufferLength; // 0x24, their length
    uint8_t unk28[4];
    int32_t bufferCount;    // 0x2C, the count
    uint32_t buffers;       // 0x30, per buffer: the buffer, then its base offset
    uint32_t currentBuffer; // 0x34, the current one
    uint32_t nextBuffer;    // 0x38, the next one
};
struct RenderResourcesVertexBuffer
{
    uint32_t bufferSlot; // 0x00, the address of a word holding the buffer
    uint32_t baseOffset; // 0x04, its base offset
    uint32_t length;     // 0x08, its length
};
struct RenderResourcesIndexBuffer
{
    uint32_t buffer;     // 0x00, the buffer
    uint32_t baseOffset; // 0x04, its base offset
    uint32_t length;     // 0x08, its length
    uint32_t format;     // 0x0C, its format
};

// An op of a render state program; ops run until opcode 29 and are size bytes apart.
struct RenderStateOp
{
    uint16_t size;  // 0x00, its size
    uint8_t opcode; // 0x02, the opcode; 32 binds a property
    uint8_t unk03;
    uint32_t token;        // 0x04, opcode 32's property index, then its resolver token
    uint32_t resolverData; // 0x08, then its resolver data
};
// A named render state of a program, 20 bytes.
struct RenderStateEntry
{
    uint32_t name;         // 0x00, its name
    uint32_t token;        // 0x04, its resolver token, 0 until resolved
    uint32_t resolverData; // 0x08, its resolver data
    uint32_t unk0C[2];
};
// A render graph's statePrograms.
struct RenderStateProgram
{
    uint32_t ops; // 0x00, its ops
    uint32_t unk04;
    uint32_t properties; // 0x08, its RenderGraphProperties
    uint32_t unk0C;
    uint32_t entries; // 0x10, its RenderStateEntry array
    uint8_t unk14[0xE];
    uint16_t entryCount; // 0x22, the entry count
};

// Writes the state's value at base + offset from the render context.
using RenderStateResolver = void (*)(void* context, uint8_t* base, uint32_t offset);
// What a resolver lookup hands back for a state's name.
using RenderStateResolverLookup = void (*)(const char* name, RenderStateResolver* out);
// Never set on the Xbox: lookups tried before the program's own, for a resolver token (CC, D0) or its data (D4, D8).
using RenderStateHook = void (*)(const char* name, uint32_t* out);
extern RenderStateHook g_opTokenHook;
extern RenderStateHook g_stateTokenHook;
extern RenderStateHook g_opDataHook;
extern RenderStateHook g_stateDataHook;

// Port: the asset's words can't hold a pointer, so resolvers are stored as tokens; 0 is none.
RenderStateResolver RenderStateResolver_FromToken(uint32_t token);

void RenderResources_Init(RenderResources* resources);         // 0x82BC32D0
void RenderResources_CreateShaders(RenderResources* resources); // 0x82BC6740
void RenderStateProgram_Resolve(RenderStateProgram* program, RenderStateResolverLookup lookup); // 0x82BC68F8
void RenderStateProgram_Resolve_RenderGraph_DefaultResolver(RenderStateProgram* program);      // 0x82BC4670
void RenderGraph_DefaultResolver(const char* name, RenderStateResolver* out);                 // 0x82BC45E0
void RenderGraph_ResolveCullMode(void* context, uint8_t* base, uint32_t offset);              // 0x82BC4580
void RenderGraph_ResolveAlphaTestEnable(void* context, uint8_t* base, uint32_t offset);       // 0x82BC6868
uint32_t AnimPlayer_util_82A038C8(const RenderGraphProperties* properties); // 0x82A038C8, the count, 0 without
bool AnimPlayer_util_822702F8(const RenderGraphProperties* properties, int32_t index,
                              const RenderGraphProperty** out); // 0x822702F8

int32_t RenderGraph_Init(void* unk, const ModelAsset_10_54* graph);                       // 0x82BC3388
bool RenderGraph_FindProperty(const ModelAsset_10_54* graph, const char* name, int32_t index,
                              const RenderGraphProperty** out); // 0x82BC3428
int RenderGraphProperties_CompareEntries(const void* a, const void* b); // 0x82A038A0
bool RenderGraphProperties_FindNth(const RenderGraphProperties* properties, const char* name, int32_t index,
                                   int32_t kind, const RenderGraphProperty** out,
                                   RenderGraphNameCompare compare); // 0x82A03920
bool RenderGraphProperties_Find(const RenderGraphProperties* properties, const char* name, int32_t index,
                                int32_t kind, const RenderGraphProperty** out); // 0x82A039F8
bool RenderGraphProperties_Find_thunk(const RenderGraphProperties* properties, const char* name, int32_t index,
                                      const RenderGraphProperty** out); // 0x82A03B50, kind 1
void AnimPlayer_util_82A03910(const RenderGraphProperty* property, uint32_t* out); // 0x82A03910
void ModelRenderGraph_util(const RenderGraphProperty* property, uint32_t* out);    // 0x82270340

bool UsesStr_PART_s_helper_82BC33F8(const ModelAsset_10_54* graph, int32_t index,
                                    const RenderGraphProperty** out); // 0x82BC33F8, one of its properties
void Ptr_Copy_wrapper(const RenderGraphProperty* property, uint32_t* out); // 0x82BC3458, the property's name
void World_util_82BC3660(const ModelAsset_10_54* graph, const RenderGraphObjects** out); // 0x82BC3660
void World_util_helper_82BC3B60(const RenderGraphObjects* objects, uint32_t index,
                                const RenderGraphObject** out); // 0x82BC3B60
void UsesStr_PART_s_helper_82BC3B78(const RenderGraphObjects* objects, const char* name,
                                    uint32_t* index); // 0x82BC3B78, 0xFFFFFFFF when no object has the name
int32_t UsesStr_NOZZLE_helper_82A038E0(const RenderGraphProperties* properties,
                                       const RenderGraphProperty* property); // 0x82A038E0, its index or -1
// The index of one of the graph's animProperties, and the index-th of them with the name.
void UsesStr_NOZZLE_helper(const ModelAsset_10_54* graph, const RenderGraphProperty* property,
                           int32_t* index); // 0x82BC4490
bool RenderGraphProperties_Find_thunk_wrapper(const ModelAsset_10_54* graph, const char* name, int32_t index,
                                              const RenderGraphProperty** out); // 0x82BC44E8

// A graph's sectionTemplate: the sections an instance copies, and pointers linking them; words are 32-bit addresses.
struct RenderGraphTemplate
{
    uint32_t sections;     // 0x00, RenderGraphTemplateSection entries
    uint32_t sectionCount; // 0x04, their count
    uint32_t links;        // 0x08, RenderGraphSectionLink entries
    uint32_t linkCount;    // 0x0C, their count
};
struct RenderGraphTemplateSection
{
    uint32_t sectionInfo; // 0x00, its RenderGraphSectionInfo
    uint32_t name;        // 0x04, its name
};
// Followed by fixupCount RenderGraphSectionFixup entries.
struct RenderGraphSectionInfo
{
    uint32_t size;        // 0x00, the size
    uint32_t alignment;   // 0x04, the alignment
    uint32_t source;      // 0x08, the data to copy, or 0 to zero the copy
    uint32_t addsAddress; // 0x0C, set when the fixups add the copy's address
    int32_t fixupCount;   // 0x10, the fixup count
    uint32_t lastCopy;    // 0x14, where the latest copy went
};
struct RenderGraphSectionFixup
{
    uint32_t offset;     // 0x00, the offset of the word it sets
    uint32_t fixupValue; // 0x04, the value
};
// Sets the word at fromOffset in section fromSection's copy to the address of toOffset in section toSection's.
struct RenderGraphSectionLink
{
    uint32_t fromSection; // 0x00
    uint32_t fromOffset;  // 0x04
    uint32_t toSection;   // 0x08
    uint32_t toOffset;    // 0x0C
};

using RenderGraphSectionFill = void* (*)(void* dest, int value, size_t size);
using RenderGraphSectionCopy = void* (*)(void* dest, const void* source, size_t size);
// How each of .data, .gpu and .gpucached is filled and copied.
struct RenderGraphSectionOps
{
    void* unk00;
    RenderGraphSectionFill fill; // 0x04
    RenderGraphSectionCopy copy; // 0x08
    void* unk0C;
};
extern const RenderGraphSectionOps g_sectionOps[3];

void* memset__wrapper(void* dest, int value, size_t size);                       // 0x82377348
void* memcpy_wrapper_82377318(void* dest, const void* source, size_t size);      // 0x82377318
int32_t RenderGraphTemplate_Find(const RenderGraphTemplate* graphTemplate, const char* name,
                                 RenderGraphSectionInfo** out); // 0x82BC6DE8
uint32_t RenderGraphInstance_shared_82BC6EC0(const RenderGraphTemplate* graphTemplate,
                                             const char* name); // 0x82BC6EC0, the section's size
void RenderGraphInstance_CopyNamedSection(const RenderGraphTemplate* graphTemplate, const char* name,
                                          RenderGraphSectionFill fill, RenderGraphSectionCopy copy,
                                          void* dest); // 0x82BC6E70
void RenderGraphInstance_CopySection(const RenderGraphSectionInfo* info, RenderGraphSectionFill fill,
                                     RenderGraphSectionCopy copy, void* dest); // 0x82BC6F60
void RenderGraphInstance_LinkSections(const RenderGraphTemplate* graphTemplate); // 0x82BC6EF8

uint32_t RenderGraphInstance_RoundUp(const ModelAsset_10_54* graph); // 0x82BC4310
void RenderGraphInstance_shared(const ModelAsset_10_54* graph, RenderGraphInstanceData* data); // 0x82BC4368
uint32_t RenderGraphEffects_StateSize(const RenderGraphEffectsAsset* asset); // 0x82BC4718
void RenderGraphEffects_InitState(const RenderGraphEffectsAsset* asset, uint8_t* data, uint8_t* targetTransforms,
                                  RenderGraphEffects* state); // 0x82BC4738
void RenderGraphInstance_Create_helper(const ModelAsset_10_54* graph, RenderGraphInstanceData* data,
                                       uint32_t* effects, RenderGraphInstanceData** out); // 0x82BC3670
void RenderGraphInstance_InitInstanceTables(const ModelAsset_10_54* graph,
                                            RenderGraphInstanceData* data); // 0x82BC3488
void RenderGraphInstance_PairStreamedTextures(const ModelAsset_10_54* graph,
                                              RenderGraphInstanceData* data); // 0x82BC3710
void RenderGraphInstance_CreateInstanceResources(RenderResources* resources); // 0x82BC3848
void RenderGraphInstance_InitInstanceData(const ModelAsset_10_54* graph, RenderGraphInstanceData* data,
                                          const RenderGraphSectionOps* ops); // 0x82BC3A98
void RenderGraphInstance_CreateInstanceData(const ModelAsset_10_54* graph, RenderGraphInstanceData** out,
                                            ModelInstanceMemory* memory); // 0x82377528
void RenderGraphInstance_Measure(const ModelAsset_10_54* graph, ModelInstanceMemory* memory); // 0x82377380
RenderGraphInstance* RenderGraphInstance_Create(const uint32_t* chunk, ModelInstanceMemory* memory, void* chunk23,
                                                void* vertexData); // 0x82376F68
